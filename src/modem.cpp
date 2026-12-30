#include "modem.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace rtty {
static const double PI = 3.14159265358979323846;

// ---------------------------------------------------------------- Baudot
//                              0123456789...                    BLANK E LF A SP S I U CR D R J N F C K T Z L W H Y P Q O B G FIGS M X V LTRS
static const char LETTERS[33] = "\0E\nA SIU\rDRJNFCKTZLWHYPQOBG\0MXV";
static const char US_TTY[33]  = "\0" "3\n- \a87\r$4',!:(5\")2#6019?&\0./;";
static const char ITA2[33]    = "\0" "3\n- '87\r\0" "4\a,\0:(5+)2\0" "6019?\0\0./=";
char baudot_char(uint8_t code, bool figures, bool ita2) {
    if (code > 31) return 0;
    return figures ? (ita2 ? ITA2 : US_TTY)[code] : LETTERS[code];
}
static int find_code(const char* table, char c) {
    if (!c) return -1;
    for (int i = 1; i < 31; i++) if (i != FIGS && table[i] == c) return i;
    return -1;
}
static char upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
bool can_send(char c, bool ita2) { return find_code(LETTERS, upper(c)) >= 0 || find_code(ita2 ? ITA2 : US_TTY, upper(c)) >= 0; }

std::vector<uint8_t> Encoder::put(char c, const Settings& s) {
    std::vector<uint8_t> v;
    c = upper(c);
    if (c == ' ' || c == '\r' || c == '\n') {   // the same in both shifts
        v.push_back(c == ' ' ? SPACE : c == '\r' ? CR : LF);
        if (c == ' ') after_space_ = true;
        return v;
    }
    int code = find_code(LETTERS, c), figures = 0;
    if (code < 0) { code = find_code(s.ita2 ? ITA2 : US_TTY, c); figures = 1; }
    if (code < 0) return v;
    // the other side may have gone back to letters at the space, or not: send the shift in both cases where it could be wrong
    if (figures != figures_ || (figures && after_space_ && s.usos_tx)) v.push_back(figures ? FIGS : LTRS);
    figures_ = figures;
    after_space_ = false;
    v.push_back((uint8_t)code);
    return v;
}

// ---------------------------------------------------------------- transmit
Modulator::Modulator(double rate, const Settings& s, double mark, double space)
    : rate_(rate), baud_(s.baud), stop_(s.stop), mark_(mark), space_(space), f_(mark), step_(1 / (0.008 * rate)) {}
void Modulator::run(double f, size_t n, std::vector<float>& out) {
    const double from = f_;
    const size_t slide = from == f ? 0 : (size_t)(0.22 * rate_ / baud_);
    for (size_t i = 0; i < n; i++) {
        f_ = i < slide ? from + (f - from) * (0.5 - 0.5 * std::cos(PI * (double)(i + 1) / (double)slide)) : f;
        phase_ += 2 * PI * f_ / rate_;
        if (phase_ > 2 * PI) phase_ -= 2 * PI;
        level_ = std::min(1.0, level_ + step_);
        out.push_back((float)(std::sin(phase_) * (0.5 - 0.5 * std::cos(PI * level_))));
    }
    f_ = f;
}
void Modulator::tone(bool mark, double bits, std::vector<float>& out) {
    owed_ += bits * rate_ / baud_;
    const size_t n = (size_t)owed_;
    owed_ -= (double)n;
    run(mark ? mark_ : space_, n, out);
}
void Modulator::start(std::vector<float>& out, double seconds) { level_ = 0; idle(out, seconds); }
void Modulator::idle(std::vector<float>& out, double seconds) { run(mark_, (size_t)(seconds * rate_), out); }
void Modulator::code(uint8_t c, std::vector<float>& out) {
    tone(false, 1, out);
    for (int i = 0; i < 5; i++) tone(c >> i & 1, 1, out);
    tone(true, stop_, out);
}
void Modulator::finish(std::vector<float>& out) {
    const size_t n = (size_t)(1 / step_), at = out.size();
    run(mark_, n, out);
    for (size_t i = 0; i < n; i++) out[at + i] *= (float)(0.5 + 0.5 * std::cos(PI * (double)i / (double)n));
    level_ = 0;
}

// ---------------------------------------------------------------- receive
Decoder::Decoder(const Settings& s, double mark, double space) : s_(s), mark_(mark), space_(space) {
    bit_ = (double)RATE / THIN / s.baud;
    const int n = 61;
    double sum = 0;
    for (int i = 0; i < n; i++) {
        const double x = i - (n - 1) / 2.0, fc = 300.0 / RATE;
        const double v = (x == 0 ? 2 * fc : std::sin(2 * PI * fc * x) / (PI * x)) * (0.54 - 0.46 * std::cos(2 * PI * i / (n - 1)));
        fir_.push_back(v);
        sum += v;
    }
    for (auto& v : fir_) v /= sum;
    // Flat and one bit long is best against noise alone, by a few tenths of a dB. With soft edges and one and a half bits long it keeps
    // strong neighbours out, and that decides more contacts
    const int m = std::max(4, (int)std::lround(bit_ * 1.5));
    sum = 0;
    for (int i = 0; i < m; i++) {
        const double v = 0.5 - 0.5 * std::cos(2 * PI * (i + 0.5) / m);
        match_.push_back(v);
        sum += v;
    }
    for (auto& v : match_) v /= sum;
    dm_.assign(fir_.size(), C()); ds_ = dm_;
    bm_.assign(match_.size(), C()); bs_ = bm_;
}
void Decoder::tune(double mark, double space) {
    mark_ = mark; space_ = space; drift_ = 0;
    env_m_ = env_s_ = noise_m_ = noise_s_ = 0;
    figures_ = false;
}
void Decoder::feed(const float* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        const C sm = std::polar(1.0, -2 * PI * (mark_ + drift_) / RATE), ss = std::polar(1.0, -2 * PI * (space_ + drift_) / RATE);
        pm_ *= sm; ps_ *= ss;
        dm_.push_back(pm_ * (double)p[i]); dm_.pop_front();
        ds_.push_back(ps_ * (double)p[i]); ds_.pop_front();
        if (++thin_ < THIN) continue;
        thin_ = 0;
        pm_ /= std::abs(pm_); ps_ /= std::abs(ps_);
        C m, s;
        for (size_t k = 0; k < fir_.size(); k++) { m += dm_[k] * fir_[k]; s += ds_[k] * fir_[k]; }
        bm_.push_back(m); bm_.pop_front();
        bs_.push_back(s); bs_.pop_front();
        m = s = 0;
        for (size_t k = 0; k < match_.size(); k++) { m += bm_[k] * match_[k]; s += bs_[k] * match_[k]; }
        sample(m, s);
    }
}
void Decoder::sample(C m, C s) {
    const double am = std::abs(m), as = std::abs(s);
    // Each tone has its own level, followed as it fades: the decision stays in the middle when one of the two is weaker.
    // The optimal ATC of W7AY (Kok Chen), from "RTTY demodulators"
    auto follow = [](double& v, double x, double up, double down) { v += (x - v) / (x > v ? up : down); };
    follow(env_m_, am, bit_ / 4, bit_ * 16); follow(env_s_, as, bit_ / 4, bit_ * 16);
    follow(noise_m_, am, bit_ * 48, bit_ / 4); follow(noise_s_, as, bit_ * 48, bit_ / 4);
    const double floor = std::min(noise_m_, noise_s_);
    const double em = std::max(0.0, env_m_ - floor), es = std::max(0.0, env_s_ - floor);
    const double cm = std::clamp(am - floor, 0.0, em), cs = std::clamp(as - floor, 0.0, es);
    double soft = cm * em - cs * es - 0.25 * (em * em - es * es);
    soft /= std::max(1e-18, soft > 0 ? 0.75 * em * em + 0.25 * es * es : 0.75 * es * es + 0.25 * em * em);   // a whole mark is 1, a whole space -1
    line_.push_back({(float)soft, (float)((am - as) / std::max(1e-12, am + as)), m, s});

    // the cross: the envelopes on two tones, as on an oscilloscope behind mark and space filters
    const double top = std::max(1e-9, std::max(env_m_, env_s_));
    cross_phase_ += 0.9;
    cross.push_back({(float)(am / top * std::sin(cross_phase_)), (float)(as / top * std::sin(cross_phase_))});
    while (cross.size() > 300) cross.pop_front();

    // a character: start bit (space), five bits, stop bit (mark). It is looked for wherever it may begin, and of the places
    // where it could be, the one where all the bits are clearest counts.
    const double end = (double)(base_ + line_.size() - 1);
    while (next_ + 15 * bit_ < end) {
        const size_t t = (size_t)std::lround(next_);
        if (frame(t) > 0) { decide(t); continue; }
        next_ += 1;
    }
    while (line_.size() > 400 && (double)base_ + 60 < next_) { line_.pop_front(); base_++; }
}
double Decoder::bit(size_t start, double bits) const {
    const size_t i = (size_t)std::lround((double)start + bits * bit_) - base_;
    return i < line_.size() ? line_[i].soft : 0;
}
// a start and a stop bit here? 0: no
double Decoder::frame(size_t t) const {
    const double b0 = -bit(t, 0), b6 = bit(t, 6);
    return b0 > 0 && b6 > 0 ? b0 + b6 : 0;
}
void Decoder::decide(size_t start) {
    size_t best = start;
    double most = -1e9;
    for (size_t t = start; t <= start + (size_t)(bit_ * 0.8); t++) {
        double v = frame(t);
        if (v <= 0) continue;
        for (int k = 1; k <= 5; k++) v += std::fabs(bit(t, k));
        // the next character helps to find this one
        v += std::max({frame(t + (size_t)(7 * bit_)), frame(t + (size_t)std::lround(7.5 * bit_)), frame(t + (size_t)(8 * bit_))});
        if (v > most) { most = v; best = t; }
    }
    uint8_t code = 0;
    double q = 0, turn_n = 0;
    C turn;
    for (int k = 0; k <= 6; k++) {
        const double b = bit(best, k);
        if (k >= 1 && k <= 5 && b > 0) code |= (uint8_t)(1 << (k - 1));
        const size_t i = (size_t)std::lround((double)best + k * bit_) - base_;
        if (i >= line_.size()) continue;
        q += std::fabs(line_[i].ratio) / 7;
        for (size_t j = i > 3 ? i - 2 : 1; j <= i + 2 && j < line_.size(); j++) {   // how fast the tone turns: how far off it is
            const C x = b > 0 ? line_[j].m * std::conj(line_[j - 1].m) : line_[j].s * std::conj(line_[j - 1].s);
            const double w = std::abs(x);
            if (w > 0) { turn += x / w * (double)std::fabs(line_[i].ratio); turn_n++; }
        }
    }
    next_ = (double)best + 6.55 * bit_;
    quality_ += (q - quality_) * 0.25;
    if (afc && q > 0.72 && quality_ > std::max(0.62, squelch) && turn_n) {
        const double hz = std::arg(turn) / (2 * PI) * RATE / THIN;
        drift_ = std::clamp(drift_ + std::clamp(hz, -20.0, 20.0) * 0.08, -60.0, 60.0);
    }
    emit(code, q);
}
void Decoder::emit(uint8_t code, double q) {
    Heard h;
    h.code = code;
    h.quality = (float)q;
    if (code == LTRS) figures_ = false;
    else if (code == FIGS) figures_ = true;
    else {
        h.c = baudot_char(code, figures_, s_.ita2);
        if (code == SPACE && s_.usos_rx) figures_ = false;
    }
    const bool was = open_;
    open_ = quality_ > squelch - (was ? 0.03 : 0);   // it does not flutter
    if (!open_) {
        if (was) figures_ = false;
        held_.push_back(h);
        while (held_.size() > 4) held_.pop_front();
        return;
    }
    if (!was) for (auto& x : held_) if (x.quality > squelch) out_.push_back(x);   // the beginning of a transmission
    held_.clear();
    out_.push_back(h);
}

// ---------------------------------------------------------------- spectrum
static void fft(std::vector<std::complex<float>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> step = std::polar(1.0, -2 * PI / (double)len);
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w = 1;
            for (size_t k = 0; k < len / 2; k++, w *= step) {
                const auto u = a[i + k], v = a[i + k + len / 2] * std::complex<float>(w);
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}
Spectrum::Spectrum(int hop) : hop_(hop), ring_(SIZE, 0.0f), window_(SIZE), average_(LINES, 0.0f) {
    for (int i = 0; i < SIZE; i++) window_[i] = (float)(0.5 - 0.5 * std::cos(2 * PI * i / SIZE));
}
void Spectrum::feed(const float* p, size_t n) {
    std::vector<std::complex<float>> a;
    for (size_t i = 0; i < n; i++) {
        ring_[at_] = p[i];
        at_ = (at_ + 1) % SIZE;
        if (++since_ < hop_) continue;
        since_ = 0;
        a.resize(SIZE);
        for (int k = 0; k < SIZE; k++) a[k] = ring_[(at_ + k) % SIZE] * window_[k];
        fft(a);
        std::vector<float> row(LINES);
        for (int k = 0; k < LINES; k++) {
            const float w = std::norm(a[k]) * (16.0f / SIZE / SIZE);
            average_[k] += (w - average_[k]) * 0.08f;
            row[k] = 10 * std::log10(w + 1e-14f);
        }
        rows.push_back(std::move(row));
    }
}
double Spectrum::find(double about, double shift, double reach) const {
    std::vector<float> s(average_.begin() + 60, average_.begin() + 1200);
    std::nth_element(s.begin(), s.begin() + s.size() / 2, s.end());
    const float noise = s[s.size() / 2] + 1e-14f;
    auto at = [&](double hz) {
        const int k = (int)std::lround(hz / HZ);
        float v = 0;
        for (int i = k - 2; i <= k + 2; i++) if (i >= 0 && i < LINES) v += average_[i] / 5;
        return v;
    };
    double best = 0, most = 0;
    for (double f = std::max(200 + shift / 2, about - reach); f <= std::min(3800 - shift / 2, about + reach); f += HZ / 2) {
        const double lo = at(f - shift / 2), hi = at(f + shift / 2), mid = at(f);
        const double v = std::min(lo, hi) - mid * 0.7;   // two humps with a dip, not one wide signal
        if (std::min(lo, hi) > 4 * noise && v > most) { most = v; best = f; }
    }
    return best;
}
}  // namespace rtty

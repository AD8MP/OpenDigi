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
    tm_ = ts_ = Tone();
    figures_ = false;
    waiting_.clear();
    proof_.reset();
    heard_[0][0] = heard_[0][1] = heard_[1][0] = heard_[1][1] = 0;
}
void Decoder::feed(const float* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        // A static crash is many times louder than the rest, but short. It is cut to 3 times the usual size before the narrow filters, which
        // would make it long. A strong station beside ours is loud all the time and passes whole
        double x = p[i];
        const double size = std::fabs(x);
        if (loud_ <= 0) loud_ = size;
        const double top = 3 * loud_;
        if (size > top) x = x > 0 ? top : -top;
        loud_ = std::max(1e-9, loud_ + (std::fabs(x) - loud_) / (0.05 * RATE));
        const C sm = std::polar(1.0, -2 * PI * (mark_ + drift_) / RATE), ss = std::polar(1.0, -2 * PI * (space_ + drift_) / RATE);
        pm_ *= sm; ps_ *= ss;
        // The tuning cross, as on an oscilloscope behind the filters of an old converter: a tuned circuit, 70 Hz wide, for each tone. It is
        // wide enough that a little of each tone comes through the other one's filter, which makes the ovals
        const double pull = 2 * PI * 35 / RATE;
        wm_ += (pm_ * x - wm_) * pull; ws_ += (ps_ * x - ws_) * pull;
        const double high = std::max(std::abs(wm_), std::abs(ws_));
        wave_ = std::max({1e-9, high, wave_ * (1 - 1 / (0.3 * RATE))});
        cross.push_back({(float)((wm_ * std::conj(pm_)).real() / wave_), (float)((ws_ * std::conj(ps_)).real() / wave_)});
        if (cross.size() > 600) cross.pop_front();             // the last 50 ms: two bits
        dm_.push_back(pm_ * x); dm_.pop_front();
        ds_.push_back(ps_ * x); ds_.pop_front();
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
    const double am = std::abs(m), as = std::abs(s), tiny = 1e-12;
    auto follow = [](double& v, double x, double up, double down) { v += (x - v) / (x > v ? up : down); };
    follow(tm_.top, am, bit_ / 4, bit_ * 16); follow(ts_.top, as, bit_ / 4, bit_ * 16);
    follow(tm_.floor, am, bit_ * 48, bit_ / 4); follow(ts_.floor, as, bit_ * 48, bit_ / 4);
    both_ += (am + as - both_) / (bit_ * 4);
    const float ratio = (float)(std::fabs(am - as) / std::max(tiny, am + as));
    {   // LEVELS. Each tone has its own level, followed as it fades: the decision stays in the middle when one of the two is weaker.
        // The optimal ATC of W7AY (Kok Chen), from "RTTY demodulators"
        const double floor = std::min(tm_.floor, ts_.floor);
        const double em = std::max(0.0, tm_.top - floor), es = std::max(0.0, ts_.top - floor);
        const double cm = std::clamp(am - floor, 0.0, em), cs = std::clamp(as - floor, 0.0, es);
        double soft = cm * em - cs * es - 0.25 * (em * em - es * es);
        soft /= std::max(1e-18, soft > 0 ? 0.75 * em * em + 0.25 * es * es : 0.75 * es * es + 0.25 * em * em);
        readers_[LEVELS].line.push_back({(float)soft, ratio});
    }
    // STRONGER. When the signal flutters, levels learned from the last letters are wrong already: which tone is stronger just now?
    readers_[STRONGER].line.push_back({(float)((am - as) / std::max(tiny, both_)), ratio});
    // MARK_ONLY and SPACE_ONLY. A strong station beside ours covers one of the tones. The other one, there or not there, has every bit too
    auto alone = [&](const Tone& t, double a) { return 2 * std::clamp((a - t.floor) / std::max(tiny, t.top - t.floor), 0.0, 1.0) - 1; };
    const double om = alone(tm_, am), os = -alone(ts_, as);
    readers_[MARK_ONLY].line.push_back({(float)om, (float)std::fabs(om)});
    readers_[SPACE_ONLY].line.push_back({(float)os, (float)std::fabs(os)});
    tones_.push_back({m, s});

    for (int w = 0; w < WAYS; w++) read(w);
    print();
    if (tones_.size() > 1200) {
        for (auto& r : readers_) r.line.erase(r.line.begin(), r.line.begin() + 200);
        tones_.erase(tones_.begin(), tones_.begin() + 200);
        base_ += 200;
    }
}
// A character: start bit (space), five bits, stop bit (mark). It is looked for wherever it may begin, and of the places where it could be,
// the one where all the bits are clearest counts.
Decoder::Bit Decoder::bit(const Reader& r, size_t start, double bits) const {
    const size_t i = (size_t)std::lround((double)start + bits * bit_) - base_;
    return i < r.line.size() ? r.line[i] : Bit{0, 0};
}
// a start and a stop bit here? 0: no
double Decoder::frame(const Reader& r, size_t t) const {
    const double b0 = -bit(r, t, 0).soft, b6 = bit(r, t, 6).soft;
    return b0 > 0 && b6 > 0 ? b0 + b6 : 0;
}
void Decoder::read(int way) {
    Reader& r = readers_[way];
    const double end = (double)(base_ + r.line.size() - 1);
    while (r.next + 15 * bit_ < end) {
        const size_t t = (size_t)std::lround(r.next);
        if (frame(r, t) > 0) decide(way, t);
        else r.next += 1;
    }
}
void Decoder::decide(int way, size_t start) {
    Reader& r = readers_[way];
    size_t best = start;
    double most = -1e9;
    for (size_t t = start; t <= start + (size_t)(bit_ * 0.8); t++) {
        double v = frame(r, t);
        if (v <= 0) continue;
        for (int k = 1; k <= 5; k++) v += std::fabs(bit(r, t, k).soft);
        // the next character helps to find this one
        v += std::max({frame(r, t + (size_t)(7 * bit_)), frame(r, t + (size_t)std::lround(7.5 * bit_)), frame(r, t + (size_t)(8 * bit_))});
        if (v > most) { most = v; best = t; }
    }
    Letter l{(double)best, 0, 0, 0, 0, false};
    double turns = 0;
    C turn;
    for (int k = 0; k <= 6; k++) {
        const Bit b = bit(r, best, k);
        const bool mark = b.soft > 0;
        if (k >= 1 && k <= 5 && mark) l.code |= (uint8_t)(1 << (k - 1));
        l.clear += b.clear / 7;
        l.score += std::min(1.0f, std::fabs(b.soft)) / 7;
        if ((way == MARK_ONLY && !mark) || (way == SPACE_ONLY && mark)) continue;
        const size_t i = (size_t)std::lround((double)best + k * bit_) - base_;
        // how fast the tone turns: how far off it is
        for (size_t j = i > 3 ? i - 2 : 1; j <= i + 2 && j < tones_.size(); j++) {
            const C x = mark ? tones_[j].first * std::conj(tones_[j - 1].first) : tones_[j].second * std::conj(tones_[j - 1].second);
            const double w = std::abs(x);
            if (w > 0) { turn += x / w * (double)b.clear; turns++; }
        }
    }
    // one tone alone looks clearer in noise than two compared: on the same scale, for the squelch
    if (way == MARK_ONLY || way == SPACE_ONLY) l.clear = std::max(0.0f, 1 - (1 - l.clear) * 1.7f);
    if (turns) { l.turn = std::arg(turn) / (2 * PI) * RATE / THIN; l.turned = true; }
    r.next = (double)best + 6.55 * bit_;
    r.letters.push_back(l);
}
void Decoder::weigh(const Letter& l) {                       // each letter has a start bit, which is space, and a stop bit, which is mark
    double p[2][2] = {}, n[2] = {};
    for (int k = 0; k <= 6; k++) {
        const size_t i = (size_t)std::lround(l.at + k * bit_) - base_;
        if (i >= tones_.size()) return;
        const int space = k == 0 || (k < 6 && !(l.code >> (k - 1) & 1));
        p[0][space] += std::norm(tones_[i].first);
        p[1][!space] += std::norm(tones_[i].second);
        n[space]++;
    }
    for (int t = 0; t < 2; t++) for (int off = 0; off < 2; off++) {
        double& h = heard_[t][off];
        h += (p[t][off] / n[t ^ off] - h) * (h > 0 ? 0.1 : 1);
    }
}
double Decoder::balance() const {
    const double m = heard_[0][0] - heard_[0][1], s = heard_[1][0] - heard_[1][1], least = std::max(heard_[0][0], heard_[1][0]) * 1e-3 + 1e-18;
    return 10 * std::log10(std::max(m, least) / std::max(s, least));
}
void Decoder::print() {
    // Every reader has read up to 16 bits ago. What is printed is 8 bits older (0.2 seconds), so that the choice can look ahead
    const double now = (double)(base_ + tones_.size() - 1) - 24 * bit_;
    // trust: the score of what was read, over the time; nothing read counts as nothing
    for (auto& r : readers_) {
        double here = 0;
        for (auto& l : r.letters) { const double d = l.at - (now + 8 * bit_); if (d <= 0 && d > -7.5 * bit_) here = l.score; }
        r.trust += (here - r.trust) * 0.12 / (7.5 * bit_);
    }
    // The one that prints keeps a small lead, so that they do not take turns; a tone alone needs a clear lead, because in noise two tones
    // know more than one; and a new signal starts with LEVELS
    auto t = [&](int w) { return readers_[w].trust + (w == used_ ? 0.03 : 0) + (w == LEVELS && !open_ ? 0.05 : 0) - (w == MARK_ONLY || w == SPACE_ONLY ? 0.1 : 0); };
    for (int w = 0; w < WAYS; w++) if (t(w) > t(used_)) used_ = w;
    for (int w = 0; w < WAYS; w++) {
        auto& q = readers_[w].letters;
        while (!q.empty() && q.front().at < now) {
            const Letter l = q.front();
            if (w == used_ && l.at > printed_ + 5 * bit_) {
                printed_ = l.at;
                quality_ += (l.clear - quality_) * 0.25;
                if (afc && l.clear > 0.72 && (automatic ? open_ || quality_ > 0.62 : quality_ > std::max(0.62, squelch)) && l.turned) drift_ = std::clamp(drift_ + std::clamp(l.turn, -20.0, 20.0) * 0.08, -60.0, 60.0);
                weigh(l);
                prove(l);                                    // also with the squelch set by hand, for the report
                if (!automatic) emit(l.code, l.clear);
            }
            q.pop_front();
        }
    }
    if (automatic) open_ = now - proof_.last < RATE / THIN;  // a second
}
void Decoder::prove(const Letter& l) {
    waiting_.push_back({l.at, l.code, l.clear});
    // Letters that repeat prove little: a carrier, PSK31 or the picture of FT8 read as RTTY gives VSVSVS or QQQQ, clear and without end.
    // Only RYRY is sent on purpose. And a tone beside the passband of the radio leaves the other one alone in the noise: that looks clear too
    const uint8_t R = 10, Y = 21;
    const bool same = l.code == before_[0] || l.code == before_[1], ry = (l.code == R && before_[0] == Y) || (l.code == Y && before_[0] == R);
    again_ = same && !ry ? again_ + 1 : 0;
    before_[1] = before_[0];
    before_[0] = l.code;
    double clear = l.clear;
    if (again_) clear = std::min(clear, l.code == LTRS || again_ < 5 ? proof_.usual : proof_.usual - 0.2);
    if (std::fabs(balance()) > 18) clear = std::min(clear, proof_.usual - 0.2);
    proof_.add(clear, l.at, 2.0 * RATE / THIN);
    while (!waiting_.empty()) {
        const Waiting w = waiting_.front();
        if (w.at > proof_.last) { if (w.at > l.at - 20.0 * RATE / THIN) break; }
        else if (w.at >= proof_.from) {
            const double sure = std::clamp((w.q - 0.25) / 0.35, 0.0, 1.0);   // how many of such letters are right
            tally_.clear += sure;
            tally_.doubtful += 1 - sure;
            if (!automatic) { waiting_.pop_front(); continue; }
            if (proof_.from != text_from_) { text_from_ = proof_.from; figures_ = false; }
            put(w.code, w.q, out_);
        }
        waiting_.pop_front();
    }
}
void Decoder::put(uint8_t code, double q, std::vector<Heard>& out) {
    Heard h;
    h.code = code;
    h.quality = (float)q;
    if (code == LTRS) figures_ = false;
    else if (code == FIGS) figures_ = true;
    else {
        h.c = baudot_char(code, figures_, s_.ita2);
        if (code == SPACE && s_.usos_rx) figures_ = false;
    }
    out.push_back(h);
}
void Decoder::emit(uint8_t code, double q) {
    std::vector<Heard> one;
    put(code, q, one);
    const Heard h = one[0];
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
double Spectrum::over_noise(double at) const {
    auto line = [](double hz) { return std::clamp((int)std::lround(hz / HZ), 0, LINES - 1); };
    double noise = 1e9, all = 0;
    for (double from : {-170.0, -110.0, 60.0, 120.0}) {      // the quietest place beside it: on a full band the others are stations
        std::vector<float> v(average_.begin() + line(at + from), average_.begin() + line(at + from + 50) + 1);
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        noise = std::min(noise, (double)v[v.size() / 2]);
    }
    noise += 1e-14;
    for (int k = line(at - 30); k <= line(at + 30); k++) all += average_[k] - noise;
    return 10 * std::log10(std::max(all, noise * 0.1) / (noise * 2500 / HZ));
}
double Spectrum::over_noise(double mark, double space) const {
    const double lo = std::min(mark, space), hi = std::max(mark, space);
    auto line = [](double hz) { return std::clamp((int)std::lround(hz / HZ), 0, LINES - 1); };
    auto middle = [&](double from, double to) {
        std::vector<float> v(average_.begin() + line(from), average_.begin() + line(to) + 1);
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        return (double)v[v.size() / 2];
    };
    const double noise = std::min(middle(lo - 180, lo - 110), middle(hi + 110, hi + 180)) + 1e-14;   // the quieter side: beside the other one may be a station
    double all = 0;
    for (double f : {mark, space}) for (int k = line(f - 40); k <= line(f + 40); k++) all += average_[k] - noise;
    return 10 * std::log10(std::max(all, noise * 0.1) / (noise * 2500 / HZ));
}
std::vector<double> Spectrum::humps(double width, double from, double to) const {
    std::vector<double> out;
    std::vector<float> s(average_.begin() + 60, average_.begin() + 1200);
    std::nth_element(s.begin(), s.begin() + s.size() / 2, s.end());
    const double noise = s[s.size() / 2] + 1e-14;
    const int w = (int)std::lround(width / HZ / 2);
    auto mean = [&](int a, int b) { double v = 0; for (int i = a; i <= b; i++) v += average_[std::clamp(i, 0, LINES - 1)]; return v / (b - a + 1); };
    const int a = std::max(3 * w, (int)(from / HZ)), b = std::min(LINES - 3 * w, (int)(to / HZ));
    for (int k = a; k <= b; k++) {
        const double in = mean(k - w, k + w);
        if (in < 1.6 * noise || in < 1.6 * mean(k - 3 * w, k - w - 2) || in < 1.6 * mean(k + w + 2, k + 3 * w)) continue;
        double best = 0, all = 0, sum = 0;                    // the highest place near here counts, and its center of weight
        for (int i = k - w; i <= k + w; i++) best = std::max(best, mean(i - w, i + w));
        if (in < best) continue;
        for (int i = k - w - 2; i <= k + w + 2; i++) { const double v = std::max(0.0, average_[i] - noise); all += v; sum += v * i; }
        if (all > 0) out.push_back(sum / all * HZ);
    }
    return out;
}
}  // namespace rtty

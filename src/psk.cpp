#include "psk.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace psk {
static const double LEAST = 0.45;                            // the automatic squelch: letters read in a fade must be at least so clear
static const double PI = 3.14159265358979323846;
static const double CUT = 23, KEEP = 0.5;                    // Hz of the narrow filter; how much the symbols before count. Both tried out in noise and fading

// ---------------------------------------------------------------- Varicode, as in the ARRL's PSK31 specification: often used letters are short,
// none has two zeros together, and two zeros are the gap between them. Each number is the bits, the first one sent highest
static const uint16_t CODES[128] = {
    0x2ab, 0x2db, 0x2ed, 0x377, 0x2eb, 0x35f, 0x2ef, 0x2fd, 0x2ff, 0xef, 0x1d, 0x36f, 0x2dd, 0x1f, 0x375, 0x3ab,
    0x2f7, 0x2f5, 0x3ad, 0x3af, 0x35b, 0x36b, 0x36d, 0x357, 0x37b, 0x37d, 0x3b7, 0x355, 0x35d, 0x3bb, 0x2fb, 0x37f,
    0x1, 0x1ff, 0x15f, 0x1f5, 0x1db, 0x2d5, 0x2bb, 0x17f, 0xfb, 0xf7, 0x16f, 0x1df, 0x75, 0x35, 0x57, 0x1af,
    0xb7, 0xbd, 0xed, 0xff, 0x177, 0x15b, 0x16b, 0x1ad, 0x1ab, 0x1b7, 0xf5, 0x1bd, 0x1ed, 0x55, 0x1d7, 0x2af,
    0x2bd, 0x7d, 0xeb, 0xad, 0xb5, 0x77, 0xdb, 0xfd, 0x155, 0x7f, 0x1fd, 0x17d, 0xd7, 0xbb, 0xdd, 0xab,
    0xd5, 0x1dd, 0xaf, 0x6f, 0x6d, 0x157, 0x1b5, 0x15d, 0x175, 0x17b, 0x2ad, 0x1f7, 0x1ef, 0x1fb, 0x2bf, 0x16d,
    0x2df, 0xb, 0x5f, 0x2f, 0x2d, 0x3, 0x3d, 0x5b, 0x2b, 0xd, 0x1eb, 0xbf, 0x1b, 0x3b, 0xf, 0x7,
    0x3f, 0x1bf, 0x15, 0x17, 0x5, 0x37, 0x7b, 0x6b, 0xdf, 0x5d, 0x1d5, 0x2b7, 0x1bb, 0x2b5, 0x2d7, 0x3b5,
};
unsigned varicode(unsigned char c) { return c < 128 ? CODES[c] : 0; }
int varicode_char(unsigned bits) {
    static const std::vector<int8_t> back = [] { std::vector<int8_t> v(1024, -1); for (int i = 0; i < 128; i++) v[CODES[i]] = (int8_t)i; return v; }();
    return bits < back.size() ? back[bits] : -1;
}

// ---------------------------------------------------------------- transmit
void Modulator::run(double from, double to, bool cosine, std::vector<float>& out) {
    owed_ += rate_ / BAUD;
    const size_t n = (size_t)owed_;
    owed_ -= (double)n;
    for (size_t i = 0; i < n; i++) {
        const double x = (double)(i + 1) / (double)n, h = cosine ? from + (to - from) * (0.5 - 0.5 * std::cos(PI * x)) : to;
        phase_ += 2 * PI * middle_ / rate_;
        if (phase_ > 2 * PI) phase_ -= 2 * PI;
        out.push_back((float)(std::sin(phase_) * h));
    }
}
void Modulator::bit(bool one, std::vector<float>& out) { const double to = one ? sign_ : -sign_; run(sign_, to, !one, out); sign_ = to; }
void Modulator::start(std::vector<float>& out, double seconds) {
    run(0, 1, true, out);
    sign_ = 1;
    idle(out, (int)std::lround(seconds * BAUD));
}
void Modulator::idle(std::vector<float>& out, int bits) { for (int i = 0; i < bits; i++) bit(false, out); }
void Modulator::put(unsigned char c, std::vector<float>& out) {
    const unsigned v = varicode(c);
    if (!v) return;
    int top = 0;
    while (v >> (top + 1)) top++;
    for (int i = top; i >= 0; i--) bit(v >> i & 1, out);
    idle(out, 2);
}
void Modulator::finish(std::vector<float>& out) {
    idle(out, 2);
    for (int i = 0; i < 32; i++) bit(true, out);
    run(sign_, 0, true, out);
    sign_ = 0;
}

// ---------------------------------------------------------------- receive
Decoder::Decoder(double middle) : middle_(middle) {
    const int n = 145;
    double sum = 0;
    for (int i = 0; i < n; i++) {                            // up to 100 Hz beside the middle; the narrow filter comes after it
        const double x = i - (n - 1) / 2.0, fc = 100.0 / RATE;
        const double v = (x == 0 ? 2 * fc : std::sin(2 * PI * fc * x) / (PI * x)) * (0.54 - 0.46 * std::cos(2 * PI * i / (n - 1)));
        fir_.push_back(v);
        sum += v;
    }
    for (auto& v : fir_) v /= sum;
    // The narrow filter: as narrow as it can be before one symbol runs into the next. Its width and length were tried out in noise
    const int m = 4 * PER + 1;
    sum = 0;
    for (int i = 0; i < m; i++) {
        const double x = i - (m - 1) / 2.0, fc = CUT / (RATE / (double)THIN);
        const double v = (x == 0 ? 2 * fc : std::sin(2 * PI * fc * x) / (PI * x)) * (0.5 + 0.5 * std::cos(2 * PI * x / (m + 1)));
        shape_.push_back(v);
        sum += v;
    }
    for (auto& v : shape_) v /= sum;
    d_.assign(fir_.size(), C());
    b_.assign(shape_.size(), C());
}
void Decoder::tune(double middle) {
    middle_ = middle;
    drift_ = 0;
    clock_ = ref_ = was_ = spin_ = 0;
    good_ = turns_ = 0;
    quality_ = 0.3;
    open_ = false;
    ways_.clear();
    now_ = 0;
    noise_ = power_ = 0;
    imd_.reset();
    wide_.clear();
    idle_ = 0;
    good_at_ = 0;
    waiting_.clear();
    proof_.reset();
    points.clear();
}
void Decoder::feed(const float* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        double x = p[i];                                     // static crashes are cut before the narrow filters, as for RTTY
        const double size = std::fabs(x), top = 4 * loud_;
        if (loud_ <= 0) loud_ = size;
        else if (size > top) x = x > 0 ? top : -top;
        loud_ = std::max(1e-9, loud_ + (std::fabs(x) - loud_) / (0.05 * RATE));
        turn_ *= std::polar(1.0, -2 * PI * (middle_ + drift_) / RATE);
        d_.push_back(turn_ * x); d_.pop_front();
        if (++thin_ < THIN) continue;
        thin_ = 0;
        turn_ /= std::abs(turn_);
        C z;
        for (size_t k = 0; k < fir_.size(); k++) z += d_[k] * fir_[k];
        b_.push_back(z); b_.pop_front();
        wide_.push_back(z);
        if (wide_.size() > 1600) wide_.erase(wide_.begin(), wide_.begin() + 800);
        z = 0;
        for (size_t k = 0; k < shape_.size(); k++) z += b_[k] * shape_[k];
        sample(z);
    }
}
// Between two symbols that differ the signal goes through nothing, so its height beats 31.25 times a second. That beat is the clock
void Decoder::sample(C z) {
    const double w = std::norm(z), step = 2 * PI / PER;
    size_ += (w - size_) / (PER * 12);
    clock_ += (std::polar(w / std::max(1e-30, size_), -step * at_) - clock_) / (PER * 24.0);
    const double best = std::fmod(std::arg(clock_) / -step + 2 * PER, PER);   // where the beat is highest
    const double from = at_, to = at_ + 1;
    double t = best;
    if (t < from) t += PER;
    if (t >= from && t < to && since_ > PER * 0.6) {         // it lies between the sample before and this one
        symbol(last_ + (z - last_) * (t - from));
        since_ = 0;
    } else since_ += 1;
    last_ = z;
    at_ = to >= PER ? to - PER : to;
}
void Decoder::symbol(C z) {
    const double tiny = 1e-15, size = std::abs(z);
    // compared with the symbols before, not only the last one: that takes some of the noise out of the comparison
    const bool same = (z * std::conj(ref_)).real() >= 0;
    const C v = z * std::conj(ref_);
    const double miss = std::abs(v) > tiny ? std::arg(same ? v : -v) : PI / 2;
    points.push_back({(float)(std::abs(v) > tiny ? v.imag() / std::abs(v) : 0), (float)(std::abs(v) > tiny ? v.real() / std::abs(v) : 0)});
    if (points.size() > 24) points.pop_front();
    ref_ = (same ? ref_ : -ref_) * KEEP + z;
    good_ += (std::cos(2 * miss) - good_) / 20;
    idle_ = same ? 0 : idle_ + 1;
    if (idle_ >= 58 && idle_ % 8 == 2) measure();
    turns_ += ((same ? 0.0 : 1.0) - turns_) / 32;
    quality_ = 0.3 + 0.7 * std::max(0.0, good_);
    // the frequency: twice the turn from one symbol to the next is the same with and without a reversal
    const C d = z * std::conj(was_);
    was_ = z;
    if (std::abs(d) > tiny) spin_ += (d * d / std::norm(d) - spin_) / 16.0;
    if (afc && size > tiny && std::abs(spin_) > 0.45) drift_ = std::clamp(drift_ + std::arg(spin_) / 2 / (2 * PI) * BAUD * 0.04, -40.0, 40.0);
    const bool was = open_;
    if (turns_ > 0.03) proof_.add(std::cos(2 * miss), (double)now_ + 1, 2 * BAUD);   // a plain carrier is no PSK31
    open_ = automatic ? (double)now_ + 1 - proof_.last < BAUD : quality_ > squelch - (was ? 0.05 : 0) && turns_ > 0.03;
    if (open_) good_at_ = now_ + 1;
    else if (now_ > good_at_ + 60) imd_.reset();              // that station is gone
    read(z);
}
double Decoder::spread() const { return std::min(90.0, std::sqrt(-std::log(std::clamp(good_, 1e-4, 1.0)) / 2) * 180 / PI); }
// An idle station sends two tones, half the symbol rate at each side of its middle. An overdriven one adds two more, three times as far away.
// Between them nothing is sent: what is there is noise
void Decoder::measure() {
    const size_t n = 800;                                    // 1.6 seconds
    if (wide_.size() < n) return;
    const C* x = &wide_[wide_.size() - n];
    const double rate = RATE / (double)THIN;
    auto power = [&](double hz) {
        const C step = std::polar(1.0, -2 * PI * hz / rate);
        C turn(1, 0), sum;
        for (size_t i = 0; i < n; i++) { sum += x[i] * turn * (0.5 - 0.5 * std::cos(2 * PI * (double)i / (double)n)); turn *= step; }
        double pass = 0;                                     // what the filter before leaves of it
        for (size_t k = 0; k < fir_.size(); k++) pass += fir_[k] * std::cos(2 * PI * hz / RATE * ((double)k - (double)(fir_.size() - 1) / 2));
        return std::norm(sum) / (pass * pass);
    };
    auto line = [&](double hz) { double p = 0; for (double d = -0.6; d <= 0.61; d += 0.3) p = std::max(p, power(hz + d)); return p; };
    const double a = line(-BAUD / 2), b = line(BAUD / 2), low = line(-BAUD * 1.5), high = line(BAUD * 1.5);
    double noise = 0;
    for (double hz : {-56.0, -39.0, -36.0, 36.0, 39.0, 56.0}) noise += power(hz) / 6;
    if (a <= 0 || b <= 0 || a > 4 * b || b > 4 * a) return;  // fading between them
    const double main = (a + b) / 2, third = std::max(low, high);
    const bool below = third < 5 * noise;
    const double db = 10 * std::log10(std::max(below ? 5 * noise : third, 1e-30) / main);
    if (db > (below ? -20 : -3)) return;                     // too weak a signal to tell
    imd_ = Imd{db, below};
}
// Which letters were sent? In a fade one symbol alone tells nothing: the phase then runs through half a circle without a reversal. So the
// possible texts are followed side by side. Each has its own idea of how strong the signal is, in which phase, and where both are going, and
// pays for what does not fit. Only one way is kept for each beginning of a letter, the cheapest. Half a second later they agree on what was sent.
void Decoder::read(C z) {
    constexpr double GAIN = 0.5, SPEED = 0.2, DAMP = 0.8;    // how fast the ideas follow. Tried out with fading of 0.25 to 1.2 Hz
    constexpr double NO_CODE = 6, RARE = 3, WEAK = 0.5;                  // what a letter that does not exist costs, and one that hardly anybody types. WEAK: a letter with less than half the power of the noise is a guess and is left out
    now_++;
    power_ += (std::norm(z) - power_) / std::min(60.0, now_ + 1.0);
    if (ways_.empty()) { ways_.push_back({}); ways_[0].h = z; ways_[0].bits = 0x7ff; noise_ = std::norm(z) * 0.1; return; }   // in the middle of something
    const double var = std::max(noise_, power_ * 0.02) + 1e-18;
    std::vector<Way> next;
    for (auto& w : ways_) for (int one = 0; one < 2; one++) {
        const C there = one ? w.h + w.v : -(w.h + w.v), miss = z - there;
        unsigned bits = w.bits;
        int zeros = w.zeros;
        double cost = w.cost + std::norm(miss) / var;
        int c = -1;
        bool end = false;
        if (one) {
            if (zeros == 1 && bits) bits <<= 1;
            bits = std::min(bits << 1 | 1, 0x7ffu);          // longer than any letter: a steady tone
            zeros = 0;
        } else if (++zeros >= 2) {                           // two zeros: the letter is complete
            if (bits) { end = true; c = varicode_char(bits); }
            bits = 0;
            zeros = 2;
        }
        const double sum = w.sum + std::norm(there);
        const int n = w.n + 1;
        if (end) cost += c < 0 ? NO_CODE : (c < 32 && c != '\n' && c != '\r' && c != '\b') || (c >= 32 && std::strchr("|`{}~^[]\\_<>#$%;*", c)) ? RARE : 0;
        Way* same = nullptr;
        for (auto& x : next) if (x.bits == bits && x.zeros == zeros) { same = &x; break; }
        if (same && same->cost <= cost) continue;
        if (!same) { next.push_back({}); same = &next.back(); }
        *same = {there + miss * GAIN, (one ? w.v : -w.v) * DAMP + miss * SPEED, bits, zeros, cost, w.text, zeros == 2 ? 0 : sum, zeros == 2 ? 0 : n};
        if (end && c >= 0) same->text.push_back({now_, (char)c, c != ' ' && sum / n < WEAK * var});   // a space keeps words apart, and does no harm
    }
    std::sort(next.begin(), next.end(), [](const Way& a, const Way& b) { return a.cost < b.cost; });
    const double best = next[0].cost;
    while (next.size() > 40 || next.back().cost > best + 25) next.pop_back();
    for (auto& w : next) w.cost -= best;
    noise_ += (std::min(best, 6.0) * var - noise_) / 40;
    ways_.swap(next);
    print();
}
void Decoder::print() {
    while (!ways_[0].text.empty() && now_ - ways_[0].text[0].at >= WAIT) {
        const Letter l = ways_[0].text[0];
        std::vector<Way> keep;                               // the others do not count any more
        for (auto& w : ways_) if (!w.text.empty() && w.text[0].c == l.c && std::labs(w.text[0].at - l.at) <= 1) { w.text.erase(w.text.begin()); keep.push_back(std::move(w)); }
        ways_ = std::move(keep);
        tally_.add(!l.weak && quality_ >= 0.6, (double)now_, 3 * BAUD);
        if (l.weak) continue;
        if (!automatic && good_at_ < l.at) continue;                       // the squelch: no good signal, neither then nor in the half second since. So a short fade does not cut letters off
        rtty::Heard h;
        h.c = l.c;
        h.code = (uint8_t)l.c;
        h.quality = (float)quality_;
        if (automatic) waiting_.push_back({l.at, h});
        else out_.push_back(h);
    }
    while (!waiting_.empty()) {
        const double at = (double)waiting_.front().first;
        if (at > proof_.last) { if (at > (double)now_ - 20 * BAUD) break; }
        else if (at >= proof_.from && !(at > proof_.gap && at < proof_.back && waiting_.front().second.quality < LEAST)) out_.push_back(waiting_.front().second);
        waiting_.pop_front();
    }
}

// ---------------------------------------------------------------- finding a signal
Found look_at(const std::vector<float>& sound, double hz) {
    // Squared, a signal that turns its phase by half a circle has a steady line at twice its frequency
    const int thin = 60;                                     // 200 a second
    std::vector<std::complex<double>> z;
    std::complex<double> turn(1, 0), sum;
    const auto step = std::polar(1.0, -2 * PI * hz / Decoder::RATE);
    int k = 0;
    for (float x : sound) { turn *= step; sum += turn * (double)x; if (++k == thin) { z.push_back(sum); sum = 0; k = 0; turn /= std::abs(turn); } }
    if (z.size() < 200) return {};
    double all = 0, most = 0, off = 0;
    for (auto& v : z) { v *= v; all += std::abs(v); }
    for (double f = -34; f <= 34; f += 0.2) {                // an idle station has two humps, each half a symbol rate beside its middle
        const auto s = std::polar(1.0, -2 * PI * f * thin / Decoder::RATE);
        std::complex<double> t(1, 0), a;
        for (auto& v : z) { a += v * t; t *= s; }
        if (std::abs(a) > most) { most = std::abs(a); off = f / 2; }
    }
    if (all <= 0 || most / all < 0.2) return {};
    Decoder d(hz + off);
    d.squelch = 0.6;
    d.feed(sound.data(), sound.size());
    if (d.reversals() < 0.12 || d.beat() < 0.13 * d.reversals() || std::fabs(d.middle() - hz - off) > 6) return {};   // Morse has no beat
    return {d.middle(), d.quality()};
}
Found find(const std::vector<float>& sound, const rtty::Spectrum& s, double about, double reach) {
    std::vector<std::pair<double, double>> places;           // where the spectrum has a narrow hump: distance, Hz
    for (double hz : s.humps(44, std::max(250.0, about - reach), std::min(3500.0, about + reach))) places.push_back({std::fabs(hz - about), hz});
    std::sort(places.begin(), places.end());
    for (size_t i = 0; i < places.size() && i < 12; i++) if (const Found f = look_at(sound, places[i].second); f.hz && f.quality > 0.72) return f;
    return {};
}
}  // namespace psk

psk::Found rtty::find_sure(const std::vector<float>& sound, const Spectrum& s, const Settings& m, double about, double reach) {
    const double f = s.find(about, m.shift, reach);
    if (!f) return {};
    psk::Found best;
    for (int way = 0; way < 2; way++) {
        const double h = way ? m.shift / 2 : -m.shift / 2;
        Decoder d(m, f + h, f - h);
        d.squelch = 0.45;
        d.feed(sound.data(), sound.size());
        const auto text = d.take();
        if (text.size() > sound.size() / (double)Decoder::RATE * 2.5 && d.quality() > best.quality) best = {f, d.quality()};
    }
    return best.quality > 0.7 ? best : psk::Found{};
}

// An RTTY station has two tones, and one of them alone can look like PSK31 for a moment. So RTTY that decodes always counts more.
bool psk::Watch::due(double now, bool receiving) {
    if (now < next_) return false;
    if (receiving) return true;                              // the caller asks this only while it receives PSK31
    return now - heard_ > QUIET;
}
double psk::Watch::look(double now, const std::vector<float>& sound, const rtty::Spectrum& s, const rtty::Settings& m, bool psk31, double here, bool receiving) {
    next_ = now + (receiving ? 2 : 1);
    if (receiving) heard_ = now;
    const Found r = rtty::find_sure(sound, s, m, here, receiving ? m.shift / 2 + 20 : 3000);
    double other = 0;
    if (receiving) other = psk31 ? r.hz : 0;                 // what it takes for PSK31 is a tone of an RTTY station
    else {
        Found p = find(sound, s, here, 3000);
        if (r.hz && std::fabs(p.hz - r.hz) < m.shift / 2 + 30) p = {};
        if (psk31 ? p.hz : r.hz) own_ = now;
        else if (!own_ || now - own_ > KEEP_OWN) other = psk31 ? r.hz : p.hz;
    }
    const bool twice = other && seen_ && std::fabs(other - seen_) < 12;
    seen_ = twice ? 0 : other;
    return twice ? other : 0;
}

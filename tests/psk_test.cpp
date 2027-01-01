// Tests of the PSK31 modem, on any system: g++ -std=c++17 -O2 tests/psk_test.cpp src/psk.cpp src/modem.cpp -o psk_test && ./psk_test
#include "../src/report.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
static const double PI = 3.14159265358979;
static int fails = 0;
static void check(bool ok, const std::string& what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str()); if (!ok) fails++; }
using Sound = std::vector<float>;
static const std::string TEXT = "CQ CQ de W1AW W1AW pse k. The quick brown fox jumps over the lazy dog 0123456789 (name: Bob) = QTH Newington, CT! ";

static Sound psk31(const std::string& text, double hz, double rate = 12000) {
    psk::Modulator m(rate, hz);
    Sound v;
    m.start(v, 1);
    for (char c : text) m.put((unsigned char)c, v);
    m.finish(v);
    return v;
}
static Sound rtty45(const std::string& text, double mark, double space) {
    const rtty::Settings s;
    rtty::Modulator m(12000, s, mark, space);
    rtty::Encoder e;
    Sound v;
    m.start(v, 0.2);
    for (char c : text) for (auto b : e.put(c, s)) m.code(b, v);
    return v;
}
static void noise(Sound& v, double db, unsigned seed) {      // signal to noise in 2500 Hz; the signal's highest power is 1/2
    std::mt19937 g(seed);
    std::normal_distribution<float> n(0, (float)std::sqrt(0.5 / std::pow(10, db / 10) * 6000 / 2500));
    for (auto& x : v) x += n(g);
}
static std::string read(const Sound& v, double hz, double squelch = 0.65, psk::Decoder* keep = nullptr) {
    psk::Decoder d(hz);
    d.squelch = squelch;
    std::string t;
    for (size_t i = 0; i < v.size(); i += 600) { d.feed(&v[i], std::min<size_t>(600, v.size() - i)); for (auto& h : d.take()) t += h.c; }
    if (keep) *keep = d;
    return t;
}
static size_t distance(const std::string& a, const std::string& b) {
    std::vector<size_t> r(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) r[j] = j;
    for (size_t i = 1; i <= a.size(); i++) {
        size_t diag = r[0];
        r[0] = i;
        for (size_t j = 1; j <= b.size(); j++) { size_t t = r[j]; r[j] = std::min({r[j] + 1, r[j - 1] + 1, diag + (a[i - 1] != b[j - 1])}); diag = t; }
    }
    return r[b.size()];
}
static Sound last(const Sound& v, double seconds) { return Sound(v.end() - std::min(v.size(), (size_t)(seconds * 12000)), v.end()); }
static rtty::Spectrum picture(const Sound& v) { rtty::Spectrum s; s.feed(v.data(), v.size()); return s; }
static Sound part(const Sound& v, double from, double seconds) { return Sound(v.begin() + (long)(from * 12000), v.begin() + (long)((from + seconds) * 12000)); }

int main() {
    using namespace psk;
    {
        bool all = true;
        for (int c = 0; c < 128; c++) {
            const unsigned v = varicode((unsigned char)c);
            all = all && v && v & 1 && varicode_char(v) == c;
            for (unsigned x = v; x; x >>= 1) if (x > 3 && (x & 3) == 0) all = false;
        }
        check(all && varicode(' ') == 1 && varicode('e') == 3 && varicode('A') == 0x7d, "Varicode: each character has its own code, without two zeros together");
    }
    {   // IMD of a signal that is bent as c x^3 bends it: 20 log (3/4 c A^3 / (A - 9/4 c A^3)), A = 1/2
        for (double c : {0.1, 0.3, 0.6}) {
            Modulator m(12000, 1500);
            Sound v;
            m.start(v, 4);
            for (auto& x : v) x -= (float)(c * x * x * x);
            noise(v, 25, 2);
            Decoder d(1502);
            d.feed(v.data(), v.size());
            const double want = 20 * std::log10(0.75 * c * 0.125 / (0.5 - 2.25 * c * 0.125));
            check(d.imd() && std::fabs(d.imd()->db - want) < 1.5 && d.spread() < 10, "IMD: " + std::to_string(d.imd() ? d.imd()->db : 0) + ", should be " + std::to_string(want));
        }
        Sound v(12000 * 300, 0);
        noise(v, 0, 4);
        Decoder d(1500);
        d.automatic = true;
        d.feed(v.data(), v.size());
        check(d.take().empty() && !d.imd() && d.spread() > 30, "automatic squelch: nothing from 5 minutes of noise, no IMD");
        auto w = psk31(TEXT, 1500);
        noise(w, -8, 6);
        Decoder e(1500);
        e.automatic = true;
        e.feed(w.data(), w.size());
        w.assign(12000 * 10, 0);
        noise(w, -8, 7);
        e.feed(w.data(), w.size());
        std::string t;
        for (auto& h : e.take()) t += h.c;
        check(distance(TEXT, t) <= 4, "automatic squelch, -8 dB, then noise: " + t);
    }
    check(read(psk31(TEXT, 1500), 1500) == TEXT, "clean signal, capital and small letters");
    { auto v = psk31(TEXT, 1500); for (auto& x : v) x *= 0.001f; check(read(v, 1500) == TEXT, "very quiet signal"); }
    check(read(psk31(TEXT, 2700), 2700) == TEXT && read(psk31(TEXT, 400), 400) == TEXT, "at both ends of the picture");
    {
        Decoder d(1500);
        const std::string t = read(psk31(TEXT + TEXT, 1505), 1500, 0.65, &d);
        check(t.find("Newington, CT! CQ CQ") != std::string::npos && std::fabs(d.middle() - 1505) < 1, "AFC: 5 Hz off, now at " + std::to_string(d.middle()));
    }
    std::string text;
    while (text.size() < 1000) text += TEXT;
    for (auto [db, most] : {std::pair<double, double>{-8, 0.5}, {-10, 2}}) {
        double e = 0;
        for (unsigned s = 0; s < 3; s++) { auto v = psk31(text, 1500); noise(v, db, s + 1); e += 100.0 * distance(text, read(v, 1500, 0.45)) / text.size() / 3; }
        check(e < most, "in noise, " + std::to_string((int)db) + " dB: " + std::to_string(e) + " % wrong");
    }
    {   // a second station 50 Hz beside it, as strong
        auto v = psk31(text, 1500);
        const auto w = psk31("the other station sends something else 73 73 " + text, 1550);
        for (size_t i = 0; i < v.size(); i++) v[i] += w[i];
        noise(v, 5, 3);
        const double e = 100.0 * distance(text, read(v, 1500)) / text.size();
        check(e < 0.5, "an equal station 50 Hz away: " + std::to_string(e) + " % wrong");
    }
    { Sound v(12000 * 120, 0); noise(v, 0, 5); const auto t = read(v, 1500, 0.65); check(t.empty(), "noise alone stays silent at squelch 50 (" + std::to_string(t.size()) + " letters)"); }
    {   // how wide: power beyond 60 Hz from the middle
        const auto v = psk31(std::string(200, ' ') + TEXT, 1500);
        rtty::Spectrum s;
        s.feed(v.data(), v.size());
        double in = 0, out = 0;
        for (size_t r = 8; r + 8 < s.rows.size(); r++) for (int i = 0; i < rtty::Spectrum::LINES; i++) (std::fabs(i * rtty::Spectrum::HZ - 1500) < 60 ? in : out) += std::pow(10, s.rows[r][i] / 10);
        check(10 * std::log10(out / in) < -28, "clean signal: " + std::to_string(10 * std::log10(out / in)) + " dB beyond 60 Hz");
    }
    // ---- finding, and telling RTTY and PSK31 apart
    int seen = 0, right = 0, wrong = 0, n = 0;
    std::mt19937 g(11);
    for (int i = 0; i < 40; i++) {
        const double hz = 500 + g() % 2400;
        auto v = part(psk31(text, hz), 3 + i % 10, 6);
        noise(v, i % 2 ? -6 : 10, i + 1);
        const auto s = picture(v);
        const auto f = find(last(v, 4), s, 1700, 1500);
        const auto r = rtty::find_sure(last(v, 4), s, {}, 1700, 1500);
        n++; seen += f.hz > 0; right += std::fabs(f.hz - hz) < 3; wrong += r.hz > 0;
    }
    check(right >= 38 && right == seen && !wrong, "PSK31 found: " + std::to_string(right) + " of " + std::to_string(n) + ", taken for RTTY: " + std::to_string(wrong));
    right = wrong = n = 0;
    std::string big;
    for (char c : text) big += (char)toupper(c);
    for (int i = 0; i < 40; i++) {
        const double hz = 600 + g() % 2200, h = i % 4 < 2 ? 85 : -85;
        auto v = part(rtty45(big, hz - h, hz + h), 3 + i % 10, 6);
        noise(v, i % 2 ? -2 : 12, i + 1);
        const auto s = picture(v);
        const auto r = rtty::find_sure(last(v, 4), s, {}, 1700, 1500);
        n++; right += std::fabs(r.hz - hz) < 8; wrong += find(last(v, 4), s, 1700, 1500).hz > 0;
    }
    check(right >= 38 && !wrong, "RTTY found: " + std::to_string(right) + " of " + std::to_string(n) + ", taken for PSK31: " + std::to_string(wrong));
    {   // what is neither: noise, a carrier, Morse, FT8-like steps
        int false_psk = 0, false_rtty = 0;
        for (int i = 0; i < 400; i++) {
            Sound v(12000 * 6, 0);
            const double hz = 500 + g() % 2400;
            double ph = 0, level = 0, f = hz;
            const int dit = 12000 * 6 / (5 * (15 + (int)(g() % 20)));
            bool on = false;
            for (size_t k = 0; k < v.size(); k++) {
                if (i % 4 == 2 && k % dit == 0) on = g() % 5 < 3;
                if (i % 4 == 3 && k % 1920 == 0) f = hz + 6.25 * (g() % 8);
                level += ((i % 4 == 2 ? on : i % 4 != 0) - level) * 0.02;
                ph += 2 * PI * f / 12000;
                v[k] = (float)(std::sin(ph) * level);
            }
            noise(v, i % 8 < 4 ? 15 : 0, i + 1);
            const auto s = picture(v);
            false_psk += find(last(v, 4), s, 1700, 1500).hz > 0;
            false_rtty += rtty::find_sure(last(v, 4), s, {}, 1700, 1500).hz > 0;
        }
        check(false_psk < 3 && !false_rtty,   // the engine wants to see it twice
              "noise, carriers, Morse and FT8 taken for PSK31: " + std::to_string(false_psk) + ", for RTTY: " + std::to_string(false_rtty) + " of 400");
    }
    {   // the report by itself
        auto report = [](const Sound& v, double squelch, double seconds_after, bool rtty) {
            psk::Decoder p(1500);
            rtty::Decoder d({}, 1500, 1330);
            p.squelch = d.squelch = squelch;
            rtty::Spectrum s;
            Reporter r;
            Sound all = v;
            Sound quiet((size_t)(12000 * seconds_after), 0);
            noise(quiet, 20, 77);
            all.insert(all.end(), quiet.begin(), quiet.end());
            for (size_t i = 0; i + 600 <= all.size(); i += 600) {
                s.feed(&all[i], 600);
                if (rtty) { d.feed(&all[i], 600); r.feed(d, s.over_noise(d.mark(), d.space()), 0.05); }
                else { p.feed(&all[i], 600); r.feed(p, s.over_noise(p.middle()), 0.05); }
            }
            return r.report();
        };
        for (auto [db, want] : std::vector<std::pair<double, std::string>>{{20, "599"}, {5, "579"}, {-3, "559"}, {-10, "539"}}) {
            Sound v = psk31(TEXT, 1500);
            noise(v, db, 5);
            const auto got = report(v, 0.65, 0, false);
            check(got == want, "RSQ of a PSK31 station " + std::to_string((int)db) + " dB over the noise: " + got);
        }
        for (auto [db, want] : std::vector<std::pair<double, std::string>>{{20, "599"}, {10, "589"}, {0, "559"}}) {
            Sound v = rtty45("CQ CQ DE W1XYZ W1XYZ THE QUICK BROWN FOX 599 001 CQ CQ DE W1XYZ", 1500, 1330);
            noise(v, db, 5);
            for (double squelch : {0.65, 0.4, 0.0}) { const auto got = report(v, squelch, squelch == 0.4 ? 4 : 0, true); check(got == want, "RST of an RTTY station " + std::to_string((int)db) + " dB over the noise: " + got); }
        }
        {   // bent by too much sound: idles, then sends
            Modulator m(12000, 1500);
            Sound v;
            m.start(v, 5);
            for (char c : TEXT) m.put((unsigned char)c, v);
            m.finish(v);
            for (auto& x : v) x -= 0.6f * x * x * x;
            noise(v, 25, 2);
            const auto got = report(v, 0.65, 0, false);
            check(got == "597" || got == "595", "RSQ of a PSK31 station with too much sound: " + got);
        }
        for (bool rtty : {false, true}) for (double squelch : {0.65, 0.0}) {
            Sound v = rtty ? rtty45("CQ CQ DE W1XYZ W1XYZ THE QUICK BROWN FOX 599 001", 1500, 1330) : psk31(TEXT, 1500);
            noise(v, 20, 6);
            const auto soon = report(v, squelch, 20, rtty), late = report(v, squelch, 75, rtty), none = report({}, squelch, 60, rtty);
            check(soon == "599" && late.empty() && none.empty(), std::string(rtty ? "RST" : "RSQ") + ": stays for a while (" + soon + "), then ends (" + late + "), nothing from noise (" + none + ")");
        }
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}

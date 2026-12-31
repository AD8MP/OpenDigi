// Tests of the modem, on any system: g++ -std=c++17 -O2 tests/modem_test.cpp src/modem.cpp -o modem_test && ./modem_test
#include "../src/modem.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
using namespace rtty;
static const double PI = 3.14159265358979323846;
static int fails = 0;
static void check(bool ok, const std::string& what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str()); if (!ok) fails++; }

static std::vector<float> sound(const std::string& text, const Settings& s, double mark, double space, int diddles = 6, double rate = Decoder::RATE) {
    Modulator m(rate, s, mark, space);
    Encoder e;
    std::vector<float> v(6000, 0.0f);
    m.start(v, 0.2);
    for (int i = 0; i < diddles; i++) m.code(LTRS, v);
    for (char c : text) for (auto b : e.put(c, s)) m.code(b, v);
    for (int i = 0; i < 3; i++) m.code(LTRS, v);
    m.finish(v);
    v.insert(v.end(), 6000, 0.0f);
    return v;
}
static std::string read(const std::vector<float>& v, const Settings& s, double mark, double space, std::function<void(Decoder&)> set = nullptr, Decoder* keep = nullptr) {
    Decoder d(s, mark, space);
    if (set) set(d);
    std::string t;
    for (size_t i = 0; i < v.size(); i += 600) {
        d.feed(&v[i], std::min<size_t>(600, v.size() - i));
        for (auto& h : d.take()) if (h.c) t += h.c;
    }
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
static void noise(std::vector<float>& v, double db, unsigned seed) {   // signal to noise in 2500 Hz; the signal has power 1/2
    std::mt19937 g(seed);
    std::normal_distribution<float> n(0, (float)std::sqrt(0.5 / std::pow(10, db / 10) * (Decoder::RATE / 2) / 2500));
    for (auto& x : v) x += n(g);
}
int main() {
    const Settings s;
    const double M = 2125, S = 2295;
    {   // the automatic squelch: a weak signal that 0.65 hides, nothing before and after it, and nothing from noise
        const std::string text = "CQ CQ DE W1XYZ W1XYZ THE QUICK BROWN FOX 599 001 CQ CQ DE W1XYZ W1XYZ THE QUICK BROWN FOX";
        auto v = sound(text, s, M, S);
        v.insert(v.begin(), 60000, 0.0f);
        v.insert(v.end(), 60000, 0.0f);
        noise(v, -6.5, 3);
        auto set = [](Decoder& d) { d.automatic = true; };
        const auto t = read(v, s, M, S, set);
        check(distance(text, t) <= 8, "automatic squelch, -6.5 dB: " + t);
        std::vector<float> n(12000 * 300, 0.0f);
        noise(n, 0, 8);
        check(read(n, s, M, S, set).empty(), "automatic squelch: nothing from 5 minutes of noise");
        for (double weak : {1.0, 0.5}) {
            Decoder d(s, M, S);
            auto c = sound(text, s, M, S);
            for (auto& x : c) x *= (float)weak;
            noise(c, 10, 5);
            d.feed(c.data(), c.size());
            check(std::fabs(d.balance()) < 1, "balance of two equal tones: " + std::to_string(d.balance()));
            Spectrum sp;
            sp.feed(c.data(), c.size() - 9000);
            check(std::fabs(sp.over_noise(M, S) - (weak == 1 ? 10 : 4)) < 2, "signal to noise: " + std::to_string(sp.over_noise(M, S)));
        }
    }
    const std::string cq = "CQ TEST W1AW W1AW CQ 599 001 001 OH K1ABC/7 14.080 (OK?) 73 DE \"W1AW\" $5 & MORE; ";
    {   // the code itself: ITA2 values of a few letters, and every character there and back
        Encoder e;
        check(e.put('E', s) == std::vector<uint8_t>({LTRS, 1}) && e.put('t', s) == std::vector<uint8_t>({16}) && e.put('5', s) == std::vector<uint8_t>({FIGS, 16}), "letters, figures and shifts");
        e.put(' ', s);
        check(e.put('9', s) == std::vector<uint8_t>({FIGS, 24}), "the figures shift is sent again after a space");
        check(e.put('~', s).empty() && !can_send('~', false) && can_send('$', false) && !can_send('$', true) && can_send('=', true), "characters RTTY does not have");
        bool all = true;
        for (int t = 0; t < 2; t++) for (int i = 1; i < 31; i++) if (i != FIGS) for (int f = 0; f < 2; f++) {
            Settings x; x.ita2 = t;
            const char c = baudot_char((uint8_t)i, f, t);
            if (!c) continue;
            Encoder k;
            auto v = k.put(c, x);
            if (v.back() != i && !(c == ' ' || c == '\r' || c == '\n')) all = false;
        }
        check(all, "every character has one code");
    }
    check(read(sound(cq, s, M, S), s, M, S) == cq, "clean signal");
    check(read(sound(cq, s, S, M), s, S, M) == cq, "reversed tones");
    check(read(sound(cq, s, S, M), s, M, S) != cq, "wrong polarity does not print the text");
    { auto v = sound(cq, s, M, S); for (auto& x : v) x *= 0.001f; check(read(v, s, M, S) == cq, "very quiet signal"); }
    for (double b : {50.0, 75.0, 100.0}) { Settings x; x.baud = b; check(read(sound(cq, x, M, S), x, M, S) == cq, "speed " + std::to_string((int)b)); }
    for (double h : {200.0, 425.0, 850.0}) { Settings x; x.shift = h; check(read(sound(cq, x, 1275, 1275 + h), x, 1275, 1275 + h) == cq, "shift " + std::to_string((int)h)); }
    for (double p : {1.0, 2.0}) { Settings x; x.stop = p; check(read(sound(cq, x, M, S), s, M, S) == cq, "stop bit " + std::to_string((int)p)); }
    {
        Decoder d(s, M, S);
        check(read(sound(cq + cq, s, M + 25, S + 25), s, M, S, nullptr, &d).find("MORE; CQ TEST W1AW") != std::string::npos && std::fabs(d.mark() - M - 25) < 4,
              "AFC finds a signal that is 25 Hz off (now at " + std::to_string(d.mark()) + ")");
    }
    {   // two paths, 2.8 ms apart: they add up at the mark and nearly cancel at the space, which is 15 dB weaker then
        const auto a = sound(cq, s, M, S);
        std::vector<float> f = a;
        for (size_t i = 34; i < f.size(); i++) f[i] += 0.7f * a[i - 34];
        noise(f, 12, 4);
        check(read(f, s, M, S) == cq, "one tone 15 dB weaker (selective fading)");
    }
    std::string text;
    while (text.size() < 1500) text += cq;
    for (double db : {0.0, -4.0, -6.0, -8.0, -9.0, -10.0}) {
        auto v = sound(text, s, M, S);
        noise(v, db, 7);
        const auto t = read(v, s, M, S, [](Decoder& d) { d.squelch = 0; });
        const double e = 100.0 * (double)distance(t, text) / (double)text.size();
        printf("      %5.1f dB in 2.5 kHz: %.1f%% wrong\n", db, e);
        if (db >= -4) check(e < 1, "noise");   // what the noise before and after prints counts as wrong too
        if (db == -6) check(e < 4, "weak signal in noise");
    }
    {   // a second station of the same strength 300 Hz away
        auto v = sound(text, s, M, S), w = sound("RYRYRYRY THE QUICK BROWN FOX " + text, s, M + 300, S + 300);
        for (size_t i = 0; i < v.size(); i++) v[i] += 3 * w[i];
        noise(v, 5, 3);
        const auto t = read(v, s, M, S);
        const double e = 100.0 * (double)distance(t, text) / (double)text.size();
        check(e < 1, "a neighbour 300 Hz up and 10 dB stronger: " + std::to_string(e) + "% wrong");
    }
    auto wrong = [&](const std::vector<float>& v) { return 100.0 * (double)distance(read(v, s, M, S), text) / (double)text.size(); };
    const std::string other = "NAME IS BOB ES QTH OHIO RIG 100W ANT DIPOLE UP 40 FT WX SUNNY 25 C HW CPY? ";
    std::string others;
    while (others.size() < 1800) others += other;
    for (double off : {-200.0, -170.0, 200.0, 300.0}) {   // one of its tones may lie on one of ours; it says something else
        auto v = sound(text, s, M, S), w = sound(others, s, M + off, S + off);
        for (size_t i = 0; i < v.size() && i + 3000 < w.size(); i++) v[i] += 3.16f * w[i + 3000];
        noise(v, 5, 3);
        const double e = wrong(v);
        check(e < 1, "another station " + std::to_string((int)off) + " Hz away and 10 dB stronger: " + std::to_string(e) + "% wrong");
    }
    {   // the tuning cross: a tone alone is a line along its own axis, a thin oval because a little comes through the other filter
        std::vector<float> v;
        for (int i = 0; i < Decoder::RATE; i++) v.push_back((float)(0.3 * std::sin(2 * PI * M / Decoder::RATE * i)));
        Decoder d(s, M, S);
        d.afc = false;
        d.feed(v.data(), v.size());
        float a = 0, b = 0;
        for (auto& c : d.cross) { a = std::max(a, std::fabs(c.mark)); b = std::max(b, std::fabs(c.space)); }
        check(a > 0.95 && a < 1.05 && b > 0.1 && b < 0.3, "the cross shows the real tones: mark " + std::to_string(a) + ", through the space filter " + std::to_string(b));
    }
    {   // crashes of 10 ms, 20 times as strong as the signal, about three a second
        auto v = sound(text, s, M, S);
        noise(v, 5, 3);
        std::mt19937 g(8);
        std::normal_distribution<float> n;
        for (size_t i = 0; i < v.size(); i += 2000 + g() % 4000) for (size_t j = i; j < i + 120 && j < v.size(); j++) v[j] += 20 * n(g);
        const double e = wrong(v);
        check(e < 8, "static crashes: " + std::to_string(e) + "% wrong");
    }
    {   // flutter: the strength of each tone changes about ten times a second, each on its own
        const auto a = sound(text, s, M, S);
        std::vector<float> v = a;
        std::mt19937 g(6);
        std::normal_distribution<double> n;
        double w[2][12], c[2][12], d[2][12];
        for (int p = 0; p < 2; p++) for (int k = 0; k < 12; k++) { w[p][k] = 2 * PI * 5 * n(g) / Decoder::RATE; c[p][k] = n(g) / std::sqrt(12); d[p][k] = n(g) / std::sqrt(12); }
        std::vector<float> q(a.size());   // the same sound a quarter turn later (Hilbert), so that strength and phase both change
        for (size_t i = 101; i + 101 < a.size(); i++) for (int k = -101; k <= 101; k += 2) q[i] += (float)(2 / (PI * k) * (0.54 + 0.46 * std::cos(PI * k / 101)) * a[(size_t)((long)i - k)]);
        for (size_t i = 40; i < v.size(); i++) {
            double x = 0;
            for (int p = 0; p < 2; p++) {
                double u = 0, z = 0;
                for (int k = 0; k < 12; k++) {
                    const double co = std::cos(w[p][k] * (double)i), si = std::sin(w[p][k] * (double)i);
                    u += c[p][k] * co - d[p][k] * si;
                    z += c[p][k] * si + d[p][k] * co;
                }
                x += (u * a[i - (size_t)(p * 34)] - z * q[i - (size_t)(p * 34)]) / 2;
            }
            v[i] = (float)x;
        }
        noise(v, 15, 3);
        const double e = wrong(v);
        check(e < 5, "flutter: " + std::to_string(e) + "% wrong");
    }
    {
        std::vector<float> v(Decoder::RATE * 120, 0.0f);
        noise(v, 0, 5);
        const auto t = read(v, s, M, S);
        check(t.size() < 12, "noise alone stays quiet: " + std::to_string(t.size()) + " letters in 2 minutes");
    }
    {
        auto v = sound(text.substr(0, 300), s, 1400, 1570);
        noise(v, 0, 9);
        Spectrum p;
        p.feed(v.data(), v.size() - 12000);
        const double f = p.find(1450, 170, 150);
        check(std::fabs(f - 1485) < 8, "the pair of tones is found in the spectrum: " + std::to_string(f));
        std::vector<float> n(60000, 0.0f);
        noise(n, 0, 2);
        Spectrum q;
        q.feed(n.data(), n.size());
        check(q.find(1450, 170, 300) == 0, "no signal is found in noise");
    }
    {   // what is sent keeps to its place: power more than 250 Hz outside the tones
        auto v = sound(text.substr(0, 400), s, M, S);
        Spectrum p;
        p.feed(v.data(), v.size());
        double in = 0, out = 0;
        for (auto& r : p.rows) for (int k = 0; k < Spectrum::LINES; k++) {
            const double hz = k * Spectrum::HZ, w = std::pow(10, r[k] / 10);
            (hz < M - 250 || hz > S + 250 ? out : in) += w;
        }
        check(10 * std::log10(out / in) < -45, "transmitted signal is narrow: " + std::to_string(10 * std::log10(out / in)) + " dB outside");
    }
    printf(fails ? "%d FAILED\n" : "All passed\n", fails);
    return fails != 0;
}

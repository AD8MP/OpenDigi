// Plays a WAV recording (16 bits) through OpenDigi's decoders the way the program does with Auto on: RTTY first, and to the other
// mode when nothing was heard for 5 seconds and the other mode is there twice. Prints the time of each change, and the text.
//   g++ -std=c++17 -O2 -Isrc tests/listen_file.cpp src/psk.cpp src/modem.cpp -o listen_file
//   listen_file recording.wav [mark tone of the first RTTY signal, 2125] [L or U, the sideband] [from s] [to s]
#include "psk.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    std::ifstream f(argv[1], std::ios::binary);
    std::string d((std::istreambuf_iterator<char>(f)), {});
    int rate = 0, channels = 1;
    std::vector<float> in;
    auto n = [&](size_t at, int b) { unsigned v = 0; for (int i = 0; i < b; i++) v |= (unsigned)(unsigned char)d[at + i] << (8 * i); return v; };
    for (size_t at = 12; at + 8 <= d.size();) {
        size_t size = n(at + 4, 4);
        if (!d.compare(at, 4, "fmt ")) { channels = (int)n(at + 10, 2); rate = (int)n(at + 12, 4); }
        if (!d.compare(at, 4, "data")) for (size_t p = at + 8; p + 2 * channels <= std::min(d.size(), at + 8 + size); p += 2 * channels) in.push_back((short)n(p, 2) / 32768.f);
        at += 8 + size + (size & 1);
    }
    if (!rate || in.empty()) { puts("not a WAV file"); return 1; }
    const int R = rtty::Decoder::RATE;
    const double mark = argc > 2 ? atof(argv[2]) : 2125, side = argc > 3 && argv[3][0] == 'U' ? -1 : 1, from = argc > 4 ? atof(argv[4]) : 0, to = argc > 5 ? atof(argv[5]) : 1e9;
    std::vector<float> x;
    const double cut = std::min(1.0, (double)R / rate);      // a windowed sinc: straight lines between the samples leave mirror images
    for (double t = from * rate; t + 1 < (double)in.size() && t < to * rate; t += (double)rate / R) {
        double v = 0;
        for (long k = std::max(0L, (long)t - 31); k <= std::min((long)in.size() - 1, (long)t + 32); k++) {
            const double u = 3.14159265358979 * (t - (double)k);
            v += in[(size_t)k] * (std::fabs(u) < 1e-9 ? cut : std::sin(u * cut) / u) * (0.5 + 0.5 * std::cos(u / 33));
        }
        x.push_back((float)v);
    }
    rtty::Settings s;
    rtty::Decoder r(s, mark, mark + side * s.shift);
    psk::Decoder p(1500);
    rtty::Spectrum spec;
    r.squelch = p.squelch = 0.65;
    bool psk31 = false;
    psk::Watch watch;
    watch.reset(from);
    size_t letters = 0;
    printf("[%.0f s: RTTY at %.0f Hz]\n", from, mark);
    const size_t STEP = (size_t)R / 20;
    for (size_t i = 0; i + STEP <= x.size(); i += STEP) {
        const double at = from + (double)(i + STEP) / R;
        spec.feed(&x[i], STEP);
        spec.rows.clear();
        auto say = [&]() { for (auto& h : psk31 ? p.take() : r.take()) if (h.c && h.c != '\r') { putchar(h.c); letters++; } };
        if (psk31) p.feed(&x[i], STEP); else r.feed(&x[i], STEP);
        say();
        const bool in = psk31 ? p.receiving() : r.receiving();
        if (in && !psk31) { watch.reset(at); continue; }
        if (i < (size_t)R * 4 || !watch.due(at, in)) continue;
        const std::vector<float> past(x.begin() + (long)(i + STEP - (size_t)R * 4), x.begin() + (long)(i + STEP));
        if (const double hz = watch.look(at, past, spec, s, psk31, psk31 ? p.middle() : (r.mark() + r.space()) / 2, in)) {
            psk31 = !psk31;
            printf("\n[%.0f s: %s at %.0f Hz]\n", at, psk31 ? "PSK31" : "RTTY", hz);
            if (psk31) p.tune(hz); else r.tune(hz - side * s.shift / 2, hz + side * s.shift / 2);
            const size_t back = std::min(i + STEP, (size_t)R * 5);
            if (psk31) p.feed(&x[i + STEP - back], back); else r.feed(&x[i + STEP - back], back);
            say();
            watch.reset(at);
        }
    }
    printf("\n[%zu letters]\n", letters);
}

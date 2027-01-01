// Reads every RTTY signal in a WAV recording (16 bits, 12000 Hz) at once, and again the way the program read it. Writes three text files.
//   g++ -std=c++17 -O2 -Isrc tests/scan_file.cpp src/psk.cpp src/modem.cpp -o scan_file
//   scan_file recording.wav tunings.txt out
// tunings.txt: lines "seconds mark", where the program listened. out.scan: a decoder every 20 Hz. out.replay: one decoder along the
// tunings, at several squelches. out.spec: the spectrum each second, dB, one figure for two lines of it.
#include "report.h"
#include <atomic>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <thread>

using Sound = std::vector<float>;
static const size_t STEP = 600;
struct Over { double from, to, db = 0, q = 0; int letters = 0; std::string text, report, sure; };
struct Collect {                                           // text with more than `gap` seconds between is another over
    double gap;
    std::vector<Over> overs;
    void add(double t, const std::vector<rtty::Heard>& hs, double db, const std::string& report) {
        for (auto& h : hs) {
            if (!h.c || h.c == '\r') continue;
            if (overs.empty() || t - overs.back().to > gap) overs.push_back({t, t});
            Over& o = overs.back();
            o.to = t; o.letters++; o.q += h.quality; o.db += db; o.report = report;
            o.text += h.c == '\n' ? '|' : h.c;
            o.sure += (char)('0' + std::clamp((int)(h.quality * 10), 0, 9));
        }
    }
    void print(FILE* f, const std::string& head, bool sure = false) {   // sure: below each letter how clear it was, 0 to 9
        for (auto& o : overs) fprintf(f, "%s %7.1f %7.1f  db %5.1f  q %.2f  n %4d  rst %s  %s\n", head.c_str(), o.from, o.to, o.db / o.letters, o.q / o.letters, o.letters, o.report.empty() ? "---" : o.report.c_str(), o.text.c_str());
        if (sure) for (auto& o : overs) fprintf(f, "%s %7.1f\n%s\n%s\n", head.c_str(), o.from, o.text.c_str(), o.sure.c_str());
    }
};
int main(int argc, char** argv) {
    if (argc < 4) return 1;
    std::ifstream f(argv[1], std::ios::binary);
    const std::string d((std::istreambuf_iterator<char>(f)), {});
    auto n = [&](size_t at, int b) { unsigned v = 0; for (int i = 0; i < b; i++) v |= (unsigned)(unsigned char)d[at + i] << (8 * i); return v; };
    Sound x;
    for (size_t at = 12; at + 8 <= d.size();) {
        const size_t size = n(at + 4, 4);
        if (!d.compare(at, 4, "fmt ") && (n(at + 10, 2) != 1 || n(at + 12, 4) != 12000)) { puts("not 12000 Hz, one channel"); return 1; }
        if (!d.compare(at, 4, "data")) for (size_t p = at + 8; p + 2 <= std::min(d.size(), at + 8 + size); p += 2) x.push_back((short)n(p, 2) / 32768.f);
        at += 8 + size + (size & 1);
    }
    std::vector<std::pair<double, double>> tunings;
    { std::ifstream t(argv[2]); double a, b; while (t >> a >> b) tunings.push_back({a, b}); }
    const std::string out = argv[3];
    const rtty::Settings s;
    printf("%.1f seconds\n", x.size() / 12000.0);
    std::vector<std::vector<float>> db(x.size() / STEP);   // the signal over the noise, one for each mark of the bank
    {
        rtty::Spectrum sp;
        FILE* o = fopen((out + ".spec").c_str(), "w");
        for (size_t i = 0; i < db.size(); i++) {
            sp.feed(&x[i * STEP], STEP);
            for (double m = 300; m <= 3000; m += 20) db[i].push_back((float)sp.over_noise(m, m + s.shift));
            if (i % 20 == 19 && !sp.rows.empty()) {
                for (int k = 60; k + 1 < 1200; k += 2) {
                    double p = 0;
                    for (auto& r : sp.rows) p += std::pow(10, r[k] / 10) + std::pow(10, r[k + 1] / 10);
                    fprintf(o, "%d ", (int)std::lround(10 * std::log10(p / sp.rows.size() / 2 + 1e-12)));
                }
                fputc('\n', o);
                sp.rows.clear();
            }
        }
        fclose(o);
    }
    std::vector<Collect> bank(db[0].size(), Collect{4});
    std::atomic<int> next{0};
    std::vector<std::thread> crew;
    for (unsigned c = 0; c < std::max(1u, std::thread::hardware_concurrency() / 2); c++) crew.emplace_back([&]() {
        for (int b; (b = next++) < (int)bank.size();) {
            rtty::Decoder r(s, 300 + 20 * b, 300 + 20 * b + s.shift);
            r.afc = false;
            r.automatic = true;
            for (size_t i = 0; i < db.size(); i++) { r.feed(&x[i * STEP], STEP); bank[b].add((double)(i + 1) * 0.05, r.take(), db[i][b], ""); }
        }
    });
    for (auto& t : crew) t.join();
    FILE* o = fopen((out + ".scan").c_str(), "w");
    for (size_t b = 0; b < bank.size(); b++) bank[b].print(o, "mark " + std::to_string(300 + 20 * b));
    fclose(o);
    o = fopen((out + ".replay").c_str(), "w");
    for (double squelch : {-1.0, 0.0, 0.4, 0.45, 0.5, 0.55, 0.6, 0.65}) {
        rtty::Decoder r(s, 2125, 2295);
        r.automatic = squelch < 0;
        r.squelch = std::max(0.0, squelch);
        Reporter rep;
        rtty::Spectrum sp;
        Collect all{2};
        size_t t = 0;
        for (size_t i = 0; i < db.size(); i++) {
            const double at = (double)(i + 1) * 0.05;
            while (t < tunings.size() && tunings[t].first <= at) { r.tune(tunings[t].second, tunings[t].second + s.shift); rep.reset(); t++; }
            r.feed(&x[i * STEP], STEP);
            sp.feed(&x[i * STEP], STEP);
            sp.rows.clear();
            const double over = sp.over_noise(r.mark(), r.space());
            rep.feed(r, over, 0.05);
            all.add(at, r.take(), over, rep.report());
        }
        all.print(o, squelch < 0 ? "auto" : "sq " + std::to_string((int)(squelch * 100)), squelch < 0 || squelch == 0.45);
    }
    fclose(o);
}

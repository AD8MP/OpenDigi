// The PSK31 modem (BPSK31): the Varicode, the sound that is sent, the decoder, and finding a signal. Plain C++ without Windows, so that
// tests/psk_test.cpp runs anywhere. How it works, and where the numbers come from, is in "How PSK31 works" in README.md.
#pragma once
#include "modem.h"
#include <optional>

namespace psk {
constexpr double BAUD = 31.25;
// ---------------------------------------------------------------- Varicode
unsigned varicode(unsigned char c);                        // the bits of a character, the highest first; 0: it has none
int varicode_char(unsigned bits);                          // -1: no character

// ---------------------------------------------------------------- transmit: sound
class Modulator {              // a 0 is a reversal of the phase, a 1 is none. The height follows a cosine, so that the signal stays narrow
public:
    Modulator(double rate, double middle) : rate_(rate), middle_(middle) {}
    void start(std::vector<float>& out, double seconds);   // reversals, with a soft beginning: the other decoder finds its place
    void put(unsigned char c, std::vector<float>& out);    // a character and the two zeros after it
    void idle(std::vector<float>& out, int bits = 4);      // reversals
    void finish(std::vector<float>& out);                  // a steady tone that says it is the end, and a soft end
private:
    void bit(bool one, std::vector<float>& out);
    void run(double from, double to, bool cosine, std::vector<float>& out);
    double rate_, middle_, phase_ = 0, owed_ = 0, sign_ = 0;
};

// ---------------------------------------------------------------- receive
class Decoder {
public:
    static constexpr int RATE = rtty::Decoder::RATE;
    explicit Decoder(double middle);
    void feed(const float* p, size_t n);
    std::vector<rtty::Heard> take() { auto v = std::move(out_); out_.clear(); return v; }
    void tune(double middle);
    double middle() const { return middle_ + drift_; }
    double quality() const { return quality_; }            // about 0.3 for noise, near 1 for a clean signal
    bool receiving() const { return open_; }
    double spread() const;                                 // degrees: how far the phase of the last symbols was off; about 5 for a clean signal, 45 and more in noise
    struct Imd { double db = 0; bool below = false; };     // the third order products beside an idle signal; below: weaker than that, they are lost in the noise
    std::optional<Imd> imd() const { return imd_; }        // of the last time the station idled for 1.6 seconds
    double reversals() const { return turns_; }            // how many of the last symbols were a reversal: 0 is a plain carrier, 1 is idle
    const rtty::Tally& tally() const { return tally_; }
    double beat() const { return std::abs(clock_); }       // how much the height beats with the symbols: none for a steady tone or another mode
    bool afc = true;
    bool automatic = false;                                // the squelch looks after itself, see rtty::Proof
    double squelch = 0.60;
    struct Point { float x, y; };
    std::deque<Point> points;                              // the last symbols beside the one before: up is steady, down is a reversal
private:
    using C = std::complex<double>;
    void sample(C z);
    void symbol(C z);
    double middle_, drift_ = 0;
    C turn_{1, 0};
    double loud_ = 0;
    static constexpr int THIN = 24, PER = RATE / THIN * 32 / 1000;   // 500 a second, 16 for each symbol
    std::vector<double> fir_, shape_;
    std::deque<C> d_, b_;
    int thin_ = 0;
    // the clock: where in the symbol the signal is highest
    C clock_{0, 0};
    double at_ = 0;                                        // the place in the symbol, 0 to PER
    C last_{0, 0};                                         // the sample before
    C ref_{0, 0}, was_{0, 0};                              // the phase that is expected; the last symbol
    C spin_{0, 0};                                         // how far off the frequency is
    double size_ = 0, good_ = 0, turns_ = 0, since_ = 0;
    // Reading: many possible texts are followed side by side, and a letter is printed when the text around it has settled which one it is
    struct Letter { long at; char c; bool weak; };
    struct Way { C h{0, 0}, v{0, 0}; unsigned bits = 0; int zeros = 0; double cost = 0; std::vector<Letter> text; double sum = 0; int n = 0; };   // h: the signal, v: its change; sum: its power in the letter that comes in, over n symbols
    static constexpr long WAIT = 16;                       // symbols until a letter is printed
    std::vector<Way> ways_;
    long now_ = 0, good_at_ = 0;
    double noise_ = 0, power_ = 0;
    void measure();
    std::optional<Imd> imd_;
    std::vector<C> wide_;                                  // the last seconds before the narrow filter
    int idle_ = 0;                                         // reversals in a row
    void read(C z);
    void print();
    rtty::Tally tally_;
    std::deque<std::pair<long, rtty::Heard>> waiting_;     // for the proof
    rtty::Proof proof_{0.25, 14};
    bool open_ = false;
    double quality_ = 0.3;
    std::vector<rtty::Heard> out_;
};

// ---------------------------------------------------------------- finding a signal
struct Found { double hz = 0, quality = 0; };              // hz 0: none
// the sound of the last seconds, and the average spectrum. The signal nearest to `about` within `reach` Hz that really decodes
Found find(const std::vector<float>& sound, const rtty::Spectrum& s, double about, double reach);
Found look_at(const std::vector<float>& sound, double hz);  // is there one within some Hz?
}  // namespace psk
namespace rtty {
// the same for RTTY: a pair of tones that really decodes, either way round
psk::Found find_sure(const std::vector<float>& sound, const Spectrum& s, const Settings& m, double about, double reach);
}
namespace psk {
// Is the other mode on the band, and the present one not? Asked again and again; it answers when it is sure.
class Watch {
public:
    static constexpr double QUIET = 5, KEEP_OWN = 10;      // seconds without text before it looks; how long a signal of the present mode elsewhere keeps the mode
    void reset(double now) { heard_ = now; own_ = seen_ = 0; }
    bool due(double now, bool receiving);                  // time to look? receiving: text comes in
    double look(double now, const std::vector<float>& sound, const rtty::Spectrum& s, const rtty::Settings& m, bool psk31, double here, bool receiving);   // Hz of the other mode, or 0
private:
    double heard_ = 0, next_ = 0, own_ = 0, seen_ = 0;
};
}

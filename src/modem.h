// The RTTY modem: the Baudot code, the tones that are sent, and the decoder. Plain C++ without Windows, so that tests/modem_test.cpp
// runs anywhere. How it works, and where the numbers come from, is in "How RTTY works" in README.md.
#pragma once
#include <complex>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace rtty {
struct Settings {
    double baud = 45.45;
    double shift = 170;        // Hz between mark and space
    double stop = 1.5;         // length of the stop bit that is sent, in bits
    bool ita2 = false;         // figures of ITA2 (Europe) in place of US-TTY
    bool usos_rx = true;       // unshift on space
    bool usos_tx = true;
};

// ---------------------------------------------------------------- Baudot
enum : uint8_t { BLANK = 0, LF = 2, SPACE = 4, CR = 8, FIGS = 27, LTRS = 31 };
char baudot_char(uint8_t code, bool figures, bool ita2);   // 0: nothing to print

class Encoder {                // text -> 5-bit codes, with the shifts
public:
    std::vector<uint8_t> put(char c, const Settings& s);   // empty: a character RTTY does not have
    void reset() { figures_ = -1; }                        // the other station's shift is not known: send it again
private:
    int figures_ = -1;         // -1 not known, 0 letters, 1 figures
    bool after_space_ = false;
};
bool can_send(char c, bool ita2);

// ---------------------------------------------------------------- transmit: sound
class Modulator {              // continuous phase; the frequency slides from one tone to the other to keep the signal narrow
public:
    Modulator(double rate, const Settings& s, double mark, double space);
    void start(std::vector<float>& out, double seconds);   // mark, with a soft beginning
    void code(uint8_t c, std::vector<float>& out);         // one start bit, five data bits, one stop bit
    void idle(std::vector<float>& out, double seconds);    // mark
    void finish(std::vector<float>& out);                  // a soft end
private:
    void tone(bool mark, double bits, std::vector<float>& out);
    void run(double f, size_t n, std::vector<float>& out);
    double rate_, baud_, stop_, mark_, space_, f_, phase_ = 0, owed_ = 0, step_, level_ = 0;
};

// ---------------------------------------------------------------- receive
struct Heard { char c = 0; uint8_t code = 0; float quality = 0; };   // c 0: a shift or a blank

class Decoder {
public:
    static constexpr int RATE = 12000;
    Decoder(const Settings& s, double mark, double space);
    void feed(const float* p, size_t n);
    std::vector<Heard> take() { auto v = std::move(out_); out_.clear(); return v; }
    void tune(double mark, double space);
    double mark() const { return mark_ + drift_; }
    double space() const { return space_ + drift_; }
    double quality() const { return quality_; }            // about 0.45 for noise, near 1 for a clean signal
    bool receiving() const { return open_; }
    bool afc = true;
    double squelch = 0.60;
    // the tuning cross: the filtered mark and space signals, newest last
    struct Cross { float mark, space; };
    std::deque<Cross> cross;
private:
    using C = std::complex<double>;
    void sample(C m, C s);
    double frame(size_t t) const;
    void decide(size_t start);
    void emit(uint8_t code, double q);
    double bit(size_t start, double bits) const;
    Settings s_;
    double mark_, space_, drift_ = 0;
    C pm_{1, 0}, ps_{1, 0};
    // first stage: mixed down and thinned out to RATE / THIN
    static constexpr int THIN = 12;
    std::vector<double> fir_;
    std::deque<C> dm_, ds_;
    int thin_ = 0;
    // second stage: a filter matched to one bit
    std::vector<double> match_;
    std::deque<C> bm_, bs_;
    double env_m_ = 0, env_s_ = 0, noise_m_ = 0, noise_s_ = 0;
    struct Point { float soft; float ratio; C m, s; };
    std::deque<Point> line_;                               // soft decisions, + is mark
    size_t base_ = 0;                                      // number of the first point of line_
    double next_ = 0;                                      // the earliest place of the next start bit
    double bit_;                                           // points in a bit
    bool figures_ = false, open_ = false;
    double quality_ = 0.45;
    std::deque<Heard> held_;                               // decoded while the squelch was still closed
    std::vector<Heard> out_;
    double cross_phase_ = 0;
};

// ---------------------------------------------------------------- the picture of the band, and finding a signal in it
class Spectrum {
public:
    static constexpr int SIZE = 4096;                      // 2.93 Hz a line at 12000
    explicit Spectrum(int hop = 1024);
    void feed(const float* p, size_t n);
    std::deque<std::vector<float>> rows;                   // dB, from 0 Hz up to 4000 Hz
    static constexpr double HZ = 12000.0 / SIZE;
    static constexpr int LINES = 1366;
    // the pair of tones nearest to `about` (their middle), within `reach` Hz. 0: none
    double find(double about, double shift, double reach) const;
private:
    int hop_, since_ = 0;
    std::vector<float> ring_, window_;
    size_t at_ = 0;
    std::vector<float> average_;
};
}  // namespace rtty

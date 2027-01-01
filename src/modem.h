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

// The automatic squelch. Every piece that is clearer than noise usually is adds to the proof that somebody is there, every other one takes
// away from it. So a weak station opens it too, only later; what came in since the proof began is printed then. After a short fade everything
// in between is printed as well; when the station stops, the proof only shrinks, and nothing more is printed.
struct Proof {
    double usual, enough;                                  // a little over what noise gives; how much proof opens it
    double sum = 0, start = 0, last = -1e9, from = 0, gap = 0, back = 0;   // gap to back: the last fade in it. when the proof began, when there was enough the last time, and from where on it is text
    void add(double clear, double now, double fade) {      // fade: how long one may last
        if (sum <= 0) start = now;
        sum = sum + clear - usual < 0 ? 0 : sum + clear - usual;
        if (sum < enough) return;
        sum = enough;
        if (now - last > fade) from = start;
        else if (now - last > 8) { gap = last; back = now; }
        last = now;
    }
    void reset() { sum = start = from = gap = back = 0; last = -1e9; }
};
// Of the letters that came in: the clear ones, and those that were read in a fade or left out. What comes after the end does not count.
// In RTTY the decoder adds them itself, for what the automatic squelch takes for text: so the letters that noise gives do not count
struct Tally {
    double clear = 0, doubtful = 0;
    void add(bool good, double now, double fade) {
        if (!good) { open++; return; }
        if (now - last < fade) doubtful += open;
        open = 0;
        clear++;
        last = now;
    }
private:
    double open = 0, last = -1e9;
};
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
    const Tally& tally() const { return tally_; }
    double balance() const;                                // dB: how much stronger the mark is than the space, over the last letters
    int reader() const { return used_; }                   // which of the readers prints now, for the tests
    bool afc = true;
    double squelch = 0.60;
    bool automatic = false;                                // the squelch looks after itself, see Proof
    // the tuning cross: the real waves behind a mark filter and a space filter, newest last, 1 is the usual height
    struct Cross { float mark, space; };
    std::deque<Cross> cross;
private:
    using C = std::complex<double>;
    struct Tone { double top = 0, floor = 0; };            // the level of a tone when it is there, and when it is not
    struct Bit { float soft, clear; };                     // soft: + is mark, 1 is a whole one. clear: 0 to 1, how sure
    struct Letter { double at; uint8_t code; float clear, score; double turn; bool turned; };
    // Four readers look at the same two tones, each in its own way, and find the letters for themselves. The one that reads best prints
    enum Way { LEVELS, STRONGER, MARK_ONLY, SPACE_ONLY, WAYS };
    struct Reader {
        std::deque<Bit> line;
        double next = 0, trust = 0;                        // the earliest place of the next start bit; how well it has read lately
        std::deque<Letter> letters;
    };
    void sample(C m, C s);
    void read(int way);
    Bit bit(const Reader& r, size_t start, double bits) const;
    double frame(const Reader& r, size_t t) const;
    void decide(int way, size_t start);
    void weigh(const Letter& l);
    void print();
    void emit(uint8_t code, double q);
    Settings s_;
    double mark_, space_, drift_ = 0;
    C pm_{1, 0}, ps_{1, 0};
    double loud_ = 0;                                      // the usual size of the sound, without crashes
    // first stage: mixed down and thinned out to RATE / THIN
    static constexpr int THIN = 12;
    std::vector<double> fir_;
    std::deque<C> dm_, ds_;
    int thin_ = 0;
    // second stage: a filter matched to one bit
    std::vector<double> match_;
    std::deque<C> bm_, bs_;
    Tone tm_, ts_;
    double heard_[2][2] = {};                              // the power of the mark (0) and the space (1), when it is there (0) and when not (1)
    Tally tally_;
    double both_ = 0;                                      // the usual level of the two together
    std::deque<std::pair<C, C>> tones_;                    // the two tones as they came, one for each Bit
    Reader readers_[WAYS];
    int used_ = LEVELS;
    double printed_ = 0;                                   // where the last printed letter began
    size_t base_ = 0;                                      // number of the first point of the lines
    double bit_;                                           // points in a bit
    bool figures_ = false, open_ = false;
    double quality_ = 0.45;
    struct Waiting { double at; uint8_t code; double q; };
    std::deque<Waiting> waiting_;                          // for the proof
    Proof proof_{0.52, 1.1};
    double text_from_ = 0;
    uint8_t before_[2] = {};                               // the codes of the last two letters
    int again_ = 0;                                        // how long they repeat
    void prove(const Letter& l);
    void put(uint8_t code, double q, std::vector<Heard>& out);
    std::deque<Heard> held_;                               // decoded while the squelch was still closed
    std::vector<Heard> out_;
    C wm_, ws_;                                            // the cross: its two filters, and the height of what they give
    double wave_ = 0;
};

// ---------------------------------------------------------------- the picture of the band, and finding a signal in it
class Spectrum {
public:
    static constexpr int SIZE = 4096;                      // 2.93 Hz a line at 12000
    static constexpr int HOP = 1024;                       // a row each 0.085 seconds
    explicit Spectrum(int hop = HOP);
    void feed(const float* p, size_t n);
    std::deque<std::vector<float>> rows;                   // dB, from 0 Hz up to 4000 Hz
    static constexpr double HZ = 12000.0 / SIZE;
    static constexpr int LINES = 1366;
    // the pair of tones nearest to `about` (their middle), within `reach` Hz. 0: none
    double find(double about, double shift, double reach) const;
    double over_noise(double mark, double space) const;    // dB: a signal of two tones against the noise beside it, in 2500 Hz as everybody counts it
    double over_noise(double at) const;                    // the same for one narrow signal
    std::vector<double> humps(double width, double from, double to) const;   // the middles of signals about so wide, or narrower
private:
    int hop_, since_ = 0;
    std::vector<float> ring_, window_;
    size_t at_ = 0;
    std::vector<float> average_;
};
}  // namespace rtty

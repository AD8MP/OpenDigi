// The report for the other station, measured while it sends: RSQ in PSK31, RST in RTTY. The User's Guide has the tables.
#pragma once
#include "psk.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <string>

class Reporter {
public:
    void reset() { *this = Reporter(); }
    std::string report() const { return last_; }           // of the station heard now, or up to a minute ago; empty until it sent long enough
    void feed(const psk::Decoder& d, double over_noise, double seconds) {
        if (!more(d.receiving() && over_noise > -18, d.tally(), over_noise, seconds)) return;   // with an open squelch noise is "received" too
        // a fade makes the IMD look worse, never better: the best of its values is the true one. Not measured: no fault to report
        if (const auto i = d.imd()) imd_ = std::min(imd_, i->below ? -99.0 : i->db);
        const double s = db();
        put(clear() >= 0.985 ? 5 : clear() >= 0.86 ? 4 : clear() >= 0.55 ? 3 : 2, s >= 8 ? 9 : s >= 1 ? 7 : s >= -6 ? 5 : s >= -11 ? 3 : 1, imd_ > 0 || imd_ <= -25 ? 9 : imd_ <= -20 ? 7 : imd_ <= -14 ? 5 : 3);
    }
    void feed(const rtty::Decoder& d, double over_noise, double seconds) {
        if (!more(d.receiving() && over_noise > -13 && (quiet_ > 2 || over_noise > db() - 15), d.tally(), over_noise, seconds)) return;   // the picture forgets a station slowly
        put(clear() >= 0.94 ? 5 : clear() >= 0.82 ? 4 : clear() >= 0.6 ? 3 : 2, std::clamp((int)std::floor((db() + 12) / 3) + 1, 1, 9), 9);   // the tone is that of our own decoder
    }
private:
    double clear() const { return clear_ / (clear_ + doubt_); }
    double db() const { return 10 * std::log10(power_ + 1e-9); }
    void put(int a, int b, int c) { if (seconds_ >= 4 && clear_ + doubt_ >= 8) last_ = std::to_string(a) + std::to_string(b) + std::to_string(c); }
    bool more(bool receiving, const rtty::Tally& t, double over_noise, double seconds) {
        if (!begun_) was_ = t;                             // the decoder counts from its own start
        begun_ = true;
        const double c = t.clear - was_.clear, b = t.doubtful - was_.doubtful;
        was_ = t;
        if (!receiving) {
            if (quiet_ == 0 && !before_.empty() && !before_.front().second.empty()) last_ = before_.front().second;   // what the noise did as the signal went does not count
            before_.clear();
            quiet_ += seconds;
            if (quiet_ > 60) last_.clear();                // too long ago for whoever comes next
            return false;
        }
        if (quiet_ > 2) { seconds_ = power_ = clear_ = doubt_ = 0; imd_ = NONE; }   // somebody else, perhaps
        quiet_ = 0;
        seconds_ += seconds;
        if (seconds_ > 1.5 && seconds_ < 4) last_.clear();   // more than a crackle: another over, perhaps another station
        before_.push_back({seconds_, last_});
        while (before_.front().first < seconds_ - 2.5) before_.pop_front();
        power_ += (std::pow(10, over_noise / 10) - power_) * seconds / std::min(seconds_, 15.0);
        const double keep = std::exp(-seconds / 30);
        clear_ = clear_ * keep + c;
        doubt_ = doubt_ * keep + b;
        return clear_ + doubt_ > 0;
    }
    static constexpr double NONE = 1e9;
    double seconds_ = 0, quiet_ = 0, power_ = 0, clear_ = 0, doubt_ = 0, imd_ = NONE;
    rtty::Tally was_;
    bool begun_ = false;
    std::deque<std::pair<double, std::string>> before_;    // the reports of the last 2.5 seconds
    std::string last_;
};

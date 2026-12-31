#include "engine.h"
#include "report.h"
#include "shared/sound.h"
#include "speaker.h"
#include <algorithm>
#include <mmsystem.h>
#include <utility>

rtty::Settings modem_settings(const Settings& s) {
    rtty::Settings m;
    m.baud = u::to_double(u::get(s, "baud")).value_or(45.45);
    m.shift = u::to_double(u::get(s, "shift")).value_or(170);
    m.stop = u::to_double(u::get(s, "stop")).value_or(1.5);
    m.ita2 = u::get(s, "ita2") == "1";
    m.usos_rx = u::get(s, "usos_rx") == "1";
    m.usos_tx = u::get(s, "usos_tx") == "1";
    return m;
}
static snd::Device device(bool input, const Str& id) {
    auto v = snd::devices(input);
    for (auto& d : v) if (d.id == id) return d;
    if (id.empty()) throw snd::SoundError("Choose the sound " + Str(input ? "input" : "output") + " of the radio in Settings > Sound");
    throw snd::SoundError("The sound " + Str(input ? "input" : "output") + " of the radio is not there. Is it connected and turned on?");
}
struct Com { Com() { CoInitializeEx(nullptr, COINIT_MULTITHREADED); } ~Com() { CoUninitialize(); } };

// ---------------------------------------------------------------- receive
void Engine::listen(const Settings& s, const Str& id) {
    stop_listen();
    stop_rx_ = false;
    rx_ = std::thread([this, s, id]() { hear(s, id); });
}
void Engine::stop_listen() {
    stop_rx_ = true;
    if (rx_.joinable()) rx_.join();
    level_ = quality_ = 0;
    receiving_ = false;
}
void Engine::tune(Tones t) { std::lock_guard<std::mutex> g(mx_); want_ = now_ = t; retune_ = true; }
Tones Engine::heard_tones() { std::lock_guard<std::mutex> g(mx_); return now_; }
std::vector<rtty::Heard> Engine::take_text() { std::lock_guard<std::mutex> g(mx_); return std::exchange(text_, {}); }
std::vector<std::vector<float>> Engine::take_rows() { std::lock_guard<std::mutex> g(mx_); return std::exchange(rows_, {}); }
std::vector<rtty::Decoder::Cross> Engine::cross() { std::lock_guard<std::mutex> g(mx_); return cross_; }
double Engine::find(double about, double shift, double reach) {
    if (psk_) { std::lock_guard<std::mutex> g(mx_); return spec_ ? psk::find(past(4), *spec_, about, reach).hz : 0; }
    std::lock_guard<std::mutex> g(mx_);
    return spec_ ? spec_->find(about, shift, reach) : 0;
}
std::vector<float> Engine::past(double seconds) { return {past_.end() - (long)std::min(past_.size(), (size_t)(seconds * rtty::Decoder::RATE)), past_.end()}; }
std::optional<Engine::Other> Engine::other() { std::lock_guard<std::mutex> g(mx_); return std::exchange(other_, {}); }
Engine::Other Engine::what(double hz) {
    std::lock_guard<std::mutex> g(mx_);
    if (!spec_) return {};
    if (const auto f = rtty::find_sure(past(4), *spec_, modem_, hz, modem_.shift / 2 + 20); f.hz) return {false, f.hz};
    const auto f = psk::find(past(4), *spec_, hz, 45);
    return {true, f.hz};
}
double Engine::find_sure(double about) {
    std::lock_guard<std::mutex> g(mx_);
    if (!spec_ || past_.size() < (size_t)rtty::Decoder::RATE * 4) return 0;
    return (psk_ ? psk::find(past(4), *spec_, about, 3000) : rtty::find_sure(past(4), *spec_, modem_, about, 3000)).hz;
}
Engine::Other Engine::find_other(double about, double reach) {
    std::lock_guard<std::mutex> g(mx_);
    if (!spec_) return {};
    return {!psk_, (psk_ ? rtty::find_sure(past(4), *spec_, modem_, about, reach) : psk::find(past(4), *spec_, about, reach)).hz};
}
// ---- the recording
void Engine::record(const Str& path, const Str& about) {
    auto w = std::make_unique<WavFile>(path, rtty::Decoder::RATE, about, u::utc_str("%Y-%m-%d %H:%M:%S UTC"));
    std::lock_guard<std::mutex> g(mx_);
    wav_ = std::move(w);
    wav_problem_.clear();
    recorded_ = 0;
    recording_ = true;
}
Str Engine::record_end() {
    std::lock_guard<std::mutex> g(mx_);
    const Str p = wav_ ? wav_->path() : Str();
    wav_.reset();
    recording_ = false;
    return p;
}
Str Engine::record_problem() { std::lock_guard<std::mutex> g(mx_); return std::exchange(wav_problem_, {}); }
Str Engine::speaker_problem() { std::lock_guard<std::mutex> g(mx_); return spk_problem_; }
Str Engine::listen_problem() { std::lock_guard<std::mutex> g(mx_); return rx_problem_; }

void Engine::hear(Settings s, Str id) {
    Com com;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    const int RATE = rtty::Decoder::RATE;
    while (!stop_rx_) {
        try {
            std::unique_ptr<snd::Recorder> in;                   // 6 seconds: nothing is lost while the computer is busy
            try { in = std::make_unique<snd::Recorder>(device(true, id), RATE, 50, 120); }
            catch (std::exception&) { if (!play_) throw; }       // a recording can be read without the radio
            Tones t;
            { std::lock_guard<std::mutex> g(mx_); if (in) rx_problem_.clear(); t = want_; retune_ = false; spec_ = std::make_unique<rtty::Spectrum>(); past_.clear(); modem_ = modem_settings(s); }
            rtty::Decoder d(modem_settings(s), t.mark, t.space);
            psk::Decoder p(t.middle());
            psk::Watch watch;
            Reporter reporter;
            auto clean = std::make_unique<rtty::Spectrum>();      // without our own signal: for the strength of the others
            watch.reset(u::mono_seconds());
            snd::Samples got, heard;
            Speaker speaker(RATE, id, u::get(s, "sound_out"));
            std::vector<float> f;
            bool muted = false, again = false, played = false, was_psk = psk_;
            while (!stop_rx_) {
                int peak = 0;
                const bool playing = play_;
                if (in) in->take(got, peak);
                else if (!playing) break;
                if (got.size() > (size_t)RATE * 20) got.erase(got.begin(), got.end() - RATE);   // the computer slept. A shorter delay is made good: decoding is much faster than the sound
                if (in) in->lost = false;
                if (recording_ && !got.empty()) {
                    std::lock_guard<std::mutex> g(mx_);
                    if (wav_) try { wav_->put(got.data(), got.size()); recorded_ = wav_->seconds(); }
                    catch (std::exception& e) { wav_problem_ = e.what(); wav_.reset(); recording_ = false; }
                }
                if (playing) {
                    { std::lock_guard<std::mutex> g(mx_); got.assign(fed_.begin(), fed_.end()); fed_.clear(); }
                    peak = 0;
                    for (int v : got) peak = std::max(peak, std::abs(v));
                }
                if (retune_.exchange(false)) { { std::lock_guard<std::mutex> g(mx_); t = want_; } d.tune(t.mark, t.space); p.tune(t.middle()); reporter.reset(); watch.reset(u::mono_seconds()); again = replay_.exchange(false) && !sending_; }
                const bool psk31 = psk_;
                if (playing != played || psk31 != was_psk) reporter.reset();
                played = playing;
                was_psk = psk31;
                d.afc = p.afc = afc_;
                d.squelch = p.squelch = squelch_;
                d.automatic = p.automatic = auto_squelch_;
                if (again) { std::lock_guard<std::mutex> g(mx_); const auto q = past(6); if (psk31) p.feed(q.data(), q.size()); else d.feed(q.data(), q.size()); again = false; }
                if (got.empty()) { Sleep(15); continue; }
                const double gain = gain_;
                level_ = std::max(gain * peak / 32768.0, level_ * 0.85);
                f.resize(got.size());
                for (size_t i = 0; i < f.size(); i++) f[i] = (float)(gain * got[i] / 32768.0);
                heard.swap(got);
                got.clear();
                if (sending_) muted = true;                          // our own signal is not decoded, but it is seen
                else {
                    if (muted) { *clean = rtty::Spectrum(); d.tune(d.mark(), d.space()); p.tune(p.middle()); muted = false; }
                    if (psk31) p.feed(f.data(), f.size());
                    else d.feed(f.data(), f.size());
                    clean->feed(f.data(), f.size());
                    clean->rows.clear();
                }
                const Str quiet = speaker.play(heard, spk_, !sending_ && !playing && (!spk_sq_ || (psk31 ? p.receiving() : d.receiving())));   // not our own signal
                std::lock_guard<std::mutex> g(mx_);
                spk_problem_ = quiet;
                spec_->feed(f.data(), f.size());
                for (auto& r : spec_->rows) rows_.push_back(std::move(r));
                spec_->rows.clear();
                if (rows_.size() > 200) rows_.erase(rows_.begin(), rows_.end() - 200);
                for (auto& h : psk31 ? p.take() : d.take()) if (h.c) text_.push_back(h);
                if (psk31) { cross_.clear(); for (auto& x : p.points) cross_.push_back({x.x, x.y}); }
                else cross_.assign(d.cross.begin(), d.cross.end());
                if (!retune_) now_ = psk31 ? Tones{p.middle(), p.middle()} : Tones{d.mark(), d.space()};
                quality_ = psk31 ? p.quality() : d.quality();
                if (!sending_) {
                    const double seconds = (double)f.size() / RATE;
                    if (psk31) reporter.feed(p, clean->over_noise(p.middle()), seconds);
                    else reporter.feed(d, clean->over_noise(d.mark(), d.space()), seconds);
                }
                report_ = reporter.report();
                rtty_signal_ = !psk31 && !sending_ && d.receiving() && level_ > 0.003 ? Rtty{true, clean->over_noise(d.mark(), d.space()), d.balance()} : Rtty{};
                psk_signal_ = psk31 && !sending_ ? Psk{p.receiving() && level_ > 0.003, p.spread(), p.imd()} : Psk{};
                receiving_ = (psk31 ? p.receiving() : d.receiving()) && !sending_;
                // the last seconds, and the other mode in them
                if (sending_) past_.clear();
                else past_.insert(past_.end(), f.begin(), f.end());
                if (past_.size() > (size_t)RATE * 6) past_.erase(past_.begin(), past_.end() - RATE * 5);
                const double at = u::mono_seconds();
                if (sending_ || !watch_ || retune_ || (receiving_ && !psk31)) { watch.reset(at); other_.reset(); }
                else if (past_.size() >= (size_t)RATE * 4 && watch.due(at, receiving_)) {
                    if (const double hz = watch.look(at, past(4), *spec_, modem_, psk31, now_.middle(), receiving_)) other_ = Other{!psk31, hz};
                }
            }
        } catch (std::exception& e) {
            { std::lock_guard<std::mutex> g(mx_); rx_problem_ = e.what(); }
            level_ = quality_ = 0;
            receiving_ = false;
            for (int i = 0; i < 30 && !stop_rx_; i++) Sleep(100);    // it may be plugged in again
        }
    }
}

// ---------------------------------------------------------------- send
bool Engine::send(const Settings& s, const Str& id, Tones t, const Out& o) {
    if (sending_) return false;
    wait_sent();
    {
        std::lock_guard<std::mutex> g(mx_);
        queue_.assign(o.text.begin(), o.text.end());
        sent_.clear();
        tx_problem_.clear();
    }
    quit_ = false;
    stay_ = o.stay;
    send_level_ = u::to_double(u::get(s, "level")).value_or(50);
    sending_ = true;
    tx_ = std::thread([this, s, id, t]() { talk(s, id, t); });
    return true;
}
void Engine::type(const Str& text) { std::lock_guard<std::mutex> g(mx_); queue_.insert(queue_.end(), text.begin(), text.end()); }
size_t Engine::waiting() { std::lock_guard<std::mutex> g(mx_); return queue_.size(); }
Str Engine::take_sent() { std::lock_guard<std::mutex> g(mx_); return std::exchange(sent_, {}); }
Str Engine::send_problem() { std::lock_guard<std::mutex> g(mx_); return std::exchange(tx_problem_, {}); }

Str Engine::send_note() { std::lock_guard<std::mutex> g(mx_); return std::exchange(note_, {}); }

namespace {
// FSK: the line is set bit by bit at the right moments. Windows wakes a thread up to a millisecond late, so the last part is waited out
class Keyer {
public:
    Keyer(Radio& r, const rtty::Settings& s) : r_(r), bit_(1 / s.baud), stop_(s.stop), log_(u::env("OPENRTTY_KEY_TEST")) { timeBeginPeriod(1); at_ = u::mono_seconds(); }
    ~Keyer() {
        r_.key(false);
        timeEndPeriod(1);
        if (!log_.empty()) u::write_file(log_, seen_);
    }
    void code(uint8_t c) {
        if (at_ < u::mono_seconds() - 0.01) at_ = u::mono_seconds();
        set(true, 1);
        for (int i = 0; i < 5; i++) set(!(c >> i & 1), 1);
        set(false, stop_);
    }
    void idle(double seconds) { at_ = std::max(at_, u::mono_seconds()); set(false, seconds / bit_); }
private:
    void set(bool space, double bits) {
        if (space != last_ && !r_.key(space) && log_.empty()) throw CatError("The FSK line could not be set. Look at Settings > Keying");
        if (!log_.empty()) seen_ += u::fmt("%.6f %d\n", u::mono_seconds(), space ? 1 : 0);
        last_ = space;
        at_ += bits * bit_;
        for (;;) {
            const double left = at_ - u::mono_seconds();
            if (left <= 0) break;
            if (left > 0.003) Sleep((DWORD)((left - 0.002) * 1000));
        }
    }
    Radio& r_;
    double bit_, stop_, at_;
    bool last_ = false;
    Str log_, seen_;
};
}  // namespace

void Engine::talk(Settings s, Str id, Tones t) {
    Com com;
    const rtty::Settings m = modem_settings(s);
    const bool psk31 = u::get(s, "op_mode") == "PSK31";
    const bool fsk = !psk31 && u::get(s, "method") == "fsk", diddle = u::get(s, "diddle") == "1";
    const double limit = std::clamp(u::to_double(u::get(s, "tx_limit")).value_or(300), 10.0, 1800.0);
    const double delay = std::clamp(u::to_double(u::get(s, "tx_delay")).value_or(80), 0.0, 2000.0) / 1000;
    bool keyed = false;
    auto problem = [this](const Str& e) { std::lock_guard<std::mutex> g(mx_); if (tx_problem_.empty()) tx_problem_ = e; };
    radio_.hold(true);
    try {
        SetThreadPriority(GetCurrentThread(), fsk ? THREAD_PRIORITY_TIME_CRITICAL : THREAD_PRIORITY_HIGHEST);
        rtty::Encoder enc;
        std::deque<std::pair<uint8_t, char>> codes;           // and the letter that is out when this code is
        double began = u::mono_seconds();
        // the next code: of the text, or an idle signal; -1: nothing, all is sent
        auto next = [&](char& c) -> int {
            c = 0;
            if (codes.empty()) {
                std::lock_guard<std::mutex> g(mx_);
                while (codes.empty() && !queue_.empty()) {
                    const char x = queue_.front();
                    queue_.pop_front();
                    if (x == '\n') { codes.push_back({rtty::CR, 0}); codes.push_back({rtty::LF, '\n'}); break; }
                    const auto v = enc.put(x, m);
                    for (size_t i = 0; i < v.size(); i++) codes.push_back({v[i], i + 1 == v.size() ? x : 0});
                }
            }
            if (!codes.empty()) { const auto x = codes.front(); codes.pop_front(); c = x.second; return x.first; }
            if (!stay_) return -1;
            return -2;
        };
        auto went = [&](char c) { if (c) { std::lock_guard<std::mutex> g(mx_); sent_ += (char)(c >= 'a' && c <= 'z' ? c - 32 : c); } };
        auto over = [&]() { if (u::mono_seconds() - began < limit) return false; problem(u::fmt("Stopped after %.0f seconds on the air, the time limit in Settings > Keying.", limit)); return true; };
        const int lead = 3;                                   // shifts first: the other decoder finds its place
        if (fsk) {
            Keyer k(radio_, m);
            keyed = true;
            radio_.ptt(true);
            k.idle(delay + 0.05);
            for (int i = 0; i < lead && !quit_; i++) k.code(rtty::LTRS);
            while (!quit_ && !over()) {
                if (carrier_) { k.idle(0.1); continue; }
                char c;
                const int x = next(c);
                if (x == -1) break;
                if (x == -2 && !diddle) { k.idle(0.05); enc.reset(); continue; }
                if (x == -2) enc.reset();                     // idle signals are letter shifts
                k.code(x == -2 ? (uint8_t)rtty::LTRS : (uint8_t)x);
                went(c);
            }
            if (!quit_) k.idle(0.05);
        } else {
            const int RATE = 48000;
            const snd::Device dev = device(false, id);
            snd::Stream out(dev, RATE, 20, 24);
            const snd::Output arrives(id);
            double loudest = -1, look = 0;
            auto note = [&](const Str& n, bool bad) { std::lock_guard<std::mutex> g(mx_); note_ = n; note_bad_ = bad; };
            note("Sending the sound to " + dev.name + ".", false);
            radio_.sound_begins(dev.name);
            keyed = true;
            radio_.ptt(true, true);
            const double t0 = u::mono_seconds();
            while (!quit_ && u::mono_seconds() - t0 < delay) Sleep(5);
            rtty::Modulator mod(RATE, m, t.mark, t.space);
            psk::Modulator pmod(RATE, t.middle());
            std::vector<float> f;
            auto level = [&]() { return 320 * std::clamp((double)send_level_, 1.0, 100.0); };
            double gain = level();
            auto play = [&]() {
                std::vector<int16_t> p(f.size());
                const double to = level(), step = f.empty() ? 0 : (to - gain) / (double)f.size();   // a moved slider makes no click
                for (size_t i = 0; i < f.size(); i++) p[i] = (int16_t)(f[i] * (gain += step));
                gain = to;
                out.put(p.data(), p.size());
                f.clear();
            };
            if (psk31) pmod.start(f, 1.2);
            else {
                mod.start(f, 0.06);
                for (int i = 0; i < lead; i++) mod.code(rtty::LTRS, f);
            }
            // after a second of sound: does it arrive?
            auto check = [&]() {
                if (look < 0) return;
                loudest = std::max(loudest, arrives.peak());
                if (look == 0) look = u::mono_seconds() + 1.2;
                if (u::mono_seconds() < look) return;
                look = -1;
                const int v = arrives.volume();
                if (v == 0) note("No sound: " + dev.name + " is muted or at volume 0 in Windows. Open Settings > Sound here and press Windows volume.", true);
                else if (loudest == 0) note("No sound arrives at " + dev.name + ". Is OpenRTTY muted in the volume mixer of Windows?", true);
                else if (v > 0 && v < 10) note(dev.name + u::fmt(" is at volume %d of 100 in Windows. Your signal may be weak.", v), true);
            };
            while (!quit_ && !over()) {
                while (f.empty() && out.queued() > 0.22 && !quit_) { check(); Sleep(4); }
                if (psk31) {                                  // letters, or reversals while there are none
                    char c = 0;
                    if (!carrier_) { std::lock_guard<std::mutex> g(mx_); if (!queue_.empty()) { c = queue_.front(); queue_.pop_front(); } }
                    if (!c && !carrier_ && !stay_) break;
                    if (c == '\n') pmod.put('\r', f);
                    if (c) pmod.put((unsigned char)c, f);
                    if (f.empty()) pmod.idle(f, 2);
                    play();
                    if (c) { std::lock_guard<std::mutex> g(mx_); sent_ += c; }
                    continue;
                }
                if (carrier_) { mod.idle(f, 0.05); play(); continue; }
                char c;
                const int x = next(c);
                if (x == -1) break;
                if (x == -2) enc.reset();
                if (x == -2 && !diddle) mod.idle(f, 0.05);
                else mod.code(x == -2 ? (uint8_t)rtty::LTRS : (uint8_t)x, f);
                play();
                went(c);
            }
            if (!quit_) {
                if (psk31) pmod.finish(f);
                else { mod.idle(f, 0.03); mod.finish(f); }
                f.insert(f.end(), RATE / 50, 0.0f);
                play();
                out.flush();
                while (!quit_ && out.queued() > 0) Sleep(5);
                Sleep(40);                                    // the sound card is a little behind
            }
            if (out.gaps) problem("The sound stopped for a moment while sending. Close other programs if this happens again.");
        }
    } catch (std::exception& e) { problem(e.what()); }
    // whatever happened: off the air
    for (int i = 0; keyed && i < 10; i++) {
        try { radio_.ptt(false, !fsk); keyed = false; }
        catch (std::exception& e) { if (i == 9) problem(Str("The radio could not be put back to receive: ") + e.what() + ". STOP IT AT THE RADIO."); Sleep(150); }
    }
    for (int i = 0; i < 10; i++) {                            // and in the mode it was in
        try { radio_.sound_ends(); break; }
        catch (std::exception& e) { if (i == 9) problem(Str("The radio could not be put back in its mode: ") + e.what() + "."); Sleep(150); }
    }
    radio_.hold(false);
    carrier_ = false;
    { std::lock_guard<std::mutex> g(mx_); queue_.clear(); }
    sending_ = false;
}

Str Engine::try_output(const Settings& s, const Str& id, Tones t) {
    Com com;
    const int RATE = 48000;
    const snd::Device dev = device(false, id);
    const snd::Output arrives(id);
    double loudest = -1;
    {
        snd::Stream out(dev, RATE, 20, 24);
        const rtty::Settings m = modem_settings(s);
        rtty::Modulator mod(RATE, m, t.mark, t.space);
        rtty::Encoder enc;
        std::vector<float> f;
        const float gain = (float)(32000 * std::clamp(u::to_double(u::get(s, "level")).value_or(50), 1.0, 100.0) / 100);
        if (u::get(s, "op_mode") == "PSK31") { psk::Modulator p(RATE, t.middle()); p.start(f, 2); p.finish(f); }
        else mod.start(f, 0.06);
        if (u::get(s, "op_mode") != "PSK31") for (char c : Str("RYRYRYRYRYRYRYRY")) for (uint8_t x : enc.put(c, m)) mod.code(x, f);
        if (u::get(s, "op_mode") != "PSK31") mod.finish(f);
        std::vector<int16_t> p(f.size());
        for (size_t i = 0; i < f.size(); i++) p[i] = (int16_t)(f[i] * gain);
        out.put(p.data(), p.size());
        out.flush();
        const double end = u::mono_seconds() + 8;
        while (out.queued() > 0) {
            loudest = std::max(loudest, arrives.peak());
            if (u::mono_seconds() > end) throw snd::SoundError(dev.name + " does not play: the sound does not move");
            Sleep(5);
        }
    }
    const int v = arrives.volume();
    if (v == 0) return "Played, but it is muted or at volume 0 in Windows. Press Windows volume.";
    if (loudest == 0) return "Played, but no sound arrives. Is OpenRTTY muted in the volume mixer?";
    return "Played" + (v > 0 ? u::fmt(". Its volume in Windows is %d of 100", v) : Str()) + (loudest > 0 ? u::fmt(", loudest %.0f%%.", loudest * 100) : Str("."));
}

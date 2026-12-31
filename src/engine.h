// Listening and sending. A thread takes the sound of the radio, decodes it and makes the picture of the band; another one sends.
#pragma once
#include "modem.h"
#include "psk.h"
#include "wavfile.h"
#include "radio.h"
#include "shared/util.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <optional>

struct Tones { double mark = 2125, space = 2295; double middle() const { return (mark + space) / 2; } };

class Engine {
public:
    explicit Engine(Radio& r) : radio_(r) {}
    ~Engine() { stop_send(); wait_sent(); stop_listen(); }
    // ---- receive
    void listen(const Settings& s, const Str& device_id);     // starts, or starts again
    void stop_listen();
    void tune(Tones t);                                       // where to listen
    Tones heard_tones();                                      // with the correction of the AFC
    void options(bool afc, double squelch, bool automatic) { afc_ = afc; squelch_ = squelch; auto_squelch_ = automatic; }
    void replay() { replay_ = true; retune_ = true; }         // the last seconds once more: what came before the signal was found
    void psk(bool on) { psk_ = on; retune_ = true; }          // PSK31 in place of RTTY; Tones then have the same place twice
    // The other mode, when this one hears nothing for a while: looked for once a second. Each is told once
    struct Other { bool psk = false; double hz = 0; };
    void watch(bool on) { watch_ = on; }
    std::optional<Other> other();
    Other find_other(double about, double reach);
    Other what(double hz);                                    // clicked there: which of the two is it? hz 0: neither
    std::vector<rtty::Heard> take_text();
    std::vector<std::vector<float>> take_rows();              // of the spectrum
    std::vector<rtty::Decoder::Cross> cross();                // with PSK31 the last symbols: up is steady, down a reversal
    double find(double about, double shift, double reach);     // the middle of a signal
    void input_gain(double g) { gain_ = g; }                  // 0 to 1, after what Windows does
    void speaker(double volume, bool squelched) { spk_ = volume; spk_sq_ = squelched; }   // 0 to 1: what the radio hears, on the speakers
    // A recording in place of the radio: the decoders, the picture and the level see only what feed() brings, and the speakers leave the radio out
    void play(bool on) { std::lock_guard<std::mutex> g(mx_); play_ = on; if (on) fed_.clear(); past_.clear(); }
    void feed(const int16_t* p, size_t n) { std::lock_guard<std::mutex> g(mx_); if (fed_.size() < 120000) fed_.insert(fed_.end(), p, p + n); }   // 12000 a second
    double find_sure(double about);                          // a signal of the present mode that really decodes, anywhere; 0: none
    Str speaker_problem();
    // the sound of the radio in a WAV file, as it comes in, without the Input dial
    void record(const Str& path, const Str& about);           // throws
    Str record_end();                                         // the file, or "" when there was none
    Str record_path() { std::lock_guard<std::mutex> g(mx_); return wav_ ? wav_->path() : Str(); }
    bool recording() const { return recording_; }
    double recorded() const { return recorded_; }             // seconds
    Str record_problem();                                     // once: it stopped by itself
    double level() const { return level_; }                   // loudest, 0 to 1
    double quality() const { return quality_; }
    struct Psk { bool on = false; double spread = 0; std::optional<psk::Decoder::Imd> imd; };
    Str report() { std::lock_guard<std::mutex> g(mx_); return report_; }          // RSQ or RST of the last station heard here, or empty
    struct Rtty { bool on = false; double noise = 0, balance = 0; };               // dB
    Rtty rtty_signal() { std::lock_guard<std::mutex> g(mx_); return rtty_signal_; }
    Psk psk_signal() { std::lock_guard<std::mutex> g(mx_); return psk_signal_; }   // how clean the received PSK31 signal is; on: there is one
    bool receiving() const { return receiving_; }
    Str listen_problem();
    // ---- send
    struct Out { Str text; bool stay = false; };              // stay: on the air until end_send, with idle signals
    bool send(const Settings& s, const Str& device_id, Tones t, const Out& o);   // false: it is sending already
    void type(const Str& text);                               // more to send
    void end_send() { stay_ = false; }                        // when all is sent
    void stop_send() { quit_ = true; }                        // now
    void send_level(double percent) { send_level_ = percent; }   // also while it sends
    void tune_signal(bool on) { carrier_ = on; }              // only the mark
    void wait_sent() { if (tx_.joinable()) tx_.join(); }
    bool sending() const { return sending_; }
    size_t waiting();                                         // letters not sent yet
    Str take_sent();                                          // letters that went out
    Str send_problem();                                       // once
    Str send_note();                                          // once: where the sound goes, or why none may arrive
    bool note_bad() const { return note_bad_; }
    // Sound without a radio, to hear or measure an output: some letters, 3 seconds. Blocks; the answer says what arrived
    static Str try_output(const Settings& s, const Str& device_id, Tones t);
private:
    void hear(Settings s, Str device);
    void talk(Settings s, Str device, Tones t);
    Radio& radio_;
    std::thread rx_, tx_;
    std::mutex mx_;
    std::atomic<bool> stop_rx_{false}, afc_{true}, retune_{false}, replay_{false}, receiving_{false};
    Psk psk_signal_;
    Str report_;
    Rtty rtty_signal_;
    std::atomic<bool> auto_squelch_{false};
    std::atomic<double> squelch_{0.6}, level_{0}, quality_{0}, send_level_{50}, gain_{1}, spk_{0};
    std::atomic<bool> spk_sq_{false}, play_{false}, psk_{false}, watch_{false}, recording_{false};
    std::atomic<double> recorded_{0};
    std::unique_ptr<WavFile> wav_;
    Str wav_problem_;
    std::vector<float> past_;                                 // the last seconds of sound
    std::vector<float> past(double seconds);
    rtty::Settings modem_;
    std::optional<Other> other_;
    Tones want_, now_;
    std::vector<rtty::Heard> text_;
    std::vector<std::vector<float>> rows_;
    std::vector<rtty::Decoder::Cross> cross_;
    std::unique_ptr<rtty::Spectrum> spec_;
    std::vector<int16_t> fed_;
    Str spk_problem_, rx_problem_, tx_problem_, note_, sent_;
    std::atomic<bool> note_bad_{false};
    std::deque<char> queue_;
    std::atomic<bool> sending_{false}, stay_{false}, quit_{false}, carrier_{false};
};
rtty::Settings modem_settings(const Settings& s);

// Listening and sending. A thread takes the sound of the radio, decodes it and makes the picture of the band; another one sends.
#pragma once
#include "modem.h"
#include "radio.h"
#include "shared/util.h"
#include <atomic>
#include <deque>
#include <mutex>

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
    void options(bool afc, double squelch) { afc_ = afc; squelch_ = squelch; }
    std::vector<rtty::Heard> take_text();
    std::vector<std::vector<float>> take_rows();              // of the spectrum
    std::vector<rtty::Decoder::Cross> cross();
    double find(double about, double shift, double reach);     // the middle of a signal
    void input_gain(double g) { gain_ = g; }                  // 0 to 1, after what Windows does
    void speaker(double volume, bool squelched) { spk_ = volume; spk_sq_ = squelched; }   // 0 to 1: what the radio hears, on the speakers
    Str speaker_problem();
    double level() const { return level_; }                   // loudest, 0 to 1
    double quality() const { return quality_; }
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
    std::atomic<bool> stop_rx_{false}, afc_{true}, retune_{false}, receiving_{false};
    std::atomic<double> squelch_{0.6}, level_{0}, quality_{0}, send_level_{50}, gain_{1}, spk_{0};
    std::atomic<bool> spk_sq_{false};
    Tones want_, now_;
    std::vector<rtty::Heard> text_;
    std::vector<std::vector<float>> rows_;
    std::vector<rtty::Decoder::Cross> cross_;
    std::unique_ptr<rtty::Spectrum> spec_;
    Str spk_problem_, rx_problem_, tx_problem_, note_, sent_;
    std::atomic<bool> note_bad_{false};
    std::deque<char> queue_;
    std::atomic<bool> sending_{false}, stay_{false}, quit_{false}, carrier_{false};
};
rtty::Settings modem_settings(const Settings& s);

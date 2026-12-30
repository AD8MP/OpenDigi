// The radio: its frequency and mode, putting it on the air, and the line that keys FSK. A thread reads the radio; while the program
// transmits it leaves the connection alone.
#pragma once
#include "shared/cat.h"
#include "store.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <thread>

class RigCommands;

struct RadioState { bool on = false, connected = false; double mhz = 0; Str mode, error; };

class Radio {
public:
    ~Radio() { stop(); }
    // The power: read once when the radio is there, then set to rig_power (watts); the old one comes back in stop(). `keep` saves what is
    // needed for that ("" when it is done), so that a crash or a radio that was turned off first does not lose it. On the window's thread
    std::function<void(const Str& kept)> keep;
    std::function<void(const Str& said, bool bad, int watts)> power_said;
    void start(const Settings& s);               // again after the settings changed
    void stop();
    RadioState state();
    // for the thread that transmits. They throw a CatError
    void ptt(bool on, bool sound = false);       // sound: that of the computer goes out, not the microphone
    // Before and after sound is sent, as OpenLogBook's Voice Key does: a radio in LSB or USB goes to LSB-D or USB-D for the message,
    // and back. Throws when the radio's menu takes the sound from somewhere else than the sound device `out`
    void sound_begins(const Str& out);
    void sound_ends();
    bool key(bool space);                        // FSK: false when the line could not be set
    void hold(bool on);                          // nobody else asks the radio
    // from the window; they are done by the reading thread
    void set_freq(double mhz);
    void set_mode(const Str& mode);
    StrVec modes();                              // those the radio offers
    void sound_from_usb(std::function<void(const Str& said, bool bad)> done);   // the radio's menu: with data mode on, from USB
    // FSK or PTT needs a port of its own. "" when it is open or not needed
    Str line_problem();
private:
    void loop(Settings s);
    void set_power(Rig& r, const RigCommands& c);
    bool power_back();
    std::shared_ptr<Rig> rig();
    bool line(const Str& port, bool rts, bool on);
    void queue(std::function<void(Rig&)> f);
    std::mutex mx_;
    std::condition_variable cv_;
    std::shared_ptr<Rig> rig_;
    std::shared_ptr<RigCommands> cmds_;
    RadioState st_;
    std::vector<std::function<void(Rig&)>> todo_;
    std::map<Str, std::unique_ptr<Port>> lines_;   // ports opened only for their RTS and DTR lines
    Str lines_problem_;
    std::atomic<bool> stop_{false}, hold_{false};
    std::thread th_;
    int power_want_ = 0;
    Str power_was_;                              // radio|its own power|the one set here, as the radio counts it
    Str back_;                                   // the mode to go back to after sending
    int back_filter_ = 0;
    Str ptt_ = "none", ptt_port_, fsk_port_;
    bool fsk_rts_ = false, fsk_invert_ = false, fsk_ = false;
};
// Icom's RTTY and LSB receive with the mark lower in the sound than the space; with these it is the other way round
bool mode_inverts(const Str& mode);
bool fsk_mode(const Str& mode);                    // RTTY, RTTY-R, FSK
bool sound_mode(const Str& mode);                  // sideband, with or without data

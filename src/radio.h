// The radio: its frequency and mode, putting it on the air, and the line that keys FSK. A thread reads the radio; while the program
// transmits it leaves the connection alone.
#pragma once
#include "shared/cat.h"
#include "store.h"
#include <atomic>
#include <condition_variable>
#include <thread>

struct RadioState { bool on = false, connected = false; double mhz = 0; Str mode, error; };

class Radio {
public:
    ~Radio() { stop(); }
    void start(const Settings& s);               // again after the settings changed
    void stop();
    RadioState state();
    // for the thread that transmits. They throw a CatError
    void ptt(bool on);
    bool key(bool space);                        // FSK: false when the line could not be set
    void hold(bool on);                          // nobody else asks the radio
    // from the window; they are done by the reading thread
    void set_freq(double mhz);
    void set_mode(const Str& mode);
    StrVec modes();                              // those the radio offers
    // FSK or PTT needs a port of its own. "" when it is open or not needed
    Str line_problem();
private:
    void loop(Settings s);
    std::shared_ptr<Rig> rig();
    bool line(const Str& port, bool rts, bool on);
    void queue(std::function<void(Rig&)> f);
    std::mutex mx_;
    std::condition_variable cv_;
    std::shared_ptr<Rig> rig_;
    std::shared_ptr<class RigCommands> cmds_;
    RadioState st_;
    std::vector<std::function<void(Rig&)>> todo_;
    std::map<Str, std::unique_ptr<Port>> lines_;   // ports opened only for their RTS and DTR lines
    Str lines_problem_;
    std::atomic<bool> stop_{false}, hold_{false};
    std::thread th_;
    Str ptt_ = "none", ptt_port_, fsk_port_;
    bool fsk_rts_ = false, fsk_invert_ = false, fsk_ = false;
};
// Icom's RTTY and LSB receive with the mark lower in the sound than the space; with these it is the other way round
bool mode_inverts(const Str& mode);
bool fsk_mode(const Str& mode);                    // RTTY, RTTY-R, FSK
bool sound_mode(const Str& mode);                  // sideband, with or without data

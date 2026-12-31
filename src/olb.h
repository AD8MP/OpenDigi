// The link to OpenLogBook. Contacts for its main log go the way WSJT-X sends them (UDP; OpenLogBook looks the station up and saves it).
// Contacts of a contest go into the log of its contest module, over the network connection OpenLogBook has for sharing its log
// (Network > Server). That connection also tells who was worked before, and the name of a station.
#pragma once
#include "shared/util.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

struct OlbState {
    bool udp_on = false, heard = false;     // heard: OpenLogBook listens for contacts (known only on this computer)
    bool net_on = false, net = false;       // the shared log is connected
    Str net_problem, server, version;
};
struct Olb {
    struct Hooks {                          // called on the window's thread
        std::function<void()> state;
        std::function<void(const Str& id, bool ok, const Str& why)> logged;
        std::function<void(const Str& log, const std::vector<Row>& rows)> contest_rows;
        std::function<void(const Str& call, const std::vector<Row>& rows)> previous;
    };
    ~Olb() { stop(); }
    void start(const std::map<Str, Str>& settings, Hooks h);
    void stop();
    OlbState state();
    void log_main(const Row& q);            // -> logged
    void log_contest(const Str& log, const Row& q);   // -> logged; not twice, also when the answer to the first time was lost
    void watch_contest(const Str& log);     // -> contest_rows, now and when they change. "": none
    void ask_previous(const Str& call);     // -> previous
    void status(double mhz, const Str& call, bool sending, const Str& mode);   // what OpenLogBook puts in New Contact
private:
    void loop(std::map<Str, Str> settings);
    void add(std::function<void()> f);
    std::thread th_;
    std::mutex mx_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> todo_;
    std::atomic<bool> stop_{false};
    OlbState st_;
    Hooks h_;
    std::shared_ptr<struct OlbWork> w_;
    Str mycall_, grid_;
    int gen_ = 0;
};
// for tests: the datagrams
Str udp_status(double mhz, const Str& call, bool sending, const Str& mycall, const Str& grid, const Str& mode);
Str udp_logged(const Row& q);

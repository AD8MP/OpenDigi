// The offline callbook (FCC USA, ISED Canada) and the country list for a computer without OpenLogBook: downloaded from where OpenLogBook
// gets them, and kept in callbook.db in OpenDigi's data folder, with the tables of OpenLogBook's.
#pragma once
#include "shared/util.h"
#include <functional>
#include <memory>

class Callbook {
public:
    Callbook();
    static bool there();                             // OpenDigi has one of its own
    static bool needed(const Str& olb_dir);          // OpenLogBook's is not on this computer
    static Str about();                              // what is in it, in words
    // In the background: what is over a week old, or all. renewed: after each list. done: what was renewed, and what went wrong
    void update(bool all, std::function<void()> renewed, std::function<void(const Str& good, const Str& bad)> done);
    bool running() const;
    Str doing() const;                               // in words; "": nothing
    void stop();
private:
    std::shared_ptr<struct BookWork> w_;
};

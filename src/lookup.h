// Who is it? The lookups of OpenLogBook, in the order chosen there (Tools > Lookup methods): QRZ.com, HamQTH.com, its offline callbook
// (FCC, ISED), your log and the country list. OpenLogBook's data folder is only read; OpenLogBook need not run. Without OpenLogBook the
// callbook and the country list are OpenRTTY's own (callbook.h).
#pragma once
#include "shared/util.h"
#include <memory>
#include <mutex>

struct LookupMethod { Str key; bool on = true; };
std::vector<LookupMethod> lookup_methods(const std::map<Str, Str>& settings);
Str lookup_method_title(const Str& key);

struct LookupSetup {                                 // what is there to look in
    bool folder = false, qrz = false, hamqth = false, callbook = false, log = false, cty = false, own = true;   // own: the callbook is not OpenLogBook's
    Str problem;
    StrVec order;                                    // the methods that are used, as titles
    Str about() const;                               // in words
};
class Lookup {
public:
    Lookup();
    ~Lookup();
    // The settings: olb_dir (the folder of OpenLogBook; empty: found by itself), qrz_user, qrz_pass, hamqth_user, hamqth_pass (own accounts,
    // the passwords as secret_keep makes them). Then the calls below may come from any thread, one after another
    void configure(const std::map<Str, Str>& settings);
    // Text values: name, fullname, address, qth, state, cnty, country, dxcc, cont, cqz, ituz, gridsquare, license_class, dist_km, sp_bearing,
    // lp_bearing, loc_quality, sources ... mine: the contacts OpenRTTY has with the station, the newest first
    Row find(const Str& call, const Str& my_grid, const std::vector<Row>& mine, StrVec& errors);
    LookupSetup setup();
    static Str folder(const Str& chosen);            // "" when OpenLogBook's data are not found
    static std::map<Str, Str> olb_settings(const Str& folder, const StrVec& keys);   // only these, of OpenLogBook's settings
private:
    std::shared_ptr<struct LookupWork> w_;
    std::mutex mx_;
};
// A password in the settings file: only this Windows user on this computer can read it
Str secret_keep(const Str& plain);
Str secret_read(const Str& kept);

// The settings and the contacts of OpenRTTY, in its data folder: settings.json and contacts.jsonl (one contact a line).
#pragma once
#include "shared/util.h"

#define APP_NAME "OpenRTTY"
#define APP_VERSION "1.15.0"

using Settings = std::map<Str, Str>;

class Store {
public:
    void load();
    Str get(const Str& k) const;                 // or the default of that setting
    bool on(const Str& k) const { return get(k) == "1"; }
    int num(const Str& k) const;
    void set(const Settings& v);                 // and saves; throws when the file cannot be written
    void set(const Str& k, const Str& v) { set(Settings{{k, v}}); }
    void put(const Settings& v);                 // not saved yet: save() does it, or the next set()
    void save(int patience);                     // ms to try again while another program holds the file; throws as set() does
    Settings all() const;                        // with the defaults

    // A contact has the names of OpenLogBook's columns. Of OpenRTTY itself: _id, _to ("" the main log, or a contest log) and
    // _state ("wait": not in OpenLogBook yet, "sent", "keep": only here)
    std::vector<Row> contacts;                   // oldest first
    Row& add(Row q);
    Row* find(const Str& id);
    void save_contacts();
    void replace(std::vector<Row> rows);         // all of them, from a backup
    Str problem;                                 // of loading
private:
    Settings values_;
    bool unsaved_ = false;
    long long next_id_ = 1;
};
Str adif(const std::vector<Row>& rows);          // a whole ADIF file
Str adif_record(const Row& q);

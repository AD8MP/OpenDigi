#include "backup.h"
#include <algorithm>
#include <stdexcept>
#include <windows.h>

static const char* ENDING = ".backup";
// What belongs to this computer and this moment, not to the copy
static bool stays(const Str& key) { return u::starts(key, "backup_") || key == "last_backup" || key == "power_was"; }

static void write_whole(const Str& path, const Str& text) {   // and read again: a full or broken stick says nothing at first
    Str back;
    if (!u::write_file(path, text) || !u::read_file(path, back) || back != text) { u::remove_file(path); throw std::runtime_error("This file cannot be written: " + path); }
}
Str backup_name(const Store& store, const Str& reason) {
    const Str call = u::replace_all(u::upper(store.get("station_callsign")), "/", "-");
    return "opendigi_" + (call.empty() ? "log" : call) + "_" + u::utc_str("%Y%m%d_%H%M%S") + "_" + reason;
}
void write_backup(const Store& store, const Str& path) {
    Json j = Json::object(), s = Json::object(), c = Json::array();
    for (auto& [k, v] : store.all()) s[k] = v;
    for (auto& q : store.contacts) {
        Json r = Json::object();
        for (auto& [k, v] : q) if (!v.empty()) r[k] = v;
        c.push(r);
    }
    j["program"] = APP_NAME;
    j["version"] = APP_VERSION;
    j["made"] = u::utc_str("%Y-%m-%d %H:%M UTC");
    j["settings"] = s;
    j["contacts"] = c;
    write_whole(path, j.dump());
}
Backup read_backup(const Str& path) {
    Str t;
    if (!u::read_file(path, t)) throw std::runtime_error("The file cannot be read: " + path);
    bool ok = false;
    const Json j = Json::parse(t, &ok);
    if (!ok || (j["program"].str() != APP_NAME && j["program"].str() != "OpenRTTY") || j["settings"].t != Json::Object || j["contacts"].t != Json::Array) throw std::runtime_error(u::basename(path) + " is not a backup of OpenDigi, or it is damaged.");
    Backup b{j["version"].str(), j["made"].str(), {}, {}};
    for (auto& [k, v] : j["settings"].o) b.settings[k] = v.str();
    for (auto& r : j["contacts"].a) {
        Row q;
        for (auto& [k, v] : r.o) q[k] = v.str();
        b.contacts.push_back(q);
    }
    return b;
}
Str make_backup(const Store& store, const Str& reason) {
    const Str dir = store.get("backup_dir");
    if (!u::make_dirs(dir) || !u::dir_exists(dir)) throw std::runtime_error("The backup folder is not there: " + dir);
    const Str base = u::path_join(dir, backup_name(store, reason));
    write_backup(store, base + ENDING);
    if (store.on("backup_adif")) write_whole(base + ".adi", adif(store.contacts));
    StrVec all = u::list_dir(dir, Str("opendigi_*") + ENDING);
    for (auto& n : u::list_dir(dir, Str("openrtty_*") + ENDING)) all.push_back(n);   // made when the program was called OpenRTTY
    std::vector<std::pair<int64_t, Str>> old;
    for (auto& n : all) old.push_back({u::file_mtime(u::path_join(dir, n)), n});
    std::sort(old.rbegin(), old.rend());
    for (size_t i = std::max(1, store.num("backup_keep")); i < old.size(); i++) {
        const Str b = u::path_join(dir, old[i].second.substr(0, old[i].second.size() - Str(ENDING).size()));
        u::remove_file(b + ENDING);
        u::remove_file(b + ".adi");
    }
    return base + ENDING;
}
Str undo_file(const Store& store) {
    const Str p = u::path_join(u::data_dir(), "before_restore_" + u::utc_str("%Y%m%d_%H%M%S") + ENDING);
    write_backup(store, p);
    return p;
}
void put_back(Store& store, const Backup& b, bool contacts, bool settings) {
    if (contacts) {
        // What OpenLogBook got after the backup was made is not given to it a second time
        auto key = [](const Row& q) { return u::get(q, "call") + "|" + u::get(q, "qso_date") + "|" + u::get(q, "time_on"); };
        std::map<Str, Str> sent;
        for (auto& q : store.contacts) if (u::get(q, "_state") == "sent") sent[key(q)] = "sent";
        std::vector<Row> rows = b.contacts;
        for (auto& q : rows) if (sent.count(key(q))) q["_state"] = "sent";
        store.replace(std::move(rows));
    }
    if (settings) {
        Settings s;
        for (auto& [k, v] : b.settings) if (!stays(k)) s[k] = v;
        store.set(s);
    }
}

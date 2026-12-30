#include "store.h"
#include <windows.h>
#include <algorithm>
#include <stdexcept>

static const Settings& defaults() {
    static const Settings d = {
        {"color_scheme", "Standard"}, {"night", "0"}, {"rig_type", "none"}, {"rig_host", "127.0.0.1"}, {"cat_model", "Icom IC-7300MKII"}, {"cat_poll_ms", "500"},
        {"baud", "45.45"}, {"shift", "170"}, {"mark", "2125"}, {"stop", "1.5"}, {"ita2", "0"}, {"usos_rx", "1"}, {"usos_tx", "1"}, {"reverse", "0"},
        {"afc", "1"}, {"squelch", "50"}, {"diddle", "1"}, {"tx_lock", "0"}, {"level", "50"}, {"method", "afsk"}, {"ptt", "cat"}, {"ptt_port", ""},
        {"fsk_port", ""}, {"fsk_line", "dtr"}, {"fsk_invert", "0"}, {"tx_delay", "80"}, {"tx_limit", "300"}, {"sideband", "LSB"}, {"fkeys_send", "1"}, {"rig_power", ""}, {"power_was", ""}, {"in_gain", ""}, {"in_win", ""},
        {"lookup_on", "1"}, {"olb_dir", ""}, {"qrz_user", ""}, {"qrz_pass", ""}, {"hamqth_user", ""}, {"hamqth_pass", ""},
        {"olb_on", "1"}, {"olb_addr", "127.0.0.1"}, {"olb_port", "2237"}, {"net_on", "0"}, {"net_host", ""}, {"net_code", ""},
        {"contest", ""}, {"bank", "0"}, {"next_nr", "1"}, {"tx_pwr", "100"}};
    return d;
}
static Str settings_path() { return u::path_join(u::data_dir(), "settings.json"); }
static Str contacts_path() { return u::path_join(u::data_dir(), "contacts.jsonl"); }

// written beside the old file first, so that a power cut never leaves half a file
static void write_safely(const Str& path, const Str& text) {
    if (!u::write_file(path + ".new", text) || !MoveFileExW(u::W(path + ".new").c_str(), u::W(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("This file cannot be written:\n" + path + "\n\nIs OpenRTTY in a folder where you may write, and is the disk full?");
}
void Store::load() {
    Str t;
    const Settings& d = defaults();
    values_ = d;
    if (u::read_file(settings_path(), t)) {
        bool ok = false;
        Json j = Json::parse(t, &ok);
        if (ok) for (auto& [k, v] : j.o) values_[k] = v.str();
        else { problem = "settings.json could not be read, so the settings are the usual ones. The old file is kept as settings.bad."; CopyFileW(u::W(settings_path()).c_str(), u::W(settings_path() + ".bad").c_str(), FALSE); }
    }
    if (u::read_file(contacts_path(), t)) {
        int bad = 0;
        for (auto& line : u::split(t, '\n', true)) {
            bool ok = false;
            Json j = Json::parse(line, &ok);
            if (!ok || j.t != Json::Object) { bad++; continue; }
            Row q;
            for (auto& [k, v] : j.o) q[k] = v.str();
            next_id_ = std::max(next_id_, u::to_int(u::get(q, "_id")).value_or(0) + 1);
            contacts.push_back(q);
        }
        if (bad) { problem = std::to_string(bad) + " line(s) of contacts.jsonl could not be read. The file is kept as contacts.jsonl.bad."; CopyFileW(u::W(contacts_path()).c_str(), u::W(contacts_path() + ".bad").c_str(), FALSE); }
    }
}
Str Store::get(const Str& k) const { return u::get(values_, k); }
int Store::num(const Str& k) const {
    if (auto v = u::to_double(get(k))) return (int)*v;
    return (int)u::to_double(u::get(defaults(), k)).value_or(0);
}
Settings Store::all() const { return values_; }
void Store::set(const Settings& v) {
    bool changed = false;
    for (auto& [k, x] : v) if (auto it = values_.find(k); it == values_.end() || it->second != x) { values_[k] = x; changed = true; }
    if (!changed) return;
    Json j = Json::object();
    for (auto& [k, x] : values_) j[k] = x;
    write_safely(settings_path(), j.dump());
}
Row& Store::add(Row q) {
    q["_id"] = std::to_string(next_id_++);
    contacts.push_back(std::move(q));
    save_contacts();
    return contacts.back();
}
Row* Store::find(const Str& id) {
    for (auto it = contacts.rbegin(); it != contacts.rend(); ++it) if (u::get(*it, "_id") == id) return &*it;
    return nullptr;
}
void Store::save_contacts() {
    Str t;
    for (auto& q : contacts) {
        Json j = Json::object();
        for (auto& [k, v] : q) if (!v.empty()) j[k] = v;
        t += j.dump() + "\n";
    }
    write_safely(contacts_path(), t);
}

static size_t letters(const Str& s) { size_t n = 0; for (unsigned char c : s) n += (c & 0xC0) != 0x80; return n; }
Str adif_record(const Row& q) {
    Str o;
    for (auto& [k, v] : q) if (!v.empty() && k[0] != '_') o += "<" + u::upper(k == "n3fjp_initials" ? Str("app_n3fjp_initials") : k) + ":" + std::to_string(letters(v)) + ">" + v + " ";
    return o + "<EOR>\n";
}
Str adif(const std::vector<Row>& rows) {
    Str o = "OpenRTTY " APP_VERSION "\n<ADIF_VER:5>3.1.4 <PROGRAMID:8>OpenRTTY <PROGRAMVERSION:" + std::to_string(Str(APP_VERSION).size()) + ">" APP_VERSION " <EOH>\n";
    for (auto& q : rows) o += adif_record(q);
    return o;
}

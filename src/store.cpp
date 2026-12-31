#include "store.h"
#include <windows.h>
#include <algorithm>
#include <stdexcept>

static const Settings& defaults() {
    static const Settings d = {
        {"color_scheme", "Standard"}, {"night", "0"}, {"rig_type", "none"}, {"rig_host", "127.0.0.1"}, {"cat_model", "Icom IC-7300MKII"}, {"cat_poll_ms", "500"},
        {"baud", "45.45"}, {"shift", "170"}, {"mark", "2125"}, {"stop", "1.5"}, {"ita2", "0"}, {"usos_rx", "1"}, {"usos_tx", "1"}, {"reverse", "0"},
        {"afc", "1"}, {"squelch", "50"}, {"squelch_auto", "0"}, {"rst_auto", "1"}, {"op_mode", "RTTY"}, {"auto_mode", "1"}, {"psk_level", ""}, {"psk_side", "USB"}, {"time_zone", "UTC"}, {"stamp", "YMDHMS"}, {"stamp_hz", "1"}, {"bank_psk", "3"},
        {"backup_dir", ""}, {"backup_startup", "1"}, {"backup_shutdown", "1"}, {"backup_adif", "1"}, {"backup_keep", "20"}, {"last_backup", ""},
        {"diddle", "1"}, {"tx_lock", "0"}, {"level", "50"}, {"method", "afsk"}, {"ptt", "cat"}, {"ptt_port", ""},
        {"fsk_port", ""}, {"fsk_line", "dtr"}, {"fsk_invert", "0"}, {"tx_delay", "80"}, {"tx_limit", "300"}, {"side_rule", "LSB"}, {"fkeys_send", "1"}, {"rig_power", ""}, {"power_was", ""}, {"in_gain", ""}, {"in_win", ""}, {"spk_vol", "0"}, {"spk_sq", "0"}, {"preset", "1"}, {"preset1", ""}, {"preset2", ""}, {"preset3", ""}, {"preset4", ""}, {"preset5", ""}, {"preset6", ""},
        {"lookup_on", "1"}, {"book_on", "1"}, {"olb_dir", ""}, {"qrz_user", ""}, {"qrz_pass", ""}, {"hamqth_user", ""}, {"hamqth_pass", ""},
        {"olb_on", "1"}, {"olb_addr", "127.0.0.1"}, {"olb_port", "2237"}, {"net_on", "0"}, {"net_host", ""}, {"net_code", ""},
        {"contest", ""}, {"bank", "0"}, {"next_nr", "1"}, {"tx_pwr", "100"}};
    return d;
}
static const int PATIENCE = 1500;
static Str settings_path() { return u::path_join(u::data_dir(), "settings.json"); }
static Str contacts_path() { return u::path_join(u::data_dir(), "contacts.jsonl"); }

// Written beside the old file first, so that a power cut never leaves half a file. Another program (a virus scanner, a backup) may
// hold the file for a moment: then it is tried again, for `patience` ms.
static void write_safely(const Str& path, const Str& text, int patience) {
    DWORD why = 0;
    for (int wait = 20;; wait = std::min(wait * 2, 200)) {
        SetLastError(0);
        if (u::write_file(path + ".new", text) && MoveFileExW(u::W(path + ".new").c_str(), u::W(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return;
        why = GetLastError();
        if (patience <= 0) break;
        Sleep(wait);
        patience -= wait;
    }
    wchar_t b[300] = L"";
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, why, 0, b, 300, nullptr);
    throw std::runtime_error("This file cannot be written:\n" + path + "\n\nWindows says: " + u::trim(u::N(b)) + " (" + std::to_string(why) + ")\n\nAnother program may hold the file, such as a virus scanner or a backup. Or is OpenRTTY in a folder where you may not write, or is the disk full?");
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
void Store::put(const Settings& v) {
    for (auto& [k, x] : v) if (auto it = values_.find(k); it == values_.end() || it->second != x) { values_[k] = x; unsaved_ = true; }
}
void Store::set(const Settings& v) { put(v); save(PATIENCE); }
void Store::save(int patience) {
    if (!unsaved_) return;
    Json j = Json::object();
    for (auto& [k, x] : values_) j[k] = x;
    write_safely(settings_path(), j.dump(), patience);
    unsaved_ = false;
}
Row& Store::add(Row q) {
    q["_id"] = std::to_string(next_id_++);
    contacts.push_back(std::move(q));
    save_contacts();
    return contacts.back();
}
void Store::replace(std::vector<Row> rows) {
    contacts = std::move(rows);
    for (auto& q : contacts) next_id_ = std::max(next_id_, u::to_int(u::get(q, "_id")).value_or(0) + 1);
    for (auto& q : contacts) if (u::get(q, "_id").empty()) q["_id"] = std::to_string(next_id_++);
    save_contacts();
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
    write_safely(contacts_path(), t, PATIENCE);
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

// The lookups. From OpenLogBook: qrz.cpp (QRZ.com, HamQTH.com, the order, what is known of a station) and datasources.cpp (the country list).
#include "lookup.h"
#include "store.h"
#include "shared/bands.h"
#include "shared/net.h"
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <regex>
#include <stdexcept>

// ---------------------------------------------------------------- SQLite, read only. Windows 10 and 11 have it as winsqlite3.dll;
// otherwise the one beside OpenLogBook is used
namespace {
struct Sqlite {
    int (*open)(const char*, void**, int, const char*) = nullptr;
    int (*close)(void*) = nullptr;
    int (*wait)(void*, int) = nullptr;
    int (*prepare)(void*, const char*, int, void**, const char**) = nullptr;
    int (*bind)(void*, int, const char*, int, void (*)(void*)) = nullptr;
    int (*step)(void*) = nullptr;
    int (*finish)(void*) = nullptr;
    int (*columns)(void*) = nullptr;
    const char* (*name)(void*, int) = nullptr;
    const unsigned char* (*text)(void*, int) = nullptr;
    const char* (*error)(void*) = nullptr;
    bool ready = false;
    bool load(HMODULE m) {
        if (!m) return false;
        auto get = [&](auto& f, const char* n) { f = reinterpret_cast<std::decay_t<decltype(f)>>(reinterpret_cast<void*>(GetProcAddress(m, n))); return f != nullptr; };
        return ready = get(open, "sqlite3_open_v2") && get(close, "sqlite3_close") && get(wait, "sqlite3_busy_timeout") && get(prepare, "sqlite3_prepare_v2") &&
                       get(bind, "sqlite3_bind_text") && get(step, "sqlite3_step") && get(finish, "sqlite3_finalize") && get(columns, "sqlite3_column_count") &&
                       get(name, "sqlite3_column_name") && get(text, "sqlite3_column_text") && get(error, "sqlite3_errmsg");
    }
};
Sqlite& sqlite(const Str& folder) {
    static std::mutex mx;
    static Sqlite s;
    std::lock_guard<std::mutex> g(mx);
    if (!s.ready) s.load(LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (!s.ready && !folder.empty()) s.load(LoadLibraryExW(u::W(u::path_join(u::dirname(folder), "libsqlite3-0.dll")).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH));
    return s;
}
class Db {
public:
    Db(const Str& folder, const Str& file) : s_(sqlite(folder)) {
        if (!s_.ready) throw std::runtime_error("Windows has no winsqlite3.dll to read OpenLogBook's data with");
        const int READONLY = 1;
        if (s_.open(u::path_join(folder, file).c_str(), &db_, READONLY, nullptr)) {
            const Str e = db_ ? s_.error(db_) : "no memory";
            if (db_) s_.close(db_);
            throw std::runtime_error(file + " could not be opened: " + e);
        }
        s_.wait(db_, 3000);
    }
    ~Db() { s_.close(db_); }
    Db(const Db&) = delete;
    Db& operator=(const Db&) = delete;
    std::vector<Row> query(const Str& sql, const StrVec& p = {}) {
        void* st = nullptr;
        if (s_.prepare(db_, sql.c_str(), -1, &st, nullptr)) throw std::runtime_error(s_.error(db_));
        for (size_t i = 0; i < p.size(); i++) s_.bind(st, (int)i + 1, p[i].c_str(), (int)p[i].size(), nullptr);
        std::vector<Row> out;
        int r;
        while ((r = s_.step(st)) == 100) {
            Row x;
            for (int i = 0; i < s_.columns(st); i++) { auto* t = s_.text(st, i); x[s_.name(st, i)] = t ? (const char*)t : ""; }
            out.push_back(std::move(x));
        }
        const Str e = r == 101 ? Str() : Str(s_.error(db_));
        s_.finish(st);
        if (!e.empty()) throw std::runtime_error(e);
        return out;
    }
private:
    Sqlite& s_;
    void* db_ = nullptr;
};
struct QRZError : std::runtime_error { using std::runtime_error::runtime_error; };

// ---------------------------------------------------------------- the country list
struct CtyEntity { Str prefix, name, dxcc, cont, cqz, ituz; double lat = 0, lon = 0, gmt = 0; };
struct CtyPrefix { Str prefix; int exact = 0; Str entity, cqz, ituz, cont; };
struct CountryHit { Str country, dxcc, cont, cqz, ituz, prefix; double lat = 0, lon = 0, gmt = 0; };

class CountryResolver {
public:
    explicit CountryResolver(Db& db) { reload(db); }
    bool loaded() const { return !entities_.empty(); }
    std::optional<CountryHit> resolve(const Str& call) const;
private:
    void reload(Db& db);
    std::optional<CountryHit> result(const CtyPrefix& hit) const;
    const CtyPrefix* longest(const Str& s) const;
    std::map<Str, CtyEntity> entities_;
    std::map<Str, CtyPrefix> prefix_, exact_;
    size_t max_len_ = 0;
};
void CountryResolver::reload(Db& db) {
    for (auto& r : db.query("SELECT * FROM cty_entity")) {
        CtyEntity e{r["prefix"], r["name"], r["dxcc"], r["cont"], r["cqz"], r["ituz"],
                    u::to_double(r["lat"]).value_or(0), u::to_double(r["lon"]).value_or(0), u::to_double(r["gmt"]).value_or(0)};
        entities_[e.prefix] = e;
    }
    for (auto& r : db.query("SELECT * FROM cty_prefix")) {
        CtyPrefix p{r["prefix"], r["exact"] == "1" ? 1 : 0, r["entity"], r["cqz"], r["ituz"], r["cont"]};
        (p.exact ? exact_ : prefix_)[p.prefix] = p;
    }
    max_len_ = 0;
    for (auto& kv : prefix_) max_len_ = std::max(max_len_, kv.first.size());
}
const CtyPrefix* CountryResolver::longest(const Str& s) const {
    for (size_t i = std::min(s.size(), max_len_); i > 0; i--) {
        auto it = prefix_.find(s.substr(0, i));
        if (it != prefix_.end()) return &it->second;
    }
    return nullptr;
}
std::optional<CountryHit> CountryResolver::result(const CtyPrefix& hit) const {
    auto it = entities_.find(hit.entity);
    if (it == entities_.end()) return std::nullopt;
    auto& e = it->second;
    CountryHit h;
    h.country = e.name; h.dxcc = e.dxcc;
    h.cont = hit.cont.empty() ? e.cont : hit.cont;
    h.cqz = hit.cqz.empty() ? e.cqz : hit.cqz;
    h.ituz = hit.ituz.empty() ? e.ituz : hit.ituz;
    h.lat = e.lat; h.lon = e.lon; h.gmt = e.gmt; h.prefix = e.prefix;
    return h;
}

std::optional<CountryHit> CountryResolver::resolve(const Str& call) const {
    Str c = u::upper(u::trim(call));
    if (c.empty() || entities_.empty()) return std::nullopt;
    auto ex = exact_.find(c);
    if (ex != exact_.end()) return result(ex->second);
    StrVec raw = u::split(c, '/', true), parts;
    for (size_t i = 0; i < raw.size(); i++) if (i == 0 || !PORTABLE_SUFFIXES.count(raw[i])) parts.push_back(raw[i]);
    if (parts.empty()) return std::nullopt;
    Str key, prefix, home;
    if (parts.size() == 1) key = parts[0];
    else if (split_prefix(c, prefix, home)) key = prefix;   // before the list of single calls: that has the home call
    else {
        Str a = parts[0], b = parts[1];
        if (b.size() == 1 && isdigit((unsigned char)b[0])) {
            static const std::regex re("^(.*?)(\\d+)([A-Z]+)$");
            std::smatch m;
            key = std::regex_match(a, m, re) ? Str(m[1]) + b + Str(m[3]) : a;
        } else {
            for (auto& p : {a, b}) {
                auto e = exact_.find(p);
                if (e != exact_.end()) return result(e->second);
            }
            key = a.size() < b.size() ? a : b;   // W1ABC/KH6 -> KH6 ; VE3/W1ABC -> VE3
        }
    }
    auto e = exact_.find(key);
    if (e != exact_.end()) return result(e->second);
    const CtyPrefix* hit = longest(key);
    return hit ? result(*hit) : std::nullopt;
}

// ---------------------------------------------------------------- QRZ.com
class QRZLookup {
public:
    QRZLookup(const Str& user, const Str& pass) : user_(user), pass_(pass) {}
    Row login();                                  // session info
    std::optional<Row> lookup(const Str& call);   // QSO-style fields, or nullopt if not found
    Row info;
private:
    Str user_, pass_, key_;
    std::mutex lock_;
};

// HamQTH.com XML lookup: free, needs a (free) HamQTH account. Sessions last an hour.
class HamQTHLookup {
public:
    HamQTHLookup(const Str& user, const Str& pass) : user_(user), pass_(pass) {}
    void login();
    std::optional<Row> lookup(const Str& call);   // QSO-style fields, or nullopt if not found
private:
    Str user_, pass_, sid_;
    double sid_time_ = 0;
    std::mutex lock_;
};

static const char* XML_URL = "https://xmldata.qrz.com/xml/current/";
static const Str AGENT = Str(APP_NAME) + "-" + APP_VERSION;

static Str http(const Str& url, const std::vector<std::pair<Str, Str>>& data) {
    auto r = http_post_form(url, data, 20000);
    if (r.status == 0) throw QRZError(r.error);
    if (!r.ok()) throw QRZError(u::fmt("HTTP %d from QRZ", r.status));
    return r.body;
}

// Inner text of the first <tag ...>...</tag> (namespace prefixes ignored).
static std::optional<Str> xml_block(const Str& text, const Str& tag) {
    size_t pos = 0;
    while ((pos = text.find('<', pos)) != Str::npos) {
        size_t e = pos + 1;
        while (e < text.size() && (isalnum((unsigned char)text[e]) || text[e] == ':' || text[e] == '_')) e++;
        Str name = text.substr(pos + 1, e - pos - 1);
        size_t colon = name.find(':');
        if (colon != Str::npos) name = name.substr(colon + 1);
        if (name == tag) {
            size_t gt = text.find('>', e);
            if (gt == Str::npos) return std::nullopt;
            if (text[gt - 1] == '/') return Str();
            size_t close = text.find("</", gt);
            while (close != Str::npos) {
                size_t ce = text.find('>', close);
                Str cn = text.substr(close + 2, ce - close - 2);
                size_t cc = cn.find(':');
                if (cc != Str::npos) cn = cn.substr(cc + 1);
                if (u::trim(cn) == tag) return text.substr(gt + 1, close - gt - 1);
                close = text.find("</", close + 2);
            }
            return std::nullopt;
        }
        pos = e;
    }
    return std::nullopt;
}
static std::map<Str, Str> xml_children(const Str& inner) {
    std::map<Str, Str> out;
    size_t pos = 0;
    while ((pos = inner.find('<', pos)) != Str::npos) {
        if (pos + 1 < inner.size() && (inner[pos + 1] == '/' || inner[pos + 1] == '?' || inner[pos + 1] == '!')) { pos++; continue; }
        size_t e = pos + 1;
        while (e < inner.size() && (isalnum((unsigned char)inner[e]) || inner[e] == ':' || inner[e] == '_')) e++;
        Str name = inner.substr(pos + 1, e - pos - 1);
        size_t gt = inner.find('>', e);
        if (gt == Str::npos) break;
        size_t colon = name.find(':');
        Str key = colon == Str::npos ? name : name.substr(colon + 1);
        if (inner[gt - 1] == '/') { out[key] = ""; pos = gt + 1; continue; }
        size_t close = inner.find("</" + name, gt);
        if (close == Str::npos) break;
        out[key] = u::trim(u::xml_unescape(inner.substr(gt + 1, close - gt - 1)));
        pos = inner.find('>', close);
        if (pos == Str::npos) break;
    }
    return out;
}
static void parse(const Str& text, std::map<Str, Str>& session, std::map<Str, Str>& callsign) {
    auto s = xml_block(text, "Session");
    if (s) session = xml_children(*s);
    auto c = xml_block(text, "Callsign");
    if (c) callsign = xml_children(*c);
}

Row QRZLookup::login() {
    Str text = http(XML_URL, {{"username", user_}, {"password", pass_}, {"agent", AGENT}});
    std::map<Str, Str> session, cs;
    parse(text, session, cs);
    if (session["Key"].empty()) throw QRZError(session["Error"].empty() ? "QRZ login failed" : session["Error"]);
    key_ = session["Key"];
    info = session;
    return session;
}

static Row to_qso(std::map<Str, Str>& cs) {
    Str first = cs["fname"], last = cs["name"], nick = cs["nickname"];
    Row q;
    q["call"] = u::upper(cs["call"]);
    q["name"] = u::trim(nick.empty() ? first + " " + last : nick);
    q["fullname"] = u::trim(first + " " + last);
    StrVec addr;
    for (auto k : {"addr1", "addr2", "state", "zip"}) if (!cs[k].empty()) addr.push_back(cs[k]);
    q["address"] = u::join(addr, ", ");
    q["qth"] = cs["addr2"];
    q["street"] = cs["addr1"];
    q["zip"] = cs["zip"];
    q["state"] = cs["state"];
    q["cnty"] = cs["county"];
    q["country"] = cs["country"].empty() ? cs["land"] : cs["country"];
    q["dxcc"] = cs["dxcc"];
    q["gridsquare"] = cs["grid"];
    q["lat"] = cs["lat"];
    q["lon"] = cs["lon"];
    q["cqz"] = cs["cqzone"];
    q["ituz"] = cs["ituzone"];
    q["iota"] = cs["iota"];
    q["email"] = cs["email"];
    q["qsl_via"] = cs["qslmgr"];
    q["license_class"] = cs["class"];
    q["expires"] = cs["expdate"];
    q["lotw"] = cs["lotw"];
    q["eqsl"] = cs["eqsl"];
    q["geoloc"] = cs["geoloc"];   // how the position is known: user, geocode, grid, zip, state, dxcc or none
    q["image"] = cs["image"];
    q["source"] = "QRZ.com";
    Row out;
    for (auto& kv : q) if (!kv.second.empty()) out[kv.first] = kv.second;
    return out;
}

std::optional<Row> QRZLookup::lookup(const Str& call) {
    std::lock_guard<std::mutex> g(lock_);
    for (int attempt = 0; attempt < 2; attempt++) {
        if (key_.empty()) login();
        Str text = http(XML_URL, {{"s", key_}, {"callsign", call}});
        std::map<Str, Str> session, cs;
        parse(text, session, cs);
        Str err = session["Error"];
        if (session["Key"].empty() || u::icontains(err, "session") || u::icontains(err, "timeout")) {
            key_.clear();
            if (attempt == 0) continue;
        }
        if (!cs.empty()) return to_qso(cs);
        if (!err.empty()) {
            if (u::icontains(err, "not found")) return std::nullopt;
            throw QRZError(err);
        }
        return std::nullopt;
    }
    return std::nullopt;
}

// ---------- HamQTH ----------
static const char* HAMQTH_URL = "https://www.hamqth.com/xml.php";
void HamQTHLookup::login() {
    auto r = http_get(Str(HAMQTH_URL) + "?u=" + u::url_encode(user_) + "&p=" + u::url_encode(pass_), 20000);
    if (r.status == 0) throw QRZError(r.error);
    if (!r.ok()) throw QRZError(u::fmt("HTTP %d from HamQTH", r.status));
    auto s = xml_block(r.body, "session");
    auto c = s ? xml_children(*s) : std::map<Str, Str>();
    if (c["session_id"].empty()) throw QRZError(c["error"].empty() ? "HamQTH login failed" : c["error"]);
    sid_ = c["session_id"];
    sid_time_ = u::mono_seconds();
}
std::optional<Row> HamQTHLookup::lookup(const Str& call) {
    std::lock_guard<std::mutex> g(lock_);
    for (int attempt = 0; attempt < 2; attempt++) {
        if (sid_.empty() || u::mono_seconds() - sid_time_ > 50 * 60) login();
        auto r = http_get(Str(HAMQTH_URL) + "?id=" + sid_ + "&callsign=" + u::url_encode(call) + "&prg=" + APP_NAME, 20000);
        if (r.status == 0) throw QRZError(r.error);
        if (!r.ok()) throw QRZError(u::fmt("HTTP %d from HamQTH", r.status));
        if (auto sr = xml_block(r.body, "search")) {
            auto c = xml_children(*sr);
            Row q;
            Str full = c["adr_name"];
            q["call"] = u::upper(c["callsign"]);
            q["name"] = !c["nick"].empty() ? c["nick"] : u::split_ws(full).empty() ? "" : u::split_ws(full)[0];
            q["fullname"] = full;
            q["qth"] = !c["adr_city"].empty() ? c["adr_city"] : c["qth"];
            q["street"] = c["adr_street1"];
            q["zip"] = c["adr_zip"];
            q["state"] = c["us_state"];
            q["cnty"] = c["us_county"];
            q["country"] = c["country"];
            q["dxcc"] = c["adif"];
            q["cqz"] = c["cq"];
            q["ituz"] = c["itu"];
            q["cont"] = c["continent"];
            q["gridsquare"] = c["grid"];
            q["lat"] = c["latitude"];
            q["lon"] = c["longitude"];
            q["email"] = c["email"];
            q["qsl_via"] = c["qsl_via"];
            q["iota"] = c["iota"];
            StrVec addr;
            for (auto k : {"adr_street1", "adr_city", "us_state", "adr_zip"}) if (!c[k].empty()) addr.push_back(c[k]);
            q["address"] = u::join(addr, ", ");
            q["source"] = "HamQTH";
            Row out;
            for (auto& kv : q) if (!kv.second.empty()) out[kv.first] = kv.second;
            return out;
        }
        auto s = xml_block(r.body, "session");
        Str err = s ? xml_children(*s)["error"] : "";
        if (u::icontains(err, "not found")) return std::nullopt;
        if (u::icontains(err, "session")) { sid_.clear(); continue; }
        if (!err.empty()) throw QRZError(err);
        return std::nullopt;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- the place of a station
static const std::map<Str, std::pair<double, double>> REGION_CENTROIDS = {
    {"AL", {32.8, -86.8}}, {"AK", {61.4, -152.3}}, {"AZ", {34.2, -111.7}}, {"AR", {34.9, -92.4}},
    {"CA", {37.2, -119.5}}, {"CO", {39.0, -105.5}}, {"CT", {41.6, -72.7}}, {"DE", {39.0, -75.5}},
    {"DC", {38.9, -77.0}}, {"FL", {28.6, -82.4}}, {"GA", {32.7, -83.4}}, {"HI", {20.8, -156.3}},
    {"ID", {44.4, -114.6}}, {"IL", {40.0, -89.2}}, {"IN", {39.9, -86.3}}, {"IA", {42.1, -93.5}},
    {"KS", {38.5, -98.4}}, {"KY", {37.5, -85.3}}, {"LA", {31.1, -92.0}}, {"ME", {45.4, -69.2}},
    {"MD", {39.0, -76.8}}, {"MA", {42.3, -71.8}}, {"MI", {44.3, -85.4}}, {"MN", {46.3, -94.3}},
    {"MS", {32.7, -89.7}}, {"MO", {38.4, -92.5}}, {"MT", {47.0, -109.6}}, {"NE", {41.5, -99.8}},
    {"NV", {39.3, -116.6}}, {"NH", {43.7, -71.6}}, {"NJ", {40.2, -74.7}}, {"NM", {34.4, -106.1}},
    {"NY", {42.9, -75.5}}, {"NC", {35.6, -79.4}}, {"ND", {47.5, -100.5}}, {"OH", {40.3, -82.8}},
    {"OK", {35.6, -97.5}}, {"OR", {43.9, -120.6}}, {"PA", {40.9, -77.8}}, {"RI", {41.7, -71.5}},
    {"SC", {33.9, -80.9}}, {"SD", {44.4, -100.2}}, {"TN", {35.9, -86.4}}, {"TX", {31.5, -99.3}},
    {"UT", {39.3, -111.7}}, {"VT", {44.1, -72.7}}, {"VA", {37.5, -78.9}}, {"WA", {47.4, -120.5}},
    {"WV", {38.6, -80.6}}, {"WI", {44.6, -89.9}}, {"WY", {43.0, -107.5}}, {"PR", {18.2, -66.5}},
    {"VI", {18.0, -64.8}}, {"GU", {13.4, 144.8}}, {"AS", {-14.3, -170.7}}, {"MP", {15.2, 145.7}},
    {"AB", {54.5, -114.5}}, {"BC", {53.7, -124.0}}, {"MB", {54.9, -97.0}}, {"NB", {46.5, -66.4}},
    {"NL", {52.0, -57.5}}, {"NS", {45.0, -63.0}}, {"NT", {64.8, -119.0}}, {"NU", {66.0, -95.0}},
    {"ON", {46.0, -83.0}}, {"PE", {46.3, -63.2}}, {"QC", {50.0, -72.0}}, {"SK", {54.5, -105.7}},
    {"YT", {63.6, -135.8}}};
Str num_text(double v, int decimals = 6) {
    Str s = u::fmt("%.*f", decimals, v);
    if (s.find('.') != Str::npos) { while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); }
    return s;
}

void add_path(Row& res, const Str& my_grid) {
    auto my = grid_to_latlon(my_grid);
    auto lat = u::to_double(u::get(res, "lat")), lon = u::to_double(u::get(res, "lon"));
    if (my && lat && lon) {
        PathInfo p = path_info(my->lat, my->lon, *lat, *lon);
        res["dist_km"] = num_text(p.dist_km, 3);
        res["sp_bearing"] = num_text(p.sp_bearing, 3);
        res["lp_bearing"] = num_text(p.lp_bearing, 3);
        res["lp_km"] = num_text(p.lp_km, 3);
        res["my_lat"] = num_text(my->lat);
        res["my_lon"] = num_text(my->lon);
    }
}
}  // namespace

// ---------------------------------------------------------------- the methods, in the order they are tried
std::vector<LookupMethod> lookup_methods(const std::map<Str, Str>& settings) {
    static const StrVec ALL = {"qrz", "hamqth", "callbook", "log", "cty"};
    std::vector<LookupMethod> v;
    auto it = settings.find("lookup_methods");
    if (it != settings.end() && !it->second.empty()) {
        for (auto& part : u::split(it->second, ',', true)) {
            size_t eq = part.find('=');
            Str k = u::trim(part.substr(0, eq));
            if (std::find(ALL.begin(), ALL.end(), k) == ALL.end()) continue;
            bool dup = false;
            for (auto& m : v) dup |= m.key == k;
            if (!dup) v.push_back({k, eq == Str::npos || u::trim(part.substr(eq + 1)) != "0"});
        }
    } else {   // from the older settings
        auto get = [&](const char* k) { auto f = settings.find(k); return f == settings.end() ? Str() : f->second; };
        Str order = get("lookup_order");
        bool q = get("qrz_enabled") == "1" && order != "offline_only";
        if (order == "qrz_first") v = {{"qrz", q}, {"hamqth", false}, {"callbook", true}};
        else v = {{"callbook", true}, {"qrz", q}, {"hamqth", false}};
        v.push_back({"log", true});
        v.push_back({"cty", true});
    }
    for (auto& k : ALL) {   // any missing (a newer version added one): at the end, off unless free and offline
        bool have = false;
        for (auto& m : v) have |= m.key == k;
        if (!have) v.push_back({k, k == "log" || k == "cty" || k == "callbook"});
    }
    return v;
}
Str lookup_method_title(const Str& key) {
    if (key == "qrz") return "QRZ.com";
    if (key == "hamqth") return "HamQTH.com";
    if (key == "callbook") return "Offline callbook (FCC USA, ISED Canada)";
    if (key == "log") return "Your log (earlier contacts with the station)";
    if (key == "cty") return "Country list (from the callsign prefix)";
    return key;
}

struct LookupWork {
    std::mutex mx;
    std::map<Str, Str> own;                          // the settings of OpenRTTY
    Str dir, problem, accounts = "?";
    std::vector<LookupMethod> methods;
    std::shared_ptr<QRZLookup> qrz;
    std::shared_ptr<HamQTHLookup> hamqth;
    std::unique_ptr<CountryResolver> resolver;
    int64_t cty_time = 0;

    bool has(const Str& file) const { return !dir.empty() && u::file_exists(u::path_join(dir, file)); }
    void refresh();
    std::optional<Row> offline(const Str& call);
    std::optional<Row> from_log(const Str& call, const std::vector<Row>& mine);
    Row find(const Str& call, const Str& my_grid, const std::vector<Row>& mine, StrVec& errors);
};
// OpenLogBook's settings are read again each time: its accounts and its order may have changed
void LookupWork::refresh() {
    problem.clear();
    dir = Lookup::folder(u::get(own, "olb_dir"));
    std::map<Str, Str> s;
    if (has("config.db")) {
        try { s = Lookup::olb_settings(dir, {"qrz_user", "qrz_password", "qrz_enabled", "hamqth_user", "hamqth_password", "lookup_methods", "lookup_order"}); }
        catch (std::exception& e) { problem = Str("OpenLogBook's settings could not be read: ") + e.what(); }
    }
    methods = lookup_methods(s);
    auto account = [&](const Str& key, Str& user, Str& pass) {   // an account of OpenRTTY's own goes first, and is then on
        user = u::get(own, key + "_user");
        pass = secret_read(u::get(own, key + "_pass"));
        if (!user.empty() && !pass.empty()) { for (auto& m : methods) if (m.key == key) m.on = true; return; }
        user = u::get(s, key + "_user");
        pass = u::get(s, key + "_password");
    };
    Str qu, qp, hu, hp;
    account("qrz", qu, qp);
    account("hamqth", hu, hp);
    const Str now = qu + "\n" + qp + "\n" + hu + "\n" + hp;
    if (now != accounts) {                           // otherwise the sessions stay
        accounts = now;
        qrz = qu.empty() || qp.empty() ? nullptr : std::make_shared<QRZLookup>(qu, qp);
        hamqth = hu.empty() || hp.empty() ? nullptr : std::make_shared<HamQTHLookup>(hu, hp);
    }
    if (!has("callbook.db")) { resolver.reset(); return; }
    if (!resolver || std::abs(u::to_epoch(u::utc_now()) - cty_time) > 6 * 3600) {
        try {
            Db db(dir, "callbook.db");
            resolver = std::make_unique<CountryResolver>(db);
            cty_time = u::to_epoch(u::utc_now());
        } catch (std::exception& e) { problem = Str("OpenLogBook's country list could not be read: ") + e.what(); }
    }
}
// Your log: the newest details from earlier contacts, here and in OpenLogBook (the grid only from the same call, not a portable one)
std::optional<Row> LookupWork::from_log(const Str& call, const std::vector<Row>& mine) {
    static const StrVec KEYS = {"name", "qth", "state", "cnty", "gridsquare", "country", "dxcc", "cqz", "ituz", "cont", "iota", "qsl_via", "email"};
    auto rows = mine;
    if (has("log.db")) {
        const auto more = Db(dir, "log.db").query("SELECT call, " + u::join(KEYS, ", ") + " FROM qso WHERE call IN (?, ?) ORDER BY qso_date DESC, time_on DESC LIMIT 25", {call, base_call(call)});
        rows.insert(rows.end(), more.begin(), more.end());
    }
    if (rows.empty()) return std::nullopt;
    Row out;
    for (auto& r : rows)
        for (auto& k : KEYS) {
            const Str v = u::get(r, k);
            if (v.empty() || !out[k].empty() || (k == "gridsquare" && u::get(r, "call") != call)) continue;
            out[k] = v;
        }
    return out;
}
std::optional<Row> LookupWork::offline(const Str& call) {
    if (!has("callbook.db")) return std::nullopt;
    auto r = Db(dir, "callbook.db").query("SELECT * FROM callbook WHERE call=?", {base_call(call)});
    if (r.empty()) return std::nullopt;
    Row& x = r[0];
    Row o;
    o["name"] = u::title(x["first"].empty() ? x["name"] : x["first"]);
    o["fullname"] = u::title(x["name"]);
    o["qth"] = u::title(x["city"]);
    o["state"] = x["state"];
    o["street"] = u::title(x["addr1"]);
    o["zip"] = x["zip"];
    StrVec addr;
    for (auto& v : {u::title(x["addr1"]), u::title(x["city"]), x["state"], x["zip"]}) if (!v.empty()) addr.push_back(v);
    o["address"] = u::join(addr, ", ");
    o["country"] = x["country"];
    o["license_class"] = x["license_class"];
    o["expires"] = x["expires"];
    o["source"] = x["source"] == "FCC" ? "FCC" : x["source"] == "ISED" ? "ISED Canada" : x["source"];
    return o;
}

Row LookupWork::find(const Str& call0, const Str& my_grid, const std::vector<Row>& mine, StrVec& errors) {
    std::lock_guard<std::mutex> g(mx);
    refresh();
    const Str call = u::upper(u::trim(call0)), who_call = without_portable(call);   // the contact keeps the /P
    Row res;
    res["call"] = call;
    StrVec sources;
    std::optional<CountryHit> cty;
    bool named = false, exact = false;   // a name source answered; it gave a position
    // J6/W1ABC: the country is the prefix's, the person W1ABC. Where W1ABC lives is not where the station is
    Str prefix, home;
    const bool away = split_prefix(who_call, prefix, home);
    static const std::set<Str> PERSON = {"name", "fullname", "address", "street", "zip", "email", "license_class", "expires", "lotw", "eqsl", "image"};
    std::set<Str> failed;
    auto fill = [&](const Row& d, const Str& src) {
        bool any = false;
        for (auto& [k, v] : d) {
            if (v.empty() || k == "source" || k == "call") continue;
            Str& cur = res[k];
            if (cur.empty()) { cur = v; any = true; }
        }
        if (any || src != "cty") sources.push_back(src);
    };
    auto from_cty = [&]() {
        if (resolver && (cty = resolver->resolve(call)))
            fill({{"country", cty->country}, {"dxcc", cty->dxcc}, {"cont", cty->cont}, {"cqz", cty->cqz}, {"ituz", cty->ituz},
                  {"gmt", num_text(cty->gmt, 2)}}, "cty");
    };
    auto ask = [&](const Str& key, const Str& c) {
        std::optional<Row> d;
        if (failed.count(key)) return d;
        try {
            if (key == "qrz" && qrz) d = qrz->lookup(c);
            else if (key == "hamqth" && hamqth) d = hamqth->lookup(c);
            else if (key == "callbook") d = offline(c);
        } catch (std::exception& e) { failed.insert(key); errors.push_back(lookup_method_title(key) + ": " + e.what()); }
        return d;
    };
    auto use = [&](Row& d, const Str& key) {
        exact = u::to_double(u::get(d, "lat")) && u::to_double(u::get(d, "lon"));
        if (!exact) { d.erase("lat"); d.erase("lon"); }
        fill(d, u::get(d, "source", lookup_method_title(key)));
        named = true;
    };
    if (away) {
        from_cty();
        for (auto& m : methods) {   // some have a page of their own for the whole call, with where they are
            if (!m.on || named || (m.key != "qrz" && m.key != "hamqth")) continue;
            auto d = ask(m.key, who_call);
            if (!d || u::upper(u::get(*d, "call")) != who_call) continue;   // nothing, or the home call's page
            if (cty && !u::get(*d, "dxcc").empty() && u::get(*d, "dxcc") != cty->dxcc) continue;   // a page with the home address
            use(*d, m.key);
        }
    }
    for (auto& m : methods) {
        if (!m.on) continue;
        if (m.key == "cty") {
            if (!away) from_cty();
            continue;
        }
        if (m.key == "log") {
            try {
                if (auto d = from_log(who_call, mine)) {
                    if (away) for (auto it = d->begin(); it != d->end();) it = PERSON.count(it->first) ? std::next(it) : d->erase(it);
                    if (!away || !d->empty()) fill(*d, "your log");
                }
            } catch (std::exception&) {}
            continue;
        }
        if (named) continue;
        auto d = ask(m.key, away ? home : who_call);
        if (!d) continue;
        if (away) {
            Row who;
            for (auto& [k, v] : *d) if (PERSON.count(k)) who[k] = v;
            who["source"] = u::get(*d, "source", lookup_method_title(m.key)) + " (" + home + ")";
            *d = who;
        }
        use(*d, m.key);
    }
    // Best location: lat/lon from QRZ or HamQTH, then the grid, then the state's centre, then the country's
    static const std::set<Str> NA = {"United States", "Canada", "Alaska", "Hawaii", "Puerto Rico"};
    Str grid = u::get(res, "gridsquare");
    if (exact) res["loc_quality"] = "grid";
    else if (auto ll = grid.empty() ? std::nullopt : grid_to_latlon(grid)) {
        res["lat"] = num_text(ll->lat); res["lon"] = num_text(ll->lon);
        res["loc_quality"] = "grid";
    } else if (REGION_CENTROIDS.count(u::get(res, "state")) && NA.count(u::get(res, "country"))) {
        auto c = REGION_CENTROIDS.at(res["state"]);
        res["lat"] = num_text(c.first); res["lon"] = num_text(c.second);
        res["loc_quality"] = "state";
    } else if (cty) {
        res["lat"] = num_text(cty->lat); res["lon"] = num_text(cty->lon);
        res["loc_quality"] = "country";
    }
    auto lat = u::to_double(u::get(res, "lat")), lon = u::to_double(u::get(res, "lon"));
    if (!lat || !lon) { res.erase("lat"); res.erase("lon"); }
    else if (grid.empty() && exact) res["gridsquare"] = latlon_to_grid(*lat, *lon);
    else if (grid.empty() && away) res["gridsquare"] = latlon_to_grid(*lat, *lon).substr(0, 4);   // the middle of the country
    for (auto it = res.begin(); it != res.end();) it = it->second.empty() ? res.erase(it) : std::next(it);
    res["sources"] = u::join(sources, ",");
    add_path(res, my_grid);
    return res;
}


// ---------------------------------------------------------------- for the program
Lookup::Lookup() : w_(std::make_shared<LookupWork>()) {}
Lookup::~Lookup() {}
void Lookup::configure(const std::map<Str, Str>& s) {
    auto w = std::make_shared<LookupWork>();         // a lookup that still runs keeps the old one
    w->own = s;
    std::lock_guard<std::mutex> g(mx_);
    w_ = w;
}
Row Lookup::find(const Str& call, const Str& my_grid, const std::vector<Row>& mine, StrVec& errors) {
    std::shared_ptr<LookupWork> w;
    { std::lock_guard<std::mutex> g(mx_); w = w_; }
    Row r = w->find(call, my_grid, mine, errors);
    if (!w->problem.empty()) errors.push_back(w->problem);
    return r;
}
LookupSetup Lookup::setup() {
    std::shared_ptr<LookupWork> w;
    { std::lock_guard<std::mutex> g(mx_); w = w_; }
    std::lock_guard<std::mutex> g(w->mx);
    w->refresh();
    LookupSetup s;
    s.folder = !w->dir.empty();
    s.qrz = (bool)w->qrz;
    s.hamqth = (bool)w->hamqth;
    s.cty = w->resolver && w->resolver->loaded();
    s.log = w->has("log.db");
    s.problem = w->problem;
    try { s.callbook = w->has("callbook.db") && !Db(w->dir, "callbook.db").query("SELECT call FROM callbook LIMIT 1").empty(); }
    catch (std::exception& e) { if (s.problem.empty()) s.problem = e.what(); }
    for (auto& m : w->methods)
        if (m.on && (m.key == "qrz" ? s.qrz : m.key == "hamqth" ? s.hamqth : m.key == "callbook" ? s.callbook : m.key == "cty" ? s.cty : true)) s.order.push_back(lookup_method_title(m.key));
    return s;
}
Str LookupSetup::about() const {
    Str t = folder ? Str() : Str("OpenLogBook's data were not found. ");
    if (!problem.empty()) t += problem + ". ";
    return t + "Asked in this order: " + u::join(order, ", ") + ".";
}
Str Lookup::folder(const Str& chosen) {              // the folder of the program or its data folder
    StrVec v;
    if (!chosen.empty()) v = {chosen, u::path_join(chosen, "data")};
    else v = {u::path_join(u::path_join(u::dirname(u::app_dir()), "OpenLogBook"), "data")};
    for (auto& d : v) if (u::file_exists(u::path_join(d, "config.db")) || u::file_exists(u::path_join(d, "callbook.db"))) return d;
    return "";
}
std::map<Str, Str> Lookup::olb_settings(const Str& dir, const StrVec& keys) {
    std::map<Str, Str> s;
    if (dir.empty() || !u::file_exists(u::path_join(dir, "config.db"))) return s;
    Db db(dir, "config.db");
    for (auto& k : keys) for (auto& r : db.query("SELECT value FROM settings WHERE key=?", {k})) s[k] = u::get(r, "value");
    return s;
}
Str secret_keep(const Str& plain) {
    if (plain.empty()) return "";
    DATA_BLOB in{(DWORD)plain.size(), (BYTE*)plain.data()}, out{};
    if (!CryptProtectData(&in, L"OpenRTTY", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    Str t;
    for (DWORD i = 0; i < out.cbData; i++) t += u::fmt("%02x", out.pbData[i]);
    LocalFree(out.pbData);
    return t;
}
Str secret_read(const Str& kept) {
    Str b;
    for (size_t i = 0; i + 1 < kept.size(); i += 2) b += (char)strtol(kept.substr(i, 2).c_str(), nullptr, 16);
    if (b.empty()) return "";
    DATA_BLOB in{(DWORD)b.size(), (BYTE*)b.data()}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    const Str t((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return t;
}

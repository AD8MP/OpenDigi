// OpenDigi's own callbook, for a computer without OpenLogBook. The three imports are those of OpenLogBook (datasources.cpp), into the same tables.
#include "callbook.h"
#include "lookup.h"
#include "sqlite.h"
#include "shared/net.h"
#include "shared/ui.h"
#include "shared/unzip.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <regex>
#include <thread>

using Say = std::function<void(const Str&)>;
using Go = std::function<void()>;                    // throws when it is to stop
struct Stopped : std::runtime_error { Stopped() : std::runtime_error("stopped") {} };
struct CtyEntity { Str prefix, name, dxcc, cont, cqz, ituz; double lat = 0, lon = 0, gmt = 0; };
struct CtyPrefix { Str prefix; int exact = 0; Str entity, cqz, ituz, cont; };
struct Source { const char *key, *url, *title; };
static const Source FCC = {"fcc", "https://data.fcc.gov/download/pub/uls/complete/l_amat.zip", "the callsigns of the USA (FCC, about 190 MB)"},
                    ISED = {"ised", "https://apc-cap.ic.gc.ca/datafiles/amateur_delim.zip", "the callsigns of Canada (ISED)"},
                    CTY = {"cty", "https://www.country-files.com/cty/cty.csv", "the country list"};

struct BookWork {
    std::atomic<bool> running{false}, stop{false};
    std::mutex mx;
    Str doing;
};

static const std::map<Str, Str> FCC_CLASS = {{"E", "Extra"}, {"A", "Advanced"}, {"G", "General"},
                                             {"T", "Technician"}, {"N", "Novice"}, {"P", "Technician Plus"}};

static Str downloads_dir() { return u::path_join(u::data_dir(), "downloads"); }
static std::unique_ptr<Db> open_book() {
    auto db = std::make_unique<Db>(u::data_dir(), "callbook.db", true);
    db->run("PRAGMA journal_mode=WAL");              // a lookup can read while the lists are renewed
    db->run("PRAGMA synchronous=NORMAL");
    db->run("CREATE TABLE IF NOT EXISTS callbook (call TEXT PRIMARY KEY, name TEXT, first TEXT, last TEXT, addr1 TEXT, city TEXT, state TEXT, zip TEXT, "
            "country TEXT, license_class TEXT, grant_date TEXT, expires TEXT, frn TEXT, source TEXT)");
    db->run("CREATE TABLE IF NOT EXISTS cty_entity (prefix TEXT PRIMARY KEY, name TEXT, dxcc TEXT, cont TEXT, cqz TEXT, ituz TEXT, lat REAL, lon REAL, gmt REAL)");
    db->run("CREATE TABLE IF NOT EXISTS cty_prefix (prefix TEXT, exact INTEGER, entity TEXT, cqz TEXT, ituz TEXT, cont TEXT, PRIMARY KEY (prefix, exact))");
    db->run("CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT)");
    return db;
}
static void updated(Db& db, const Str& key, long long count) {
    db.run("INSERT OR REPLACE INTO meta(key, value) VALUES (?, ?)", {key + "_updated", u::utc_str("%Y-%m-%d %H:%M")});
    db.run("INSERT OR REPLACE INTO meta(key, value) VALUES (?, ?)", {key + "_count", std::to_string(count)});
}
static Str fetch(const Source& s, const Say& say, const Go& go) {   // the file it is in
    Str url = s.url;
    const Str name = url.substr(url.rfind('/') + 1), path = u::path_join(downloads_dir(), name), test = u::env("OPENDIGI_BOOK_URL");   // test: from a local server
    if (!test.empty()) url = test + name;
    say(Str("Downloading ") + s.title + "...");
    double last = 0;
    const Str err = http_download(url, path, [&](int64_t done, int64_t total) {
        go();
        if (u::mono_seconds() - last < 0.5) return;
        last = u::mono_seconds();
        say(Str("Downloading ") + s.title + ": " + (total > 0 ? std::to_string(done * 100 / total) + " %" : u::fmt("%.1f MB", done / 1e6)));
    }, 60000);
    go();
    if (!err.empty()) throw std::runtime_error(err);
    return path;
}
// Read a text file line by line, calling fn(line) without the line ending.
template <class F> static void each_line(const Str& path, F fn) {
    std::ifstream f(std::filesystem::path(u::W(path)), std::ios::binary);
    if (!f) throw std::runtime_error("Cannot read " + path);
    Str line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        fn(line);
    }
}

static long long update_fcc(const Say& say, const Go& go) {
    const Str zip = fetch(FCC, say, go), folder = u::path_join(downloads_dir(), "fcc_tmp");
    say("Unpacking the callsigns of the USA...");
    u::make_dirs(folder);
    struct Clean {                                   // half a gigabyte is not left behind
        Str zip, folder;
        ~Clean() { for (auto n : {"HD.DAT", "EN.DAT", "AM.DAT"}) u::remove_file(u::path_join(folder, n)); RemoveDirectoryW(u::W(folder).c_str()); u::remove_file(zip); }
    } clean{zip, folder};
    const StrVec names = zip_names(zip);
    for (Str want : {"HD.DAT", "EN.DAT", "AM.DAT"}) {
        go();
        Str member;
        for (auto& n : names) if (u::upper(u::basename(n)) == want) member = n;
        if (member.empty()) throw std::runtime_error(want + " is not in " + u::basename(zip));
        zip_extract(zip, member, u::path_join(folder, want));
    }
    auto db = open_book();
    db->run("CREATE TEMP TABLE hd (usi TEXT PRIMARY KEY, call TEXT, grant_date TEXT, expires TEXT)");
    db->run("CREATE TEMP TABLE en (usi TEXT PRIMARY KEY, name TEXT, first TEXT, last TEXT, addr1 TEXT, city TEXT, state TEXT, zip TEXT, frn TEXT)");
    db->run("CREATE TEMP TABLE am (usi TEXT PRIMARY KEY, class TEXT)");
    auto load = [&](const char* file, const char* sql, const char* what, auto take) {
        db->run("BEGIN");                            // only the temporary tables: no lock on the callbook
        {
            Db::Many st(*db, sql);
            long long n = 0;
            each_line(u::path_join(folder, file), [&](const Str& raw) {
                const StrVec f = u::split(u::latin1_to_utf8(raw), '|');
                StrVec p;
                if (take(f, p)) st.put(p);
                if (++n % 20000 == 0) { say(Str("Reading the callsigns of the USA: ") + what + ", " + u::commas(n)); go(); }
            });
        }
        db->run("COMMIT");
    };
    load("HD.DAT", "INSERT OR REPLACE INTO hd VALUES (?,?,?,?)", "licences", [](const StrVec& f, StrVec& p) {
        if (f.size() > 8 && f[0] == "HD" && f[5] == "A") { p = {f[1], u::upper(f[4]), f[7], f[8]}; return true; }
        return false;
    });
    load("EN.DAT", "INSERT OR REPLACE INTO en VALUES (?,?,?,?,?,?,?,?,?)", "names/addresses", [](const StrVec& f, StrVec& p) {
        if (f.size() > 22 && f[0] == "EN" && (f[5] == "L" || f[5].empty())) {
            StrVec parts;
            for (int i : {8, 9, 10, 11}) if (!f[i].empty()) parts.push_back(f[i]);
            Str full = parts.empty() ? f[7] : u::join(parts, " ");
            p = {f[1], u::trim(full), f[8], f[10], f[15], f[16], f[17], f[18].substr(0, 5), f[22]};
            return true;
        }
        return false;
    });
    load("AM.DAT", "INSERT OR REPLACE INTO am VALUES (?,?)", "licence classes", [](const StrVec& f, StrVec& p) {
        if (f.size() > 5 && f[0] == "AM") {
            auto it = FCC_CLASS.find(f[5]);
            p = {f[1], it == FCC_CLASS.end() ? f[5] : it->second};
            return true;
        }
        return false;
    });
    say("Building the callbook of the USA...");
    Db::Together all(*db);
    db->run("DELETE FROM callbook WHERE source='FCC'");
    db->run(R"(
        INSERT OR REPLACE INTO callbook (call, name, first, last, addr1, city, state, zip, country, license_class, grant_date, expires, frn, source)
        SELECT hd.call, en.name, en.first, en.last, en.addr1, en.city, en.state, en.zip,
               'United States', COALESCE(am.class, ''), hd.grant_date, hd.expires, en.frn, 'FCC'
        FROM hd JOIN en ON en.usi = hd.usi LEFT JOIN am ON am.usi = hd.usi)");
    const long long count = std::stoll(db->query("SELECT COUNT(*) AS n FROM callbook WHERE source='FCC'")[0]["n"]);
    if (!count) throw std::runtime_error("the list of the FCC looks incomplete, and is not used");
    updated(*db, "fcc", count);
    go();
    all.keep();
    return count;
}

static Str ised_class(const std::map<Str, Str>& r) {
    auto q = [&](char k) { auto it = r.find(Str("qual_") + k); return it == r.end() ? Str() : u::trim(it->second); };
    StrVec parts;
    if (!q('a').empty()) parts.push_back("Basic");
    if (!q('d').empty()) parts.push_back("Honours");
    if (!q('c').empty()) parts.push_back("Advanced");
    if (!q('b').empty() || !q('e').empty()) parts.push_back("Morse");
    return u::join(parts, "+");
}

static long long update_ised(const Say& say, const Go& go) {
    const Str zip = fetch(ISED, say, go);
    say("Reading the callsigns of Canada...");
    Str member;
    for (auto& n : zip_names(zip)) {
        const Str b = u::lower(u::basename(n));
        if (u::starts(b, "amateur_delim") && u::ends(b, ".txt")) { member = n; break; }
    }
    if (member.empty()) throw std::runtime_error("amateur_delim.txt is not in " + u::basename(zip));
    const Str file = u::path_join(downloads_dir(), "amateur_delim.txt");
    zip_extract(zip, member, file);
    Str text = [&] { Str raw; u::read_file(file, raw); return u::valid_utf8(raw) ? raw : u::latin1_to_utf8(raw); }();
    u::remove_file(file);
    u::remove_file(zip);
    if (u::starts(text, "\xEF\xBB\xBF")) text = text.substr(3);
    auto lines = u::split(text, '\n');
    if (lines.empty()) throw std::runtime_error("ISED file is empty");
    StrVec head = u::csv_parse_line(lines[0], ';');
    for (auto& h : head) h = u::trim(h);
    auto db = open_book();
    long long n = 0;
    {
        Db::Together all(*db);
        db->run("DELETE FROM callbook WHERE source='ISED'");
        Db::Many st(*db, R"(INSERT OR REPLACE INTO callbook (call, name, first, last, addr1, city, state, zip,
                          country, license_class, grant_date, expires, frn, source)
                          VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?))");
        for (size_t i = 1; i < lines.size(); i++) {
            if (u::trim(lines[i]).empty()) continue;
            StrVec f = u::csv_parse_line(lines[i], ';');
            std::map<Str, Str> r;
            for (size_t k = 0; k < head.size() && k < f.size(); k++) r[head[k]] = f[k];
            auto g = [&](const char* k) { auto it = r.find(k); return it == r.end() ? Str() : u::trim(it->second); };
            auto g2 = [&](const char* a, const char* b) { Str v = g(a); return v.empty() ? g(b) : v; };
            Str call = u::upper(g("callsign"));
            if (call.empty()) continue;
            Str first = g("first_name"), last = g("surname");
            Str name = u::trim(first + " " + last);
            if (name.empty()) name = g("club_name");
            st.put({call, name, first, last, g2("address_line", "club_address"), u::title(g2("city", "club_city")),
                     g2("prov_cd", "club_prov_cd"), g2("postal_code", "club_postal_code"), "Canada", ised_class(r),
                     "", "", "", "ISED"});
            n++;
        }
        if (!n) throw std::runtime_error("the list of Canada looks incomplete, and is not used");
        updated(*db, "ised", n);
        go();
        all.keep();
    }
    return n;
}

static void parse_cty_csv(const Str& text, std::vector<CtyEntity>& ents, std::vector<CtyPrefix>& pfx) {
    static const std::regex tok_re("^(=?)([A-Z0-9/]+)");
    static const std::regex cq_re("\\((\\d+)\\)"), it_re("\\[(\\d+)\\]"), ct_re("\\{(\\w+)\\}");
    for (auto& raw : u::split(text, '\n')) {
        Str line = u::trim(raw);
        if (line.empty()) continue;
        // split into at most 10 fields
        StrVec f; size_t start = 0;
        for (int k = 0; k < 9; k++) {
            size_t c = line.find(',', start);
            if (c == Str::npos) break;
            f.push_back(line.substr(start, c - start));
            start = c + 1;
        }
        f.push_back(line.substr(start));
        if (f.size() < 10) continue;
        auto lat = u::to_double(f[6]), lon = u::to_double(f[7]), gmt = u::to_double(f[8]);
        if (!lat || !lon || !gmt) continue;
        CtyEntity e{f[0], f[1], f[2], f[3], f[4], f[5], *lat, -*lon, -*gmt};   // file uses west-positive
        ents.push_back(e);
        Str plist = u::replace_all(f[9], ";", " ");
        for (auto& tok : u::split_ws(plist)) {
            Str up = u::upper(tok);
            std::smatch m;
            if (!std::regex_search(up, m, tok_re)) continue;
            CtyPrefix p;
            p.exact = m[1].length() ? 1 : 0;
            p.prefix = m[2];
            p.entity = f[0];
            std::smatch x;
            if (std::regex_search(tok, x, cq_re)) p.cqz = x[1];
            if (std::regex_search(tok, x, it_re)) p.ituz = x[1];
            if (std::regex_search(tok, x, ct_re)) p.cont = x[1];
            pfx.push_back(p);
        }
    }
}

static long long update_cty(const Say& say, const Go& go) {
    const Str path = fetch(CTY, say, go);
    Str raw;
    if (!u::read_file(path, raw)) throw std::runtime_error("Cannot read " + path);
    u::remove_file(path);
    std::vector<CtyEntity> ents;
    std::vector<CtyPrefix> pfx;
    parse_cty_csv(u::latin1_to_utf8(raw), ents, pfx);
    if (ents.size() < 300) throw std::runtime_error("the country list looks incomplete, and is not used");
    auto db = open_book();
    Db::Together all(*db);
    db->run("DELETE FROM cty_entity");
    db->run("DELETE FROM cty_prefix");
    {
        Db::Many st(*db, "INSERT OR REPLACE INTO cty_entity VALUES (?,?,?,?,?,?,?,?,?)");
        for (auto& e : ents) st.put({e.prefix, e.name, e.dxcc, e.cont, e.cqz, e.ituz, u::fmt("%.4f", e.lat), u::fmt("%.4f", e.lon), u::fmt("%.2f", e.gmt)});
        Db::Many sp(*db, "INSERT OR REPLACE INTO cty_prefix VALUES (?,?,?,?,?,?)");
        for (auto& x : pfx) sp.put({x.prefix, std::to_string(x.exact), x.entity, x.cqz, x.ituz, x.cont});
    }
    updated(*db, "cty", (long long)ents.size());
    all.keep();
    return (long long)ents.size();
}

// ---------------------------------------------------------------- for the program
static std::map<Str, Str> facts() {                  // of the lists that are there: fcc_updated, fcc_count ...
    std::map<Str, Str> m;
    if (Callbook::there()) try { for (auto& r : Db(u::data_dir(), "callbook.db").query("SELECT key, value FROM meta")) m[r["key"]] = r["value"]; } catch (std::exception&) {}
    return m;
}
bool Callbook::there() { return u::file_exists(u::path_join(u::data_dir(), "callbook.db")); }
bool Callbook::needed(const Str& olb_dir) {
    const Str d = Lookup::folder(olb_dir);
    return d.empty() || !u::file_exists(u::path_join(d, "callbook.db"));
}
Str Callbook::about() {
    const auto m = facts();
    auto part = [&](const Str& name, const Str& key, const Str& of) {
        const Str at = u::get(m, key + "_updated");
        return name + ": " + (at.empty() ? Str("not yet") : u::commas(std::atoll(u::get(m, key + "_count").c_str())) + of + ", " + at.substr(0, 10));
    };
    return part("USA", "fcc", " callsigns") + ".  " + part("Canada", "ised", " callsigns") + ".  " + part("Country list", "cty", " countries") + ".";
}
Callbook::Callbook() : w_(std::make_shared<BookWork>()) {}
bool Callbook::running() const { return w_->running; }
Str Callbook::doing() const { std::lock_guard<std::mutex> g(w_->mx); return w_->doing; }
void Callbook::stop() { w_->stop = true; }
void Callbook::update(bool all, std::function<void()> renewed, std::function<void(const Str&, const Str&)> done) {
    auto w = w_;
    if (w->running.exchange(true)) return;
    w->stop = false;
    std::thread([w, all, renewed, done]() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);   // receiving goes first
        const Say say = [w](const Str& t) { std::lock_guard<std::mutex> g(w->mx); w->doing = t; };
        const Go go = [w]() { if (w->stop) throw Stopped(); };
        const auto m = facts();
        const u::DT d = u::from_epoch(u::to_epoch(u::utc_now()) - 7 * 86400);
        const Str week_ago = u::fmt("%04d-%02d-%02d %02d:%02d", d.year, d.mon, d.day, d.hour, d.min);
        StrVec good, bad;
        try {
            for (auto& [s, work, name] : {std::tuple{&CTY, &update_cty, "country list"}, std::tuple{&ISED, &update_ised, "Canada"}, std::tuple{&FCC, &update_fcc, "USA"}}) {   // the small ones first
                if (!all && u::get(m, Str(s->key) + "_updated") > week_ago) continue;
                try { work(say, go); good.push_back(name); ui::post(renewed); }
                catch (Stopped&) { throw; }
                catch (std::exception& e) { bad.push_back(Str(name) + ": " + e.what()); }
            }
        } catch (Stopped&) {}
        say("");
        w->running = false;
        ui::post([done, good, bad]() { done(u::join(good, ", "), u::join(bad, "; ")); });
    }).detach();
}

#include "contest.h"
#include "shared/bands.h"
#include <algorithm>
#include <regex>

const std::vector<Contest>& contests() {
    static const StrVec five = {"80m", "40m", "20m", "15m", "10m"};
    static const std::vector<Contest> v = {
        //  key        title                               id                rst    nr     name   qth    zone   text   sends               bands  olb
        {"",        "No contest",                      "",               true,  false, true,  true,  false, false, Contest::NONE,      {},    ""},
        {"rttyru",  "ARRL RTTY Roundup",               "ARRL-RTTY",      true,  true,  false, true,  false, false, Contest::QTH_OR_NR, five,  "RTTYRU"},
        {"naqp",    "North American QSO Party, RTTY",  "NAQP-RTTY",      false, false, true,  true,  false, false, Contest::NAME_QTH,  five,  "NAQP"},
        {"wrt",     "Weekly RTTY Test",                "WRT",            false, false, true,  true,  false, false, Contest::NAME_QTH,  five,  "WRT"},
        {"cqww",    "CQ WW RTTY",                      "CQ-WW-RTTY",     true,  false, false, true,  true,  false, Contest::ZONE_QTH,  five,  ""},
        {"cqwpx",   "CQ WPX RTTY",                     "CQ-WPX-RTTY",    true,  true,  false, false, false, false, Contest::NR,        five,  ""},
        {"serial",  "Other contest: report and number", "",              true,  true,  false, false, false, false, Contest::NR,        {},    ""},
        {"text",    "Other contest: any exchange",      "",              true,  false, false, false, false, true,  Contest::TEXT,      {},    ""},
    };
    return v;
}
const Contest& contest_by_key(const Str& key) {
    for (auto& c : contests()) if (c.key == key) return c;
    return contests()[0];
}

// ---------------------------------------------------------------- dates, as OpenLogBook's modules count them
static int64_t epoch(int y, int m, int d) { u::DT t; t.year = y; t.mon = m; t.day = d; return u::to_epoch(t); }
static int weekday(int64_t t) { return (int)((t / 86400 + 4) % 7); }                // 0 Sunday
static int64_t saturday(int y, int m, int week, bool never_first) {                 // week -1: the last one
    const int64_t first = epoch(y, m, 1);
    int64_t s = first + (6 - weekday(first)) * 86400;
    if (week < 0) { while (u::from_epoch(s + 7 * 86400).mon == m) s += 7 * 86400; return s; }
    if (never_first && s == first) s += 7 * 86400;
    return s + (week - 1) * 7 * 86400;
}
Str contest_log(const Contest& c, int64_t now) {
    const int y = u::from_epoch(now).year;
    if (c.olb == "RTTYRU") {   // 1800Z Saturday to 2359Z Sunday, the logs are due 5 days later; a week after that the next one is meant
        const int64_t end = saturday(y, 1, 1, true) + 48 * 3600 - 1;
        return "RTTYRU-" + std::to_string(now <= end + 12 * 86400 ? y : y + 1);
    }
    if (c.olb == "NAQP") {     // 1800Z to 0600Z, logs due 5 days later
        for (int year = y; year <= y + 1; year++)
            for (auto& [m, w, key] : std::vector<std::tuple<int, int, Str>>{{2, -1, "RTTY-FEB"}, {7, 3, "RTTY-JUL"}})
                if (now <= saturday(year, m, w, false) + 30 * 3600 - 1 + 5 * 86400) return "NAQP-" + key + "-" + std::to_string(year);
    }
    if (c.olb == "WRT") {      // Fridays 0145Z to 0215Z since 5 January 2024; the log stays the same for two days after it
        int64_t t = epoch(2024, 1, 5);
        while (t + 2 * 3600 + 15 * 60 - 1 < now - 2 * 86400) t += 7 * 86400;
        return "WRT-" + u::strftime_dt(u::from_epoch(t), "%Y%m%d");
    }
    return "";
}

// ---------------------------------------------------------------- the exchange
bool is_place(const Str& s) {
    static const std::set<Str> p = {"AL", "AK", "AZ", "AR", "CA", "CO", "CT", "DE", "DC", "FL", "GA", "HI", "ID", "IL", "IN", "IA", "KS", "KY", "LA", "ME", "MD", "MA", "MI",
        "MN", "MS", "MO", "MT", "NE", "NV", "NH", "NJ", "NM", "NY", "NC", "ND", "OH", "OK", "OR", "PA", "RI", "SC", "SD", "TN", "TX", "UT", "VT", "VA", "WA", "WV", "WI", "WY",
        "NB", "NS", "QC", "ON", "MB", "SK", "AB", "BC", "NT", "NF", "LB", "NL", "YT", "PE", "NU"};
    return p.count(s) > 0;
}
static bool canada(const Str& s) { static const std::set<Str> p = {"NB", "NS", "QC", "ON", "MB", "SK", "AB", "BC", "NT", "NF", "LB", "NL", "YT", "PE", "NU"}; return p.count(s) > 0; }
Str place_as_logged(const Contest& c, const Str& typed) {
    static const std::map<Str, Str> other = {{"PEI", "PE"}, {"NWT", "NT"}, {"PQ", "QC"}, {"QUE", "QC"}, {"ONT", "ON"}, {"NFLD", "NF"}, {"LAB", "LB"}, {"YUK", "YT"}};
    Str s = u::upper(u::trim(typed));
    if (auto it = other.find(s); it != other.end()) s = it->second;
    if (c.key == "rttyru") return s == "NL" ? "NF" : s;
    return (s == "NF" || s == "LB") && !c.key.empty() ? "NL" : s;
}
Str my_exchange(const Contest& c, const std::map<Str, Str>& s, int nr) {
    const Str number = u::fmt("%03d", nr), qth = u::upper(u::get(s, "my_state")), name = u::upper(u::split(u::get(s, "my_name") + " ", ' ')[0]);
    switch (c.sends) {
        case Contest::QTH_OR_NR: return qth.empty() || qth == "DX" || qth == "AK" || qth == "HI" ? number : qth;
        case Contest::NAME_QTH: return name + " " + qth;
        case Contest::ZONE_QTH: return u::get(s, "my_zone") + (qth.empty() || qth == "DX" ? "" : " " + qth);
        case Contest::NR: return number;
        case Contest::TEXT: return u::upper(u::get(s, "contest_exchange"));
        default: return "";
    }
}
bool looks_like_call(const Str& s) {
    static const std::regex re(R"(^([A-Z0-9]{1,4}/)?([A-Z]{1,2}|[0-9][A-Z]|[A-Z][0-9])[0-9]{1,4}[A-Z]{1,4}(/[A-Z0-9]{1,4})?$)");
    return s.size() >= 3 && s.size() <= 14 && std::regex_match(s, re);
}
Str contest_problem(const Contest& c, const Row& q) {
    if (c.key.empty()) return "";
    const Str place = u::get(q, "_qth");
    if (!c.bands.empty() && std::find(c.bands.begin(), c.bands.end(), u::get(q, "band")) == c.bands.end()) return c.title + " is on " + u::join(c.bands, ", ") + ".";
    if (c.name && u::get(q, "name").empty()) return "Enter the name they sent.";
    if (c.zone && !u::is_digits(u::get(q, "_zone"))) return "Enter the CQ zone they sent.";
    if (c.text && u::get(q, "_text").empty()) return "Enter the exchange they sent.";
    if (c.key == "rttyru") {
        const bool number = place.empty() || place == "DX" || place == "AK" || place == "HI";
        if (number && u::get(q, "srx").empty()) return "Enter their state or province, or the number they sent.";
        if (!number && !is_place(place)) return place + " is not a state or province. A station in another country sends a number: leave QTH empty for it.";
    } else if (c.nr && u::get(q, "srx").empty()) return "Enter the number they sent.";
    if ((c.key == "naqp" || c.key == "wrt") && place.empty()) return "Enter their state, province or country prefix, or DX.";
    return "";
}
void contest_fill(const Contest& c, Row& q) {
    const Str place = u::get(q, "_qth"), zone = u::get(q, "_zone"), text = u::get(q, "_text");
    if (is_place(place)) {
        q["state"] = place == "NF" || place == "LB" ? Str("NL") : place;
        const bool ca = canada(place);
        q["country"] = ca ? "Canada" : place == "AK" ? "Alaska" : place == "HI" ? "Hawaii" : "United States";
        q["dxcc"] = ca ? "1" : place == "AK" ? "6" : place == "HI" ? "110" : "291";
        q["cont"] = place == "HI" ? "OC" : "NA";
    }
    if (c.key == "rttyru") { q["srx_string"] = place.empty() ? Str("DX") : place; if (place != "" && place != "DX" && place != "AK" && place != "HI") q.erase("srx"); }
    else if (c.key == "naqp") q["srx_string"] = place;
    else if (c.key == "wrt") q["srx_string"] = is_place(place) ? place : Str("DX");
    else if (c.zone) { q["cqz"] = zone; q["srx_string"] = u::trim(zone + " " + place); }
    else if (c.text) q["srx_string"] = text;
    for (auto k : {"_qth", "_zone", "_text"}) q.erase(k);
}
Str cabrillo(const Contest& c, const std::vector<Row>& rows, const std::map<Str, Str>& s) {
    const Str call = u::upper(u::get(s, "station_callsign"));
    Str o = "START-OF-LOG: 3.0\nCREATED-BY: OpenDigi\nCONTEST: " + (c.id.empty() ? u::upper(u::get(s, "contest_id")) : c.id) + "\nCALLSIGN: " + call +
            "\nCATEGORY-OPERATOR: SINGLE-OP\nCATEGORY-TRANSMITTER: ONE\nCATEGORY-BAND: ALL\nCATEGORY-MODE: RTTY\nCATEGORY-POWER: " +
            (u::to_double(u::get(s, "tx_pwr")).value_or(100) > 100 ? "HIGH" : u::to_double(u::get(s, "tx_pwr")).value_or(100) <= 5 ? "QRP" : "LOW") +
            "\nCLAIMED-SCORE: 0\nNAME: " + u::get(s, "my_name") + "\nGRID-LOCATOR: " + u::get(s, "my_gridsquare") + "\nOPERATORS: " + call + "\n";
    for (auto& q : rows) {
        const Str d = u::get(q, "qso_date"), t = u::get(q, "time_on");
        if (d.size() < 8 || t.size() < 4) continue;
        auto side = [&](bool mine) {
            Str x;
            if (c.rst) x = u::fmt("%-4s", u::get(q, mine ? "rst_sent" : "rst_rcvd", "599").c_str());
            const Str nr = u::get(q, mine ? "stx" : "srx"), str = u::get(q, mine ? "stx_string" : "srx_string");
            if (c.name) x += u::fmt("%-11s", u::upper(mine ? u::split(u::get(s, "my_name") + " ", ' ')[0] : u::get(q, "name")).c_str());
            // two columns, zone and state, where the contest asks for both
            if (c.zone) { auto p = u::split_ws(str); return x + u::fmt("%-3s %-3s", p.empty() ? "" : p[0].c_str(), p.size() > 1 ? p[1].c_str() : "DX"); }
            const bool number = c.sends == Contest::NR || (c.key == "rttyru" && (str == "DX" || str.empty() || str == "AK" || str == "HI"));
            return x + u::fmt("%-6s", (number ? nr : str).c_str());
        };
        o += u::fmt("QSO: %5d %s %s-%s-%s %s %-13s ", (int)(u::to_double(u::get(q, "freq")).value_or(0) * 1000 + 0.5), u::get(q, "mode") == "PSK" ? "DG" : "RY", d.substr(0, 4).c_str(), d.substr(4, 2).c_str(),
                    d.substr(6, 2).c_str(), t.substr(0, 4).c_str(), call.c_str()) + side(true) + u::fmt(" %-13s ", u::get(q, "call").c_str()) + side(false) + "\n";
    }
    return o + "END-OF-LOG:\n";
}

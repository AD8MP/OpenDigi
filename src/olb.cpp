#include <winsock2.h>
#include <ws2tcpip.h>
#include "olb.h"
#include "store.h"
#include "shared/net.h"
#include "shared/ui.h"
#include <algorithm>
#include <stdexcept>

// ---------------------------------------------------------------- WSJT-X's messages: Qt's QDataStream, big-endian
namespace {
struct Writer {
    Str d;
    void n(uint64_t v, int bytes) { for (int i = bytes - 1; i >= 0; i--) d += (char)(v >> (8 * i)); }
    void s(const Str& t) { n(t.size(), 4); d += t; }
    explicit Writer(int type) { n(0xadbccbda, 4); n(2, 4); n(type, 4); s("OpenRTTY"); }
};
const int LAN_PORT = 52740;
struct Refused : std::runtime_error { using std::runtime_error::runtime_error; };   // by OpenLogBook: asking again does not help

Str quoted(const Str& s) { return Json(s).dump(); }

class Session {                                  // one connection to OpenLogBook's server: a line of JSON each way
public:
    void open(const Str& host, int port, const Str& version, const Str& code, const Str& db) {
        Str err;
        wchar_t name[256] = L"";
        DWORD n = 255;
        GetComputerNameW(name, &n);
        if (!c_.connect(host, port, 3000, &err)) throw std::runtime_error("OpenLogBook could not be reached at " + host + " (" + err + ")");
        const Json r = ask("{\"hello\": \"OpenLogBook\", \"ver\": " + quoted(version) + ", \"code\": " + quoted(code) + ", \"kind\": \"db\", \"name\": " +
                           quoted(u::N(name) + " OpenRTTY") + ", \"op\": \"RTTY\", \"db\": " + quoted(db) + "}");
        server = r["server"].str();
        for (auto& q : query("PRAGMA table_info(qso)")) columns.insert(u::get(q, "name"));
        if (!columns.count("call") || !columns.count("qso_date")) throw Refused("This version of OpenLogBook keeps its log in a way OpenRTTY does not know");
    }
    std::vector<Row> query(const Str& sql, const StrVec& p = {}) {
        const Json r = ask(request("query", sql, p));
        const StrVec cols = r["cols"].strings();
        std::vector<Row> v;
        for (auto& x : r["rows"].a) {
            Row q;
            for (size_t i = 0; i < cols.size() && i < x.a.size(); i++) q[cols[i]] = x.a[i].str();
            v.push_back(std::move(q));
        }
        return v;
    }
    void insert(const Row& q0) {
        Row q;
        for (auto& [k, v] : q0) if (columns.count(k)) q[k] = v;
        if (columns.count("created")) q["created"] = q["updated"] = u::utc_str("%Y-%m-%d %H:%M:%S");
        StrVec keys, marks, p;
        for (auto& [k, v] : q) { keys.push_back("\"" + k + "\""); marks.push_back("?"); p.push_back(v); }
        ask(request("run", "INSERT INTO qso (" + u::join(keys, ",") + ") VALUES (" + u::join(marks, ",") + ")", p));
    }
    bool is_open() const { return c_.is_open(); }
    void close() { c_.close(); buf_.clear(); }
    Str server;
    std::set<Str> columns;
private:
    static Str request(const Str& op, const Str& sql, const StrVec& p) {
        Str o = "{\"op\": \"" + op + "\", \"sql\": " + quoted(sql) + ", \"p\": [";
        for (size_t i = 0; i < p.size(); i++) o += (i ? "," : "") + quoted("t" + p[i]);
        return o + "]}";
    }
    Json ask(const Str& line) {
        if (!c_.send_all(line + "\n")) { close(); throw std::runtime_error("The connection to OpenLogBook broke"); }
        const double t0 = u::mono_seconds();
        size_t nl;
        while ((nl = buf_.find('\n')) == Str::npos) {
            char b[16384];
            const int n = c_.recv_some(b, sizeof b, 5000);
            if (n <= 0 || u::mono_seconds() - t0 > 30) { close(); throw std::runtime_error("OpenLogBook did not answer"); }
            buf_.append(b, (size_t)n);
        }
        bool ok = false;
        const Json r = Json::parse(buf_.substr(0, nl), &ok);
        buf_.erase(0, nl + 1);
        if (!ok) { close(); throw std::runtime_error("OpenLogBook sent something OpenRTTY cannot read"); }
        if (!r["ok"].b) throw Refused(r["error"].str());
        return r;
    }
    TcpClient c_;
    Str buf_;
};
}  // namespace

Str udp_status(double mhz, const Str& call, bool sending, const Str& mycall, const Str& grid, const Str& mode) {
    Writer w(1);
    w.n((uint64_t)(mhz * 1e6 + 0.5), 8);
    w.s(mode); w.s(call); w.s("599"); w.s(mode);
    w.n(0, 1); w.n(sending, 1); w.n(0, 1);
    w.n(0, 4); w.n(0, 4);
    w.s(mycall); w.s(grid); w.s("");
    return w.d;
}
Str udp_logged(const Row& q) { Writer w(12); w.s(adif({q})); return w.d; }

struct OlbWork {
    SOCKET udp = INVALID_SOCKET;
    Session main, contest;
    Str host, code, version, contest_name, contest_version;
    int port = LAN_PORT;
    double tried = -100, probed = -100, looked = 0;
    ~OlbWork() { if (udp != INVALID_SOCKET) closesocket(udp); }

    // The server tells its version to who asks for it, and wants to hear the same version from its clients.
    void discover() {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) throw std::runtime_error("Windows gave no network connection");
        BOOL yes = TRUE;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&yes, sizeof yes);
        DWORD wait = 700;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&wait, sizeof wait);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons((u_short)(port + 1));
        const char ask[] = "OPENLOGBOOK-DISCOVER 1";
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        if (getaddrinfo(host.c_str(), nullptr, &hints, &res) || !res) { closesocket(s); throw std::runtime_error("The computer " + host + " was not found"); }
        a.sin_addr = ((sockaddr_in*)res->ai_addr)->sin_addr;
        freeaddrinfo(res);
        version.clear();
        for (int i = 0; i < 2 && version.empty(); i++) {
            sendto(s, ask, sizeof ask - 1, 0, (sockaddr*)&a, sizeof a);
            char b[600];
            const int n = recv(s, b, sizeof b, 0);
            if (n <= 0) continue;
            const Json j = Json::parse(Str(b, (size_t)n));
            if (j["app"].str() == "OpenLogBook") { version = j["ver"].str(); if (j["port"].num() > 0) port = (int)j["port"].num(); }
        }
        closesocket(s);
        if (version.empty()) throw std::runtime_error("OpenLogBook does not share its log. In OpenLogBook choose Network > Server - share this log");
    }
    Session& log(const Str& name) {              // connected, or it throws
        Session& s = name.empty() ? main : contest;
        if (!name.empty() && name != contest_name) { contest.close(); contest_name = name; contest_version.clear(); }
        if (s.is_open()) return s;
        if (code.empty()) throw Refused("Enter the four-digit code that OpenLogBook shows under Network > Status, code and computers");
        discover();
        s.open(host, port, version, code, name);
        return s;
    }
};

void Olb::start(const std::map<Str, Str>& s, Hooks h) {
    stop();
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
    h_ = std::move(h);
    mycall_ = u::upper(u::get(s, "station_callsign"));
    grid_ = u::get(s, "my_gridsquare");
    st_ = OlbState();
    st_.udp_on = u::get(s, "olb_on") == "1";
    st_.net_on = u::get(s, "net_on") == "1";
    stop_ = false;
    w_ = std::make_shared<OlbWork>();
    if (st_.udp_on) {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons((u_short)u::to_int(u::get(s, "olb_port")).value_or(2237));
        inet_pton(AF_INET, u::get(s, "olb_addr", "127.0.0.1").c_str(), &a.sin_addr);
        w_->udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        connect(w_->udp, (sockaddr*)&a, sizeof a);          // connected: Windows tells when nobody listens there
        u_long nb = 1;
        ioctlsocket(w_->udp, FIONBIO, &nb);
        st_.heard = (ntohl(a.sin_addr.s_addr) >> 24) != 127;   // on another computer it cannot be known
    }
    w_->host = u::trim(u::get(s, "net_host"));
    if (w_->host.empty()) w_->host = "127.0.0.1";
    w_->code = u::trim(u::get(s, "net_code"));
    gen_++;
    th_ = std::thread([this, s]() { loop(s); });
}
void Olb::stop() {
    stop_ = true;
    cv_.notify_all();
    if (th_.joinable()) th_.join();
    std::lock_guard<std::mutex> g(mx_);
    todo_.clear();
    gen_++;
}
OlbState Olb::state() { std::lock_guard<std::mutex> g(mx_); return st_; }
void Olb::add(std::function<void()> f) { { std::lock_guard<std::mutex> g(mx_); todo_.push_back(std::move(f)); } cv_.notify_all(); }

static bool local_udp(SOCKET s) { sockaddr_in a{}; int n = sizeof a; return !getpeername(s, (sockaddr*)&a, &n) && (ntohl(a.sin_addr.s_addr) >> 24) == 127; }
// Does somebody listen there? A small message is sent; when nobody does, Windows reports it at the next look.
static bool probe(SOCKET s, const Str& msg) {
    char b[64];
    while (recv(s, b, sizeof b, 0) >= 0) {}
    if (send(s, msg.data(), (int)msg.size(), 0) < 0 && WSAGetLastError() != WSAEWOULDBLOCK) return false;
    if (!local_udp(s)) return true;
    Sleep(60);
    const int n = recv(s, b, sizeof b, 0);
    return n >= 0 || WSAGetLastError() == WSAEWOULDBLOCK;
}

void Olb::loop(std::map<Str, Str>) {
    const int gen = gen_;
    auto tell = [this, gen](std::function<void()> f) { ui::post([this, gen, f]() { if (gen_ == gen) f(); }); };
    auto change = [&](std::function<void(OlbState&)> f) {
        OlbState was, now;
        { std::lock_guard<std::mutex> g(mx_); was = st_; f(st_); now = st_; }
        if (was.heard != now.heard || was.net != now.net || was.net_problem != now.net_problem) tell([this]() { h_.state(); });
    };
    while (!stop_) {
        std::function<void()> f;
        {
            std::unique_lock<std::mutex> l(mx_);
            cv_.wait_for(l, std::chrono::milliseconds(500), [&]() { return stop_ || !todo_.empty(); });
            if (stop_) return;
            if (!todo_.empty()) { f = std::move(todo_.front()); todo_.pop_front(); }
        }
        if (f) f();
        const double now = u::mono_seconds();
        if (w_->udp != INVALID_SOCKET && now - w_->probed > 5) {
            w_->probed = now;
            Writer beat(0);
            beat.n(3, 4); beat.s(APP_VERSION); beat.s("");
            const bool ok = probe(w_->udp, beat.d);
            change([&](OlbState& s) { s.heard = ok; });
        }
        if (!st_.net_on) continue;
        try {
            if (!w_->main.is_open()) {
                if (now - w_->tried < 10) continue;
                w_->tried = now;
                Session& m = w_->log("");
                change([&](OlbState& s) { s.net = true; s.net_problem.clear(); s.server = m.server; s.version = w_->version; });
            }
            if (!w_->contest_name.empty() && now - w_->looked > 2) {
                w_->looked = now;
                Session& c = w_->log(w_->contest_name);
                const auto v = c.query("PRAGMA data_version");
                const Str ver = v.empty() ? Str() : u::get(v[0], "data_version");
                if (ver != w_->contest_version) {
                    const auto rows = c.query("SELECT id, call, band, mode, submode, name, stx, srx, srx_string, qso_date, time_on FROM qso ORDER BY id");
                    w_->contest_version = ver;
                    const Str name = w_->contest_name;
                    tell([this, name, rows]() { h_.contest_rows(name, rows); });
                }
            }
        } catch (std::exception& e) {
            w_->main.close();
            w_->contest.close();
            const Str m = e.what();
            // a wrong code is not tried again by itself: after five OpenLogBook shuts this computer out for ten minutes
            w_->tried = u::mono_seconds() + (u::contains(m, "code") ? 1e9 : 0);
            change([&](OlbState& s) { s.net = false; s.net_problem = m; });
        }
    }
}
void Olb::log_main(const Row& q) {
    const int gen = gen_;
    add([this, gen, q]() {
        const Str id = u::get(q, "_id"), msg = udp_logged(q);
        Str why;
        if (w_->udp == INVALID_SOCKET) why = "the link is turned off in Settings > OpenLogBook";
        else {
            // first a look whether OpenLogBook is there at all: a message nobody receives is lost
            Writer beat(0);
            beat.n(3, 4); beat.s(APP_VERSION); beat.s("");
            if (!probe(w_->udp, beat.d) || !probe(w_->udp, msg)) why = "OpenLogBook is not listening. Start it, and turn on Tools > External Logging there";
            { std::lock_guard<std::mutex> g(mx_); st_.heard = why.empty(); }
        }
        ui::post([this, gen, id, why]() { if (gen_ == gen) h_.logged(id, why.empty(), why); });
    });
}
void Olb::log_contest(const Str& log, const Row& q) {
    const int gen = gen_;
    add([this, gen, log, q]() {
        const Str id = u::get(q, "_id");
        Str why;
        try {
            if (!st_.net_on) throw std::runtime_error("the shared log is turned off in Settings > OpenLogBook");
            const Str watched = w_->contest_name;
            if (!w_->main.is_open()) throw std::runtime_error("the shared log is not connected");
            Session& s = w_->log(log);
            const auto there = s.query("SELECT id FROM qso WHERE call=? AND band=? AND qso_date=? AND time_on=?", {u::get(q, "call"), u::get(q, "band"), u::get(q, "qso_date"), u::get(q, "time_on")});
            if (there.empty()) s.insert(q);
            if (!watched.empty() && watched != log) { w_->contest.close(); w_->contest_name = watched; }
            w_->contest_version.clear();
            w_->looked = 0;
        } catch (std::exception& e) { why = e.what(); }
        ui::post([this, gen, id, why]() { if (gen_ == gen) h_.logged(id, why.empty(), why); });
    });
}
void Olb::watch_contest(const Str& log) { add([this, log]() { if (w_->contest_name != log) { w_->contest.close(); w_->contest_name = log; w_->contest_version.clear(); w_->looked = 0; } }); }
void Olb::ask_previous(const Str& call) {
    const int gen = gen_;
    add([this, gen, call]() {
        if (!w_->main.is_open()) return;
        try {
            const auto rows = w_->main.query("SELECT qso_date, time_on, band, mode, submode, rst_rcvd, name, qth, state, gridsquare, country FROM qso WHERE call=? ORDER BY qso_date DESC, time_on DESC LIMIT 50", {call});
            ui::post([this, gen, call, rows]() { if (gen_ == gen) h_.previous(call, rows); });
        } catch (std::exception&) {}             // the loop sees that the connection is gone
    });
}
void Olb::status(double mhz, const Str& call, bool sending, const Str& mode) {
    const Str m = udp_status(mhz, call, sending, mycall_, grid_, mode);
    add([this, m]() { if (w_->udp != INVALID_SOCKET) send(w_->udp, m.data(), (int)m.size(), 0); });
}

#include "radio.h"
#include "shared/rigctl.h"
#include <windows.h>

bool fsk_mode(const Str& m0) { const Str m = u::upper(m0); return u::starts(m, "RTTY") || u::starts(m, "FSK"); }
bool sound_mode(const Str& m0) {
    const Str m = u::upper(m0);
    return u::contains(m, "SB") || u::contains(m, "DATA") || u::contains(m, "DIG") || u::contains(m, "PKT") || u::contains(m, "PSK") || u::contains(m, "FM");
}
bool mode_inverts(const Str& m0) {
    const Str m = u::upper(m0);
    if (fsk_mode(m)) return u::ends(m, "R");                 // RTTY-R, RTTYR, FSK-R
    return u::contains(m, "USB") || u::ends(m, "-U") || m == "DIGU" || m == "D-USB" || m == "DATA" || m == "PSK";
}

static Str port_name(const Str& s) { return u::upper(u::split(u::trim(s) + " ", ' ')[0]); }   // "COM5  (USB Serial Device)" -> COM5

void Radio::start(const Settings& s) {
    stop();
    const Str kind = u::get(s, "rig_type", "none"), cat = kind == "cat" ? port_name(u::get(s, "cat_port")) : Str();
    ptt_ = u::get(s, "ptt");
    ptt_port_ = port_name(u::get(s, "ptt_port"));
    fsk_ = u::get(s, "method") == "fsk";
    fsk_port_ = port_name(u::get(s, "fsk_port"));
    fsk_rts_ = u::get(s, "fsk_line") == "rts";
    fsk_invert_ = u::get(s, "fsk_invert") == "1";
    if (ptt_port_ == cat) ptt_port_.clear();                 // the connection to the radio is used for it
    if (fsk_port_ == cat) fsk_port_.clear();
    {
        std::lock_guard<std::mutex> g(mx_);
        lines_problem_.clear();
        StrVec want;
        if ((ptt_ == "rts" || ptt_ == "dtr") && !ptt_port_.empty()) want.push_back(ptt_port_);
        if (fsk_ && !fsk_port_.empty()) want.push_back(fsk_port_);
        for (auto& p : want) if (!lines_.count(p)) {
            try { lines_[p] = open_serial(p, 9600, 1, false, false); }
            catch (std::exception& e) { lines_problem_ = e.what(); }
        }
        if (((ptt_ == "rts" || ptt_ == "dtr") && ptt_port_.empty() && cat.empty()) || (fsk_ && fsk_port_.empty() && cat.empty())) lines_problem_ = "Choose the COM port for keying in Settings > Keying";
        st_ = RadioState();
        st_.on = kind != "none" && !kind.empty();
        if (kind == "none" && ptt_ == "cat") ptt_ = "none";
    }
    if (fsk_) key(false);
    stop_ = false;
    if (st_.on) th_ = std::thread([this, s]() { loop(s); });
}
void Radio::stop() {
    stop_ = true;
    cv_.notify_all();
    if (th_.joinable()) th_.join();
    std::lock_guard<std::mutex> g(mx_);
    if (rig_) rig_->close();
    rig_ = nullptr;
    cmds_ = nullptr;
    lines_.clear();
    todo_.clear();
    st_ = RadioState();
}
RadioState Radio::state() { std::lock_guard<std::mutex> g(mx_); return st_; }
std::shared_ptr<Rig> Radio::rig() { std::lock_guard<std::mutex> g(mx_); return rig_; }
Str Radio::line_problem() { std::lock_guard<std::mutex> g(mx_); return lines_problem_; }
StrVec Radio::modes() { std::lock_guard<std::mutex> g(mx_); return cmds_ ? cmds_->modes : StrVec(); }
void Radio::hold(bool on) { hold_ = on; cv_.notify_all(); }
void Radio::queue(std::function<void(Rig&)> f) { { std::lock_guard<std::mutex> g(mx_); todo_.push_back(std::move(f)); } cv_.notify_all(); }
void Radio::set_freq(double mhz) { queue([mhz](Rig& r) { r.set_freq(mhz); }); }
void Radio::set_mode(const Str& m) {
    std::shared_ptr<RigCommands> c;
    { std::lock_guard<std::mutex> g(mx_); c = cmds_; }
    if (c) queue([c, m](Rig& r) { c->set_mode(r, m, 0); });
}
void Radio::loop(Settings s) {
    const Str kind = u::get(s, "rig_type");
    const int every = std::max(200, (int)u::to_int(u::get(s, "cat_poll_ms")).value_or(500));
    const RadioDef* def = radio_by_name(u::get(s, "cat_model"));
    int misses = 0;
    auto rest = [&](int ms) { std::unique_lock<std::mutex> l(mx_); cv_.wait_for(l, std::chrono::milliseconds(ms), [&]() { return stop_ || (!todo_.empty() && !hold_); }); };
    while (!stop_) {
        if (hold_) { rest(100); continue; }
        try {
            auto r = rig();
            if (!r) {
                r = std::shared_ptr<Rig>(kind == "cat" ? make_cat_rig(s) : make_net_rig(kind, u::get(s, "rig_host"), u::get(s, "rig_port")));
                if (!r) throw CatError("Unknown interface " + kind);
                auto c = std::make_shared<RigCommands>(kind == "cat" && def ? def->name : Str(), r->kind(), 100);
                std::lock_guard<std::mutex> g(mx_);
                rig_ = r;
                cmds_ = c;
            }
            decltype(todo_) todo;
            { std::lock_guard<std::mutex> g(mx_); todo.swap(todo_); }
            Str refused;
            for (auto& f : todo) try { f(*r); } catch (CatError& e) { refused = e.what(); }
            const RigReading x = r->read();
            misses = 0;
            std::lock_guard<std::mutex> g(mx_);
            st_.connected = true;
            st_.mhz = x.mhz;
            st_.mode = x.mode;
            if (!refused.empty() || !todo.empty()) st_.error = refused;
        } catch (std::exception& e) {
            if (++misses >= 3 || !rig()) {
                std::lock_guard<std::mutex> g(mx_);
                if (rig_) rig_->close();
                rig_ = nullptr;
                st_.connected = false;
                st_.error = e.what();
            }
            if (!rig()) { rest(3000); continue; }
        }
        rest(every);
    }
}
bool Radio::line(const Str& port, bool rts, bool on) {
    if (!port.empty()) {
        std::lock_guard<std::mutex> g(mx_);
        auto it = lines_.find(port);
        return it != lines_.end() && it->second->line(rts, on);
    }
    auto r = std::dynamic_pointer_cast<SerialRig>(rig());
    return r && r->line(rts, on);
}
bool Radio::key(bool space) { return line(fsk_port_, fsk_rts_, space != fsk_invert_); }
void Radio::ptt(bool on, bool sound) {
    if (ptt_ == "none") return;
    if (ptt_ == "rts" || ptt_ == "dtr") {
        if (!line(ptt_port_, ptt_ == "rts", on)) throw CatError("The " + u::upper(ptt_) + " line could not be set" + (ptt_port_.empty() ? Str() : " on " + ptt_port_) + ". Look at Settings > Keying");
        return;
    }
    auto r = rig();
    std::shared_ptr<RigCommands> c;
    { std::lock_guard<std::mutex> g(mx_); c = cmds_; }
    if (!r || !c) throw CatError("The radio is not connected");
    if (sound) c->send_sound(*r, on);
    else c->ptt(*r, on);
}
static bool from_usb(const Str& in) { return u::contains(in, "USB") || u::contains(in, "M/U") || u::contains(in, "MUA"); }
void Radio::sound_begins(const Str& out) {
    auto r = rig();
    std::shared_ptr<RigCommands> c;
    { std::lock_guard<std::mutex> g(mx_); c = cmds_; }
    if (!r || !c) return;                                    // no radio control: the user sees to it
    const auto [mode, filter] = c->get_mode(*r);
    const bool turn = c->needs_data(mode), data = turn || u::ends(mode, "-D");
    const Str in = c->sound_input(*r, data);
    // another input is right when an interface at the radio's ACC socket is used, but never for the radio's own USB sound
    if (!in.empty() && !from_usb(in) && (in == "MIC" || in == "LAN" || in == "WLAN" || u::contains(u::lower(out), "usb audio codec")))
        throw CatError("Not sent: the radio takes its sound from " + in + (data ? ", not from USB. Choose Radio > Set the radio to take data sound from USB" : ". Press Radio to RTTY"));
    if (!turn) return;
    { std::lock_guard<std::mutex> g(mx_); back_ = mode; back_filter_ = filter; }
    c->computer_sound(*r, mode, filter, true);
}
void Radio::sound_ends() {
    Str mode;
    int filter;
    std::shared_ptr<RigCommands> c;
    { std::lock_guard<std::mutex> g(mx_); mode = back_; filter = back_filter_; c = cmds_; }
    if (mode.empty()) return;
    auto r = rig();
    if (!r || !c) throw CatError("The radio is not connected");
    c->computer_sound(*r, mode, filter, false);
    std::lock_guard<std::mutex> g(mx_);
    back_.clear();
}
void Radio::sound_from_usb(std::function<void(const Str&, bool)> done) {
    std::shared_ptr<RigCommands> c;
    { std::lock_guard<std::mutex> g(mx_); c = cmds_; }
    if (!c) { done("The radio is not connected.", true); return; }
    queue([c, done](Rig& r) {
        const Str name = c->sound_item(true);
        const RigItem* it = nullptr;
        for (auto& i : c->items) if (!name.empty() && i.name == name) it = &i;
        if (!it) { done("OpenRTTY does not know that menu item of this radio. Set it at the radio: data sound (DATA MOD) from USB.", true); return; }
        try {
            const auto was = c->read(r, *it);
            for (auto& [n, t] : it->choices) if (t == "USB") {
                RigValue v;
                v.n = n;
                v.text = t;
                c->write(r, *it, v, was);
                done("The radio now takes its sound from USB in data mode.", false);
                return;
            }
            done("This radio has no USB choice for \"" + name + "\".", true);
        } catch (std::exception& e) { done(Str("The radio did not take it: ") + e.what(), true); }
    });
}

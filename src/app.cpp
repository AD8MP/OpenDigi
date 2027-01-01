// The main window: what happens in it.
#include "app.h"
#include "backup.h"
#include "shared/bands.h"
#include <algorithm>
#include <cmath>
#include <utility>

using namespace ui;

App::App() {
    store.load();
    set_theme(store.get("color_scheme"), store.on("night"));
    create("OpenRTTY " APP_VERSION, 1240, 800, nullptr, true, false, 1230, 660);
    build_menu();
    build_ui();
}
void App::start() {
    const Settings was = store.all();
    if (store.get("psk_level").empty()) store.put({{"psk_level", std::to_string(std::max(1, store.num("level") / 2))}});   // PSK31 must stay below the ALC
    engine.psk(psk());
    middle_ = store.get("middle").empty() ? usual_middle() : store.num("middle");
    tx_middle_ = middle_;
    input_kept();                                            // before anything looks at the dials
    fill_macros();
    contest_changed();
    show_menu_state();
    refresh_log();
    theme_changed();
    tune_sound(middle_);
    on_close = [this]() {
        play_end();
        if (engine.sending()) { engine.stop_send(); engine.wait_sent(); }   // never leave the radio on the air
        try {
            store.set({{level_key(), std::to_string(std::max(1, out_dial_.value()))}, {"middle", std::to_string((int)std::lround(middle_))}, {"last_freq", u::trim(text(fld_["freq"]))}, {"tx_pwr", u::trim(text(fld_["pwr"]))},
                       {"squelch", std::to_string(sq_dial_.value())}, {"maximized", IsZoomed(hwnd) ? "1" : "0"}});
        } catch (std::exception& e) { error(this, e.what()); }
        if (store.on("backup_shutdown") && !store.get("backup_dir").empty() && !auto_backup("shutdown", false) && !ask(this, text(status_) + "\n\nExit anyway?")) return false;
        play_end();
        engine.stop_listen();
        engine.record_end();
        olb.stop();
        radio.stop();
        return true;
    };
    on_destroy = []() { PostQuitMessage(0); };
    radio.keep = [this](const Str& kept) { try { store.set("power_was", kept); } catch (std::exception& e) { error(this, e.what()); } };
    radio.power_said = [this](const Str& t, bool bad, int w) { status(t, bad); if (w) set_text(fld_["pwr"], std::to_string(w)); };
    settings_changed({});
    show(store.on("maximized") ? SW_SHOWMAXIMIZED : SW_SHOW);
    set_timer(40, [this]() { tick(); });
    set_timer(300, [this]() { slow_tick(); });
    slow_tick();
    if (store.on("backup_startup") && !store.get("backup_dir").empty()) after(1500, [this]() { auto_backup("startup", false); });
    SetFocus(fld_["call"]);
    if (!store.problem.empty()) warn(this, store.problem);
    if (store.get("station_callsign").empty()) {
        info(this, "Welcome to OpenRTTY!\n\nEnter your station first. Then choose the sound devices of your radio on the page Sound, and the radio on the page Radio.");
        open_settings(this, 0);
    }
}
void App::status(const Str& s, bool bad) {
    set_text(status_, s);
    if (bad) color(status_, ink(RGB(0xb0, 0, 0)));
    else uncolor(status_);
    status_until_ = u::mono_seconds() + 15;
}

// ---------------------------------------------------------------- settings
void App::settings_changed(const Settings& was) {
    const Settings now = store.all();
    auto changed = [&](const StrVec& keys) {
        for (auto& k : keys) if (was.empty() || u::get(was, k) != u::get(now, k)) return true;
        return false;
    };
    if (changed({"rig_type", "rig_host", "rig_port", "cat_model", "cat_port", "cat_baud", "cat_civ", "cat_stopbits", "cat_dtr", "cat_rts", "cat_poll_ms", "rig_power", "ptt", "ptt_port", "method",
                 "fsk_port", "fsk_line", "fsk_invert"})) {
        radio.stop();                                        // the radio gets its own power back
        radio.start(store.all());
        const Str p = radio.line_problem();
        if (!p.empty()) status(p, true);
    }
    if (changed({"sound_in"})) {
        in_level_.reset();
        in_tried_ = 0;
        if (!was.empty()) store.set({{"in_gain", ""}, {"in_win", ""}});   // that was for the other one
        input_kept();
    }
    if (changed({"sound_in", "sound_out", "baud", "shift", "ita2", "usos_rx"})) engine.listen(now, u::get(now, "sound_in"));
    if (changed({"olb_on", "olb_addr", "olb_port", "net_on", "net_host", "net_code", "station_callsign", "my_gridsquare"})) {
        flying_.clear();
        remote_.clear();
        Olb::Hooks h;
        h.state = [this]() { last_retry_ = 0; slow_tick(); };
        h.logged = [this](const Str& id, bool ok, const Str& why) {
            flying_.erase(id);
            Row* q = store.find(id);
            if (!q) return;
            if (ok) {
                (*q)["_state"] = "sent";
                try { store.save_contacts(); } catch (std::exception& e) { error(this, e.what()); }
                status(u::get(*q, "call") + (u::get(*q, "_to").empty() ? " was given to OpenLogBook." : " is in OpenLogBook's log " + u::get(*q, "_to") + "."));
            } else status(u::get(*q, "call") + " is kept here and waits for OpenLogBook: " + why + ".", true);
            refresh_log();
        };
        h.contest_rows = [this](const Str& log, const std::vector<Row>& rows) {
            if (log != contest_log_) return;
            remote_ = rows;
            long long top = 0;
            for (auto& r : rows) top = std::max(top, u::to_int(u::get(r, "stx")).value_or(0));
            if (number_sent_ && top >= store.num("next_nr")) store.set("next_nr", std::to_string(top + 1));
            call_typed();
            slow_tick();
        };
        h.previous = [this](const Str& call, const std::vector<Row>& rows) {
            if (u::upper(u::trim(text(fld_["call"]))) != call) return;
            std::vector<StrVec> v;
            Str name;
            for (auto& r : rows) {
                const Str m = u::get(r, "submode").empty() ? u::get(r, "mode") : u::get(r, "submode");
                v.push_back({fmt_date(u::get(r, "qso_date")), fmt_time(u::get(r, "time_on")), u::get(r, "band"), m, u::get(r, "rst_rcvd")});
                if (name.empty()) name = u::split(u::get(r, "name") + " ", ' ')[0];
            }
            prev_.set_rows(v);
            if (!name.empty() && u::trim(text(fld_["name"])).empty() && (!contest().name || contest().key.empty())) { set_text(fld_["name"], u::upper(name)); filled_["name"] = u::upper(name); }
        };
        olb.start(now, h);
        if (!contest_log_.empty()) olb.watch_contest(contest_log_);
    }
    if (changed({"lookup_on", "book_on", "olb_dir"})) {
        if (!was.empty()) book_next_ = 0;
        if (!store.on("lookup_on") || !store.on("book_on")) book.stop();
    }
    if (changed({"lookup_on", "olb_dir", "qrz_user", "qrz_pass", "hamqth_user", "hamqth_pass"})) {
        lookup.configure(now);
        last_call_.clear();
        if (!was.empty()) call_typed();
    }
    if (changed({"op_mode"})) { engine.psk(psk()); fill_macros(); show_mode(); }
    if (changed({"shift", "reverse", "side_rule", "psk_side", "op_mode"})) tune_sound(middle_);
    if (changed({"contest_id", "contest_exchange", "my_state", "my_name", "my_zone", "next_nr"})) contest_changed();
    receive_options();
    show_menu_state();
    show_dials();
}
void App::set_option(const Str& key, const Str& value) {
    const Settings was = store.all();
    store.set(key, value);
    if (key == "tx_lock") tx_middle_ = middle_;
    settings_changed(was);
}
void App::contest_changed() {
    const Contest& c = contest();
    contest_log_ = c.olb.empty() ? Str() : contest_log(c, u::to_epoch(u::utc_now()));
    remote_.clear();
    olb.watch_contest(store.on("net_on") ? contest_log_ : Str());
    const bool any = c.key.empty();
    auto on = [&](const Str& k, bool x) { enable(fld_[k], x); if (!x) set_text(fld_[k], ""); };
    number_sent_ = c.sends == Contest::NR || (c.sends == Contest::QTH_OR_NR && u::is_digits(exchange()));
    on("stx", number_sent_);
    on("srx", c.nr);
    on("qth", any || c.qth);
    on("zone", any || c.zone);
    on("exch", any || c.text);
    fill_macros();
    show_menu_state();
    clear_form();
    slow_tick();
}

// ---------------------------------------------------------------- RTTY or PSK31
bool App::psk() const { return store.get("op_mode") == "PSK31"; }
Str App::method() const { return psk() ? Str("afsk") : store.get("method"); }   // PSK31 is always sound
Str App::level_key() const { return psk() ? "psk_level" : "level"; }           // PSK31 needs less level, so each keeps its own
Str App::bank_key() const { return psk() ? "bank_psk" : "bank"; }
double App::half() const { return psk() ? 0 : store.num("shift") / 2.0; }
double App::usual_middle() const { return psk() ? 1500 : 2125 + store.num("shift") / 2.0; }
Settings App::tx_settings() const {
    Settings s = store.all();
    s["method"] = method();
    s["level"] = store.get(level_key());
    return s;
}
// the names radios have for LSB and USB with data, as in OpenLogBook's Voice Key. Each has its other side at the same place
static const StrVec LSBS = {"LSB-D", "LSB-D1", "DATA-L", "DATA-LSB", "PKT-L", "PKTLSB", "PSK-L", "DIGL", "D-LSB", "LSB-DATA", "LSB"},
                    USBS = {"USB-D", "USB-D1", "DATA-U", "DATA-USB", "PKT-U", "PKTUSB", "PSK-U", "DIGU", "D-USB", "USB-DATA", "USB"};
void App::set_op_mode(bool to_psk, double hz, bool by_hand) {
    if (by_hand) { hold_until_ = u::mono_seconds() + 120; before_.moved = false; }
    if (to_psk == psk()) { if (hz) tune_sound(hz); return; }
    if (!off_air()) { status("The radio is transmitting.", true); return; }
    store.set("op_mode", to_psk ? "PSK31" : "RTTY");
    engine.psk(to_psk);
    word_.clear();
    if (!lines_ && GetWindowTextLengthW(rx_)) { add_text("\r\n", theme.text); lines_ = 1; }
    tx_middle_ = hz ? hz : middle_;                          // also with Lock TX: the old place was for the other mode
    tune_sound(hz ? hz : middle_);
    if (!hz) if (const double f = engine.find(middle_, store.num("shift"), 60)) tune_sound(f);   // the cursor stays, or goes to the signal right there
    if (!by_hand) engine.replay();
    side_own_ = false;                                       // the new mode has its usual sideband, by hand or by itself
    const Str went = follow();
    tx_middle_ = middle_;
    fill_macros();
    show_mode();
    show_dials();
    show_menu_state();
    call_typed();
    status(Str(by_hand ? "" : "Heard " + Str(to_psk ? "PSK31" : "RTTY") + " at " + u::fmt("%.0f Hz. ", middle_)) + (to_psk ? "OpenRTTY now receives and sends PSK31." : "OpenRTTY now receives and sends RTTY.") +
           (!went.empty() ? " The radio goes to " + went + "." : !before_.on && rig_.connected && !fsk_mode(rig_.mode) && !sound_mode(rig_.mode) ? " The radio is in " + rig_.mode + ": press Radio to " + (to_psk ? "PSK31." : "RTTY.") : Str()));
}
// RTTY is sent in LSB and PSK31 in USB (or as Settings > Sound says), with data mode or without as before. The dial moves with it, so that
// the station under the cursor stays there: 1500 Hz below the dial in LSB is 1500 Hz above a dial that is 3000 Hz lower in USB
Str App::follow() {
    if (!rig_.connected || before_.on || engine.sending()) return "";   // a recording does not move the radio
    if (u::mono_seconds() - moved_.at < 3) { rig_.mode = moved_.mode; rig_.mhz = moved_.mhz; }
    if (!fsk_mode(rig_.mode) && !sound_mode(rig_.mode)) return "";      // CW, FM and so on: only with the button for it
    const bool was_fsk = fsk_mode(rig_.mode), fsk = method() == "fsk";
    Str to;
    if (fsk || was_fsk) {
        static const StrVec F = {"RTTY", "FSK", "RTTY-L"};
        if (fsk && was_fsk) return "";
        for (auto& want : fsk ? F : side() == "USB" ? USBS : LSBS)
            for (auto& m : radio.modes()) if (to.empty() && u::upper(m) == want) to = m;
    } else to = same_mode(side());
    if (!to.empty()) move_to(to);                                       // otherwise it is there
    return to;
}
void App::move_to(const Str& to) {
    const bool was_fsk = fsk_mode(rig_.mode);
    const double here = rig_.mhz + (mode_inverts(rig_.mode) ? 1 : -1) * (middle_ - (was_fsk ? 2125 : 0)) / 1e6;
    double dial = here - (mode_inverts(to) ? 1 : -1) * middle_ / 1e6;
    if (!was_fsk && !sound_mode(rig_.mode)) dial = rig_.mhz;            // from CW, FM: nothing to keep
    if (fsk_mode(to)) {                                                 // the radio makes the tones: its dial is the mark, and its place in the sound is fixed
        const bool rev = store.on("reverse");
        dial = here + (rev ? -1 : 1) * half() / 1e6;
        tune_sound(2125 + (mode_inverts(to) != rev ? -half() : half()));
    }
    dial = std::round(dial * 1e6) / 1e6;
    radio.set_mode(to);
    radio.set_freq(dial);                                               // after the mode: some radios move it then
    moved_ = {u::mono_seconds(), to, dial};
}
void App::next_side() {
    if (!rig_.connected) { status("The radio is not connected.", true); return; }
    if (!off_air()) { status("The radio is transmitting.", true); return; }
    if (before_.on) { status("A recording is played. Stop it first: the square beside the red dot.", true); return; }
    if (u::mono_seconds() - moved_.at < 3) { rig_.mode = moved_.mode; rig_.mhz = moved_.mhz; }
    StrVec have;                                                        // as this radio calls them
    for (auto* l : {&LSBS, &USBS}) {
        const auto modes = radio.modes();
        auto named = [&](const Str& n) { for (auto& m : modes) if (u::upper(m) == n) return m; return Str(); };
        if (const Str m = named(l->back()); !m.empty()) have.push_back(m);
        for (size_t i = 0; i + 1 < l->size(); i++) if (const Str m = named((*l)[i]); !m.empty()) { have.push_back(m); break; }
    }
    if (have.empty()) { status("The radio offers neither LSB nor USB.", true); return; }
    const auto at = std::find(have.begin(), have.end(), rig_.mode);
    const Str to = at == have.end() || at + 1 == have.end() ? have.front() : *(at + 1);
    side_own_ = true;
    move_to(to);
    set_text(side_btn_, to);
    status("The radio goes to " + to + ". It stays there until OpenRTTY changes between RTTY and PSK31, or you press Radio to " + Str(psk() ? "PSK31." : "RTTY."));
}
static u::DT local_of(int64_t t) {
    const u::DT d = u::from_epoch(t);
    SYSTEMTIME a{}, b{};
    a.wYear = (WORD)d.year; a.wMonth = (WORD)d.mon; a.wDay = (WORD)d.day; a.wHour = (WORD)d.hour; a.wMinute = (WORD)d.min; a.wSecond = (WORD)d.sec;
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &a, &b)) return d;
    return {b.wYear, b.wMonth, b.wDay, b.wHour, b.wMinute, b.wSecond};
}
void App::change_zone() {
    const bool local = store.get("time_zone") != "LOCAL";
    store.set("time_zone", local ? "LOCAL" : "UTC");
    set_text(zone_btn_, local ? "Local" : "UTC");
    slow_tick();
    status(local ? "The clock and new messages show the time of this computer. The log stays in UTC." : "The clock and new messages show UTC, as the log does.");
}
void App::show_mode() {
    const Str m = psk() ? "PSK31" : "RTTY";
    set_text(mode_btn_, m);
    set_text(zone_btn_, store.get("time_zone") == "LOCAL" ? "Local" : "UTC");
    set_text(rig_btn_, "Radio to " + m);
    enable(rev_, !psk());
}
// Only when nothing of yours is going on: no contact, no contest, nothing typed, and not soon after you sent or chose something yourself
bool App::may_switch() {
    return store.on("auto_mode") && contest().key.empty() && off_air() && u::mono_seconds() > hold_until_ && u::trim(text(fld_["call"])).empty() && GetWindowTextLengthW(txbox_) == 0;
}
void App::clicked_band(double hz) {
    hold_until_ = std::max(hold_until_, u::mono_seconds() + 30);
    before_.moved = false;
    if (store.on("auto_mode") && off_air()) if (const auto o = engine.what(hz); o.hz && o.psk != psk()) { set_op_mode(o.psk, o.hz, false); return; }
    const double f = engine.find(hz, store.num("shift"), psk() ? 40 : 70);
    tune_sound(f ? f : hz);
}

// ---------------------------------------------------------------- recording
Str App::record_folder() { return u::path_join(u::data_dir(), "recordings"); }
void App::toggle_record() {
    if (engine.recording()) {
        const Str p = engine.record_end();
        status(u::fmt("Recorded %d:%02d: ", (int)engine.recorded() / 60, (int)engine.recorded() % 60) + p);
        show_record();
        return;
    }
    const double f = dial_mhz();
    const Str mode = rig_.connected ? rig_.mode : "", name = "OpenRTTY_" + u::utc_str("%Y%m%d_%H%M%S") + "Z" + (f > 0 ? u::fmt("_%.6fMHz", f) : Str()) + ".wav";
    try {
        if (!engine.listen_problem().empty()) throw std::runtime_error("There is no sound to record. " + engine.listen_problem());
        if (!u::make_dirs(record_folder())) throw std::runtime_error("The folder cannot be made: " + record_folder());
        engine.record(u::path_join(record_folder(), name), "OpenRTTY recording" + (f > 0 ? u::fmt("  %.6f MHz ", f) + mode : Str()) + u::utc_str("  RX %Y-%m-%d %H:%M:%S UTC"));
        status("Recording the sound of the radio: " + name);
    } catch (std::exception& e) { status(e.what(), true); }
    show_record();
}
void App::show_record() {
    const int s = (int)engine.recorded();
    const int p = (int)player_.seconds();
    const bool rec = engine.recording(), play = player_.playing();
    set_text(rec_btn_, rec ? u::fmt("%d:%02d", s / 60, s % 60) : Str("Record"));
    set_text(play_btn_, play ? u::fmt("%d:%02d", p / 60, p % 60) : Str("Play Back"));
}
// The buttons have a symbol: a red dot to record, an arrow to play, a square to stop, and beside the square how long it has been going
bool App::draw_symbol(DRAWITEMSTRUCT* d) {
    using namespace Gdiplus;
    if (d->CtlType != ODT_BUTTON || (d->hwndItem != rec_btn_ && d->hwndItem != play_btn_)) return false;
    const bool rec = d->hwndItem == rec_btn_, busy = rec ? engine.recording() : player_.playing(), down = d->itemState & ODS_SELECTED, focus = d->itemState & ODS_FOCUS;
    const RECT& r = d->rcItem;
    auto c = [](COLORREF x) { return Color(255, GetRValue(x), GetGValue(x), GetBValue(x)); };
    const COLORREF ink_now = down ? RGB(255, 255, 255) : theme.text;
    {
        Graphics g(d->hDC);
        g.Clear(c(theme.bg));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        const REAL w = (REAL)(r.right - r.left), h = (REAL)(r.bottom - r.top), k = (REAL)S(3) * 2;
        GraphicsPath p;
        p.AddArc(0.5f, 0.5f, k, k, 180, 90);
        p.AddArc(w - 1.5f - k, 0.5f, k, k, 270, 90);
        p.AddArc(w - 1.5f - k, h - 1.5f - k, k, k, 0, 90);
        p.AddArc(0.5f, h - 1.5f - k, k, k, 90, 90);
        p.CloseFigure();
        SolidBrush face(c(down ? theme.dark : theme.btn));
        g.FillPath(&face, &p);
        Pen rim(c(focus ? theme.acc : ink(RGB(0x8c, 0x8c, 0x8c))), focus ? 2.0f : 1.0f);
        g.DrawPath(&rim, &p);
        const REAL z = (REAL)S(12), x = busy ? (REAL)S(8) : (w - z) / 2, y = (h - z) / 2;
        SolidBrush red(c(down ? ink_now : RGB(0xd8, 0x2c, 0x24))), green(c(down ? ink_now : theme.night ? RGB(0x5c, 0xc8, 0x6c) : RGB(0x1f, 0x86, 0x36))), plain(c(rec && !down ? RGB(0xd8, 0x2c, 0x24) : ink_now));
        if (busy) g.FillRectangle(&plain, x, y + S(1), z - S(2), z - S(2));
        else if (rec) g.FillEllipse(&red, x, y, z, z);
        else { const PointF t[3] = {{x + S(1), y - S(1)}, {x + S(1), y + z + S(1)}, {x + z + S(1), y + z / 2}}; g.FillPolygon(&green, t, 3); }
    }
    if (busy) {
        RECT t = r;
        t.left += S(8) + S(12);
        SetBkMode(d->hDC, TRANSPARENT);
        SetTextColor(d->hDC, ink_now);
        const HGDIOBJ was = SelectObject(d->hDC, f_normal);
        DrawTextW(d->hDC, u::W(text(d->hwndItem)).c_str(), -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(d->hDC, was);
    }
    return true;
}

// ---------------------------------------------------------------- playing back
void App::play_back() {
    if (before_.on) { play_end(); return; }
    Str last;
    int64_t when = 0;
    for (auto& n : u::list_dir(record_folder(), "*.wav")) {
        const Str p = u::path_join(record_folder(), n);
        if (engine.recording() && p == engine.record_path()) continue;   // that one is not finished
        if (const int64_t t = u::file_mtime(p); t >= when) { when = t; last = p; }
    }
    if (last.empty()) { status("There is no recording yet. Press the red dot to make one, or right-click the arrow to choose a file.", true); return; }
    play_file(last);
}
void App::choose_recording() {
    u::make_dirs(record_folder());
    const Str p = open_file(this, "Play back a recording", "Recordings (WAV)|*.wav|All files|*.*", record_folder());
    if (!p.empty()) play_file(p);
}
void App::play_file(const Str& path) {
    if (!off_air()) { status("Not while the radio transmits.", true); return; }
    try {
        show_speaker();
        if (before_.on) play_end();
        player_.feed = [this](const int16_t* p, size_t n) { engine.feed(p, n); };
        engine.play(true);
        try { player_.start(path, store.get("sound_in"), store.get("sound_out")); } catch (...) { engine.play(false); throw; }
        before_ = {true, psk(), false, middle_};
        played_heard_ = played_look_ = u::mono_seconds();
        hold_until_ = 0;
        fresh_ = true;
        drop_until_ = u::mono_seconds() + 0.3;               // the last letters of the radio
        tune_sound(middle_);                                 // the recording may be of the other sideband
        received('\n', false);
        add_text("--- " + u::basename(path) + " ---\r\n", ink(RGB(0x70, 0x70, 0x70)));
        lines_ = 1;
        const int s = (int)player_.length();
        status(u::fmt("Playing back on the speakers, %d:%02d: ", s / 60, s % 60) + u::basename(path));
    } catch (std::exception& e) { status(e.what(), true); }
    show_record();
}

void App::play_end() {
    if (!before_.on) return;
    player_.stop();
    engine.play(false);
    const Before b = before_;
    before_ = {};
    fresh_ = true;
    drop_until_ = u::mono_seconds() + 0.7;                   // letters of the recording that are still on their way
    if (b.moved && off_air()) {                              // back to where you listened, unless you chose another place meanwhile
        set_op_mode(b.psk, b.middle, true);
        hold_until_ = 0;
    } else {
        tune_sound(middle_);
        if (psk() != b.psk) follow();                        // you chose the other mode meanwhile
    }
    received('\n', false);
    add_text("--- end of the recording ---\r\n", ink(RGB(0x70, 0x70, 0x70)));
    lines_ = 1;
    status("The recording has ended. OpenRTTY hears the radio again.");
    show_record();
}
// While a recording plays nobody knows yet where its signals are: OpenRTTY goes to them by itself
void App::play_look() {
    const double now = u::mono_seconds();
    if (engine.receiving()) played_heard_ = now;
    if (now - played_heard_ < 3 || now - played_look_ < 1.5 || now < hold_until_) return;
    played_look_ = now;
    const double f = engine.find_sure(middle_);
    if (!f || std::abs(f - middle_) < 8) return;
    before_.moved = true;
    tune_sound(f);
    engine.replay();
    played_heard_ = now;
}

// ---------------------------------------------------------------- backups
bool App::auto_backup(const Str& reason, bool notify) {
    if (store.get("backup_dir").empty()) {
        if (notify) { info(this, "Choose a backup folder first."); open_settings(this, 6); }
        return true;
    }
    try {
        const Str f = make_backup(store, reason);
        store.set("last_backup", u::utc_str("%Y-%m-%d %H:%M UTC") + " (" + reason + ")");
        status("Backup written: " + f);
        if (notify) info(this, "Backup written:\n" + f + (store.on("backup_adif") ? "\nand the log as an ADIF file beside it." : ""));
        return true;
    } catch (std::exception& e) {
        status(Str("The backup failed. ") + e.what(), true);
        if (notify) error(this, Str("The backup failed.\n") + e.what());
        return false;
    }
}
void App::backup_as() {
    const Str p = save_file(this, "Save a backup copy", "OpenRTTY backup|*.backup|All files|*.*", "backup", backup_name(store, "copy"), store.get("backup_dir"));
    if (p.empty()) return;
    try { write_backup(store, p); status("Backup written: " + p); } catch (std::exception& e) { error(this, e.what()); }
}
void App::restore_backup() {
    if (!off_air()) { status("Stop sending first (Esc).", true); return; }
    const Str p = open_file(this, "Restore from a backup", "OpenRTTY backup|*.backup|All files|*.*", store.get("backup_dir").empty() ? u::data_dir() : store.get("backup_dir"));
    if (p.empty()) return;
    try {
        const Backup b = read_backup(p);
        bool contacts = false, settings = false;
        if (!ask_restore(this, p, b, contacts, settings)) return;
        const Str kept = undo_file(store);
        const Settings was = store.all();
        put_back(store, b, contacts, settings);
        if (settings) {
            set_theme(store.get("color_scheme"), store.on("night"));
            engine.psk(psk());
            settings_changed(was);
            tune_sound(store.get("middle").empty() ? usual_middle() : store.num("middle"));
            show_mode();
            fill_macros();
            contest_changed();
            show_dials();
        }
        show_menu_state();
        refresh_log();
        call_typed();
        info(this, Str(contacts && settings ? "The log and the settings are" : contacts ? "The log is" : "The settings are") + " back as in the backup.\n\nWhat there was before is in\n" + kept);
    } catch (std::exception& e) { error(this, e.what()); }
}

// ---------------------------------------------------------------- tones
bool App::inverted() { return mode_inverts(before_.on && !player_.side().empty() ? player_.side() : rig_.connected && !rig_.mode.empty() ? rig_.mode : side()) != store.on("reverse"); }
Tones App::tones(double middle) {
    const double half = this->half();
    return inverted() ? Tones{middle + half, middle - half} : Tones{middle - half, middle + half};
}
void App::tune_sound(double middle) {
    const double half = this->half();
    if (std::abs(middle - middle_) > 50) fresh_ = true;      // another station
    middle_ = std::clamp(middle, 300 + half, 3300 - half);
    was_inverted_ = inverted();
    engine.tune(tones(middle_));
    fall_.redraw();
}
void App::find_signal(double about, double reach) {
    const double f = engine.find(about, store.num("shift"), reach);
    if (f) { tune_sound(f); status(u::fmt("Listening to the signal at %.0f Hz.", f)); }
    else if (const auto o = engine.find_other(about, reach); o.hz && store.on("auto_mode") && off_air()) set_op_mode(o.psk, o.hz, false);
    else status(psk() ? "No PSK31 signal is found in what the radio hears now." : "No RTTY signal is found in what the radio hears now.");
}
// The frequency that is shown and set is the one on the radio's dial. Contacts are logged with that of the mark
double App::dial_mhz() { return rig_.connected ? rig_.mhz : u::to_double(text(fld_["freq"])).value_or(0); }
double App::mark_mhz() {
    if (!rig_.connected) {                                   // Freq is what the dial shows, in the mode it should be in
        const double dial = dial_mhz();
        return dial <= 0 || method() == "fsk" ? dial : dial + (side() == "USB" ? 1 : -1) * engine.heard_tones().mark / 1e6;
    }
    const double mark = engine.heard_tones().mark, sign = mode_inverts(rig_.mode) ? 1 : -1;
    if (fsk_mode(rig_.mode)) return rig_.mhz + sign * (mark - 2125) / 1e6;   // the radio shows the mark
    if (sound_mode(rig_.mode)) return rig_.mhz + sign * mark / 1e6;
    return rig_.mhz;
}
Str App::side() { return psk() ? store.get("psk_side") == "LSB" ? "LSB" : "USB" : store.get("side_rule") == "USB" ? "USB" : "LSB"; }   // "BAND", which 1.5.2 had, is LSB
Str App::same_mode(const Str& s) {
    const StrVec &from = s == "USB" ? LSBS : USBS, &to = s == "USB" ? USBS : LSBS;
    for (size_t i = 0; i < from.size(); i++)
        if (from[i] == u::upper(rig_.mode)) for (auto& m : radio.modes()) if (u::upper(m) == to[i]) return m;
    return "";
}
void App::tune_radio(double dial, bool preset) {
    if (!rig_.connected) { set_text(fld_["freq"], mhz_text(dial)); status("The radio is not connected: only the Freq box was changed."); return; }
    if (engine.sending()) { status("The radio is transmitting.", true); return; }
    radio.set_freq(dial);
    // the sideband for sound. One chosen on the radio stays as long as the band does
    if (method() == "fsk" || (!preset && (side_own_ || freq_to_band(dial) == freq_to_band(rig_.mhz)))) return;
    const Str m = same_mode(side());
    if (m.empty()) return;                                   // it is on that side, or in CW, FM ...
    radio.set_mode(m);
    radio.set_freq(dial);                                    // some radios move it with the mode
}
void App::net_radio() {
    if (!rig_.connected) { status("The radio is not connected.", true); return; }
    if (!fsk_mode(rig_.mode) && !sound_mode(rig_.mode)) { status("Press Radio to " + Str(psk() ? "PSK31" : "RTTY") + " first: the radio is in " + rig_.mode + ".", true); return; }
    const double at = mark_mhz();
    // with FSK the mark is at 2125 Hz in either case. With sound the pair of tones has its lower one there
    const bool up = fsk_mode(rig_.mode) && inverted();
    tune_sound(up && !psk() ? 2125 - half() : usual_middle());
    const double t = engine.heard_tones().mark, sign = mode_inverts(rig_.mode) ? 1 : -1;
    if (engine.sending()) { status("The radio is transmitting.", true); return; }
    radio.set_freq(at - sign * (fsk_mode(rig_.mode) ? t - 2125 : t) / 1e6);   // the signal stays, so the dial moves
}
void App::radio_mode() {
    if (!rig_.connected) { status("The radio is not connected.", true); return; }
    if (engine.sending()) { status("The radio is transmitting.", true); return; }
    side_own_ = false;
    const bool fsk = method() == "fsk";
    static const StrVec F = {"RTTY", "FSK", "RTTY-L"};
    const Str way = side();
    for (auto& want : fsk ? F : way == "USB" ? USBS : LSBS)
        for (auto& m : radio.modes()) if (u::upper(m) == want) {
            if (rig_.mode == m) { status("The radio is in " + m + "."); return; }
            // the dial stays where it is. LSB and LSB-D sound the same, so a station that is heard stays too; otherwise the usual tones
            const double dial = rig_.mhz, half = this->half();
            const bool alike = !fsk && sound_mode(rig_.mode) && !fsk_mode(rig_.mode) && mode_inverts(m) == mode_inverts(rig_.mode);
            radio.set_mode(m);
            radio.set_freq(dial);                            // some radios move it with the mode
            if (!alike && psk()) tune_sound(1500);
            else if (!alike) tune_sound(2125 + (fsk && mode_inverts(m) != store.on("reverse") ? -half : half));
            status("The radio is set to " + m + ".");
            return;
        }
    radio.set_mode(fsk ? "RTTY" : way);
}
void App::sideband(const Str& s) {
    if (engine.sending()) { status("The radio is transmitting.", true); return; }
    set_option(psk() ? "psk_side" : "side_rule", s);
    if (method() == "fsk") status("FSK uses the radio's RTTY mode. The sideband is for sound: Settings > Keying.");
    else if (rig_.connected) radio_mode();
}

// ---------------------------------------------------------------- what comes in
void App::tick() {
    const bool sending = engine.sending();
    const auto heard = engine.take_text();
    if (!heard.empty() || (engine.receiving() && engine.level() > 0.003)) {   // a pause of 2 seconds ends a message; without any sound
                                                             // the decoder keeps what it knew of the last letters
        const double now = u::mono_seconds();
        if (now - heard_at_ > 2) fresh_ = true;
        heard_at_ = now;
    }
    for (auto& h : heard) if (u::mono_seconds() > drop_until_) received(h.c == '\r' && psk() ? '\n' : h.c, false);   // some PSK31 programs send only that
    if (const auto o = engine.other(); o && o->psk != psk() && may_switch()) { before_.moved = before_.on; set_op_mode(o->psk, o->hz, false); }
    for (char c : engine.take_sent()) received(c, true);
    if (was_sending_ && !sending) {
        if (word_.size()) word_.clear();
        const Str p = engine.send_problem();
        if (!p.empty()) status(p, true);
        else status("Receiving.");
        engine.send_note();
        tx_problem = p;
        if (message_ && typing_) {                           // it was broken off
            const Str t = text(txbox_);
            clear_typed();
            if (!p.empty()) { put_message("\n" + t); unsent_ = text(txbox_); }
        }
        typing_ = ending_ = tuning_ = message_ = false;
        own_fresh_ = true;
        set_text(tx_btn_, "Transmit (Ctrl+T)");
        if (!lines_ && GetWindowTextLengthW(rx_)) { add_text("\r\n", theme.text); lines_ = 1; }
    }
    if (sending) hold_until_ = std::max(hold_until_, u::mono_seconds() + 60);   // an answer may come
    if (sending) { const Str n = engine.send_note(); if (!n.empty()) { status(n, engine.note_bad()); tx_note = n; } }
    if (sending != was_sending_) { was_sending_ = sending; last_status_ = 0; slow_tick(); }
    if (again_ && !sending) { again_ = false; send_message(); }
    if (tuning_ && u::mono_seconds() > tune_until_) stop_sending();
    if (typing_) feed_typed();
    auto rows = engine.take_rows();
    if (!rows.empty()) {
        for (auto& r : rows) {
            std::vector<float> s(r.begin() + 110, r.begin() + 1100);
            std::nth_element(s.begin(), s.begin() + s.size() / 2, s.end());
            noise_db_ += (std::max(-105.0f, s[s.size() / 2]) + 3 - noise_db_) * (noise_db_ == -90 ? 1 : 0.05);
            pic_.push_front(std::move(r));
        }
        while (pic_.size() > 90) pic_.pop_back();
        cross_pts_ = engine.cross();
        fall_.redraw();
        cross_box_.redraw();
        meter_.redraw();
    }
}
Str App::stamp_text(int64_t t, char zone) const {
    const Stamp* s = &STAMPS[std::size(STAMPS) - 1];
    for (auto& x : STAMPS) if (store.get("stamp") == x.key) s = &x;
    return u::strftime_dt(zone == 'L' ? local_of(t) : u::from_epoch(t), s->form) + (zone ? Str(1, zone) : Str());
}
void App::put_stamp(bool own) {
    const char zone = store.get("time_zone") == "LOCAL" ? 'L' : 'Z';
    const int s = (int)player_.seconds();                    // a recording: when it was on the air
    const COLORREF gray = ink(RGB(0x70, 0x70, 0x70));
    add_text("[" + (!before_.on ? stamp_text(u::to_epoch(u::utc_now()), zone) : !player_.made() ? u::fmt("%d:%02d of the recording", s / 60, s % 60) :
                    stamp_text(player_.made() + s, player_.made_utc() ? zone : 0)), gray);   // without a letter: the clock of the radio, whatever that was
    if (store.on("stamp_hz") && !(own && method() == "fsk")) {   // FSK has no sound
        const Str hz = u::fmt("%.0f Hz", (own && store.on("tx_lock") ? tones(tx_middle_) : engine.heard_tones()).mark);
        add_text(" " + hz, gray);
        color_last(hz.size(), ink(RGB(0x1f, 0x5f, 0xae)), false);   // to click
    }
    add_text("] ", gray);
}
void App::go_back(double hz) {                               // of the mark in RTTY, as it is shown above the text
    if (!off_air()) { status("The radio is transmitting.", true); return; }
    hold_until_ = std::max(hold_until_, u::mono_seconds() + 30);
    before_.moved = false;
    tune_sound(hz + (inverted() ? -half() : half()));
    status(u::fmt("The cursor is back at %.0f Hz.", hz));
}
void App::received(char c, bool own) {
    if (c != '\n' && (c < ' ' || c == 127)) { if (c == '\b' && !lines_ && letters_ && psk() && !own) { rub_out(); letters_--; } return; }
    const COLORREF col = own ? ink(RGB(0xb2, 0x3b, 0x3b)) : theme.text;
    const bool part = (c >= 'A' && c <= 'Z') || (psk() && c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/';
    if (!part && !own) word_done();
    if (c == '\n') {
        if (!lines_ && GetWindowTextLengthW(rx_)) { add_text("\r\n", col); lines_ = 1; }   // no empty lines: most messages begin and end with a new line
        word_.clear();
        return;
    }
    if (c == ' ' && (lines_ || !GetWindowTextLengthW(rx_))) return;   // a line of spaces would look empty
    if (own) {
        fresh_ = true;                                       // what comes after it is an answer
        if (own_fresh_) {
            if (c == ' ') return;
            if (!lines_ && GetWindowTextLengthW(rx_)) add_text("\r\n", col);
            put_stamp(true);
            own_fresh_ = false;
        }
    } else if (fresh_) {
        if (c == ' ') return;
        word_done();
        if (!lines_ && GetWindowTextLengthW(rx_)) add_text("\r\n", col);
        put_stamp(false);
        fresh_ = false;
        letters_ = 0;
    }
    if (lines_) letters_ = 0;
    letters_++;
    lines_ = 0;
    add_text(Str(1, c), col);
    if (part && !own) word_ += c;
    if (word_.size() > 20) word_.clear();
}
void App::rub_out() {                                        // PSK31 has a backspace: the other operator took a letter back
    CHARRANGE was, r;
    SendMessageW(rx_, EM_EXGETSEL, 0, (LPARAM)&was);
    GETTEXTLENGTHEX q{GTL_NUMCHARS | GTL_PRECISE, 1200};
    r.cpMax = (LONG)SendMessageW(rx_, EM_GETTEXTLENGTHEX, (WPARAM)&q, 0);
    r.cpMin = std::max(0L, r.cpMax - 1);
    SendMessageW(rx_, EM_EXSETSEL, 0, (LPARAM)&r);
    SendMessageW(rx_, EM_REPLACESEL, FALSE, (LPARAM)L"");
    if (was.cpMin != was.cpMax) SendMessageW(rx_, EM_EXSETSEL, 0, (LPARAM)&was);
    if (!word_.empty()) word_.pop_back();
}
void App::clear_text() {
    set_text(rx_, "");
    word_.clear();
    lines_ = 0;
    fresh_ = true;
    status("The text is cleared.");
}
void App::copy_text() {
    const Str t = u::replace_all(u::replace_all(u::replace_all(text(rx_), "\r\n", "\n"), "\r", "\n"), "\n", "\r\n");
    if (u::trim(t).empty()) { status("There is no text to copy yet."); return; }
    const std::wstring w = u::W(t);
    HGLOBAL m = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
    if (!m) { status("The text could not be copied.", true); return; }
    memcpy(GlobalLock(m), w.c_str(), (w.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(m);
    bool open = false;
    for (int i = 0; i < 10 && !(open = OpenClipboard(hwnd)); i++) Sleep(20);   // another program may look at it just now
    bool done = false;
    if (open) { EmptyClipboard(); done = SetClipboardData(CF_UNICODETEXT, m) != nullptr; CloseClipboard(); }
    if (!done) { GlobalFree(m); status("The text could not be copied: another program holds the clipboard.", true); return; }
    status("All of the text is copied: " + u::commas((long long)std::count(t.begin(), t.end(), '\n') + (t.back() != '\n')) + " lines.");
}
void App::word_done() {   // callsigns stand out, and tell whether they were worked before
    const Str w = u::upper(std::exchange(word_, ""));
    if (!looks_like_call(w) || w == u::upper(store.get("station_callsign"))) return;
    const Str band = freq_to_band(u::fmt("%.6f", dial_mhz()));
    const bool worked = !dupe(w, band).empty();
    color_last(w.size(), ink(worked ? RGB(0x90, 0x90, 0x90) : RGB(0x1f, 0x5f, 0xae)), !worked);
}
void App::clicked_word(LPARAM at) {
    POINTL p{(short)LOWORD(at), (short)HIWORD(at)};
    const LONG i = (LONG)SendMessageW(rx_, EM_CHARFROMPOS, 0, (LPARAM)&p);
    if (i < 0) return;
    const LONG from = std::max(0L, i - 40);
    wchar_t b[100] = L"";
    TEXTRANGEW r{{from, i + 40}, b};
    const LONG n = (LONG)SendMessageW(rx_, EM_GETTEXTRANGE, 0, (LPARAM)&r);
    auto part = [](wchar_t c) { return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'/'; };
    LONG a = i - from, z = a;
    if (a >= n) return;
    for (LONG q = a; q >= 0 && b[q] != L']' && b[q] != L'\r'; q--)   // not the date and time
        if (b[q] == L'[' && b[q + 1] >= L'0' && b[q + 1] <= L'9' && wcschr(b + q, L':')) {
            const wchar_t *end = wcschr(b + q, L']'), *hz = wcsstr(b + q, L" Hz]");
            if (!end || !hz || hz > end) return;
            while (hz > b + q && hz[-1] >= L'0' && hz[-1] <= L'9') hz--;
            if (b + a >= hz) go_back(wcstod(hz, nullptr));   // the offset
            return;
        }
    if (!part(b[a])) return;
    while (a > 0 && part(b[a - 1])) a--;
    while (z < n && part(b[z])) z++;
    use_word(u::upper(u::N(std::wstring(b + a, b + z))));
}
void App::use_word(const Str& w) {   // a click on a word puts it in the box where it belongs
    const Contest& c = contest();
    if (looks_like_call(w)) {
        if (u::trim(text(fld_["call"])) != w) { clear_form(); set_text(fld_["call"], w); }
        SetFocus(c.key.empty() ? txbox_ : fld_["call"]);
        return;
    }
    const bool number = u::is_digits(w);
    if (c.text) { const Str was = u::trim(text(fld_["exch"])); set_text(fld_["exch"], was.empty() ? w : was + " " + w); return; }
    if ((w.size() == 3 && w[0] >= '3' && w[0] <= '5' && u::ends(w, "99")) || (number && w.size() == 3 && w[0] == '5' && w[2] == '9')) {
        if (!c.nr || w == "599") { if (c.rst) set_text(fld_["rst_rcvd"], w); return; }
    }
    if (number && c.zone && w.size() <= 2) { set_text(fld_["zone"], w); return; }
    if (number && c.nr) { set_text(fld_["srx"], w); return; }
    const Str place = place_as_logged(c, w);
    if (is_place(place) && (c.qth || c.key.empty())) { set_text(fld_["qth"], place); return; }
    if (w.size() >= 4 && isalpha((unsigned char)w[0]) && isalpha((unsigned char)w[1]) && isdigit((unsigned char)w[2]) && isdigit((unsigned char)w[3])) { set_text(fld_["grid"], w); return; }
    if (!number && (c.name || c.key.empty())) set_text(fld_["name"], w);
}

// ---------------------------------------------------------------- the dials
void App::show_dials() {
    const bool fsk = method() == "fsk";           // the radio makes the tones itself
    out_dial_.show(store.num(level_key()), !fsk);
    set_text(out_lbl_, "Output\n" + (fsk ? Str("FSK") : std::to_string(out_dial_.value()) + " %"));
    const double at = u::mono_seconds();
    int v = in_level_ ? in_level_->volume() : -1;
    if (v < 0 && at - in_tried_ > 4) {                       // not there yet, or plugged in again
        in_tried_ = at;
        in_level_ = std::make_unique<snd::Output>(store.get("sound_in"));
        v = in_level_->volume();
    }
    if (v >= 0 && !in_dial_.held()) {
        if (v != in_win_) input_set(v, v, true);             // moved in Windows, or by another program
        v = in_set_;
    }
    in_dial_.show(std::max(v, 0), v >= 0);
    show_squelch();
    set_text(in_lbl_, "Input\n" + (v < 0 ? Str("--") : std::to_string(in_dial_.value()) + " %"));
    show_preset();
}
// The switch with six positions keeps the three levels together, for bands or antennas or radios that need others
std::array<int, 3> App::levels() const { return {std::max(1, store.num(level_key())), in_level_ && in_win_ >= 0 ? in_set_ : -1, sq_dial_.value()}; }
std::optional<std::array<int, 3>> App::preset(int at) const {
    const StrVec v = u::split(store.get("preset" + std::to_string(at + 1)), ',');
    if (v.size() != 3) return {};
    std::array<int, 3> n{};
    for (size_t i = 0; i < 3; i++) { const auto x = u::to_int(v[i]); if (!x) return {}; n[i] = (int)std::clamp<long long>(*x, i == 1 ? -1 : 0, 100); }
    return n;
}
void App::show_preset() {
    const auto p = preset(preset_dial_.at());
    const auto now = levels();
    const bool same = p && (*p)[0] == now[0] && ((*p)[1] < 0 || (*p)[1] == now[1]) && (*p)[2] == now[2];
    set_text(preset_lbl_, Str("Preset\n") + (!p ? "empty" : same ? "in use" : "saved"));
}
static Str levels_text(const std::array<int, 3>& v) {
    return "Output " + std::to_string(v[0]) + " %, Input " + (v[1] < 0 ? Str("--") : std::to_string(v[1]) + " %") + ", Squelch " + std::to_string(v[2]) + " %";
}
void App::preset_moved(int at) {                             // only the pointer
    keep_dials({{"preset", std::to_string(at + 1)}});
    show_preset();
    const auto p = preset(at);
    status("Preset " + std::to_string(at + 1) + (p ? ": " + levels_text(*p) + ". Click to use it." : Str(" is empty. Right-click to save the three dials here.")));
}
void App::preset_chosen(int at) {
    keep_dials({{"preset", std::to_string(at + 1)}});
    if (const auto p = preset(at)) {
        output_turned(std::max(1, (*p)[0]), true);
        if ((*p)[1] >= 0) input_turned((*p)[1], true);
        sq_dial_.show((*p)[2]);
        squelch_turned(true);
        show_dials();
        status("Preset " + std::to_string(at + 1) + " is in use: " + levels_text(*p) + ".");
    } else {
        show_preset();
        status("Preset " + std::to_string(at + 1) + " is empty. Set the three dials, then right-click the preset dial to save them here.");
    }
}
void App::show_speaker() {
    set_text(spk_lbl_, "Speakers\n" + (spk_dial_.value() && !spk_told_.empty() ? Str("no sound") : std::to_string(spk_dial_.value()) + " %" + (store.on("spk_sq") ? " SQL" : "")));
    engine.speaker(spk_dial_.value() / 100.0, store.on("spk_sq"));
    player_.volume = spk_dial_.value() ? spk_dial_.value() / 100.0 : 0.5;   // at 0 the radio is silent, but who presses Play wants to hear it
}
void App::speaker_turned(int v, bool done) {
    if (done) keep_dials({{"spk_vol", std::to_string(v)}});
    if (v && !spk_told_.empty()) status(spk_told_ + ".", true);   // why it stays silent
    show_speaker();
}
void App::preset_kept(int at) {
    const auto was = preset(at);
    const auto now = levels();
    keep_dials({{"preset", std::to_string(at + 1)}, {"preset" + std::to_string(at + 1), std::to_string(now[0]) + "," + std::to_string(now[1]) + "," + std::to_string(now[2])}});
    show_preset();
    status("Saved as preset " + std::to_string(at + 1) + ": " + levels_text(now) + "." + (was && *was != now ? " Before: " + levels_text(*was) + "." : Str()));
}
void App::output_turned(int v, bool done) {
    engine.send_level(v);                                    // at once, also on the air
    set_text(out_lbl_, "Output\n" + std::to_string(v) + " %");
    if (done) keep_dials({{level_key(), std::to_string(std::max(1, v))}});
}
void App::keep_dials(const Settings& v) {
    store.put(v);
    dial_fails_ = 0;
    save_dials(1000);
}
void App::save_dials(int ms) {
    if (dial_save_) kill_timer(dial_save_);
    dial_save_ = after(ms, [this]() {
        dial_save_ = 0;
        if (out_dial_.held() || in_dial_.held() || sq_dial_.held()) { save_dials(1000); return; }
        try { store.save(0); }
        catch (std::exception& e) {                          // the dials work all the same: tried again after 1, 2, 4, 8 and 16 s, and only then told
            if (++dial_fails_ > 5) error(this, e.what());
            else save_dials(500 << dial_fails_);
        }
    });
}
void App::receive_options() { engine.options(store.on("afc"), 0.45 + 0.4 * sq_dial_.value() / 100.0, store.on("squelch_auto")); }
void App::show_report() {
    HWND box = fld_["rst_sent"];
    if (rst_sent_ || !contest().key.empty() || before_.on || engine.sending() || GetFocus() == box || SendMessageW(box, EM_GETMODIFY, 0, 0) || u::trim(text(box)) != rst_set_) return;   // typed by hand: it stays
    const Str call = u::upper(u::trim(text(fld_["call"])));
    Str t = store.on("rst_auto") && !call.empty() ? engine.report() : Str();
    if (t.empty()) t = store.on("rst_auto") && !call.empty() && call == rst_call_ ? rst_set_ : Str("599");   // still the same station: what was measured stays
    rst_call_ = call;
    if (t == rst_set_) return;
    rst_set_ = t;
    set_text(box, t);
}
void App::show_squelch() {
    sq_dial_.rest(store.on("squelch_auto"));
    set_text(sq_lbl_, "Squelch\n" + (store.on("squelch_auto") ? Str("Auto") : std::to_string(sq_dial_.value()) + " %"));
}
void App::squelch_auto(bool on) {
    keep_dials({{"squelch_auto", on ? "1" : "0"}});
    show_squelch();
    receive_options();
}
void App::squelch_turned(bool done) {
    receive_options();
    show_squelch();
    if (done) keep_dials({{"squelch", std::to_string(sq_dial_.value())}});
}
void App::input_kept() {
    in_win_ = store.get("in_win").empty() ? -1 : store.num("in_win");
    in_set_ = store.num("in_gain");
    engine.input_gain(in_win_ < 0 ? 1 : in_set_ * in_set_ / 10000.0);
}
void App::input_turned(int v, bool done) {
    if (!in_level_) return;
    in_level_->volume(v);
    input_set(v, in_level_->volume(), done);
    set_text(in_lbl_, "Input\n" + std::to_string(v) + " %");
}
// The lowest level of Windows is seldom silence, and some inputs have no level at all: OpenRTTY turns the sound down as well, to nothing at 0.
void App::input_set(int dial, int windows, bool keep) {
    in_set_ = dial;
    in_win_ = windows;
    engine.input_gain(dial * dial / 10000.0);                // squared, as the ear and the meter count in dB
    if (keep) keep_dials({{"in_gain", std::to_string(dial)}, {"in_win", std::to_string(windows)}});
}

// The callbook and the country list, when OpenLogBook with its own is not on this computer: once a week, as OpenLogBook does it
void App::update_book(bool all) {
    book_next_ = u::mono_seconds() + 3600;                   // after a failure, too
    book.update(all, [this]() { lookup.configure(store.all()); }, [this, all](const Str& good, const Str& bad) {
        const bool told = std::exchange(book_told_, !bad.empty());   // a station without internet hears it once, not every hour
        if (!bad.empty()) { if (all || !told) status("Not downloaded, and tried again every hour: " + bad, true); }
        else if (!good.empty()) status("Downloaded for the callsign lookup: " + good + ".");
    });
}

void App::slow_tick() {
    show_dials();
    upper_typed();
    const Str quiet = engine.speaker_problem();
    if (quiet != spk_told_) { spk_told_ = quiet; if (!quiet.empty()) status(quiet + ".", true); show_speaker(); }
    const RadioState now = radio.state();
    const bool sending = engine.sending();
    rig_ = now;
    if (const double t = u::mono_seconds() - moved_.at; now.mode == moved_.mode || !now.connected) moved_.at = -100;
    else if (t > 0.3 && t < 3) rig_.mode = moved_.mode;      // it has not told yet
    if (const Str m = !now.on ? "" : !now.connected ? "no radio" : rig_.mode; m != scope_mode_) { scope_mode_ = m; cross_box_.redraw(); }
    set_text(side_btn_, rig_.connected && !rig_.mode.empty() ? rig_.mode : side());
    if (was_inverted_ != inverted()) tune_sound(middle_);
    // the lamp and the line of the radio, as in OpenLogBook
    if (sending) { set_text(lamp_, " TX "); color(lamp_, RGB(255, 255, 255), RGB(0xc6, 0x28, 0x28)); }
    else if (before_.on) { set_text(lamp_, " PLAY "); color(lamp_, RGB(255, 255, 255), RGB(0x1f, 0x5f, 0xa8)); }
    else if (!now.on) { set_text(lamp_, " RIG OFF "); color(lamp_, RGB(255, 255, 255), RGB(0x9e, 0x9e, 0x9e)); }
    else if (now.connected) { set_text(lamp_, " RX "); color(lamp_, RGB(255, 255, 255), RGB(0x2e, 0x7d, 0x32)); }
    else { set_text(lamp_, " NO RIG "); color(lamp_, RGB(255, 255, 255), RGB(0xe5, 0x73, 0x73)); }
    const double dial = dial_mhz();
    if (now.connected) {
        set_text(rig_lbl_, "Radio " + u::fmt("%.6f", now.mhz) + " MHz  " + now.mode + (now.error.empty() ? "" : "    " + now.error));
        if (GetFocus() != fld_["freq"]) set_text(fld_["freq"], u::fmt("%.6f", dial));
    } else set_text(rig_lbl_, !now.on ? "No radio control: Freq is what you type" : now.error.empty() ? "Connecting to the radio..." : now.error);

    show_report();
    const Tones t = engine.heard_tones();
    engine.watch(may_switch());
    if (const Str p = engine.record_problem(); !p.empty()) status(p, true);
    if (const Str p = player_.problem(); !p.empty()) status(p + ". The recording is read all the same.", true);
    if (before_.on) { if (player_.playing() && !sending) play_look(); else play_end(); }
    show_record();
    if (!store.on("tx_lock")) tx_middle_ = t.middle();
    receive_options();
    set_text(clock_, store.get("time_zone") == "LOCAL" ? u::strftime_dt(local_of(u::to_epoch(u::utc_now())), "Local %Y-%m-%d %H:%M:%S") : u::utc_str("UTC %Y-%m-%d %H:%M:%S"));
    const Contest& c = contest();
    set_text(sends_, c.key.empty() ? "" : c.title + "   you send: " + (c.rst ? "599 " : "") + exchange());
    if (number_sent_) set_text(fld_["stx"], u::fmt("%03d", store.num("next_nr")));

    const OlbState o = olb.state();
    int waiting = 0;
    for (auto& q : store.contacts) waiting += u::get(q, "_state") == "wait";
    Str s = !o.udp_on && !o.net_on ? "OpenLogBook: off" : o.net ? "OpenLogBook: shared log of " + o.server : o.udp_on && o.heard ? "OpenLogBook: listening" : "OpenLogBook: not there";
    if (o.net_on && !o.net) s += ", no shared log";
    if (waiting) s += u::fmt(" - %d waiting", waiting);
    set_text(olb_lbl_, s);
    if (waiting || (o.net_on && !o.net) || (o.udp_on && !o.heard)) color(olb_lbl_, ink(RGB(0xb0, 0x50, 0)));
    else uncolor(olb_lbl_);
    if (o.net_on && !o.net && !o.net_problem.empty() && last_told_ != o.net_problem) { last_told_ = o.net_problem; status(o.net_problem + ".", true); }
    if (o.net) last_told_.clear();
    const double at = u::mono_seconds();
    if (waiting && at - last_retry_ > 20) { last_retry_ = at; hand_over_waiting(); }
    if (o.udp_on && at - last_status_ > 5) { last_status_ = at; olb.status(dial, u::upper(u::trim(text(fld_["call"]))), sending, psk() ? "PSK31" : "RTTY"); }
    if (!c.key.empty() && !contest_log_.empty() && contest_log_ != contest_log(c, u::to_epoch(u::utc_now()))) contest_changed();   // the next session began
    if (at > status_until_ && status_until_ > 0 && !sending) {
        status_until_ = 0;
        uncolor(status_);
        const Str p = radio.line_problem();
        set_text(status_, !p.empty() ? p : engine.receiving() ? "Receiving." : "Ready");
    }
    if (status_until_ == 0 && book.running()) { const Str t = book.doing(); if (!t.empty()) set_text(status_, t); }
    if (!book_next_) book_next_ = at + 10;
    if (at > book_next_ && !book.running()) {
        book_next_ = at + 3600;
        if (store.on("lookup_on") && store.on("book_on") && Callbook::needed(store.get("olb_dir"))) update_book(false);
    }
}

// ---------------------------------------------------------------- sending
bool App::can_transmit() {
    const Str p = cannot_transmit();
    if (!p.empty()) status(p, true);
    return p.empty();
}
Str App::cannot_transmit() {
    if (before_.on) return "A recording is played. Stop it first: the square beside the red dot.";
    if (u::trim(store.get("station_callsign")).empty()) return "Enter your callsign first: Settings > Station.";
    const bool fsk = method() == "fsk";
    const Str p = radio.line_problem();
    if (!p.empty()) return p;
    if (rig_.on && !rig_.connected && store.get("ptt") == "cat") return "The radio is not connected.";
    if (rig_.connected && !rig_.mode.empty()) {
        if (fsk && !fsk_mode(rig_.mode)) return "FSK needs the radio in RTTY, and it is in " + rig_.mode + ". Press Radio to RTTY.";
        if (!fsk && !sound_mode(rig_.mode)) return "Sound is sent in LSB-D or USB-D, and the radio is in " + rig_.mode + ". Press Radio to " + (psk() ? "PSK31" : "RTTY") + ".";
    }
    return "";
}
Str App::air_test(const Str& out, int level) {
    if (method() == "fsk") return "With FSK the radio makes the tones itself: there is no sound level.";
    if (engine.sending()) return "The radio is transmitting already.";
    const Str p = cannot_transmit(), call = u::upper(u::trim(store.get("station_callsign")));
    if (!p.empty()) return p;
    Settings s = tx_settings();
    s["level"] = std::to_string(level);
    s["diddle"] = "1";
    s["tx_limit"] = "60";
    tx_problem.clear();
    tx_note.clear();
    if (!engine.send(s, out, tones(tx_middle_), {"\nTEST DE " + call + " " + call + "\n", true})) return "The radio is transmitting already.";
    was_sending_ = true;
    slow_tick();
    return "";
}
void App::air_test_ends() {
    if (!engine.sending()) return;
    engine.type("\nDE " + u::upper(u::trim(store.get("station_callsign"))) + "\n");
    engine.end_send();
}
void App::transmit(const Str& text, bool stay) {
    if (!can_transmit()) return;
    if (!engine.send(tx_settings(), store.get("sound_out"), tones(tx_middle_), {text, stay})) return;
    was_sending_ = true;
    status("Sending.");
    if (!lines_ && GetWindowTextLengthW(rx_)) { add_text("\r\n", theme.text); lines_ = 1; }
    last_status_ = 0;
    slow_tick();
}
void App::stop_sending() { again_ = false; if (!message_) typing_ = ending_ = false; engine.stop_send(); }
void App::clear_typed() { set_text(txbox_, ""); typed_ = 0; lead_ = false; unsent_.clear(); }
void App::put_message(const Str& t0) {   // at the end of the typing box, in the color of text that is still to be sent
    if (!unsent_.empty() && !typing_ && text(txbox_) == unsent_) clear_typed();   // instead of the one that could not be sent
    unsent_.clear();
    // Most messages begin and end with a new line. In the box that would leave empty lines, so the first one is not shown: it goes out when
    // the transmission begins, or the message before has it already
    Str t = t0;
    const Str is = text(txbox_);
    if (!t.empty() && t[0] == '\n') {
        t.erase(0, t.find_first_not_of('\n'));
        if (is.empty() && !typing_) lead_ = true;
        else if (is.empty() || (is.back() != '\n' && is.back() != '\r')) t = "\n" + t;
    }
    SendMessageW(txbox_, WM_SETREDRAW, FALSE, 0);
    CHARRANGE end{-1, -1};
    SendMessageW(txbox_, EM_EXSETSEL, 0, (LPARAM)&end);
    CHARFORMAT2W f{};
    f.cbSize = sizeof f;
    f.dwMask = CFM_COLOR;
    f.crTextColor = theme.text;
    SendMessageW(txbox_, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&f);
    SendMessageW(txbox_, EM_REPLACESEL, TRUE, (LPARAM)u::W(t).c_str());
    SendMessageW(txbox_, WM_SETREDRAW, TRUE, 0);
    SendMessageW(txbox_, EM_SCROLLCARET, 0, 0);
    InvalidateRect(txbox_, nullptr, TRUE);
}
void App::send_message() {
    if (engine.sending()) { if (!typing_) again_ = true; return; }   // it goes out with the rest, or as soon as the last one is off the air
    transmit(lead_ ? "\n" : "", true);
    if (!engine.sending()) return;
    lead_ = false;
    typing_ = ending_ = message_ = true;
    set_text(tx_btn_, "Finishing...");
}
void App::toggle_transmit() {
    if (tuning_) { stop_sending(); return; }
    if (typing_ && !ending_) { ending_ = true; set_text(tx_btn_, "Finishing..."); return; }   // what is typed still goes out
    if (ending_) { ending_ = message_ = false; set_text(tx_btn_, "Receive (Ctrl+T)"); return; }
    if (engine.sending()) { status("A message is being sent. Esc stops it.", true); return; }
    transmit(lead_ ? "\n" : "", true);
    if (!engine.sending()) return;
    lead_ = false;
    typing_ = true;
    message_ = false;
    set_text(tx_btn_, "Receive (Ctrl+T)");
    SetFocus(txbox_);
    SendMessageW(txbox_, EM_SETSEL, (WPARAM)-1, -1);
}
void App::toggle_tune() {
    if (tuning_) { stop_sending(); return; }
    if (engine.sending()) { status("A message is being sent. Esc stops it.", true); return; }
    transmit("", true);
    if (!engine.sending()) return;
    engine.tune_signal(true);
    tuning_ = true;
    tune_until_ = u::mono_seconds() + 15;
    status(psk() ? "The idle signal of PSK31 is on the air for 15 seconds. Esc stops it." : "The mark is on the air for 15 seconds. Esc stops it.");
}
// What was pasted, or typed in PSK31 before. Typed letters are changed at once, in pre_translate
void App::upper_typed() {
    if (psk()) return;
    const std::wstring w = u::W(u::replace_all(text(txbox_), "\r\n", "\n"));   // one place for a new line, as the box counts
    auto low = [](wchar_t c) { return c >= L'a' && c <= L'z'; };
    if (std::none_of(w.begin() + (long)std::min(typed_, w.size()), w.end(), low)) return;
    const bool same = !unsent_.empty() && text(txbox_) == unsent_;
    CHARRANGE was;
    SendMessageW(txbox_, EM_EXGETSEL, 0, (LPARAM)&was);
    SendMessageW(txbox_, WM_SETREDRAW, FALSE, 0);
    for (size_t i = typed_; i < w.size(); i++) if (low(w[i])) {
        size_t n = i;
        while (n < w.size() && low(w[n])) n++;
        CHARRANGE r{(LONG)i, (LONG)n};
        SendMessageW(txbox_, EM_EXSETSEL, 0, (LPARAM)&r);
        SendMessageW(txbox_, EM_REPLACESEL, TRUE, (LPARAM)u::W(u::upper(u::N(w.substr(i, n - i)))).c_str());
        i = n;
    }
    SendMessageW(txbox_, EM_EXSETSEL, 0, (LPARAM)&was);
    SendMessageW(txbox_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(txbox_, nullptr, FALSE);
    if (same) unsent_ = text(txbox_);
}
// The typing box gives its letters one at a time, so that a mistake can be corrected until it is sent. What went out turns grey.
void App::feed_typed() {
    upper_typed();
    if (!engine.sending()) return;
    GETTEXTLENGTHEX q{GTL_NUMCHARS | GTL_PRECISE, 1200};
    const size_t n = (size_t)SendMessageW(txbox_, EM_GETTEXTLENGTHEX, (WPARAM)&q, 0);
    typed_ = std::min(typed_, n);
    while (typed_ < n && engine.waiting() < 2) {
        wchar_t b[2] = L"";
        TEXTRANGEW r{{(LONG)typed_, (LONG)typed_ + 1}, b};
        SendMessageW(txbox_, EM_GETTEXTRANGE, 0, (LPARAM)&r);
        engine.type(b[0] == L'\r' || b[0] == L'\n' || b[0] == L'\v' ? Str("\n") : b[0] < 128 ? Str(1, (char)b[0]) : Str(" "));
        CHARRANGE was, one{(LONG)typed_, (LONG)typed_ + 1};
        SendMessageW(txbox_, EM_EXGETSEL, 0, (LPARAM)&was);
        SendMessageW(txbox_, WM_SETREDRAW, FALSE, 0);
        SendMessageW(txbox_, EM_EXSETSEL, 0, (LPARAM)&one);
        CHARFORMAT2W f{};
        f.cbSize = sizeof f;
        f.dwMask = CFM_COLOR;
        f.crTextColor = ink(RGB(0x9a, 0x9a, 0x9a));
        SendMessageW(txbox_, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&f);
        SendMessageW(txbox_, EM_EXSETSEL, 0, (LPARAM)&was);
        f.crTextColor = theme.text;
        if (was.cpMin == was.cpMax && was.cpMin == (LONG)n) SendMessageW(txbox_, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&f);   // what follows is black
        SendMessageW(txbox_, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(txbox_, nullptr, FALSE);
        typed_++;
    }
    if (ending_ && typed_ >= n && engine.waiting() == 0) {
        engine.end_send();
        typing_ = false;
        clear_typed();
    }
}
Str App::expand(const Str& t0, bool& log, bool& clear) {
    const Settings s = store.all();
    Str t = u::replace_all(t0, "\\n", "\n");
    log = u::icontains(t, "{LOG}");
    clear = u::icontains(t, "{CLEAR}");
    Str rst = u::trim(text(fld_["rst_sent"]));
    const Contest& c = contest();
    if (!c.key.empty() && !c.rst) rst.clear();
    const Str name = u::split(u::get(s, "my_name") + " ", ' ')[0];
    const std::vector<std::pair<Str, Str>> v = {{"{MYCALL}", u::get(s, "station_callsign")}, {"{CALL}", u::trim(text(fld_["call"]))}, {"{RST}", rst.empty() && c.rst ? "599" : rst},
        {"{EXCH}", exchange()}, {"{NR}", u::fmt("%03d", store.num("next_nr"))}, {"{NAME}", psk() ? u::title(u::lower(u::trim(text(fld_["name"])))) : u::trim(text(fld_["name"]))}, {"{MYNAME}", name}, {"{MYQTH}", u::get(s, "my_qth")},
        {"{MYSTATE}", u::get(s, "my_state")}, {"{GRID}", u::get(s, "my_gridsquare").substr(0, 6)}, {"{RIG}", u::get(s, "my_rig")}, {"{ANT}", u::get(s, "my_antenna")},
        {"{POWER}", u::trim(text(fld_["pwr"]))}, {"{ZONE}", u::get(s, "my_zone")}, {"{LOG}", ""}, {"{CLEAR}", ""}};
    for (auto& [k, x] : v) t = u::replace_all(u::replace_all(t, k, x), u::lower(k), x);
    while (u::contains(t, "  ")) t = u::replace_all(t, "  ", " ");
    return psk() ? t : u::upper(t);
}
Str App::preview(int i) {
    const Macro m = macro(store, std::clamp(store.num(bank_key()), 0, 3), i);
    Str t0 = m.text;
    if (u::trim(text(fld_["call"])).empty()) t0 = u::replace_all(u::replace_all(t0, "{CALL}", "[callsign]"), "{call}", "[callsign]");
    bool log, clear;
    Str t = u::trim(expand(t0, log, clear));
    if (log) t += Str(t.empty() ? "" : "\n") + "(logs the contact)";
    if (clear) t += Str(t.empty() ? "" : "\n") + "(empties the form)";
    return t.empty() ? Str("(no message)") : t;
}
void App::press(int i) {
    const Macro m = macro(store, std::clamp(store.num(bank_key()), 0, 3), i);
    if (m.text.empty()) return;
    if (tuning_) { status("The steady tone is on the air. Esc stops it.", true); return; }
    if (u::icontains(m.text, "{CALL}") && u::trim(text(fld_["call"])).empty()) { status("Enter a callsign first.", true); SetFocus(fld_["call"]); return; }
    bool log, clear;
    const Str t = expand(m.text, log, clear);
    if (u::icontains(m.text, "{RST}")) rst_sent_ = true;
    const bool words = !u::trim(t).empty();
    if (words && !store.on("fkeys_send") && !typing_) {    // only written: Ctrl+T sends it
        if (log && !log_contact()) return;
        put_message(t);
        SetFocus(txbox_);
        status("Press Ctrl+T to send what is in the box.");
        if (clear) clear_form();
        return;
    }
    if (words && !engine.sending() && !can_transmit()) {   // it said why. The message waits in the box
        put_message(t);
        unsent_ = text(txbox_);
        return;
    }
    if (log && !log_contact()) return;                     // it said what is missing; nothing is sent
    if (words) { put_message(t); send_message(); }
    if (clear) clear_form();
}

// ---------------------------------------------------------------- contacts
void App::clear_form() {
    for (auto k : {"call", "name", "srx", "qth", "zone", "exch", "grid", "comment"}) set_text(fld_[k], "");
    for (auto k : {"rst_sent", "rst_rcvd"}) set_text(fld_[k], contest().rst ? "599" : "");
    for (auto k : {"rst_sent", "rst_rcvd"}) enable(fld_[k], contest().rst);
    rst_set_ = "599";
    rst_sent_ = false;
    time_on_.clear();
    last_call_.clear();
    forget_station();
    set_text(dupe_, "");
    prev_.set_rows({});
}
void App::call_typed() {
    const Str call = u::upper(u::trim(text(fld_["call"])));
    if (call.size() >= 3 && time_on_.empty()) time_on_ = u::utc_str("%Y%m%d%H%M%S");
    if (call.empty()) time_on_.clear();
    set_text(dupe_, call.size() < 3 ? Str() : dupe(call, freq_to_band(u::fmt("%.6f", dial_mhz()))));
    if (call == last_call_) return;
    last_call_ = call;
    prev_.set_rows({});
    forget_station();
    if (looks_like_call(call)) { olb.ask_previous(call); last_status_ = 0; }
    if (call.size() >= 3 && store.on("lookup_on")) look_timer_ = after(700, [this]() { look_timer_ = 0; look_up(); });   // when the typing pauses
}
void App::forget_station() {
    if (look_timer_) { kill_timer(look_timer_); look_timer_ = 0; }
    look_seq_++;
    look_.clear();
    for (auto& [k, v] : filled_) if (u::trim(text(fld_[k])) == v) set_text(fld_[k], "");
    filled_.clear();
    set_text(info_, "");
}
void App::look_up() {
    const Str call = u::upper(u::trim(text(fld_["call"]))), grid = store.get("my_gridsquare"), base = base_call(call);
    if (call.size() < 3) return;
    std::vector<Row> mine;
    for (auto it = store.contacts.rbegin(); it != store.contacts.rend() && mine.size() < 25; ++it) if (u::get(*it, "call") == call || u::get(*it, "call") == base) mine.push_back(*it);
    const int seq = ++look_seq_;
    set_text(info_, "Looking up " + call + "...");
    using R = std::pair<Row, StrVec>;
    Lookup* l = &lookup;
    run_bg<R>([l, call, grid, mine]() { StrVec e; Row r = l->find(call, grid, mine, e); return R{r, e}; },
              [this, seq, call](R r) { if (seq == look_seq_) looked_up(call, r.first, r.second); },
              [this, seq](const Str& e) { if (seq == look_seq_) set_text(info_, "The lookup failed: " + e); });
}
// Only empty boxes are filled, or what an earlier lookup put there. In a contest what the other station sends must be copied, so there the
// lookup is only shown
void App::looked_up(const Str& call, const Row& r, const StrVec& errors) {
    look_ = r;
    const Contest& c = contest();
    auto g = [&](const char* k) { return u::get(r, k); };
    auto fill = [&](const Str& k, const Str& v) {
        const Str was = u::trim(text(fld_[k]));
        if (v.empty() || (!was.empty() && was != u::get(filled_, k))) return;
        set_text(fld_[k], v);
        filled_[k] = v;
    };
    if (!c.name || c.key.empty()) fill("name", u::upper(u::split(g("name") + " ", ' ')[0]));
    if (c.key.empty()) { if (is_place(u::upper(g("state")))) fill("qth", u::upper(g("state"))); fill("zone", g("cqz")); }
    fill("grid", u::upper(g("gridsquare")));

    StrVec town, facts, src;
    const Str who = g("fullname").empty() ? g("name") : g("fullname");
    for (auto k : {"qth", "state"}) if (!g(k).empty()) town.push_back(g(k));
    if (!g("country").empty()) facts.push_back(g("country"));
    if (!g("cnty").empty()) facts.push_back(g("cnty") + " Co.");
    if (!g("license_class").empty()) facts.push_back("Class " + g("license_class"));
    Str place;
    if (!g("cqz").empty()) place += "CQ " + g("cqz") + "  ITU " + g("ituz") + "   ";
    if (auto km = u::to_double(g("dist_km"))) place += (g("loc_quality") == "grid" ? "" : "about ") + fmt_dist(*km, "mi") + ", beam " + u::fmt("%.0f\xC2\xB0", u::to_double(g("sp_bearing")).value_or(0));
    for (auto& s : u::split(g("sources"), ',', true)) if (s != "cty") src.push_back(s);
    StrVec lines;
    if (!who.empty() || !town.empty()) lines.push_back(who + (who.empty() || town.empty() ? "" : ", ") + u::join(town, ", "));
    if (!facts.empty()) lines.push_back(u::join(facts, "   "));
    if (!place.empty()) lines.push_back(place);
    lines.push_back(!src.empty() ? "From " + u::join(src, ", ") : lines.empty() ? call + " is not known." : Str("From the country list only"));
    set_text(info_, u::join(lines, "\n"));
    if (!errors.empty()) status(u::join(errors, "; "), true);
}
std::vector<Row> App::contest_contacts() {
    const Contest& c = contest();
    std::vector<Row> v;
    if (c.key.empty()) return v;
    // a contest without a module has no log of its own: its contacts are those of the last three days
    const Str since = u::strftime_dt(u::from_epoch(u::to_epoch(u::utc_now()) - 3 * 86400), "%Y%m%d");
    for (auto& q : store.contacts) if (u::get(q, "_contest") == c.key && (c.olb.empty() ? u::get(q, "qso_date") >= since : u::get(q, "_log") == contest_log_)) v.push_back(q);
    return v;
}
Str App::dupe(const Str& call, const Str& band) {
    if (contest().key.empty()) {
        const Str today = u::utc_str("%Y%m%d");
        for (auto& q : store.contacts) if (u::get(q, "call") == call && u::get(q, "band") == band && u::get(q, "qso_date") == today && u::get(q, "mode") == (psk() ? "PSK" : "RTTY")) return "DUPE today";
        return "";
    }
    for (auto& q : contest_contacts()) if (u::get(q, "call") == call && u::get(q, "band") == band) return "DUPE " + fmt_time(u::get(q, "time_on"));
    for (auto& q : remote_) if (u::get(q, "call") == call && u::get(q, "band") == band) return "DUPE " + fmt_time(u::get(q, "time_on"));
    return "";
}
Row App::form_row() {
    const Contest& c = contest();
    const Settings s = store.all();
    auto get = [&](const char* k) { return u::trim(text(fld_[k])); };
    Row q;
    q["call"] = u::upper(get("call"));
    const Str now = u::utc_str("%Y%m%d%H%M%S"), on = c.key.empty() && !time_on_.empty() ? time_on_ : now;
    q["qso_date"] = on.substr(0, 8);
    q["time_on"] = on.substr(8);
    if (c.key.empty()) { q["qso_date_off"] = now.substr(0, 8); q["time_off"] = now.substr(8); }
    const double f = mark_mhz();
    if (f > 0) q["freq"] = u::fmt("%.6f", f);
    q["band"] = f > 0 ? freq_to_band(f) : Str();
    q["mode"] = psk() ? "PSK" : "RTTY";
    if (psk()) q["submode"] = "PSK31";
    if (c.rst) { q["rst_sent"] = get("rst_sent"); q["rst_rcvd"] = get("rst_rcvd"); }
    q["name"] = get("name");
    q["gridsquare"] = get("grid");
    q["comment"] = get("comment");
    q["tx_pwr"] = get("pwr");
    for (auto k : {"station_callsign", "my_gridsquare", "my_state", "my_rig", "my_antenna"}) q[k] = u::get(s, k);
    q["n3fjp_initials"] = u::upper(u::get(s, "op_initials"));
    q["_qth"] = place_as_logged(c, get("qth"));
    q["_zone"] = get("zone");
    q["_text"] = get("exch");
    if (c.key.empty()) {
        if (!q["_qth"].empty()) q["state"] = q["_qth"];
        if (!q["_zone"].empty()) q["cqz"] = q["_zone"];
        if (!q["_text"].empty()) q["srx_string"] = q["_text"];
        for (auto k : {"_qth", "_zone", "_text"}) q.erase(k);
        if (u::get(look_, "call") == q["call"]) for (auto k : {"qth", "cnty", "country", "dxcc", "cont", "ituz"}) q[k] = u::get(look_, k);
        return q;
    }
    q["contest_id"] = c.id.empty() ? u::upper(u::get(s, "contest_id")) : c.id;
    if (c.nr) q["srx"] = get("srx");
    const Str mine = exchange(), state = place_as_logged(c, u::get(s, "my_state"));
    if (number_sent_) q["stx"] = std::to_string(store.num("next_nr"));
    // the modules of OpenLogBook keep the place you are in
    q["stx_string"] = c.olb.empty() ? (c.sends == Contest::NR ? Str() : mine) : state.empty() ? Str("DX") : state;
    return q;
}
bool App::log_contact() {
    const Contest& c = contest();
    Row q = form_row();
    auto no = [&](const Str& m, const char* k) { status(m, true); MessageBeep(MB_ICONWARNING); SetFocus(fld_[k]); return false; };
    if (q["call"].empty()) return no("Enter a callsign first.", "call");
    if (!call_valid(q["call"])) return no(q["call"] + " does not look like a callsign.", "call");
    if (q["band"].empty()) return no("Enter a frequency in an amateur band, in MHz.", "freq");
    const Str bad = contest_problem(c, q);
    if (!bad.empty()) return no(bad, u::contains(bad, "name") ? "name" : u::contains(bad, "zone") ? "zone" : u::contains(bad, "exchange") ? "exch" : u::contains(bad, "number") && !c.qth ? "srx" : "qth");
    contest_fill(c, q);
    q["_contest"] = c.key;
    if (!c.key.empty()) q["_log"] = contest_log_;
    q["_to"] = !contest_log_.empty() && store.on("net_on") ? contest_log_ : Str();
    q["_state"] = q["_to"].empty() && !store.on("olb_on") ? "keep" : "wait";
    for (auto it = q.begin(); it != q.end();) it = it->second.empty() ? q.erase(it) : std::next(it);
    try {
        const Row saved = store.add(q);
        if (number_sent_) store.set("next_nr", std::to_string(store.num("next_nr") + 1));
        status(q["call"] + " is logged.");
        hand_over(saved);
    } catch (std::exception& e) { error(this, q["call"] + " could not be saved.\n\n" + e.what()); return false; }
    clear_form();
    refresh_log();
    SetFocus(fld_["call"]);
    return true;
}
void App::hand_over(const Row& q) {
    const Str id = u::get(q, "_id");
    if (u::get(q, "_state") != "wait" || flying_.count(id)) return;
    flying_.insert(id);
    if (u::get(q, "_to").empty()) olb.log_main(q);
    else olb.log_contest(u::get(q, "_to"), q);
}
void App::hand_over_waiting() {
    const OlbState o = olb.state();
    for (auto& q : store.contacts) if (u::get(q, "_state") == "wait" && (u::get(q, "_to").empty() ? o.udp_on && o.heard : o.net)) hand_over(q);
}
void App::transfer(const std::vector<long long>& ids, bool contest_log) {
    if (!store.on(contest_log ? "net_on" : "olb_on")) {
        status(contest_log ? "The shared log is turned off. Turn it on in Settings > OpenLogBook." : "The link to OpenLogBook is turned off. Turn it on in Settings > OpenLogBook.", true);
        return;
    }
    std::vector<Row> go;
    for (auto id : ids) {
        Row* q = store.find(std::to_string(id));
        if (!q || flying_.count(std::to_string(id))) continue;
        (*q)["_to"] = contest_log ? u::get(*q, "_log") : Str();
        if ((*q)["_to"].empty()) q->erase("_to");
        (*q)["_state"] = "wait";
        go.push_back(*q);
    }
    if (go.empty()) return;
    try { store.save_contacts(); } catch (std::exception& e) { error(this, e.what()); return; }
    refresh_log();
    for (auto& q : go) hand_over(q);
}
void App::log_menu(int x, int y) {
    const auto ids = log_.selected_ids();
    std::vector<long long> rest, here;                       // what OpenLogBook has not got; those of the selected that belong to a contest log there
    Str name;
    bool same = true;
    for (auto& q : store.contacts) if (u::get(q, "_state") != "sent") rest.push_back(u::to_int(u::get(q, "_id")).value_or(0));
    for (auto id : ids) if (const Row* q = store.find(std::to_string(id))) {
        const Str l = u::get(*q, "_log");
        if (l.empty() || (!name.empty() && l != name)) same = false;
        name = l;
    }
    enum { MAIN = 1, CONTEST, REST, EDIT, DEL };
    HMENU m = CreatePopupMenu();
    auto item = [&](int id, const Str& t, bool on) { AppendMenuW(m, MF_STRING | (on ? 0 : MF_GRAYED), (UINT_PTR)id, u::W(t).c_str()); };
    const Str many = ids.size() > 1 ? std::to_string(ids.size()) + " contacts" : "";
    item(MAIN, "Transfer " + many + (many.empty() ? "" : " ") + "to OpenLogBook", !ids.empty());
    if (same && !name.empty()) item(CONTEST, "Transfer " + many + (many.empty() ? "" : " ") + "to OpenLogBook's contest log " + name, true);
    item(REST, "Transfer all that OpenLogBook has not got (" + std::to_string(rest.size()) + ")", !rest.empty());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    item(EDIT, "Edit...", ids.size() == 1);
    item(DEL, "Delete...", !ids.empty());
    const int pick = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, hwnd, nullptr);
    DestroyMenu(m);
    if (pick == MAIN) transfer(ids, false);
    else if (pick == CONTEST) transfer(ids, true);
    else if (pick == EDIT) edit_contact();
    else if (pick == DEL) delete_contacts();
    else if (pick == REST) {                                 // each to where it belongs
        for (auto id : rest) if (const Row* q = store.find(std::to_string(id)); q && !u::get(*q, "_to").empty()) here.push_back(id);
        const std::set<long long> there(here.begin(), here.end());
        rest.erase(std::remove_if(rest.begin(), rest.end(), [&](long long id) { return there.count(id) > 0; }), rest.end());
        if (!here.empty()) transfer(here, true);
        if (!rest.empty()) transfer(rest, false);
    }
}
void App::refresh_log() {
    std::vector<StrVec> rows;
    std::vector<long long> ids;
    for (auto it = store.contacts.rbegin(); it != store.contacts.rend(); ++it) {
        auto& q = *it;
        auto g = [&](const char* k) { return u::get(q, k); };
        const Str st = g("_state"), sent = u::trim(g("stx") + " " + (g("stx").empty() ? g("stx_string") : Str())), got = u::trim(g("srx") + " " + g("srx_string"));
        rows.push_back({fmt_date(g("qso_date")), fmt_time(g("time_on")), g("call"), g("band"), g("submode").empty() ? g("mode") : g("submode"), fmt_freq(g("freq")), g("rst_sent"), g("rst_rcvd"), sent, got, g("name"), g("state"), g("contest_id"),
                        st == "sent" ? (g("_to").empty() ? Str("sent") : g("_to")) : st == "wait" ? Str("waiting") : Str("only here")});
        ids.push_back(u::to_int(g("_id")).value_or(0));
    }
    log_.set_rows(rows, ids);
    log_.resort();
    const size_t here = contest_contacts().size();
    set_text(count_, contest().key.empty() ? u::commas((long long)store.contacts.size()) + (store.contacts.size() == 1 ? " contact" : " contacts") : std::to_string(here) + " in this contest, " + u::commas((long long)store.contacts.size()) + " in all");
}
void App::edit_contact() {
    const auto ids = log_.selected_ids();
    if (ids.size() != 1) { status("Select one contact in the list first."); return; }
    Row* q = store.find(std::to_string(ids[0]));
    if (!q) return;
    Row x = *q;
    if (!edit_row(this, x)) return;
    q = store.find(std::to_string(ids[0]));
    if (!q) return;
    *q = x;
    try { store.save_contacts(); } catch (std::exception& e) { error(this, e.what()); }
    refresh_log();
    if (u::get(x, "_state") == "sent") info(this, "The contact is changed here. OpenLogBook has it already: change it there too.");
}
void App::delete_contacts() {
    const auto ids = log_.selected_ids();
    if (ids.empty()) { status("Select contacts in the list first."); return; }
    if (!ask(this, "Delete " + std::to_string(ids.size()) + (ids.size() == 1 ? " contact" : " contacts") + " from OpenRTTY?\n\nWhat OpenLogBook has of them stays there. This cannot be undone.")) return;
    const std::set<long long> gone(ids.begin(), ids.end());
    auto& v = store.contacts;
    v.erase(std::remove_if(v.begin(), v.end(), [&](const Row& q) { return gone.count(u::to_int(u::get(q, "_id")).value_or(0)) > 0; }), v.end());
    try { store.save_contacts(); } catch (std::exception& e) { error(this, e.what()); }
    refresh_log();
}
void App::export_file(bool cab) {
    const Contest& c = contest();
    if (cab && c.key.empty()) { info(this, "Choose the contest in the Contest menu first."); return; }
    std::vector<Row> rows = c.key.empty() ? store.contacts : contest_contacts();
    if (rows.empty()) { info(this, "There are no contacts to export."); return; }
    if (cab && !c.olb.empty()) info(this, "This makes a plain Cabrillo file of the contacts OpenRTTY has. The " + c.title + " window of OpenLogBook knows the categories and the score: "
                                          "its own Cabrillo file is the better one to send in.");
    const Str p = save_file(this, cab ? "Export Cabrillo" : "Export ADIF", cab ? "Cabrillo|*.log|All|*.*" : "ADIF|*.adi|All|*.*", cab ? "log" : "adi", u::upper(store.get("station_callsign")));
    if (p.empty()) return;
    if (!u::write_file(p, cab ? cabrillo(c, rows, store.all()) : adif(rows))) { error(this, "The file could not be written:\n" + p); return; }
    status(std::to_string(rows.size()) + " contacts are in " + p);
}

// ---------------------------------------------------------------- keys and the mouse
bool App::pre_translate(MSG& m) {
    if (m.message == WM_LBUTTONUP && m.hwnd == rx_) {
        CHARRANGE r;
        SendMessageW(rx_, EM_EXGETSEL, 0, (LPARAM)&r);
        if (r.cpMin == r.cpMax) clicked_word(m.lParam);
        return false;
    }
    if (m.message == WM_CHAR && m.hwnd == txbox_ && !psk() && m.wParam >= 'a' && m.wParam <= 'z') m.wParam -= 'a' - 'A';
    if (m.message != WM_KEYDOWN && m.message != WM_SYSKEYDOWN) return false;
    const int vk = (int)m.wParam;
    const bool ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0;
    if (vk >= VK_F1 && vk <= VK_F12 && !alt && !ctrl) { if (!(m.lParam & (1 << 30))) press(vk - VK_F1); return true; }   // not while it is held down
    if (vk == VK_ESCAPE) { if (engine.sending()) stop_sending(); else clear_form(); return true; }
    if (ctrl && !alt && vk == 'T') { toggle_transmit(); return true; }
    if (ctrl && !alt && vk == 'F') { find_signal(middle_, 1200); return true; }
    if (ctrl && !alt && vk == 'M') { set_op_mode(!psk(), 0, true); return true; }
    if (ctrl && !alt && vk == 'N') { net_radio(); return true; }
    if (vk == VK_RETURN && m.hwnd != txbox_) {
        if (m.hwnd == fld_["freq"]) {
            if (auto f = u::to_double(text(fld_["freq"]))) { double x = *f; if (x > 1000) x /= 1000; SetFocus(fld_["call"]); tune_radio(x, false); }
            return true;
        }
        for (auto& [k, h] : fld_) if (h == m.hwnd) { log_contact(); return true; }
    }
    return false;
}
LRESULT App::handle(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NOTIFY && ((NMHDR*)lp)->code == TTN_GETDISPINFOW) {   // the mouse rests on a message key: with what is in the form now
        for (int i = 0; i < MACROS; i++) if ((HWND)((NMHDR*)lp)->idFrom == macro_[i]) { tip_ = u::W(preview(i)); ((NMTTDISPINFOW*)lp)->lpszText = tip_.data(); return 0; }
        if (auto it = hints_.find((HWND)((NMHDR*)lp)->idFrom); it != hints_.end()) { tip_ = u::W(it->second); ((NMTTDISPINFOW*)lp)->lpszText = tip_.data(); return 0; }
    }
    if (msg == WM_DRAWITEM && draw_symbol((DRAWITEMSTRUCT*)lp)) return TRUE;
    if (msg == WM_CONTEXTMENU && (HWND)wp == play_btn_) { choose_recording(); return 0; }
    if (msg == WM_ENDSESSION && wp) {                        // Windows closes: off the air, and the radio gets its own power back
        engine.stop_send();
        engine.wait_sent();
        radio.stop();
    }
    if (msg == WM_POWERBROADCAST && wp == PBT_APMSUSPEND) engine.stop_send();
    return Window::handle(msg, wp, lp);
}

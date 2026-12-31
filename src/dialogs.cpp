// The settings, the messages, the contest settings, the editor of a contact and restoring a backup.
#include "app.h"
#include "backup.h"
#include "shared/bands.h"
#include "shared/rigctl.h"
#include "shared/sound.h"
#include <algorithm>
#include <commctrl.h>
#include <shlwapi.h>

using namespace ui;

namespace {
const COLORREF GREY = RGB(0x66, 0x66, 0x66);

// Tab strip + overlapping pages (each page a Grid in the same cell; only the selected one is shown)
struct Pages {
    HWND tabs = nullptr;
    std::vector<Grid*> pages;
    void select(int i) {
        if (tabs) TabCtrl_SetCurSel(tabs, i);
        for (size_t k = 0; k < pages.size(); k++) pages[k]->show((int)k == i);
    }
};
HWND add_label(Window* w, Grid* g, int r, int c, const Str& t, int sticky = E_, HFONT f = nullptr, Pad pad = {0, 0, S(6), 0}) {
    HWND h = w->label(t, f);
    g->add(h, r, c, text_w(t, f) + S(4), edit_h(), sticky, 1, 1, pad);
    SetWindowLongW(h, GWL_STYLE, GetWindowLongW(h, GWL_STYLE) | SS_CENTERIMAGE | (sticky == E_ ? SS_RIGHT : 0));
    return h;
}
void hint(Window* w, Grid* g, int r, int c, const Str& t, int lines = 1, int span = 1) {
    HWND h = w->label(t, f_small);
    w->color(h, GREY);
    g->add(h, r, c, lines > 1 ? S(600) : text_w(t, f_small) + S(12), line_h(f_small) * lines + S(4), W_, span, 1, {S(2), S(1), 0, S(3)});
}
void fit_window(Window* w) {
    SIZE need = w->root.measure();
    RECT cr;
    GetClientRect(w->hwnd, &cr);
    int cx = std::max<int>(need.cx, cr.right), cy = std::max<int>(need.cy, cr.bottom);
    if (cx == cr.right && cy == cr.bottom) return;
    RECT wr{0, 0, cx, cy};
    AdjustWindowRectEx(&wr, GetWindowLongW(w->hwnd, GWL_STYLE), GetMenu(w->hwnd) != nullptr, GetWindowLongW(w->hwnd, GWL_EXSTYLE));
    SetWindowPos(w->hwnd, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top, SWP_NOMOVE | SWP_NOZORDER);
    if (HWND o = GetWindow(w->hwnd, GW_OWNER)) if (Window* ow = Window::from(o)) w->center_on(ow);
}
void ok_cancel(Window* w, int row, std::function<void()> save) {
    Grid* b = w->root.add_grid(row, 0, E_, 1, 1, {0, S(8), 0, 0});
    b->hgap = S(8);
    b->add(w->button("Save", save, true), 0, 0, S(100), button_h(), E_);
    b->add(w->button("Cancel", [w]() { w->close(0); }), 0, 1, S(100), button_h(), E_);
}
typedef std::vector<std::pair<Str, Str>> Options;            // what is shown, and its value

class SettingsDialog : public Window {
public:
    SettingsDialog(App* app, int page) : app_(app), s_(app->store.all()) {
        create("Settings", 720, 560, app, true, true, 560, 420);
        root.margin = S(8);
        root.col_weight(0, 1);
        root.row_weight(1, 1);
        const StrVec names = {"Station", "Sound", "Radio", "Keying", "OpenLogBook", "Lookup", "Backup"};
        pages_.tabs = tabs(names, nullptr);
        root.add(pages_.tabs, 0, 0, S(200), S(26), EW);
        for (size_t i = 0; i < names.size(); i++) {
            Grid* g = root.add_grid(1, 0, NSEW, 1, 1, {S(4), S(8), S(4), S(4)});
            g->col_weight(1, 1);
            g->vgap = S(4);
            g->row_weight(40, 1);
            pages_.pages.push_back(g);
        }
        station(pages_.pages[0]);
        sound(pages_.pages[1]);
        radio(pages_.pages[2]);
        keying(pages_.pages[3]);
        logbook(pages_.pages[4]);
        lookups(pages_.pages[5]);
        backup(pages_.pages[6]);
        on_notify(pages_.tabs, [this](NMHDR* n) -> LRESULT { if (n->code == TCN_SELCHANGE) pages_.select(TabCtrl_GetCurSel(pages_.tabs)); return 0; });
        ok_cancel(this, 2, [this]() { save(); });
        fit_window(this);
        pages_.select(page);
        interface_changed();
        keying_changed();
        relayout();
        set_timer(100, [this]() { air_tick(); });
    }
    ~SettingsDialog() { air_off(); }
private:
    HWND entry(Grid* g, int r, const Str& key, const Str& title, int chars, DWORD style = 0) {
        add_label(this, g, r, 0, title);
        HWND h = edit(u::get(s_, key), style);
        g->add(h, r, 1, edit_w(chars), edit_h(), W_);
        return v_[key] = h;
    }
    HWND choice(Grid* g, int r, const Str& key, const Str& title, const Options& o, int chars, std::function<void()> f = nullptr) {
        add_label(this, g, r, 0, title);
        StrVec names;
        Str now;
        for (auto& [k, x] : o) { names.push_back(k); if (x == u::get(s_, key)) now = k; }
        HWND h = combo(names, false, now.empty() && !names.empty() ? names[0] : now, f);
        g->add(h, r, 1, edit_w(chars) + S(18), edit_h(), W_);
        options_[key] = {h, o};
        return h;
    }
    Str chosen(const Str& key) {
        auto& [h, o] = options_[key];
        const Str t = combo_text(h);
        for (auto& [k, x] : o) if (k == t) return x;
        return "";
    }
    HWND tick(Grid* g, int r, const Str& key, const Str& title, std::function<void()> f = nullptr) {
        HWND h = check(title, u::get(s_, key) == "1", f);
        g->add(h, r, 1, text_w(title) + S(26), edit_h(), W_);
        return c_[key] = h;
    }
    HWND port(Grid* g, int r, const Str& key, const Str& title) {
        add_label(this, g, r, 0, title);
        HWND h = combo({}, true, u::get(s_, key));
        g->add(h, r, 1, edit_w(44) + S(18), edit_h(), W_);
        ports_.push_back(h);
        return v_[key] = h;
    }
    void station(Grid* g) {
        int r = 0;
        entry(g, r++, "station_callsign", "Your callsign", 14, ES_UPPERCASE);
        entry(g, r++, "my_name", "Name", 24);
        entry(g, r++, "my_qth", "Town (QTH)", 24);
        entry(g, r++, "my_state", "State or province", 6, ES_UPPERCASE);
        hint(this, g, r++, 1, "Two letters, as contests want it: OH. Outside the USA and Canada leave it empty.");
        entry(g, r++, "my_gridsquare", "Grid square", 10);
        entry(g, r++, "my_zone", "CQ zone", 4, ES_NUMBER);
        entry(g, r++, "my_rig", "Radio", 36);
        entry(g, r++, "my_antenna", "Antenna", 36);
        entry(g, r++, "op_initials", "Operator's initials", 6, ES_UPPERCASE);
        hint(this, g, r++, 1, "The messages on F1 to F12 use these, and every contact is saved with them.");
    }
    void sound(Grid* g) {
        const auto olb = voice_key();
        for (bool input : {true, false}) {
            const Str key = input ? "sound_in" : "sound_out";
            Options o;
            Str radio;
            for (auto& d : snd::devices(input)) {
                Str name = d.name;
                for (int n = 2; std::any_of(o.begin(), o.end(), [&](auto& x) { return x.first == name; }); n++) name = d.name + u::fmt("  (%d)", n);
                o.push_back({name, d.id});
                if (radio.empty() && snd::radio_like(d.name)) radio = d.id;
                if (!input && d.id == olb) olb_name_ = name;
            }
            if (!input && !olb_name_.empty()) radio = olb;
            const Str now = u::get(s_, key);
            const bool there = std::any_of(o.begin(), o.end(), [&](auto& x) { return x.second == now; });
            if (now.empty() && !radio.empty()) s_[key] = radio;                                    // a guess, to be saved by you
            else if (now.empty()) o.insert(o.begin(), {"Choose...", ""});
            else if (!there) o.insert(o.begin(), {"(not connected now)", now});
            choice(g, input ? 0 : 2, key, input ? "From the radio" : "To the radio", o, 50);
            hint(this, g, input ? 1 : 3, 1, input ? "The sound input the radio is heard on: often \"USB Audio CODEC\", never your own microphone." : "Needed for sound (AFSK). Never choose the speakers of the computer.");
        }
        Grid* t = g->add_grid(4, 1, EW);
        t->hgap = S(6);
        t->col_weight(4, 1);
        try_ = button("Test sound", [this]() { try_sound(); });
        t->add(try_, 0, 0, button_w("Test sound"), button_h(), W_);
        air_btn_ = button("Test on the air", [this]() { test_air(); });
        t->add(air_btn_, 0, 1, std::max(button_w("Test on the air"), button_w("Stop the test")), button_h(), W_);
        t->add(button("Windows volume", []() { u::open_shell("ms-settings:apps-volume"); }), 0, 2, button_w("Windows volume"), button_h(), W_);
        const bool other = !olb_name_.empty() && u::get(s_, "sound_out") != olb;
        tried_ = label(other ? "OpenLogBook's Voice Key sends to " + olb_name_ + "." : "Test sound: the radio stays on receive. Test on the air: it transmits, for the ALC.", f_small);
        if (!other) color(tried_, GREY);
        t->add(tried_, 0, 4, S(270), line_h(f_small) * 3 + S(2), EW);
        if (other) {
            HWND use = button("Use that", [this]() { set_combo(options_["sound_out"].first, olb_name_); set_text(tried_, "Press Save to keep it."); });
            t->add(use, 0, 3, button_w("Use that"), button_h(), W_);
        }
        add_label(this, g, 5, 0, Str("Sending level") + (app_->psk() ? ", PSK31" : ", RTTY"));
        Grid* l = g->add_grid(5, 1, W_);
        level_ = make(TRACKBAR_CLASSW, "", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS);
        SendMessageW(level_, TBM_SETRANGE, TRUE, MAKELPARAM(1, 100));
        SendMessageW(level_, TBM_SETPOS, TRUE, app_->store.num(app_->level_key()));
        l->add(level_, 0, 0, S(330), button_h(), W_);
        percent_ = label("", f_bold, SS_CENTERIMAGE);
        l->add(percent_, 0, 1, S(60), button_h(), W_, 1, 1, {S(8), 0, 0, 0});
        hint(this, g, 6, 1, app_->psk() ? "PSK31 needs a clean signal. Set the radio to a quarter or a half of its power (page Radio). Press Test on the air, best into a dummy load, watch the ALC meter "
                            "of the radio, and turn this level down until the ALC does not move at all. It takes effect at once. RTTY has a level of its own." :
                            "RTTY is on the air all the time while it sends. Set the radio to the power it can bear for that, often half (page Radio). Press Test on the air, "
                            "best into a dummy load, watch the ALC meter of the radio, and move this level until the ALC just stops moving. It takes effect at once. "
                            "Too much level makes your signal wide. PSK31 has a level of its own.", 4);
        choice(g, 7, "side_rule", "Sideband for RTTY", {{"LSB-D (usual for RTTY)", "LSB"}, {"USB-D", "USB"}}, 24);
        choice(g, 8, "psk_side", "Sideband for PSK31", {{"USB-D (usual for PSK31)", "USB"}, {"LSB-D", "LSB"}}, 24);
        hint(this, g, 9, 1, "Radio to RTTY, Radio to PSK31 and the frequencies of the Radio menu put the radio on these sides. The tones fit themselves to it, so your signal is right in both. A radio in plain LSB or USB "
                            "goes to its data mode for each message and back, as with OpenLogBook's Voice Key.", 3);
    }
    static Str voice_key() {                                 // the output OpenLogBook's Voice Key has for the radio
        const Str dir = Lookup::folder("");
        try { return u::get(Lookup::olb_settings(dir, {"voicekey_radio"}), "voicekey_radio"); } catch (std::exception&) { return ""; }
    }
    void test_air() {
        if (air_) { app_->air_test_ends(); set_text(air_btn_, "Stopping..."); enable(air_btn_, false); return; }
        const Str p = app_->air_test(chosen("sound_out"), (int)SendMessageW(level_, TBM_GETPOS, 0, 0));
        color(tried_, ink(RGB(0xb0, 0, 0)));
        set_text(tried_, p.empty() ? Str("ON THE AIR. ") + (app_->psk() ? "Turn the level down until the ALC does not move." : "Move the level until the ALC just stops moving.") : p);
        if (!p.empty()) return;
        air_ = true;
        air_until_ = u::mono_seconds() + 45;
        set_text(air_btn_, "Stop the test");
        enable(try_, false);
    }
    void air_tick() {
        const int v = (int)SendMessageW(level_, TBM_GETPOS, 0, 0);
        set_text(percent_, std::to_string(v) + " %");
        if (!air_) return;
        app_->engine.send_level(v);
        if (u::mono_seconds() > air_until_) { air_until_ = 1e18; app_->air_test_ends(); }
        if (app_->engine.note_bad() && !app_->tx_note.empty()) set_text(tried_, app_->tx_note);
        if (!app_->off_air()) return;
        air_ = false;
        set_text(air_btn_, "Test on the air");
        enable(air_btn_, true);
        enable(try_, true);
        if (app_->tx_problem.empty()) uncolor(tried_);
        set_text(tried_, app_->tx_problem.empty() ? u::fmt("Off the air. Press Save to keep the level of %d %%.", v) : app_->tx_problem);
    }
    void air_off() {
        if (!air_) return;
        app_->engine.stop_send();
        app_->engine.wait_sent();
        air_ = false;
    }
    void try_sound() {
        Settings s = taken();
        s["op_mode"] = app_->store.get("op_mode");
        s["level"] = std::to_string(SendMessageW(level_, TBM_GETPOS, 0, 0));
        const Str id = u::get(s, "sound_out");
        enable(try_, false);
        uncolor(tried_);
        set_text(tried_, "Playing...");
        HWND me = hwnd;
        auto done = [this, me](const Str& t) { if (IsWindow(me) && Window::from(me) == this) { set_text(tried_, t); enable(try_, true); } };
        run_bg<Str>([s, id]() { return Engine::try_output(s, id, Tones{}); }, done, done);
    }
    void lookups(Grid* g) {
        for (auto k : {"qrz_pass", "hamqth_pass"}) s_[k] = secret_read(u::get(s_, k));
        tick(g, 0, "lookup_on", "Look up each new callsign");
        hint(this, g, 1, 1, "The same lookups as in OpenLogBook, in the order of its Tools > Lookup methods. Empty boxes of New Contact are filled in. "
                            "In a contest the state and zone are only shown, because there you must log what you hear.", 3);
        add_label(this, g, 2, 0, "Folder of OpenLogBook");
        Grid* f = g->add_grid(2, 1, EW);
        f->hgap = S(6);
        f->col_weight(0, 1);
        v_["olb_dir"] = edit(u::get(s_, "olb_dir"));
        f->add(v_["olb_dir"], 0, 0, S(300), edit_h(), EW);
        f->add(button("Browse...", [this]() { const Str d = pick_folder(this, "The folder of OpenLogBook", text(v_["olb_dir"])); if (!d.empty()) { set_text(v_["olb_dir"], d); show_lookups(); } }), 0, 1, button_w("Browse..."), button_h(), W_);
        hint(this, g, 3, 1, "Empty: found by itself, beside the folder of OpenRTTY or where its setup program put it. Its accounts, offline callbook, log and country list are read there, never changed.", 2);
        tick(g, 5, "book_on", "Without OpenLogBook: download the callbook and the country list, and renew them each week");
        Grid* k = g->add_grid(6, 1, EW, 1, 1, {0, 0, 0, S(4)});
        k->hgap = S(8);
        k->col_weight(1, 1);
        book_btn_ = button("Update now", [this]() { app_->update_book(true); show_book(); });
        k->add(book_btn_, 0, 0, button_w("Update now"), button_h(), W_);
        book_lbl_ = label("", f_small, SS_NOPREFIX);
        k->add(book_lbl_, 0, 1, S(480), line_h(f_small) * 2 + S(4), EW);
        set_timer(500, [this]() { show_book(); });
        about_ = label("Looking...", f_small, SS_NOPREFIX);
        color(about_, RGB(0x1a, 0x5a, 0x8a));
        g->add(about_, 4, 1, S(600), line_h(f_small) * 3 + S(4), EW);
        Grid* a = g->add_group(group(" Accounts of your own, only when OpenLogBook has none "), 7, 0, EW, 2, 1, {0, S(4), 0, S(4)});
        a->col_weight(1, 1);
        a->vgap = S(4);
        entry(a, 0, "qrz_user", "QRZ.com username", 24);
        entry(a, 1, "qrz_pass", "QRZ.com password", 24, ES_PASSWORD);
        entry(a, 2, "hamqth_user", "HamQTH.com username", 24);
        entry(a, 3, "hamqth_pass", "HamQTH.com password", 24, ES_PASSWORD);
        hint(this, a, 4, 1, "The passwords are kept so that only your Windows account can read them.");
        show_lookups();
    }
    void show_book() {
        const bool needed = Callbook::needed(u::trim(text(v_["olb_dir"]))), runs = app_->book.running();
        const Str doing = app_->book.doing();
        if (runs != book_ran_) { book_ran_ = runs; show_lookups(); }
        enable(book_btn_, needed && !runs);
        set_text(book_lbl_, !needed ? "Not needed: OpenLogBook is on this computer, and its lists are used." : runs ? doing : Callbook::about());
    }
    void show_lookups() {
        Settings s;
        for (auto k : {"olb_dir", "qrz_user", "hamqth_user"}) s[k] = u::trim(v_.count(k) ? text(v_[k]) : u::get(s_, k));
        for (auto k : {"qrz_pass", "hamqth_pass"}) s[k] = secret_keep(v_.count(k) ? text(v_[k]) : u::get(s_, k));
        HWND me = hwnd;
        auto done = [this, me](const Str& t) { if (IsWindow(me) && Window::from(me) == this) set_text(about_, t); };
        run_bg<Str>([s]() { Lookup l; l.configure(s); return l.setup().about(); }, done, done);
    }
    void radio(Grid* g) {
        choice(g, 0, "rig_type", "Interface", {{"None", "none"}, {"Direct CAT (USB / serial port)", "cat"}, {"flrig (network)", "flrig"}, {"hamlib rigctld (network)", "rigctld"}}, 34, [this]() { interface_changed(); });
        cat_ = g->add_group(group(" Direct CAT "), 1, 0, EW, 2, 1, {0, S(6), 0, S(4)});
        Grid* f = cat_;
        f->col_weight(1, 1);
        f->vgap = S(4);
        StrVec radios;
        for (auto& r : RADIOS) radios.push_back(r.name);
        std::sort(radios.begin(), radios.end(), [](const Str& a, const Str& b) { return StrCmpLogicalW(u::W(a).c_str(), u::W(b).c_str()) < 0; });   // 706 before 7000
        add_label(this, f, 0, 0, "Radio");
        model_ = combo(radios, false, u::get(s_, "cat_model"), [this]() { model_changed(true); });
        f->add(model_, 0, 1, edit_w(44) + S(18), edit_h(), W_);
        port(f, 1, "cat_port", "COM port");
        StrVec bauds;
        for (int b : BAUD_RATES) bauds.push_back(std::to_string(b));
        add_label(this, f, 2, 0, "Baud rate");
        v_["cat_baud"] = combo(bauds, true, u::get(s_, "cat_baud"));
        f->add(v_["cat_baud"], 2, 1, edit_w(10) + S(18), edit_h(), W_);
        entry(f, 3, "cat_civ", "CI-V address (Icom, Xiegu)", 6, ES_UPPERCASE);
        choice(f, 4, "cat_stopbits", "Stop bits", {{"1", "1"}, {"2", "2"}}, 4);
        note_ = label("", f_small);
        color(note_, RGB(0x1a, 0x5a, 0x8a));
        f->add(note_, 5, 0, S(560), line_h(f_small) * 2 + S(4), EW, 2);
        Grid* t = f->add_grid(6, 0, EW, 2);
        t->col_weight(1, 1);
        t->add(button("Test connection", [this]() { test(); }), 0, 0, button_w("Test connection"), button_h(), W_);
        result_ = label("", f_mono_small, SS_CENTERIMAGE | SS_ENDELLIPSIS);
        t->add(result_, 0, 1, S(380), button_h(), EW, 1, 1, {S(8), 0, 0, 0});
        net_ = g->add_group(group(" flrig / rigctld "), 2, 0, EW, 2, 1, {0, S(4), 0, S(4)});
        net_->col_weight(1, 1);
        net_->vgap = S(4);
        entry(net_, 0, "rig_host", "Host", 24);
        entry(net_, 1, "rig_port", "Port", 8, ES_NUMBER);
        choice(g, 3, "cat_poll_ms", "Read the radio every", {{"0.5 second", "500"}, {"1 second", "1000"}, {"2 seconds", "2000"}}, 14);
        entry(g, 4, "rig_power", "Power to send with (watts)", 6, ES_NUMBER);
        hint(this, g, 5, 1, "When OpenRTTY connects it reads the radio's power and sets this one. When OpenRTTY closes, the radio gets its own power back. "
                            "Empty: the power is left alone.", 2);
        hint(this, g, 6, 0, "Only one program can have the radio's COM port. OpenLogBook leaves it to OpenRTTY while its Tools > External Logging is on.\n"
                            "It then follows the frequency that OpenRTTY reads.", 3, 2);
        refresh_ports();
        model_changed(false);
    }
    void keying(Grid* g) {
        choice(g, 0, "method", "Send with", {{"Sound (AFSK), the radio in LSB-D or USB-D", "afsk"}, {"FSK, the radio in RTTY mode", "fsk"}}, 40, [this]() { keying_changed(); });
        choice(g, 1, "ptt", "Put the radio on the air by", {{"CAT command", "cat"}, {"RTS line of a COM port", "rts"}, {"DTR line of a COM port", "dtr"}, {"Nothing: the radio does it (VOX, SEND)", "none"}}, 40, [this]() { keying_changed(); });
        port(g, 2, "ptt_port", "COM port of that line");
        hint(this, g, 3, 1, "Empty: the port of the radio on the page Radio.");
        fsk_ = g->add_group(group(" FSK "), 4, 0, EW, 2, 1, {0, S(4), 0, S(4)});
        fsk_->col_weight(1, 1);
        fsk_->vgap = S(4);
        port(fsk_, 0, "fsk_port", "COM port that keys");
        choice(fsk_, 1, "fsk_line", "Line", {{"DTR", "dtr"}, {"RTS", "rts"}}, 8);
        tick(fsk_, 2, "fsk_invert", "Turn the line round (when others see your signal upside down)");
        hint(this, fsk_, 3, 0, "Set the same line in the radio's menu, \"USB SEND / keying\" at an Icom. The IC-7300MKII has two USB ports: one can be for control, the other for keying.", 2, 2);
        choice(g, 5, "stop", "Stop bits", {{"1.5 (usual)", "1.5"}, {"1", "1"}, {"2", "2"}}, 14);
        entry(g, 6, "tx_delay", "Wait before the text (ms)", 6, ES_NUMBER);
        entry(g, 7, "tx_limit", "Stop sending after (seconds)", 6, ES_NUMBER);
        hint(this, g, 8, 1, "A safety limit for one transmission, 10 to 1800 seconds.");
        refresh_ports();
    }
    void logbook(Grid* g) {
        Grid* a = g->add_group(group(" OpenLogBook's main log "), 0, 0, EW, 2, 1, {0, 0, 0, S(6)});
        a->col_weight(1, 1);
        a->vgap = S(4);
        tick(a, 0, "olb_on", "Give contacts to OpenLogBook");
        entry(a, 1, "olb_addr", "Address", 18);
        entry(a, 2, "olb_port", "UDP port", 8, ES_NUMBER);
        hint(this, a, 3, 0, "In OpenLogBook turn on Tools > External Logging. Contacts then go to its log at once: OpenLogBook looks the station up and saves it. "
                            "127.0.0.1 is this computer. The port is the one in its Settings > External. When another program, such as WSJT-X, logs there too, turn that off while OpenRTTY runs.", 3, 2);
        Grid* b = g->add_group(group(" Contests and earlier contacts "), 1, 0, EW, 2);
        b->col_weight(1, 1);
        b->vgap = S(4);
        tick(b, 0, "net_on", "Use OpenLogBook's shared log");
        entry(b, 1, "net_host", "Computer", 24);
        entry(b, 2, "net_code", "Code", 8, ES_NUMBER);
        hint(this, b, 3, 0, "In OpenLogBook choose Network > Server and enter the four digits it shows here. Leave Computer empty to find it by itself. OpenRTTY then puts contest "
                            "contacts in the log of the contest's own window in OpenLogBook (ARRL RTTY Roundup, NAQP RTTY, Weekly RTTY Test), knows its dupes, and shows your earlier contacts "
                            "with a station.", 4, 2);
        hint(this, g, 2, 0, "While OpenLogBook is closed your contacts wait in OpenRTTY. They are given to it later.", 1, 2);
    }
    void refresh_ports() {
        auto ports = list_ports();
        StrVec names;
        for (auto& [d, desc] : ports) names.push_back(d + "  (" + u::replace_all(desc, " (" + d + ")", "") + ")");
        for (HWND h : ports_) {
            Str now = text(h);
            set_combo_values(h, names);
            for (auto& n : names) if (!now.empty() && u::starts(n, u::split(now, ' ')[0] + " ")) now = n;
            set_text(h, now);
        }
    }
    void interface_changed() {
        const Str k = chosen("rig_type");
        cat_->enable(k == "cat");
        net_->enable(k == "flrig" || k == "rigctld");
    }
    void keying_changed() {
        const Str p = chosen("ptt");
        enable(v_["ptt_port"], p == "rts" || p == "dtr");
        fsk_->enable(chosen("method") == "fsk");
    }
    void model_changed(bool force) {
        const RadioDef* d = radio_by_name(combo_text(model_));
        if (!d) return;
        if (force || text(v_["cat_baud"]).empty()) set_text(v_["cat_baud"], std::to_string(d->baud));
        if (force || u::get(s_, "cat_stopbits").empty()) set_combo(options_["cat_stopbits"].first, std::to_string(d->stopbits));
        if (d->protocol != "icom") { if (force) set_text(v_["cat_civ"], ""); }
        else if (force || text(v_["cat_civ"]).empty()) set_text(v_["cat_civ"], d->civ);
        set_text(note_, d->note.empty() ? Str() : "Tip: " + d->note);
    }
    void backup(Grid* g) {
        g->col_weight(1, 1);
        add_label(this, g, 0, 0, "Backup folder");
        Grid* f = g->add_grid(0, 1, EW);
        f->col_weight(0, 1);
        f->hgap = S(6);
        f->add(v_["backup_dir"] = edit(u::get(s_, "backup_dir")), 0, 0, edit_w(50), edit_h(), EW);
        f->add(button("Browse...", [this]() {
            Str init = text(v_["backup_dir"]);
            if (init.empty()) init = u::env("USERPROFILE");
            const Str d = pick_folder(this, "Choose the backup folder", init);
            if (!d.empty()) set_text(v_["backup_dir"], d);
        }), 0, 1, button_w("Browse..."), button_h(), W_);
        hint(this, g, 1, 1, "Best on another drive, a USB stick or a folder that is copied to the cloud (OneDrive, Dropbox). Empty: no backups by themselves.");
        tick(g, 2, "backup_startup", "Back up when OpenRTTY starts");
        tick(g, 3, "backup_shutdown", "Back up when OpenRTTY closes");
        tick(g, 4, "backup_adif", "Also save the log as an ADIF file with each backup");
        add_label(this, g, 5, 0, "Keep the newest");
        Grid* k = g->add_grid(5, 1, W_);
        k->hgap = S(6);
        k->add(v_["backup_keep"] = edit(u::get(s_, "backup_keep"), ES_NUMBER), 0, 0, edit_w(6), edit_h(), W_);
        add_label(this, k, 0, 1, "backups (older ones are deleted by themselves)", W_);
        add_label(this, g, 6, 0, "Last backup");
        const Str last = u::get(s_, "last_backup");
        last_ = label(last.empty() ? Str("never") : last, nullptr, SS_CENTERIMAGE);
        g->add(last_, 6, 1, S(400), edit_h(), W_);
        Grid* b = g->add_grid(7, 1, W_, 1, 1, {0, S(8), 0, 0});
        b->hgap = S(6);
        b->add(button("Back up now", [this]() {
            const Settings d = taken();
            try { for (auto key : {"backup_dir", "backup_startup", "backup_shutdown", "backup_adif", "backup_keep"}) app_->store.put({{key, u::get(d, key)}}); app_->store.save(1500); }
            catch (std::exception& e) { error(this, e.what()); return; }
            if (app_->store.get("backup_dir").empty()) { warn(this, "Choose a backup folder first."); return; }
            if (app_->auto_backup("manual", true)) set_text(last_, app_->store.get("last_backup"));
        }), 0, 0, button_w("Back up now"), button_h(), W_);
        b->add(button("Open the folder", [this]() { const Str d = u::trim(text(v_["backup_dir"])); if (u::dir_exists(d)) u::open_shell(d); }), 0, 1, button_w("Open the folder"), button_h(), W_);
        b->add(button("Restore from a backup...", [this]() { App* a = app_; close(0); a->restore_backup(); }), 0, 2, button_w("Restore from a backup..."), button_h(), W_);
        hint(this, g, 8, 1, "A backup holds your settings, messages, presets and all contacts. The lookup passwords in it are locked to your Windows account.", 2);
    }
    static Str only_port(const Str& t) { return u::upper(u::split(u::trim(t) + " ", ' ')[0]); }
    Settings taken() {
        Settings d;
        for (auto& [k, h] : v_) d[k] = u::ends(k, "_port") && k != "rig_port" && k != "olb_port" ? only_port(text(h)) : u::trim(text(h));
        for (auto& [k, h] : c_) d[k] = checked(h) ? "1" : "0";
        for (auto& [k, x] : options_) d[k] = chosen(k);
        d["cat_model"] = combo_text(model_);
        for (auto k : {"qrz_pass", "hamqth_pass"}) {
            const Str kept = app_->store.get(k), now = text(v_[k]);
            d[k] = secret_read(kept) == now ? kept : secret_keep(now);
        }
        d[app_->level_key()] = std::to_string(SendMessageW(level_, TBM_GETPOS, 0, 0));
        return d;
    }
    void test() {
        if (air_) return;
        Settings s = taken();
        set_text(result_, "Testing...");
        app_->radio.stop();                                  // the port can be open only once
        HWND me = hwnd;
        App* app = app_;
        auto done = [this, me, app](const Str& r) {
            if (IsWindow(me) && Window::from(me) == this) set_text(result_, r);
            app->radio.start(app->store.all());
        };
        run_bg<Str>([s]() {
            auto rig = make_cat_rig(s);
            RigReading r;
            try { r = rig->read(); } catch (...) { rig->close(); throw; }
            rig->close();
            return "OK: " + freq_text(r.mhz) + " MHz  " + r.mode;
        }, done, [done](const Str& e) { done("Failed: " + e); });
    }
    void save() {
        air_off();
        const Settings d = taken();
        auto bad = [&](int page, const Str& key, const Str& why) { pages_.select(page); relayout(); SetFocus(v_[key]); warn(this, why); };
        const Str call = u::get(d, "station_callsign"), grid = u::get(d, "my_gridsquare"), st = u::get(d, "my_state"), zone = u::get(d, "my_zone");
        if (!call.empty() && !call_valid(call)) return bad(0, "station_callsign", call + " does not look like a callsign.");
        if (!st.empty() && !is_place(st)) return bad(0, "my_state", st + " is not a state or province of two letters. Leave it empty outside the USA and Canada.");
        if (!zone.empty() && (u::to_int(zone).value_or(0) < 1 || u::to_int(zone).value_or(0) > 40)) return bad(0, "my_zone", "CQ zones are 1 to 40.");
        if (u::get(d, "rig_type") == "cat" && u::get(d, "cat_port").empty()) return bad(2, "cat_port", "Choose the COM port of the radio.");
        if (!u::get(d, "rig_power").empty()) {
            const RadioDef* def = radio_by_name(u::get(d, "cat_model"));
            const int w = (int)u::to_int(u::get(d, "rig_power")).value_or(0), top = u::get(d, "rig_type") == "cat" && def && def->max_power ? def->max_power : 200;
            if (w < 1 || w > top) return bad(2, "rig_power", u::fmt("The power of this radio is 1 to %d watts. Leave it empty to leave the power alone.", top));
        }
        const Str pp = u::get(d, "ptt_port").empty() ? u::get(d, "cat_port") : u::get(d, "ptt_port"), fp = u::get(d, "fsk_port").empty() ? u::get(d, "cat_port") : u::get(d, "fsk_port");
        if (u::get(d, "method") == "fsk" && u::get(d, "ptt") == u::get(d, "fsk_line") && pp == fp) return bad(3, "fsk_port", "The same line cannot put the radio on the air and send the letters. Choose RTS for one and DTR for the other.");
        if (!u::get(d, "backup_keep").empty() && u::to_int(u::get(d, "backup_keep")).value_or(0) < 1) return bad(6, "backup_keep", "Keep at least one backup.");
        if (u::get(d, "net_on") == "1" && (u::get(d, "net_code").size() != 4)) return bad(4, "net_code", "Enter the four digits that OpenLogBook shows in Network > Server.");
        const Settings was = app_->store.all();
        try { app_->store.set(d); } catch (std::exception& e) { error(this, e.what()); return; }
        App* app = app_;
        close(1);
        app->settings_changed(was);
    }
    App* app_;
    Settings s_;
    Pages pages_;
    std::map<Str, HWND> v_, c_;
    std::map<Str, std::pair<HWND, Options>> options_;
    std::vector<HWND> ports_;
    Grid *cat_ = nullptr, *net_ = nullptr, *fsk_ = nullptr;
    Str olb_name_;                                           // the output of OpenLogBook's Voice Key
    bool air_ = false;                                       // the test on the air runs
    double air_until_ = 0;
    HWND air_btn_ = nullptr, percent_ = nullptr, try_ = nullptr, tried_ = nullptr, about_ = nullptr;
    HWND last_ = nullptr;
    HWND book_btn_ = nullptr, book_lbl_ = nullptr;           // the callbook without OpenLogBook
    bool book_ran_ = false;
    HWND model_ = nullptr, note_ = nullptr, result_ = nullptr, level_ = nullptr;
};

class MacroDialog : public Window {
public:
    explicit MacroDialog(App* app) : app_(app), bank_(std::clamp(app->store.num(app->psk() ? "bank_psk" : "bank"), 0, 3)) {
        create("Messages F1 to F12", 860, 440, app, true, true, 620, 440);
        root.margin = S(10);
        root.col_weight(0, 1);
        root.vgap = S(6);
        for (int b = 0; b < 4; b++) for (int i = 0; i < MACROS; i++) all_[b][i] = macro(app->store, b, i);
        Grid* t = root.add_grid(0, 0, EW);
        t->hgap = S(8);
        add_label(this, t, 0, 0, "Set");
        pick_ = combo(BANKS(), false, BANKS()[bank_], [this]() { take(); bank_ = (int)SendMessageW(pick_, CB_GETCURSEL, 0, 0); fill(); });
        t->add(pick_, 0, 1, edit_w(30) + S(18), edit_h(), W_);
        t->add(button("The usual messages again", [this]() { for (int i = 0; i < MACROS; i++) all_[bank_][i] = usual_macro(bank_, i); fill(); }), 0, 2, button_w("The usual messages again"), button_h(), W_);
        Grid* g = root.add_grid(1, 0, EW);
        g->col_weight(2, 1);
        g->hgap = S(6);
        g->vgap = S(3);
        for (int i = 0; i < MACROS; i++) {
            add_label(this, g, i, 0, "F" + std::to_string(i + 1));
            g->add(label_[i] = edit(""), i, 1, edit_w(12), edit_h(), W_);
            g->add(text_[i] = edit("", ES_AUTOHSCROLL), i, 2, S(560), edit_h(), EW);
        }
        HWND h = label("{MYCALL} your call   {CALL} the other station   {RST} report   {EXCH} what the contest wants from you   {NR} your number   {NAME} the other one's name\n"
                       "{MYNAME} {MYQTH} {MYSTATE} {GRID} {ZONE} {RIG} {ANT} {POWER} from your settings   {LOG} log the contact   {CLEAR} empty the form   \\n new line", f_small);
        color(h, GREY);
        root.add(h, 2, 0, S(760), line_h(f_small) * 3, EW);
        ok_cancel(this, 3, [this]() { save(); });
        fill();
        fit_window(this);
    }
private:
    void take() { for (int i = 0; i < MACROS; i++) all_[bank_][i] = {u::trim(text(label_[i])), text(text_[i])}; }
    void fill() { for (int i = 0; i < MACROS; i++) { set_text(label_[i], all_[bank_][i].label); set_text(text_[i], all_[bank_][i].text); } }
    void save() {
        take();
        Settings d;
        d[app_->psk() ? "bank_psk" : "bank"] = std::to_string(bank_);
        for (int b = 0; b < 4; b++) for (int i = 0; i < MACROS; i++) { d[macro_key(b, i, "label")] = all_[b][i].label; d[macro_key(b, i, "text")] = all_[b][i].text; }
        try { app_->store.set(d); } catch (std::exception& e) { error(this, e.what()); return; }
        app_->fill_macros();
        close(1);
    }
    App* app_;
    int bank_;
    Macro all_[4][MACROS];
    HWND pick_ = nullptr, label_[MACROS] = {}, text_[MACROS] = {};
};

class ContestDialog : public Window {
public:
    explicit ContestDialog(App* app) : app_(app) {
        const Settings s = app->store.all();
        const Contest& c = app->contest();
        create("Contest settings", 660, 230, app, false, true);
        root.margin = S(10);
        root.col_weight(0, 1);
        Grid* g = root.add_grid(0, 0, EW);
        g->vgap = S(4);
        g->col_weight(1, 1);
        add_label(this, g, 0, 0, "Contest");
        add_label(this, g, 0, 1, c.title, W_, f_bold);
        int r = 1;
        auto row = [&](const Str& key, const Str& title, int chars, DWORD style) { add_label(this, g, r, 0, title); g->add(v_[key] = edit(u::get(s, key), style), r++, 1, edit_w(chars), edit_h(), W_); };
        row("next_nr", "Next number to send", 8, ES_NUMBER);
        row("contest_exchange", "Exchange you send", 24, ES_UPPERCASE);
        row("contest_id", "Contest name in the log", 24, ES_UPPERCASE);
        enable(v_["next_nr"], c.nr);
        enable(v_["contest_exchange"], c.sends == Contest::TEXT);
        enable(v_["contest_id"], c.id.empty() && !c.key.empty());
        hint(this, g, r++, 0, "Choose the contest in the Contest menu. The state, name and zone you send come from Settings > Station. Set the number to 1 before a new contest.\n"
                              "The name in the log is the ADIF contest ID, for example BARTG-RTTY; it is asked for only at the two \"Other contest\" choices.", 4, 2);
        ok_cancel(this, 1, [this]() {
            const int n = (int)u::to_int(text(v_["next_nr"])).value_or(0);
            if (n < 1) { warn(this, "The next number is at least 1."); return; }
            try { app_->store.set({{"next_nr", std::to_string(n)}, {"contest_exchange", u::trim(text(v_["contest_exchange"]))}, {"contest_id", u::trim(text(v_["contest_id"]))}}); }
            catch (std::exception& e) { error(this, e.what()); return; }
            app_->contest_changed();
            close(1);
        });
        fit_window(this);
    }
private:
    App* app_;
    std::map<Str, HWND> v_;
};

class RowDialog : public Window {
public:
    RowDialog(App* app, Row& q) : q_(q) {
        create("Edit contact - " + u::get(q, "call"), 560, 290, app, false, true);
        root.margin = S(10);
        root.col_weight(0, 1);
        Grid* g = root.add_grid(0, 0, EW);
        g->vgap = S(4);
        g->hgap = S(4);
        static const std::vector<std::tuple<Str, Str, DWORD>> F = {{"call", "Callsign", ES_UPPERCASE}, {"name", "Name", 0}, {"qso_date", "Date (YYYYMMDD)", ES_NUMBER}, {"time_on", "UTC (HHMMSS)", ES_NUMBER},
            {"freq", "Frequency (MHz)", 0}, {"tx_pwr", "Power (W)", 0}, {"rst_sent", "RST sent", 0}, {"rst_rcvd", "RST received", 0}, {"stx", "Number sent", ES_NUMBER}, {"srx", "Number received", ES_NUMBER},
            {"_mode", "Mode", ES_UPPERCASE}, {"stx_string", "Exchange sent", ES_UPPERCASE}, {"srx_string", "Exchange received", ES_UPPERCASE}, {"state", "State / province", ES_UPPERCASE}, {"gridsquare", "Grid", 0}, {"comment", "Comment", 0}};
        int i = 0;
        for (auto& [k, t, style] : F) {
            add_label(this, g, i / 2, i % 2 * 2, t);
            g->add(v_[k] = edit(k == "_mode" ? (u::get(q, "submode").empty() ? u::get(q, "mode") : u::get(q, "submode")) : u::get(q, k), style), i / 2, i % 2 * 2 + 1, edit_w(20), edit_h(), W_);
            i++;
        }
        ok_cancel(this, 1, [this]() {
            const Str mode = u::upper(u::trim(text(v_["_mode"])));
            if (mode != "RTTY" && mode != "PSK31") { warn(this, "The mode is RTTY or PSK31."); return; }
            Row x = q_;
            for (auto& [k, h] : v_) { const Str t = u::trim(text(h)); if (t.empty()) x.erase(k); else x[k] = t; }
            if (!call_valid(u::get(x, "call"))) { warn(this, "Enter a callsign."); return; }
            if (u::get(x, "qso_date").size() != 8 || (u::get(x, "time_on").size() != 6 && u::get(x, "time_on").size() != 4)) { warn(this, "The date is 8 digits, the time 4 or 6."); return; }
            const auto f = u::to_double(u::get(x, "freq"));
            const Str band = f ? freq_to_band(*f) : Str();
            if (band.empty()) { warn(this, "The frequency is not in an amateur band."); return; }
            x["band"] = band;
            x.erase("_mode");
            x.erase("submode");
            x["mode"] = mode == "PSK31" ? "PSK" : mode;
            if (mode == "PSK31") x["submode"] = mode;
            q_ = x;
            close(1);
        });
        fit_window(this);
    }
private:
    Row& q_;
    std::map<Str, HWND> v_;
};

// What a backup holds, and which part of it comes back
class RestoreDialog : public Window {
public:
    RestoreDialog(App* app, const Str& file, const Backup& b) {
        create("Restore from a backup", 560, 230, app, false, true);
        root.margin = S(12);
        root.col_weight(0, 1);
        root.vgap = S(4);
        const Str about = u::basename(file) + "\nMade " + b.made + " by OpenRTTY " + b.version + (u::get(b.settings, "station_callsign").empty() ? "" : " for " + u::get(b.settings, "station_callsign"));
        root.add(label(about), 0, 0, S(520), line_h() * 2 + S(6), EW);
        const Str c = u::fmt("The log: %d contacts, in place of the %d there are now", (int)b.contacts.size(), (int)app->store.contacts.size()), s = "The settings, with the messages on F1 to F12 and the presets";
        rows_ = check(c, true);
        root.add(rows_, 1, 0, text_w(c) + S(26), edit_h(), W_);
        settings_ = check(s, true);
        root.add(settings_, 2, 0, text_w(s) + S(26), edit_h(), W_);
        HWND h = label("What there is now is saved first in the data folder (before_restore_...backup), so this can be undone.\nPasswords come back only on the same Windows account; elsewhere enter them again.", f_small);
        color(h, GREY);
        root.add(h, 3, 0, S(520), line_h(f_small) * 3 + S(4), EW);
        Grid* g = root.add_grid(4, 0, E_, 1, 1, {0, S(8), 0, 0});
        g->hgap = S(8);
        g->add(button("Restore", [this]() { contacts = checked(rows_); settings = checked(settings_); if (contacts || settings) close(1); }, true), 0, 0, S(100), button_h(), E_);
        g->add(button("Cancel", [this]() { close(0); }), 0, 1, S(100), button_h(), E_);
        fit_window(this);
    }
    bool contacts = false, settings = false;
private:
    HWND rows_ = nullptr, settings_ = nullptr;
};
}  // namespace

void open_settings(App* app, int page) {
    if (app->engine.sending()) { app->status("Stop sending first (Esc).", true); return; }
    SettingsDialog d(app, page);
    d.run_modal();
}
void open_macros(App* app) { MacroDialog d(app); d.run_modal(); }
void open_contest_settings(App* app) { ContestDialog d(app); d.run_modal(); }
bool edit_row(App* app, Row& q) { RowDialog d(app, q); return d.run_modal() == 1; }
bool ask_restore(App* app, const Str& file, const Backup& b, bool& contacts, bool& settings) {
    RestoreDialog d(app, file, b);
    const bool yes = d.run_modal() == 1;
    contacts = d.contacts;
    settings = d.settings;
    return yes;
}

// The main window: its menus, its boxes and what is drawn in them.
#include "app.h"
#include "shared/bands.h"
#include <algorithm>
#include <cmath>

using namespace ui;
using namespace Gdiplus;

static Color gp(COLORREF c, BYTE a = 255) { return Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

struct Choice { int id; const char* text; const char* value; };
static const std::vector<Choice> SPEEDS = {{300, "45.45 baud (the usual one)", "45.45"}, {301, "50 baud", "50"}, {302, "75 baud", "75"}, {303, "100 baud", "100"}};
static const std::vector<Choice> SHIFTS = {{310, "170 Hz (the usual one)", "170"}, {311, "200 Hz", "200"}, {312, "425 Hz", "425"}, {313, "450 Hz", "450"}, {314, "850 Hz", "850"}};
static const std::vector<Choice> TICKS = {{320, "Automatic frequency control (AFC)", "afc"}, {321, "Reverse (mark and space the other way round)", "reverse"},
    {322, "Send where I sent before (lock TX)", "tx_lock"}, {323, "Letters again after a space, receiving (USOS)", "usos_rx"}, {324, "Letters again after a space, sending", "usos_tx"},
    {325, "Idle signals while I think (diddle)", "diddle"}, {326, "European figures (ITA2)", "ita2"}, {327, "The report I send (RST, RSQ) by itself, as measured", "rst_auto"}};
struct Place { int id; const char* text; double dial; };
// the usual part of each band; the radio is set to this
static const std::vector<Place> PLACES = {{400, "80 m    3.585", 3.585}, {401, "40 m    7.045", 7.045}, {402, "40 m    7.085", 7.085}, {403, "30 m    10.142", 10.142}, {404, "20 m    14.085", 14.085},
    {405, "17 m    18.105", 18.105}, {406, "15 m    21.085", 21.085}, {407, "12 m    24.925", 24.925}, {408, "10 m    28.085", 28.085}};

static const std::vector<Place> PSK_PLACES = {{420, "160 m    1.838", 1.838}, {421, "80 m    3.580", 3.580}, {422, "40 m    7.070  (Americas)", 7.070}, {423, "40 m    7.040  (Europe, Africa)", 7.040}, {424, "30 m    10.142", 10.142},
    {425, "20 m    14.070", 14.070}, {426, "17 m    18.100", 18.100}, {427, "15 m    21.070", 21.070}, {428, "12 m    24.920", 24.920}, {429, "10 m    28.120", 28.120}, {430, "6 m    50.290", 50.290}};

void App::build_menu() {
    menu_ = CreateMenu();
    auto sub = [&](const char* t) { HMENU m = CreatePopupMenu(); AppendMenuW(menu_, MF_POPUP, (UINT_PTR)m, u::W(t).c_str()); return m; };
    auto in = [&](HMENU p, const char* t) { HMENU m = CreatePopupMenu(); AppendMenuW(p, MF_POPUP, (UINT_PTR)m, u::W(t).c_str()); return m; };
    auto item = [&](HMENU m, int id, const Str& t, std::function<void()> f) { AppendMenuW(m, MF_STRING, id, u::W(t).c_str()); on_menu(id, f); };
    auto line = [](HMENU m) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); };
    HMENU m = sub("File");
    item(m, 100, "Export ADIF...", [this]() { export_file(false); });
    item(m, 101, "Export Cabrillo...", [this]() { export_file(true); });
    HMENU bk = in(m, "Backup");
    item(bk, 105, "Back up now (to the backup folder)", [this]() { auto_backup("manual", true); });
    item(bk, 106, "Save a backup copy as...", [this]() { backup_as(); });
    item(bk, 107, "Restore from a backup...", [this]() { restore_backup(); });
    item(bk, 108, "Backup settings...", [this]() { open_settings(this, 6); });
    line(m);
    item(m, 102, "Send waiting contacts to OpenLogBook", [this]() { flying_.clear(); hand_over_waiting(); });
    item(m, 103, "Open the data folder", []() { u::open_shell(u::data_dir()); });
    item(m, 119, "Play back a recording...", [this]() { choose_recording(); });
    item(m, 109, "Open the recordings folder", [this]() { u::make_dirs(record_folder()); u::open_shell(record_folder()); });
    line(m);
    item(m, 104, "Exit", [this]() { PostMessageW(hwnd, WM_CLOSE, 0, 0); });
    m = sub("Edit");
    item(m, 110, "Edit contact...", [this]() { edit_contact(); });
    item(m, 111, "Delete contacts", [this]() { delete_contacts(); });
    line(m);
    item(m, 112, "Copy the received text", [this]() { CHARRANGE was; SendMessageW(rx_, EM_EXGETSEL, 0, (LPARAM)&was); SendMessageW(rx_, EM_SETSEL, 0, -1); SendMessageW(rx_, WM_COPY, 0, 0); SendMessageW(rx_, EM_EXSETSEL, 0, (LPARAM)&was); });
    item(m, 113, "Clear the received text", [this]() { clear_text(); });
    m = sub("View");
    HMENU k = in(m, "Color scheme");
    int id = 120;
    for (auto& [name, x] : color_schemes()) { const Str n = name; item(k, id++, n, [this, n]() { store.set("color_scheme", n); set_theme(n, store.on("night")); show_menu_state(); }); }
    item(m, 130, "Dark", [this]() { store.set("night", store.on("night") ? "0" : "1"); set_theme(store.get("color_scheme"), store.on("night")); show_menu_state(); });
    line(m);
    k = in(m, "Date and time in the received text");
    id = 140;
    for (auto& s : STAMPS) { const Str v = s.key; item(k, id++, s.name, [this, v]() { store.set("stamp", v); show_menu_state(); status("New messages begin with [" + stamp_text(u::to_epoch(u::utc_now()), store.get("time_zone") == "LOCAL" ? 'L' : 'Z') + (store.on("stamp_hz") ? " 1500 Hz]" : "]")); }); }
    item(m, 149, "Offset frequency in the received text", [this]() { store.set("stamp_hz", store.on("stamp_hz") ? "0" : "1"); show_menu_state(); });
    m = sub("Modem");
    item(m, 333, "RTTY\tCtrl+M", [this]() { set_op_mode(false, 0, true); });
    item(m, 334, "PSK31 (BPSK31)\tCtrl+M", [this]() { set_op_mode(true, 0, true); });
    item(m, 335, "Change between them by itself (Auto)", [this]() { set_option("auto_mode", store.on("auto_mode") ? "0" : "1"); });
    line(m);
    for (auto& t : TICKS) { const Str key = t.value; item(m, t.id, t.text, [this, key]() { set_option(key, store.on(key) ? "0" : "1"); }); if (t.id == 322) line(m); }
    line(m);
    k = in(m, "Speed");
    for (auto& c : SPEEDS) { const Str v = c.value; item(k, c.id, c.text, [this, v]() { set_option("baud", v); }); }
    k = in(m, "Shift");
    for (auto& c : SHIFTS) { const Str v = c.value; item(k, c.id, c.text, [this, v]() { set_option("shift", v); }); }
    line(m);
    item(m, 330, "Find a signal\tCtrl+F", [this]() { find_signal(middle_, 1200); });
    item(m, 331, "Usual tones (RTTY 2125 Hz, PSK31 1500 Hz)", [this]() { if (psk()) tune_sound(1500); else tune_sound(2125 + store.num("shift") / 2.0 * (rig_.connected && fsk_mode(rig_.mode) && inverted() ? -1 : 1)); });
    item(m, 332, "Send a test signal for 15 seconds, to set the level", [this]() { toggle_tune(); });
    m = sub("Radio");
    item(m, 340, "Put the radio in the mode for RTTY or PSK31", [this]() { radio_mode(); });
    item(m, 347, "Sound in LSB-D (usual for RTTY)", [this]() { sideband("LSB"); });
    item(m, 348, "Sound in USB-D (usual for PSK31)", [this]() { sideband("USB"); });
    line(m);
    item(m, 341, "Bring the signal to the usual tones (tunes the radio)\tCtrl+N", [this]() { net_radio(); });
    k = in(m, "Go to the RTTY part of a band");
    for (auto& p : PLACES) { const double f = p.dial; item(k, p.id, p.text, [this, f]() { if (psk()) set_op_mode(false, 2210, true); tune_radio(f, true); }); }
    k = in(m, "Go to the PSK31 part of a band");
    for (auto& p : PSK_PLACES) { const double f = p.dial; item(k, p.id, p.text, [this, f]() { if (!psk()) set_op_mode(true, 1500, true); tune_radio(f, true); }); }
    line(m);
    item(m, 345, "Set the radio to take data sound from USB", [this]() {
        if (engine.sending()) { status("The radio is transmitting.", true); return; }
        radio.sound_from_usb([this](const Str& t, bool bad) { ui::post([this, t, bad]() { status(t, bad); }); });
    });
    item(m, 342, "Connect again", [this]() { radio.start(store.all()); });
    m = sub("Contest");
    id = 200;
    for (auto& c : contests()) { const Str key = c.key; item(m, id++, c.title, [this, key]() { store.set({{"contest", key}, {"bank", key.empty() ? "0" : store.get("bank") == "0" ? "1" : store.get("bank")}}); contest_changed(); }); }
    line(m);
    item(m, 230, "Contest settings...", [this]() { open_contest_settings(this); });
    m = sub("Settings");
    id = 240;
    for (auto t : {"Station...", "Sound...", "Radio...", "Keying...", "OpenLogBook...", "Lookup...", "Backup..."}) { const int page = id - 240; item(m, id++, t, [this, page]() { open_settings(this, page); }); }
    line(m);
    item(m, 250, "Messages F1 to F12...", [this]() { open_macros(this); });
    item(m, 251, "F1 to F12 send at once", [this]() { set_option("fkeys_send", store.on("fkeys_send") ? "0" : "1"); });
    m = sub("Help");
    item(m, 260, "User's Guide", [this]() { open_guide(); });
    item(m, 261, "About OpenRTTY", [this]() {
        info(this, "OpenRTTY " APP_VERSION "\nRTTY and PSK31 for amateur radio, by AD8MP\n\nIt receives and sends RTTY and PSK31 with the sound of your radio, RTTY also by FSK, reads and tunes "
                   "the radio, and puts your contacts in OpenLogBook.\n\nThe window, the radio control and the sound come from OpenLogBook. Radio data: wfview, (C) W6EL and M0VSE, GPL v3, and Hamlib, (C) the Hamlib Group, LGPL v2.1.\n\n"
                   "Free software under the GNU GPL v3. See LICENSE.", "About OpenRTTY");
    });
    SetMenu(hwnd, menu_);
}
void App::show_menu_state() {
    auto tick = [&](int id, bool on) { CheckMenuItem(menu_, id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED)); };
    for (auto& t : TICKS) tick(t.id, store.on(t.value));
    for (auto& c : SPEEDS) tick(c.id, store.get("baud") == c.value);
    for (auto& c : SHIFTS) tick(c.id, store.get("shift") == c.value);
    int id = 120;
    for (auto& [name, x] : color_schemes()) tick(id++, store.get("color_scheme") == name);
    tick(130, store.on("night"));
    id = 140;
    for (auto& s : STAMPS) tick(id++, store.get("stamp") == s.key);
    tick(149, store.on("stamp_hz"));
    tick(251, store.on("fkeys_send"));
    CheckMenuRadioItem(menu_, 347, 348, side() == "USB" ? 348 : 347, MF_BYCOMMAND);
    id = 200;
    for (auto& c : contests()) tick(id++, store.get("contest") == c.key);
    CheckMenuRadioItem(menu_, 333, 334, psk() ? 334 : 333, MF_BYCOMMAND);
    tick(335, store.on("auto_mode"));
    set_check(auto_, store.on("auto_mode"));
    set_check(afc_, store.on("afc"));
    set_check(rev_, store.on("reverse"));
    set_check(lock_, store.on("tx_lock"));
}

void App::build_ui() {
    root.margin = S(8);
    root.vgap = S(4);
    root.hgap = S(8);
    root.col_weight(0, 1);
    root.row_weight(0, 3);
    root.row_weight(2, 1);
    const int lh = line_h(f_small), eh = edit_h(), bh = button_h();
    Grid* top = root.add_grid(0, 0, NSEW);
    top->col_weight(1, 1);
    top->row_weight(0, 1);
    top->hgap = S(8);

    // ---- left: the contact
    Grid* left = top->add_group(group(" New Contact "), 0, 0, NSEW);
    left->vgap = S(3);
    left->col_weight(0, 1);
    left->row_weight(6, 1);
    form_ = left->add_grid(0, 0, EW);
    form_->hgap = S(6);
    form_->vgap = S(2);
    form_->equal = 4;
    form_->equal_w = S(330);
    auto box = [&](const Str& key, const Str& title, int r, int c, int cs, DWORD style = ES_UPPERCASE, HFONT f = nullptr) {
        lbl_[key] = label(title, f_small, SS_ENDELLIPSIS);
        fld_[key] = edit("", style, f);
        form_->add(lbl_[key], r * 2, c, S(40), lh, EW, cs);
        form_->add(fld_[key], r * 2 + 1, c, S(40), edit_h(f), EW, cs);
    };
    box("call", "Callsign", 0, 0, 2, ES_UPPERCASE, f_call);
    dupe_ = label("", f_small_bold, SS_ENDELLIPSIS);
    color(dupe_, RGB(0xb0, 0, 0));
    form_->add(dupe_, 0, 1, S(40), lh, EW);
    box("name", "Name", 0, 2, 2);
    box("rst_sent", "RST Sent", 1, 0, 1);
    box("rst_rcvd", "RST Rcvd", 1, 1, 1);
    box("stx", "Nr Sent", 1, 2, 1, ES_NUMBER);
    box("srx", "Nr Rcvd", 1, 3, 1, ES_NUMBER);
    box("qth", "State/Prov", 2, 0, 1);
    box("zone", "CQ Zone", 2, 1, 1, ES_NUMBER);
    box("exch", "Exch Rcvd", 2, 2, 2);
    box("freq", "Freq (MHz)", 3, 0, 2, 0);
    box("grid", "Grid", 3, 2, 1);
    box("pwr", "Power (W)", 3, 3, 1, ES_NUMBER);
    box("comment", "Comment", 4, 0, 4, 0);
    set_text(fld_["pwr"], store.get("tx_pwr"));
    set_text(fld_["freq"], store.get("last_freq"));
    on_command(fld_["call"], [this](int code) { if (code == EN_CHANGE) call_typed(); });
    Grid* b = left->add_grid(1, 0, EW, 1, 1, {0, S(3), 0, 0});
    b->hgap = S(4);
    HWND lb = button("Log QSO  (Enter)", [this]() { log_contact(); });
    SendMessageW(lb, WM_SETFONT, (WPARAM)f_bold, TRUE);
    b->add(lb, 0, 0, text_w("Log QSO  (Enter)", f_bold) + S(24), bh, W_);
    b->add(button("Clear (Esc)", [this]() { clear_form(); }), 0, 1, button_w("Clear (Esc)"), bh, W_);
    b->col_weight(2, 1);
    sends_ = label("", f_small_bold, SS_ENDELLIPSIS | SS_CENTERIMAGE);
    left->add(sends_, 2, 0, S(330), lh + S(4), EW);
    info_ = label("", f_small, SS_NOPREFIX);
    left->add(info_, 3, 0, S(330), lh * 4 + S(4), EW);
    clock_ = label("", f_mono_big);
    left->add(clock_, 4, 0, S(330), line_h(f_mono_big), EW);
    lbl_["prev"] = label("Previous QSOs with this station", f_small, SS_ENDELLIPSIS);
    left->add(lbl_["prev"], 5, 0, S(330), lh, EW);
    prev_.attach(this, listview(LVS_NOSORTHEADER));
    prev_.columns({"Date", "UTC", "Band", "Mode", "Rcvd"}, {84, 50, 50, 64, 50});
    prev_.sortable = false;
    left->add(prev_.hwnd, 6, 0, S(330), S(60), NSEW);

    // ---- right: the signal and the text
    Grid* right = top->add_grid(0, 1, NSEW);
    right->vgap = S(4);
    right->col_weight(0, 1);
    right->row_weight(2, 3);
    right->row_weight(3, 1);
    Grid* sig = right->add_grid(0, 0, EW);
    sig->hgap = S(6);
    sig->col_weight(0, 1);
    fall_.create(this);
    fall_.cursor = LoadCursor(nullptr, IDC_CROSS);
    fall_.paint = [this](Graphics& g, int w, int h) { draw_waterfall(g, w, h); };
    fall_.click = [this](int x, int) {
        RECT r;
        GetClientRect(fall_.hwnd, &r);
        clicked_band(300 + 3000.0 * x / std::max(1L, r.right));
    };
    sig->add(fall_.hwnd, 0, 0, S(480), S(120), EW);
    cross_box_.create(this);
    cross_box_.paint = [this](Graphics& g, int w, int h) { draw_cross(g, w, h); };
    sig->add(cross_box_.hwnd, 0, 1, S(120), S(120), W_);
    Grid* strip = right->add_grid(1, 0, EW);
    strip->hgap = S(14);
    strip->vgap = S(2);
    strip->col_weight(0, 1);
    Grid* ctl = strip->add_grid(0, 0, W_);
    ctl->hgap = S(6);
    ctl->give = S(12);
    int c = 0;
    ctl->add(button("Find signal", [this]() { find_signal(middle_, 1200); }), 0, c++, button_w("Find signal"), bh, W_);
    auto chk = [&](HWND& h, const Str& t, const Str& key) { h = check(t, store.on(key), [this, key]() { set_option(key, store.on(key) ? "0" : "1"); }); ctl->add(h, 0, c++, text_w(t) + S(24), bh, W_); };
    chk(afc_, "AFC", "afc");
    chk(rev_, "Reverse", "reverse");
    chk(lock_, "Lock TX", "tx_lock");
    side_btn_ = button("USB-D", [this]() { next_side(); });
    ctl->add(side_btn_, 0, c++, text_w("USB-D") + S(16), bh, W_);
    mode_btn_ = button(psk() ? "PSK31" : "RTTY", [this]() { set_op_mode(!psk(), 0, true); });
    SendMessageW(mode_btn_, WM_SETFONT, (WPARAM)f_bold, TRUE);
    ctl->add(mode_btn_, 0, c++, text_w("PSK31", f_bold) + S(20), bh, W_);
    chk(auto_, "Auto", "auto_mode");
    zone_btn_ = button(store.get("time_zone") == "LOCAL" ? "Local" : "UTC", [this]() { change_zone(); });
    ctl->add(zone_btn_, 0, c++, text_w("Local") + S(18), bh, W_);
    meter_.create(this);
    meter_.paint = [this](Graphics& g, int w, int h) {   // the sound level, and red when it is too much
        g.SetSmoothingMode(SmoothingModeNone);
        g.Clear(gp(paper(RGB(0xe6, 0xe6, 0xe6))));
        const double v = engine.level();
        const double x = v <= 0 ? 0 : std::clamp(1 + 20 * std::log10(v) / 60, 0.0, 1.0);
        SolidBrush br(gp(v > 0.95 ? RGB(0xe5, 0x39, 0x35) : v < 0.003 ? RGB(0xfb, 0xc0, 0x2d) : RGB(0x43, 0xa0, 0x47)));
        g.FillRectangle(&br, 0, 0, (int)(w * x), h);
        Pen p(gp(ink(RGB(0x90, 0x90, 0x90))));
        g.DrawRectangle(&p, 0, 0, w - 1, h - 1);
    };
    Grid* sm = strip->add_grid(0, 1, E_);
    sm->hgap = S(6);
    sm->col_weight(1, 1);
    sm->add(label("Sound", nullptr, SS_CENTERIMAGE), 0, 0, text_w("Sound"), S(20), W_);
    sm->add(meter_.hwnd, 0, 1, S(110), S(14), EW);
    Grid* dg = strip->add_grid(1, 0, EW, 2);              // the whole width: the dials fit in the smallest window
    dg->hgap = S(3);
    dg->give = S(6);
    dg->col_weight(2, 1);
    dg->add(button("Copy all text", [this]() { copy_text(); }), 0, 0, button_w("Copy all text"), bh, W_ | S_);
    dg->add(button("Clear", [this]() { clear_text(); }), 0, 1, button_w("Clear"), bh, W_ | S_);
    rec_btn_ = button("Record", [this]() { toggle_record(); });
    Grid* rg = dg->add_grid(0, 2, W_ | S_);
    rg->hgap = S(3);
    rg->add(rec_btn_, 0, 0, text_w("88:88") + S(32), bh, W_);
    play_btn_ = button("Play Back", [this]() { play_back(); });
    rg->add(play_btn_, 0, 1, text_w("88:88") + S(32), bh, W_);
    dg->add(spk_dial_.create(this), 0, 3, S(46), S(46), W_);
    spk_lbl_ = label("Speakers\n100 % SQL", f_small);
    dg->add(spk_lbl_, 0, 4, text_w("100 % SQL", f_small) + S(4), line_h(f_small) * 2 + S(2), W_);
    spk_dial_.show(store.num("spk_vol"));
    spk_dial_.on_turn = [this](int v, bool done) { speaker_turned(v, done); };
    spk_dial_.on_click = [this]() {
        keep_dials({{"spk_sq", store.on("spk_sq") ? "0" : "1"}});
        show_speaker();
        if (!spk_told_.empty()) status(spk_told_ + ".", true);
        else status(store.on("spk_sq") ? "The squelch also silences the speakers." : "The speakers play all that the radio hears, whatever the squelch does.");
    };
    show_speaker();
    dg->add(preset_dial_.create(this), 0, 5, S(54), S(54), W_);
    preset_lbl_ = label("Preset\nin use", f_small);
    dg->add(preset_lbl_, 0, 6, text_w("Preset", f_small) + S(3), line_h(f_small) * 2 + S(2), W_);
    preset_dial_.show(store.num("preset") - 1);
    preset_dial_.filled = [this](int at) { return preset(at).has_value(); };
    preset_dial_.on_move = [this](int at) { preset_moved(at); };
    preset_dial_.on_choose = [this](int at) { preset_chosen(at); };
    preset_dial_.on_keep = [this](int at) { preset_kept(at); };
    auto dial = [&](Dial& d, HWND& l, const Str& name, int at) {
        dg->add(d.create(this), 0, at, S(46), S(46), W_, 1, 1, {S(4), 0, 0, 0});
        l = label(name + "\n100 %", f_small);
        dg->add(l, 0, at + 1, text_w(name, f_small) + S(3), line_h(f_small) * 2 + S(2), W_);
    };
    dial(out_dial_, out_lbl_, "Output", 7);
    dial(in_dial_, in_lbl_, "Input", 9);
    dial(sq_dial_, sq_lbl_, "Squelch", 11);
    sq_dial_.show(store.num("squelch"));
    out_dial_.on_turn = [this](int v, bool done) { output_turned(v, done); };
    in_dial_.on_turn = [this](int v, bool done) { input_turned(v, done); };
    sq_dial_.on_turn = [this](int, bool done) {
        if (store.on("squelch_auto")) squelch_auto(false);   // turned by hand: by hand from now on
        squelch_turned(done);
    };
    sq_dial_.on_click = [this]() {
        squelch_auto(!store.on("squelch_auto"));
        status(store.on("squelch_auto") ? Str("Automatic squelch: it opens by itself for every signal that can be read.") : "Squelch by hand: " + std::to_string(sq_dial_.value()) + " %.");
    };
    rx_ = rich();
    SendMessageW(rx_, WM_SETFONT, (WPARAM)f_mono_big, TRUE);
    SendMessageW(rx_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(6), S(6)));
    SendMessageW(rx_, EM_EXLIMITTEXT, 0, 2000000);
    right->add(rx_, 2, 0, S(480), S(150), NSEW);
    Grid* tx = right->add_grid(3, 0, NSEW);
    tx->hgap = S(6);
    tx->col_weight(0, 1);
    tx->row_weight(0, 1);
    txbox_ = make(MSFTEDIT_CLASS, "", WS_TABSTOP | ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL | ES_AUTOVSCROLL, WS_EX_CLIENTEDGE, f_mono_big);
    SendMessageW(txbox_, EM_SETTEXTMODE, TM_RICHTEXT, 0);
    SendMessageW(txbox_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(4), S(4)));
    rich_paper(txbox_, RGB(255, 255, 255));
    tx->add(txbox_, 0, 0, S(360), S(64), NSEW);
    Grid* tb = tx->add_grid(0, 1, N_);
    tb->vgap = S(4);
    const int bw = text_w("Transmit (Ctrl+T)", f_bold) + S(28);
    tx_btn_ = button("Transmit (Ctrl+T)", [this]() { toggle_transmit(); }, true);
    tb->add(tx_btn_, 0, 0, bw, bh + S(4), EW);
    tb->add(button("Stop now (Esc)", [this]() { stop_sending(); }), 1, 0, bw, bh, EW);

    // ---- the messages
    Grid* mg = right->add_grid(4, 0, EW);
    mg->hgap = S(3);
    mg->vgap = S(3);
    mg->col_weight(0, 1);
    Grid* mk = mg->add_grid(0, 0, EW);
    mk->equal = 6;
    mk->equal_w = S(420);
    mk->vgap = S(3);
    for (int i = 0; i < MACROS; i++) {
        macro_[i] = button("F" + std::to_string(i + 1), [this, i]() { press(i); });
        mk->add(macro_[i], i / 6, i % 6, S(60), bh, EW, 1, 1, {0, 0, S(3), 0});
    }
    tips_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, 0, 0, 0, 0, hwnd, nullptr, hinst, nullptr);
    SendMessageW(tips_, WM_SETFONT, (WPARAM)f_mono, FALSE);
    SendMessageW(tips_, TTM_SETMAXTIPWIDTH, 0, S(700));       // with a width, lines may end
    SendMessageW(tips_, TTM_SETDELAYTIME, TTDT_AUTOPOP, 30000);
    for (auto b : macro_) {
        TOOLINFOW ti{};
        ti.cbSize = TTTOOLINFOW_V2_SIZE;
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = hwnd;
        ti.uId = (UINT_PTR)b;
        ti.lpszText = LPSTR_TEXTCALLBACKW;
        SendMessageW(tips_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
    hint_on(side_btn_, "The mode of the radio. Click for the next one: LSB, LSB-D, USB, USB-D.\nThe signal under the cursor stays there. Your choice holds until the next change\nbetween RTTY and PSK31, which brings the usual one: LSB for RTTY, USB for PSK31.");
    hint_on(zone_btn_, "The time zone of the clock and of the new messages in the text (Z: UTC, L: local).\nClick: UTC or the time of this computer. The log always has UTC.");
    hint_on(mode_btn_, "The mode OpenRTTY receives and sends now. The radio goes with it: LSB for RTTY, USB for PSK31.\nClick: RTTY or PSK31 (Ctrl+M)");
    hint_on(auto_, "When the present mode hears nothing for 5 seconds and the other one is on the band,\nOpenRTTY changes to it. Not during a contact, a contest or while you type.");
    hint_on(rec_btn_, "Record: the sound of the radio, in a WAV file. Click again to stop.\nFile > Open the recordings folder");
    hint_on(play_btn_, "Play Back: the last recording, on the computer's speakers. Click again to stop.\nRight click: choose a recording");
    hint_on(sq_dial_.box.hwnd, "How clear a signal must be before its letters are printed.\nClick: automatic, or by hand again");
    hint_on(lock_, "You send where you sent before, wherever you listen.");
    Grid* ms = mg->add_grid(0, 1, N_);
    ms->vgap = S(3);
    bank_ = combo(BANKS(), false, BANKS()[std::clamp(store.num(bank_key()), 0, 3)], [this]() { store.set(bank_key(), std::to_string(SendMessageW(bank_, CB_GETCURSEL, 0, 0))); fill_macros(); });
    ms->add(bank_, 0, 0, bw, eh, EW);
    ms->add(button("Edit messages", [this]() { open_macros(this); }), 1, 0, bw, bh, EW);

    // ---- the radio
    Grid* rp = root.add_grid(1, 0, EW);
    rp->hgap = S(8);
    lamp_ = label(" RIG OFF ", f_small_bold, SS_CENTER | SS_CENTERIMAGE | SS_NOTIFY);
    rp->add(lamp_, 0, 0, S(86), line_h() + S(6), W_);
    on_command(lamp_, [this](int code) { if (code == STN_CLICKED) { if (store.get("rig_type") == "none") open_settings(this, 2); else radio.start(store.all()); } });
    rig_lbl_ = label("", nullptr, SS_CENTERIMAGE | SS_ENDELLIPSIS);
    rp->add(rig_lbl_, 0, 1, S(330), line_h() + S(6), EW);
    rp->col_weight(1, 1);
    rig_btn_ = button("Radio to RTTY", [this]() { radio_mode(); });
    rp->add(rig_btn_, 0, 2, button_w("Radio to PSK31"), bh, W_);
    rp->add(button("Tune radio to signal", [this]() { net_radio(); }), 0, 3, button_w("Tune radio to signal"), bh, W_);
    rp->add(button("Edit", [this]() { edit_contact(); }), 0, 4, button_w("Edit"), bh, W_, 1, 1, {S(10), 0, 0, 0});
    rp->add(button("Delete", [this]() { delete_contacts(); }), 0, 5, button_w("Delete"), bh, W_);
    count_ = label("", nullptr, SS_CENTERIMAGE | SS_RIGHT | SS_ENDELLIPSIS);
    rp->add(count_, 0, 6, S(230), bh, E_);

    log_.attach(this, listview());
    log_.columns({"Date", "UTC", "Call", "Band", "Mode", "Freq", "Sent", "Rcvd", "Exch sent", "Exch rcvd", "Name", "St", "Contest", "OpenLogBook"}, {84, 50, 100, 50, 60, 90, 50, 50, 100, 100, 90, 40, 110, 130});
    log_.on_dblclick = [this]() { edit_contact(); };
    log_.on_rclick = [this](int x, int y) { log_menu(x, y); };
    log_.on_key = [this](int vk) { if (vk == VK_DELETE) delete_contacts(); };
    root.add(log_.hwnd, 2, 0, S(800), S(90), NSEW);

    Grid* sb = root.add_grid(3, 0, EW);
    sb->hgap = S(10);
    sb->col_weight(0, 1);
    status_ = label("Ready", nullptr, SS_ENDELLIPSIS);
    sb->add(status_, 0, 0, S(300), line_h() + S(2), EW);
    olb_lbl_ = label("", nullptr, SS_NOTIFY | SS_RIGHT | SS_ENDELLIPSIS);
    sb->add(olb_lbl_, 0, 1, S(330), line_h() + S(2), E_);
    on_command(olb_lbl_, [this](int code) { if (code == STN_CLICKED) open_settings(this, 4); });
    on_theme = [this]() { theme_changed(); };
    show_mode();
}
void App::hint_on(HWND h, const Str& t) {
    hints_[h] = t;
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V2_SIZE;
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = hwnd;
    ti.uId = (UINT_PTR)h;
    ti.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tips_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}
void App::fill_macros() {
    const int bank = std::clamp(store.num(bank_key()), 0, 3);
    SendMessageW(bank_, CB_SETCURSEL, bank, 0);
    for (int i = 0; i < MACROS; i++) set_text(macro_[i], "F" + std::to_string(i + 1) + " " + u::replace_all(macro(store, bank, i).label, "&", "&&"));
}
void App::theme_changed() {
    CHARFORMAT2W f{};
    f.cbSize = sizeof f;
    f.dwMask = CFM_COLOR;
    f.crTextColor = theme.text;
    SendMessageW(txbox_, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&f);
    SendMessageW(rx_, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&f);
}

// ---------------------------------------------------------------- the received text
void App::add_text(const Str& s, COLORREF c) {
    CHARRANGE was;
    SendMessageW(rx_, EM_EXGETSEL, 0, (LPARAM)&was);
    SCROLLINFO si{sizeof si, SIF_ALL, 0, 0, 0, 0, 0};
    GetScrollInfo(rx_, SB_VERT, &si);
    const bool bottom = si.nMax <= 0 || si.nPos + (int)si.nPage >= si.nMax - S(30);   // stays where it is when you look back
    POINT at;
    SendMessageW(rx_, EM_GETSCROLLPOS, 0, (LPARAM)&at);
    SendMessageW(rx_, WM_SETREDRAW, FALSE, 0);
    const int n = GetWindowTextLengthW(rx_);
    if (n > 200000) { CHARRANGE r{0, 50000}; SendMessageW(rx_, EM_EXSETSEL, 0, (LPARAM)&r); SendMessageW(rx_, EM_REPLACESEL, FALSE, (LPARAM)L""); was = {0, 0}; }
    CHARRANGE end{-1, -1};
    SendMessageW(rx_, EM_EXSETSEL, 0, (LPARAM)&end);
    CHARFORMAT2W f{};
    f.cbSize = sizeof f;
    f.dwMask = CFM_COLOR | CFM_BOLD | CFM_UNDERLINE;
    f.crTextColor = c;
    SendMessageW(rx_, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&f);
    SendMessageW(rx_, EM_REPLACESEL, FALSE, (LPARAM)u::W(s).c_str());
    if (was.cpMin != was.cpMax) SendMessageW(rx_, EM_EXSETSEL, 0, (LPARAM)&was);
    SendMessageW(rx_, WM_SETREDRAW, TRUE, 0);
    if (bottom) SendMessageW(rx_, WM_VSCROLL, SB_BOTTOM, 0);
    else SendMessageW(rx_, EM_SETSCROLLPOS, 0, (LPARAM)&at);
    InvalidateRect(rx_, nullptr, FALSE);
}
void App::color_last(size_t n, COLORREF c, bool bold) {
    CHARRANGE was;
    SendMessageW(rx_, EM_EXGETSEL, 0, (LPARAM)&was);
    GETTEXTLENGTHEX q{GTL_NUMCHARS | GTL_PRECISE, 1200};
    const LONG end = (LONG)SendMessageW(rx_, EM_GETTEXTLENGTHEX, (WPARAM)&q, 0);
    SendMessageW(rx_, WM_SETREDRAW, FALSE, 0);
    CHARRANGE r{std::max(0L, end - (LONG)n), end};
    SendMessageW(rx_, EM_EXSETSEL, 0, (LPARAM)&r);
    CHARFORMAT2W f{};
    f.cbSize = sizeof f;
    f.dwMask = CFM_COLOR | CFM_BOLD | CFM_UNDERLINE;
    f.crTextColor = c;
    f.dwEffects = (bold ? CFE_BOLD : 0) | CFE_UNDERLINE;
    SendMessageW(rx_, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&f);
    SendMessageW(rx_, EM_EXSETSEL, 0, (LPARAM)&was);
    SendMessageW(rx_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(rx_, nullptr, FALSE);
}

// ---------------------------------------------------------------- pictures
void App::draw_waterfall(Graphics& g, int w, int h) {
    const double LOW = 300, HIGH = 3300;
    const int first = (int)(LOW / rtty::Spectrum::HZ), n = (int)((HIGH - LOW) / rtty::Spectrum::HZ), rows = 90, foot = S(17), top = std::max(1, h - foot);
    g.Clear(Color(255, 0x10, 0x16, 0x20));
    static const bool segoe = FontFamily(L"Segoe UI").IsAvailable();   // not under Wine
    Font f(segoe ? L"Segoe UI" : L"Liberation Sans", (REAL)S(11), FontStyleRegular, UnitPixel);
    SolidBrush text(Color(255, 0xb0, 0xc0, 0xd0));
    const Str bad = before_.on ? Str() : engine.listen_problem();
    if (!bad.empty() || pic_.empty()) {
        StringFormat mid;
        mid.SetAlignment(StringAlignmentCenter);
        mid.SetLineAlignment(StringAlignmentCenter);
        const std::wstring t = u::W(bad.empty() ? Str("Waiting for the sound of the radio") : bad);
        g.DrawString(t.c_str(), -1, &f, RectF(0, 0, (REAL)w, (REAL)top), &mid, &text);
    } else {
        std::vector<DWORD> px((size_t)n * rows, 0x101620);
        for (int y = 0; y < rows && y < (int)pic_.size(); y++)
            for (int x = 0; x < n; x++) {
                const double v = std::clamp((pic_[y][first + x] - noise_db_) / 38, 0.0, 1.0);
                const int r = (int)(255 * std::clamp(v * 2.2 - 0.9, 0.0, 1.0)), gr = (int)(22 + 233 * std::clamp(v * 1.7 - 0.35, 0.0, 1.0)),
                          b = (int)(32 + 200 * std::clamp(v * 1.6, 0.0, 1.0) * (1 - 0.6 * std::clamp(v * 2 - 1, 0.0, 1.0)));
                px[(size_t)y * n + x] = (DWORD)(r << 16 | gr << 8 | b);
            }
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = n;
        bi.bmiHeader.biHeight = -rows;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        HDC dc = g.GetHDC();
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, 0, 0, w, top, 0, 0, n, rows, px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        g.ReleaseHDC(dc);
    }
    // how many seconds ago it was received, with a thin line across at each second
    const REAL wide = (REAL)S(17), second = (REAL)(top * rtty::Decoder::RATE / (rtty::Spectrum::HOP * (double)rows));
    if (!pic_.empty()) {
        SolidBrush back(Color(190, 0x10, 0x16, 0x20));
        g.FillRectangle(&back, 0.0f, 0.0f, wide, (REAL)top);
        Pen line(Color(70, 255, 255, 255));
        StringFormat mid;
        mid.SetLineAlignment(StringAlignmentCenter);
        for (int s = 1; s * second < top; s++) {
            const REAL y = std::floor(s * second);
            g.DrawLine(&line, 0.0f, y, (REAL)w, y);
            const std::wstring t = std::to_wstring(s) + (s == 1 ? L"s" : L"");
            if (y + S(6) <= top) g.DrawString(t.c_str(), -1, &f, PointF((REAL)S(2), y), &mid, &text);
        }
    }
    auto at = [&](double hz) { return (REAL)((hz - LOW) / (HIGH - LOW) * w); };
    for (int hz = 500; hz < 3300; hz += 500) {
        Pen p(Color(60, 255, 255, 255));
        g.DrawLine(&p, at(hz), 0.0f, at(hz), (REAL)top);
        const Tones on = engine.heard_tones();
        if (std::abs(on.mark - hz) < 100 || std::abs(on.space - hz) < 100) continue;   // M or S is written there
        const std::wstring t = std::to_wstring(hz) + (hz == 500 ? L" Hz" : L"");
        g.DrawString(t.c_str(), -1, &f, PointF(at(hz) - S(12), (REAL)top + S(1)), &text);
    }
    const Tones t = engine.heard_tones();
    auto marker = [&](double hz, const wchar_t* t, Color c) {
        Pen p(c, (REAL)std::max(1, S(1)));
        g.DrawLine(&p, at(hz), 0.0f, at(hz), (REAL)top);
        SolidBrush b(c);
        g.DrawString(t, -1, &f, PointF(at(hz) - S(5), (REAL)top + S(1)), &b);
    };
    if (psk()) marker(t.mark, L"P", Color(255, 0xff, 0x60, 0x50));
    else {
        marker(t.mark, L"M", Color(255, 0xff, 0x60, 0x50));
        marker(t.space, L"S", Color(255, 0x60, 0xd0, 0xff));
    }
    if (store.on("tx_lock") && method() != "fsk") {
        const Tones x = tones(tx_middle_);
        Pen p(Color(255, 0xff, 0xd0, 0x40), (REAL)S(3));
        const double wide = psk() ? 25 : 0;
        g.DrawLine(&p, at(std::min(x.mark, x.space) - wide), (REAL)S(2), at(std::max(x.mark, x.space) + wide), (REAL)S(2));
    }
    // in the corners: the mode and where the cursor is, and how clean a PSK31 signal is
    Font bold(segoe ? L"Segoe UI" : L"Liberation Sans", (REAL)S(13), FontStyleBold, UnitPixel);
    auto corner = [&](const Str& s, bool left, Color c) {
        const std::wstring t = u::W(s);
        RectF box;
        g.MeasureString(t.c_str(), -1, &bold, PointF(0, 0), &box);
        box.Offset(left ? wide : (REAL)w - box.Width, (REAL)S(4));
        SolidBrush back(Color(190, 0x10, 0x16, 0x20)), b(c);
        g.FillRectangle(&back, box);
        g.DrawString(t.c_str(), -1, &bold, PointF(box.X, box.Y), &b);
    };
    corner(psk() ? u::fmt("PSK31  %.0f Hz", t.mark) : u::fmt("RTTY  M %.0f  S %.0f Hz", t.mark, t.space), true, Color(255, 0xff, 0xff, 0xff));
    const Color none(255, 0xb0, 0xc0, 0xd0), green(255, 0x80, 0xe8, 0x90), yellow(255, 0xff, 0xd5, 0x4f), red(255, 0xff, 0x90, 0x70);
    if (!psk()) {
        const auto s = engine.rtty_signal();
        const double off = std::abs(s.balance);
        corner(s.on ? u::fmt("S/N %d dB   M/S %+d dB", (int)std::lround(s.noise), (int)std::lround(s.balance)) : Str("S/N --   M/S --"), false,
               !s.on ? none : s.noise >= 3 && off < 6 ? green : s.noise < -3 || off > 12 ? red : yellow);
    } else {
        const auto s = engine.psk_signal();
        const bool good = s.on && s.spread < 15 && (!s.imd || s.imd->db <= -20), bad_one = s.on && (s.spread > 25 || (s.imd && s.imd->db > -15));
        corner(Str("IMD ") + (s.on && s.imd ? (s.imd->below ? "< " : "") + u::fmt("%.0f dB", s.imd->db) : Str("--")) + "   PD " + (s.on ? u::fmt("%.0f\xc2\xb0", s.spread) : Str("--")), false,
               !s.on ? none : good ? green : bad_one ? red : yellow);
    }
}
void App::draw_cross(Graphics& g, int w, int h) {
    draw_scope(g, w, h);
    if (scope_mode_.empty()) return;                         // the mode of the radio, in the upper right corner of the window
    static const bool segoe = FontFamily(L"Segoe UI").IsAvailable();
    Font f(segoe ? L"Segoe UI" : L"Liberation Sans", (REAL)S(15), FontStyleBold, UnitPixel);
    StringFormat right;
    right.SetAlignment(StringAlignmentFar);
    const std::wstring t = u::W(scope_mode_);
    RectF box, all(0, 0, (REAL)w, (REAL)h);
    g.MeasureString(t.c_str(), -1, &f, all, &right, &box);
    SolidBrush back(Color(190, 0x10, 0x16, 0x20)), ink_b(Color(255, 0xff, 0xd5, 0x4f));
    g.FillRectangle(&back, box);
    g.DrawString(t.c_str(), -1, &f, all, &right, &ink_b);
}
void App::draw_scope(Graphics& g, int w, int h) {
    g.Clear(Color(255, 0x10, 0x16, 0x20));
    Pen axis(Color(70, 255, 255, 255));
    g.DrawLine(&axis, w / 2, 0, w / 2, h);
    g.DrawLine(&axis, 0, h / 2, w, h / 2);
    if (cross_pts_.size() < 2 || engine.sending()) return;
    if (psk()) {                                             // the last symbols: a good signal points straight up and down
        const REAL r = std::min(w, h) * 0.45f;
        for (size_t i = 0; i < cross_pts_.size(); i++) {
            const BYTE a = (BYTE)(40 + 200 * (i + 1) / cross_pts_.size());
            Pen hand(engine.receiving() ? Color(a, 0x60, 0xe8, 0x80) : Color((BYTE)(a / 2), 0x80, 0xa0, 0x90), (REAL)S(2));
            g.DrawLine(&hand, w / 2.0f, h / 2.0f, w / 2.0f + cross_pts_[i].mark * r, h / 2.0f - cross_pts_[i].space * r);
        }
        return;
    }
    std::vector<PointF> p;
    for (auto& c : cross_pts_) p.push_back({(REAL)(w / 2 + c.mark * w * 0.45), (REAL)(h / 2 - c.space * h * 0.45)});
    Pen line(engine.receiving() ? Color(200, 0x60, 0xe8, 0x80) : Color(110, 0x80, 0xa0, 0x90));
    g.DrawLines(&line, p.data(), (INT)p.size());
}

// The main window.
#pragma once
#include "shared/ui.h"
#include "shared/paintbox.h"
#include "contest.h"
#include "dial.h"
#include "presets.h"
#include "engine.h"
#include "player.h"
#include "callbook.h"
#include "lookup.h"
#include "macros.h"
#include "olb.h"
#include "radio.h"
#include "store.h"
#include "shared/sound.h"
#include <array>
#include <optional>

class App : public ui::Window {
public:
    App();
    void start();
    bool pre_translate(MSG& m) override;
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) override;

    Store store;
    Radio radio;
    Engine engine{radio};
    Olb olb;
    Lookup lookup;
    Callbook book;                              // without OpenLogBook
    void update_book(bool all);

    void status(const Str& s, bool bad = false);
    // Settings > Sound: a signal on the air, whose level can be moved (engine.send_level). "" or why not
    Str air_test(const Str& sound_out, int level);
    void air_test_ends();                        // with the callsign
    bool off_air() const { return !engine.sending() && !was_sending_; }
    Str tx_problem, tx_note;                     // of the last transmission
    void settings_changed(const Settings& was);  // starts again what needs it
    void contest_changed();
    void fill_macros();
    void refresh_log();
    const Contest& contest() const { return contest_by_key(store.get("contest")); }
    // RTTY or PSK31: the whole program is in one of the two
    bool psk() const;
    Str level_key() const;                       // the setting with the sending level of this mode
    bool auto_backup(const Str& reason, bool notify);   // into the backup folder; false: it failed, the status line says why
    void backup_as();
    void restore_backup();
    Str exchange() const { return my_exchange(contest(), store.all(), store.num("next_nr")); }

private:
    // ---- app_ui.cpp: the window
    void build_menu();
    void build_ui();
    void show_menu_state();
    void draw_waterfall(Gdiplus::Graphics& g, int w, int h);
    void draw_cross(Gdiplus::Graphics& g, int w, int h);
    void draw_scope(Gdiplus::Graphics& g, int w, int h);
    void add_text(const Str& s, COLORREF c);
    void color_last(size_t n, COLORREF c, bool bold);
    void theme_changed();
    // ---- app.cpp
    void tick();
    void slow_tick();
    void show_dials();
    void receive_options();                                  // AFC and squelch, to the modem
    void squelch_turned(bool done);
    void squelch_auto(bool on);
    void show_squelch();
    void show_report();                                      // RST Sent, as measured
    Str rst_set_ = "599";                                    // what was put there; anything else was typed
    Str rst_call_;                                           // for whom
    bool rst_sent_ = false;                                  // it went out in a message: it stays as it is
    void output_turned(int v, bool done);
    void input_turned(int v, bool done);
    void keep_dials(const Settings& v);                      // saved once they stand still
    void save_dials(int ms);
    void preset_moved(int at);
    void preset_chosen(int at);                              // the six positions: levels that were kept
    void preset_kept(int at);
    void show_preset();
    void speaker_turned(int v, bool done);
    void show_speaker();
    void clear_text();
    std::optional<std::array<int, 3>> preset(int at) const;  // output, input (-1: none), squelch
    std::array<int, 3> levels() const;
    void input_kept();
    void input_set(int dial, int windows, bool keep);
    void received(char c, bool own);
    struct Stamp { const char *key, *name, *form; };         // how the date and the time stand before a message
    static constexpr Stamp STAMPS[] = {{"HM", "HH:MM", "%H:%M"}, {"HMS", "HH:MM:SS", "%H:%M:%S"}, {"MDHM", "MM-DD HH:MM", "%m-%d %H:%M"},
                                       {"YMDHM", "YYYY-MM-DD HH:MM", "%Y-%m-%d %H:%M"}, {"YMDHMS", "YYYY-MM-DD HH:MM:SS", "%Y-%m-%d %H:%M:%S"}};
    Str stamp_text(int64_t t, char zone) const;              // t in UTC. Z: so; L: in the time of this computer; 0: a clock that is not known
    void put_stamp(bool own);                                // of what is heard or sent now, with its offset frequency
    bool own_fresh_ = true;                                  // the next letter that is sent begins a transmission
    void go_back(double hz);                                 // the cursor to such an offset
    double heard_at_ = -100;                                 // the last sign of a signal
    bool fresh_ = true;                                      // the next letter begins a message
    int letters_ = 0;                                        // in this line, after the stamp
    Str method() const;
    Str bank_key() const;
    double half() const, usual_middle() const;
    Settings tx_settings() const;                            // with the method and the level of this mode
    void set_op_mode(bool to_psk, double hz, bool by_hand);  // hz 0: near where it listens now
    void show_mode();
    Str follow();                                            // the radio to the sideband of the mode, with the same signal at the same tone. The new mode, or ""
    void move_to(const Str& mode);                           // the radio, without losing the signal under the cursor
    void next_side();                                        // LSB, LSB-D, USB, USB-D, by hand
    bool side_own_ = false;                                  // chosen so: it stays until the mode changes
    HWND side_btn_ = nullptr;
    struct Moved { double at = -100; Str mode; double mhz = 0; } moved_;   // what the radio was told last, until it says so itself
    void change_zone();
    HWND zone_btn_ = nullptr;
    Str scope_mode_;                                         // the radio's mode, in the corner of the scope
    bool may_switch();                                       // by itself, now?
    void clicked_band(double hz);
    void rub_out();
    Str record_folder();
    void toggle_record();
    void show_record();
    void play_back();                                        // the last recording, or stops
    void choose_recording();
    void play_file(const Str& path);
    bool draw_symbol(DRAWITEMSTRUCT* d);                     // on the buttons Record and Play Back
    void upper_typed();                                      // RTTY has only capital letters
    void play_end();
    void play_look();
    Player player_;
    struct Before { bool on = false, psk = false, moved = false; double middle = 0; } before_;   // where it listened when the playing began
    double played_look_ = 0, played_heard_ = 0, drop_until_ = 0;
    HWND play_btn_ = nullptr;
    void hint_on(HWND h, const Str& t);                      // shown when the mouse rests there
    double hold_until_ = 0;                                  // no change of the mode by itself before this
    HWND mode_btn_ = nullptr, auto_ = nullptr, rec_btn_ = nullptr, rig_btn_ = nullptr;
    std::map<HWND, Str> hints_;
    void copy_text();                                        // all of the text window
    Str preview(int i);                                      // what a key would send now
    void word_done();
    void clicked_word(LPARAM at);
    void use_word(const Str& w);
    // tones
    bool inverted();
    Tones tones(double middle);
    void tune_sound(double middle);
    void find_signal(double about, double reach);
    void net_radio();                            // moves the radio so that the signal is at the usual tones
    double dial_mhz();                           // what the radio shows, or without one the Freq box
    double mark_mhz();                           // where the mark is on the band: that is logged
    void tune_radio(double dial_mhz, bool preset);
    void radio_mode();
    // sending
    void press(int i);
    void put_message(const Str& t);              // into the typing box
    void send_message();                         // what is in the typing box, and back to receive
    void clear_typed();
    void transmit(const Str& text, bool stay);
    bool can_transmit();
    Str cannot_transmit();                       // why, or ""
    void toggle_transmit();
    void toggle_tune();                          // the mark alone, to set the level
    void stop_sending();
    void feed_typed();
    Str expand(const Str& text, bool& log, bool& clear);
    // contacts
    Row form_row();
    bool log_contact();
    void clear_form();
    void call_typed();
    void look_up();                              // who it is, as OpenLogBook does
    void looked_up(const Str& call, const Row& r, const StrVec& errors);
    void forget_station();                       // what the lookup filled in
    void sideband(const Str& s);                 // LSB or USB, on all bands
    Str side();                                  // LSB or USB, for sound
    Str same_mode(const Str& side);              // the radio's mode on that side: LSB-D for USB-D, LSB for USB. "": none
    Str dupe(const Str& call, const Str& band);
    std::vector<Row> contest_contacts();
    void hand_over(const Row& q);                // to OpenLogBook
    void hand_over_waiting();
    void edit_contact();
    void log_menu(int x, int y);                             // right click in the log
    void transfer(const std::vector<long long>& ids, bool contest_log);
    void delete_contacts();
    void export_file(bool cab);
    void set_option(const Str& key, const Str& value);

    std::map<Str, HWND> fld_, lbl_;
    ui::Grid *form_ = nullptr;
    HWND rx_ = nullptr, txbox_ = nullptr, tx_btn_ = nullptr, dupe_ = nullptr, status_ = nullptr, clock_ = nullptr, lamp_ = nullptr, rig_lbl_ = nullptr, olb_lbl_ = nullptr, info_ = nullptr,
         afc_ = nullptr, rev_ = nullptr, lock_ = nullptr, bank_ = nullptr, sends_ = nullptr, count_ = nullptr;
    HWND macro_[MACROS] = {};
    // the dials under Sound: the sending level, and the recording level Windows has for the radio's input
    Dial out_dial_, in_dial_, sq_dial_;                      // and the squelch
    PresetDial preset_dial_;
    Dial spk_dial_;                                          // the radio on the speakers
    HWND spk_lbl_ = nullptr;
    Str spk_told_;
    HWND sq_lbl_ = nullptr, preset_lbl_ = nullptr;
    HWND tips_ = nullptr;                                    // the text of F1 to F12
    std::wstring tip_;
    HWND out_lbl_ = nullptr, in_lbl_ = nullptr;
    std::unique_ptr<snd::Output> in_level_;
    double in_tried_ = 0;
    int in_set_ = 100, in_win_ = -1;                         // the dial, and what Windows made of it
    bool book_told_ = false;
    double book_next_ = 0;                                   // when to look again if the callbook is old
    int dial_save_ = 0, dial_fails_ = 0;                     // the timer that saves the dials
    PaintBox fall_, cross_box_, meter_;
    ui::ListView log_, prev_;
    HMENU menu_ = nullptr;
    std::deque<std::vector<float>> pic_;         // the newest first
    std::vector<rtty::Decoder::Cross> cross_pts_;
    double noise_db_ = -90;
    double middle_ = 2210, tx_middle_ = 2210;
    bool was_inverted_ = false, was_sending_ = false, tuning_ = false, ending_ = false;
    bool number_sent_ = false, typing_ = false;                        // Transmit is on: what is typed goes out
    bool message_ = false, again_ = false;       // a message of a key goes out; send what came after it
    Str unsent_;                                 // a message that could not be sent is still in the box
    bool lead_ = false;                          // a new line goes out before the typing box
    size_t typed_ = 0;                           // letters of the typing box that went out
    int lines_ = 0;                              // line ends since the last letter
    Str word_;                                   // the word that is coming in
    Str time_on_, last_call_, own_;              // own_: what the form got by itself
    double tune_until_ = 0, status_until_ = 0, last_retry_ = 0, last_status_ = 0;
    Str last_told_;
    std::set<Str> flying_;                       // contacts on their way to OpenLogBook
    std::vector<Row> remote_;                    // the contest's log in OpenLogBook
    Str contest_log_;
    RadioState rig_;
    Row look_, filled_;                          // the station that was looked up; what the form got from that
    int look_seq_ = 0, look_timer_ = 0;
};
void open_settings(App* app, int page = 0);
void open_macros(App* app);
void open_contest_settings(App* app);
void open_guide(const Str& topic = "");
struct Backup;
bool ask_restore(App* app, const Str& file, const Backup& b, bool& contacts, bool& settings);
bool edit_row(App* app, Row& q);

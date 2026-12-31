// A rotary dial from 0 to 100, from 7 o'clock to 5 o'clock. Turn it with the mouse around its middle, with the wheel or with the arrow keys.
#pragma once
#include "shared/paintbox.h"
#include <algorithm>
#include <cmath>

class Dial {
public:
    PaintBox box;
    std::function<void(int value, bool done)> on_turn;      // done: it is let go
    std::function<void()> on_click;                         // pressed and let go without turning
    HWND create(ui::Window* parent) {
        box.create(parent, WS_TABSTOP);
        box.cursor = LoadCursor(nullptr, IDC_HAND);
        box.paint = [this](Gdiplus::Graphics& g, int w, int h) { draw(g, w, h); };
        box.click = [this](int x, int y) { if (!on_) return; held_ = true; still_ = true; x_ = x; y_ = y; at_ = value_; far_ = angle(x, y, last_); };
        box.move = [this](int x, int y) {
            double a = 0;
            if (!held_) return;
            if (on_click && still_ && std::hypot(x - x_, y - y_) < 4) return;   // a hand that is not quite still
            still_ = false;
            if (!angle(x, y, a)) { far_ = false; return; }   // too near the middle to tell
            if (!far_) { last_ = a; far_ = true; return; }
            double d = a - last_;
            if (d > 180) d -= 360;
            if (d < -180) d += 360;
            last_ = a;
            at_ = std::clamp(at_ + d / SWEEP * 100, 0.0, 100.0);
            turn((int)std::lround(at_), false);
        };
        box.up = [this]() { if (!held_) return; held_ = false; if (still_ && on_click) { on_click(); return; } if (on_turn) on_turn(value_, true); };
        box.wheel = [this](int delta, bool ctrl) { step((delta > 0 ? 1 : -1) * (ctrl ? 10 : 2)); };
        box.key = [this](int vk) {
            if (vk == VK_UP || vk == VK_RIGHT) step(1);
            else if (vk == VK_DOWN || vk == VK_LEFT) step(-1);
            else if (vk == VK_PRIOR) step(10);
            else if (vk == VK_NEXT) step(-10);
        };
        return box.hwnd;
    }
    int value() const { return value_; }
    bool held() const { return held_; }
    void rest(bool r) { if (r != rest_) { rest_ = r; box.redraw(); } }   // gray, because something else decides now. It can still be turned and clicked
    void show(int v, bool on = true) {                       // without on_turn
        if (held_ || (v == value_ && on == on_)) return;
        value_ = std::clamp(v, 0, 100);
        on_ = on;
        box.redraw();
    }
private:
    static constexpr double SWEEP = 300;
    bool angle(int x, int y, double& a) const {
        RECT r;
        GetClientRect(box.hwnd, &r);
        const double dx = x - r.right / 2.0, dy = y - r.bottom / 2.0;
        if (std::hypot(dx, dy) < r.right * 0.12) return false;
        a = std::atan2(dy, dx) * 180 / 3.14159265358979;     // clockwise, as y goes down
        return true;
    }
    void step(int d) { if (on_ && !held_) { turn(std::clamp(value_ + d, 0, 100), true); } }
    void turn(int v, bool done) {
        if (v == value_) return;
        value_ = v;
        box.redraw();
        if (on_turn) on_turn(v, done);
    }
    void draw(Gdiplus::Graphics& g, int w, int h) {
        using namespace Gdiplus;
        auto c = [](COLORREF x) { return Color(255, GetRValue(x), GetGValue(x), GetBValue(x)); };
        g.Clear(c(ui::theme.bg));
        const REAL d = (REAL)std::min(w, h), t = d * 0.09f, x = (w - d) / 2 + t, y = (h - d) / 2 + t, s = d - 2 * t, turned = (REAL)(SWEEP * value_ / 100);
        const COLORREF full = !on_ || rest_ ? RGB(0x9e, 0x9e, 0x9e) : ui::theme.night ? RGB(0x6c, 0xa6, 0xdc) : RGB(0x2f, 0x6d, 0xa8);
        Pen rest(c(ui::ink(RGB(0xb4, 0xb4, 0xb4))), t), part(c(full), t);
        g.DrawArc(&rest, x, y, s, s, 120, (REAL)SWEEP);
        if (value_) g.DrawArc(&part, x, y, s, s, 120, turned);
        const REAL k = d * 0.2f, kx = (w - d) / 2 + k, ky = (h - d) / 2 + k, ks = d - 2 * k;
        LinearGradientBrush knob(PointF(kx, ky), PointF(kx, ky + ks), c(ui::theme.night ? RGB(0x5a, 0x60, 0x68) : RGB(0xfa, 0xfa, 0xfa)), c(ui::theme.night ? RGB(0x34, 0x38, 0x3e) : RGB(0xc4, 0xc6, 0xc8)));
        g.FillEllipse(&knob, kx, ky, ks, ks);
        Pen rim(c(GetFocus() == box.hwnd ? full : ui::theme.night ? RGB(0x80, 0x86, 0x8e) : RGB(0x84, 0x86, 0x88)), GetFocus() == box.hwnd ? 2.0f : 1.0f);
        g.DrawEllipse(&rim, kx, ky, ks, ks);
        const double a = (120 + turned) * 3.14159265358979 / 180, r = ks / 2;
        Pen hand(c(!on_ || rest_ ? full : ui::theme.night ? RGB(0xff, 0xff, 0xff) : RGB(0x20, 0x20, 0x20)), std::max(2.0f, d * 0.055f));
        hand.SetStartCap(LineCapRound);
        hand.SetEndCap(LineCapRound);
        g.DrawLine(&hand, (REAL)(w / 2.0 + std::cos(a) * r * 0.35), (REAL)(h / 2.0 + std::sin(a) * r * 0.35), (REAL)(w / 2.0 + std::cos(a) * r * 0.82), (REAL)(h / 2.0 + std::sin(a) * r * 0.82));
    }
    int value_ = 0;
    double at_ = 0, last_ = 0;
    bool on_ = true, rest_ = false, held_ = false, far_ = false, still_ = false;
    int x_ = 0, y_ = 0;
};

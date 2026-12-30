// A rotary switch with six positions, each holding a preset. Turning it (mouse, wheel, arrow keys) chooses
// one, and so does a click on another number. A click on the knob, or on the number it is on, keeps the present levels there.
#pragma once
#include "shared/paintbox.h"
#include <algorithm>
#include <cmath>

class PresetDial {
public:
    static constexpr int N = 6;
    PaintBox box;
    std::function<void(int at)> on_choose;                  // 0 to 5, when it is let go
    std::function<void(int at)> on_keep;
    std::function<bool(int at)> filled;                     // is there a preset?
    HWND create(ui::Window* parent) {
        box.create(parent, WS_TABSTOP);
        box.cursor = LoadCursor(nullptr, IDC_HAND);
        box.paint = [this](Gdiplus::Graphics& g, int w, int h) { draw(g, w, h); };
        box.click = [this](int x, int y) { held_ = true; turned_ = false; was_ = at_; pos_ = at_; x_ = x; y_ = y; far_ = angle(x, y, last_); };
        box.move = [this](int x, int y) {
            if (!held_) return;
            if (!turned_ && std::hypot(x - x_, y - y_) < size() * 0.08) return;   // a hand that is not quite still
            turned_ = true;
            double a = 0;
            if (!angle(x, y, a)) { far_ = false; return; }
            if (!far_) { last_ = a; far_ = true; return; }
            double d = a - last_;
            if (d > 180) d -= 360;
            if (d < -180) d += 360;
            last_ = a;
            pos_ = std::clamp(pos_ + d / STEP, 0.0, N - 1.0);
            if ((int)std::lround(pos_) != at_) { at_ = (int)std::lround(pos_); box.redraw(); }
        };
        box.up = [this]() {
            if (!held_) return;
            held_ = false;
            if (turned_) { if (at_ != was_ && on_choose) on_choose(at_); return; }
            double a = 0;
            RECT r;
            GetClientRect(box.hwnd, &r);
            if (std::hypot(x_ - r.right / 2.0, y_ - r.bottom / 2.0) > size() * 0.32 && angle(x_, y_, a)) {   // on a number
                int best = at_;
                double least = 25;
                for (int i = 0; i < N; i++) { const double d = std::fabs(std::remainder(a - (FIRST + i * STEP), 360)); if (d < least) { least = d; best = i; } }
                if (best != at_) { at_ = best; chosen_ = GetTickCount(); box.redraw(); if (on_choose) on_choose(at_); return; }
                if (GetTickCount() - chosen_ < 2 * GetDoubleClickTime()) return;   // the second click of a double click must not overwrite it
            }
            box.redraw();
            if (on_keep) on_keep(at_);
        };
        box.wheel = [this](int delta, bool) { step(delta > 0 ? 1 : -1); };
        box.key = [this](int vk) {
            if (vk == VK_UP || vk == VK_RIGHT) step(1);
            else if (vk == VK_DOWN || vk == VK_LEFT) step(-1);
            else if (vk == VK_RETURN || vk == VK_SPACE) { if (on_keep) on_keep(at_); box.redraw(); }
        };
        return box.hwnd;
    }
    int at() const { return at_; }
    void show(int at) { at_ = std::clamp(at, 0, N - 1); box.redraw(); }
private:
    static constexpr double FIRST = 120, STEP = 60;         // from 7 o'clock to 5 o'clock, as the other dials
    double size() const { RECT r; GetClientRect(box.hwnd, &r); return std::min(r.right, r.bottom); }
    bool angle(int x, int y, double& a) const {
        RECT r;
        GetClientRect(box.hwnd, &r);
        const double dx = x - r.right / 2.0, dy = y - r.bottom / 2.0;
        if (std::hypot(dx, dy) < size() * 0.12) return false;
        a = std::atan2(dy, dx) * 180 / 3.14159265358979;
        return true;
    }
    void step(int d) {
        const int to = std::clamp(at_ + d, 0, N - 1);
        if (held_ || to == at_) return;
        at_ = to;
        box.redraw();
        if (on_choose) on_choose(at_);
    }
    void draw(Gdiplus::Graphics& g, int w, int h) {
        using namespace Gdiplus;
        auto c = [](COLORREF x) { return Color(255, GetRValue(x), GetGValue(x), GetBValue(x)); };
        const bool night = ui::theme.night, focus = GetFocus() == box.hwnd;
        g.Clear(c(ui::theme.bg));
        const REAL d = (REAL)std::min(w, h), mx = w / 2.0f, my = h / 2.0f, r = d * 0.27f;
        const COLORREF full = night ? RGB(0x6c, 0xa6, 0xdc) : RGB(0x2f, 0x6d, 0xa8);
        static const bool segoe = FontFamily(L"Segoe UI").IsAvailable();   // not under Wine
        const FontFamily face(segoe ? L"Segoe UI" : L"Liberation Sans");
        Font plain(&face, d * 0.2f, FontStyleRegular, UnitPixel), bold(&face, d * 0.23f, FontStyleBold, UnitPixel);
        StringFormat mid(StringFormat::GenericTypographic());
        mid.SetAlignment(StringAlignmentCenter);
        mid.SetLineAlignment(StringAlignmentCenter);
        for (int i = 0; i < N; i++) {                        // empty ones are pale
            const double a = (FIRST + i * STEP) * 3.14159265358979 / 180;
            const REAL x = mx + (REAL)(std::cos(a) * d * 0.4), y = my + (REAL)(std::sin(a) * d * 0.4);
            SolidBrush b(c(i == at_ ? full : filled && filled(i) ? ui::theme.text : ui::ink(RGB(0xa0, 0xa0, 0xa0))));
            const wchar_t t[2] = {(wchar_t)(L'1' + i), 0};
            g.DrawString(t, 1, i == at_ ? &bold : &plain, RectF(x - d / 4, y - d / 4, d / 2, d / 2), &mid, &b);
        }
        LinearGradientBrush knob(PointF(mx, my - r - 1), PointF(mx, my + r + 1), c(night ? RGB(0x5a, 0x60, 0x68) : RGB(0xfa, 0xfa, 0xfa)), c(night ? RGB(0x34, 0x38, 0x3e) : RGB(0xc4, 0xc6, 0xc8)));
        g.FillEllipse(&knob, mx - r, my - r, 2 * r, 2 * r);
        Pen rim(c(focus ? full : night ? RGB(0x80, 0x86, 0x8e) : RGB(0x84, 0x86, 0x88)), focus ? 2.0f : 1.0f);
        g.DrawEllipse(&rim, mx - r, my - r, 2 * r, 2 * r);
        const double a = (FIRST + at_ * STEP) * 3.14159265358979 / 180;
        Pen hand(c(night ? RGB(0xff, 0xff, 0xff) : RGB(0x20, 0x20, 0x20)), std::max(2.0f, d * 0.055f));
        hand.SetStartCap(LineCapRound);
        hand.SetEndCap(LineCapRound);
        g.DrawLine(&hand, mx + (REAL)(std::cos(a) * r * 0.2), my + (REAL)(std::sin(a) * r * 0.2), mx + (REAL)(std::cos(a) * r * 0.8), my + (REAL)(std::sin(a) * r * 0.8));
    }
    DWORD chosen_ = 0;
    int at_ = 0, was_ = 0, x_ = 0, y_ = 0;
    double pos_ = 0, last_ = 0;
    bool held_ = false, turned_ = false, far_ = false;
};

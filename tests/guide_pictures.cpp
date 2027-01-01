// Takes the pictures of the User's Guide on Windows: starts opendigi.exe with made-up contacts, made-up signals and a made-up radio, and
// captures its windows. It touches neither a real radio, nor a sound device, nor the data of an installed OpenDigi.
//   g++ -std=c++17 -O2 -static -D_WIN32_WINNT=0x0A00 -Isrc tests/guide_pictures.cpp src/psk.cpp src/modem.cpp -o guide_pictures.exe -lgdiplus -ldwmapi -lws2_32 -lgdi32 -luser32
//   guide_pictures <opendigi.exe> <a new, empty folder to work in> <folder for the pictures> [seconds without keyboard and mouse to wait for first]
#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include "psk.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
using namespace Gdiplus;
typedef std::string Str;
typedef std::vector<float> Sound;
typedef std::unique_ptr<Bitmap> Pic;

static Str exe, work, out;
static double dpi = 96;
static int S(double px) { return (int)std::lround(px * dpi / 96); }
static std::wstring W(const Str& s) { return std::wstring(s.begin(), s.end()); }
static void write(const Str& p, const Str& t) { std::ofstream(p, std::ios::binary) << t; }

// ---------------------------------------------------------------- the signals
constexpr int RATE = 12000;
static Sound rtty45(double mark, const Str& text) {
    rtty::Settings s;
    rtty::Modulator m(RATE, s, mark, mark + 170);            // as it sounds in LSB
    rtty::Encoder e;
    Sound v;
    m.start(v, .3);
    for (char c : text) for (auto k : e.put(c, s)) m.code(k, v);
    m.finish(v);
    return v;
}
static Sound psk31(double hz, const Str& text) {
    psk::Modulator m(RATE, hz);
    Sound v;
    m.start(v, 1.5);
    for (char c : text) { m.put((unsigned char)c, v); if (c == '\n') m.idle(v, 80); }   // thinks for a moment: its IMD can be measured
    m.finish(v);
    return v;
}
static void wav(const Str& path, const std::vector<std::pair<double, Sound>>& parts, double seconds) {
    std::mt19937 g(5);
    std::normal_distribution<float> n(0, 260);
    std::vector<int16_t> x((size_t)(seconds * RATE));
    for (size_t i = 0; i < x.size(); i++) {
        double v = n(g);
        for (auto& p : parts) if (!p.second.empty()) v += p.first * p.second[i % p.second.size()];
        x[i] = (int16_t)std::clamp(v, -32000.0, 32000.0);
    }
    Str o = "RIFF";
    auto num = [&](uint32_t v, int b) { for (int i = 0; i < b; i++) o += (char)(v >> (8 * i)); };
    const uint32_t size = (uint32_t)x.size() * 2;
    num(36 + size, 4); o += "WAVEfmt "; num(16, 4); num(1, 2); num(1, 2); num(RATE, 4); num(RATE * 2, 4); num(2, 2); num(16, 2); o += "data"; num(size, 4);
    write(path, o + Str((const char*)x.data(), size));
}

// ---------------------------------------------------------------- the radio: as much of flrig as OpenDigi asks for
static std::mutex radio_mx;
static double hz = 14085000;
static Str mode = "LSB-D";
static void serve(SOCKET s) {
    for (;;) {
        SOCKET c = accept(s, nullptr, nullptr);
        if (c == INVALID_SOCKET) return;
        std::thread([c]() {
            Str in;
            char b[4096];
            for (int n; (n = recv(c, b, sizeof b, 0)) > 0;) {
                in.append(b, n);
                const size_t end = in.find("</methodCall>");
                if (end == Str::npos) continue;
                auto between = [&](const Str& a, const Str& z) { const size_t i = in.find(a); return i == Str::npos ? Str() : in.substr(i + a.size(), in.find(z, i + a.size()) - i - a.size()); };
                const Str m = between("<methodName>", "<");
                Str r = "<string>0</string>";
                {
                    std::lock_guard<std::mutex> g(radio_mx);
                    if (m == "rig.set_frequency") hz = atof(between("<double>", "<").c_str());
                    else if (m == "rig.set_mode") mode = between("<string>", "<");
                    else if (m == "rig.get_vfo" || m == "rig.get_vfoA" || m == "rig.get_vfoB") r = "<string>" + std::to_string((long long)hz) + "</string>";
                    else if (m == "rig.get_mode") r = "<string>" + mode + "</string>";
                    else if (m == "rig.get_power") r = "<i4>50</i4>";
                    else if (m == "rig.get_xcvr") r = "<string>IC-7300</string>";
                    else if (m == "rig.get_modes") {
                        r = "<array><data>";
                        for (auto x : {"LSB", "USB", "AM", "FM", "CW", "CW-R", "RTTY", "RTTY-R", "LSB-D", "USB-D"}) r += Str("<value><string>") + x + "</string></value>";
                        r += "</data></array>";
                    }
                }
                const Str body = "<?xml version=\"1.0\"?><methodResponse><params><param><value>" + r + "</value></param></params></methodResponse>";
                const Str all = "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
                send(c, all.data(), (int)all.size(), 0);
                break;
            }
            shutdown(c, SD_SEND);
            closesocket(c);
        }).detach();
    }
}

// ---------------------------------------------------------------- windows
static DWORD pid = 0;
static HANDLE process = nullptr;
static Str title_of(HWND h) { wchar_t b[200] = L""; GetWindowTextW(h, b, 200); Str o; for (wchar_t* p = b; *p; p++) o += *p < 128 ? (char)*p : '?'; return o; }
static Str class_of(HWND h) { char b[100] = ""; GetClassNameA(h, b, 100); return b; }
static HWND window(const Str& cls, const Str& title, double seconds = 20) {
    struct Q { Str cls, title; HWND found; };
    for (double t = 0; t < seconds; t += .2) {
        Q q{cls, title, nullptr};
        EnumWindows([](HWND h, LPARAM l) -> BOOL {
            auto& q = *(Q*)l;
            DWORD p = 0;
            GetWindowThreadProcessId(h, &p);
            if (p != pid || !IsWindowVisible(h) || class_of(h) != q.cls || title_of(h).compare(0, q.title.size(), q.title)) return TRUE;
            q.found = h;
            return FALSE;
        }, (LPARAM)&q);
        if (q.found) return q.found;
        Sleep(200);
    }
    printf("no window %s '%s'\n", cls.c_str(), title.c_str());
    return nullptr;
}
static std::vector<HWND> children(HWND h, const Str& cls, const Str& text = "") {   // the visible ones
    struct Q { Str cls, text; std::vector<HWND> v; } q{cls, text, {}};
    EnumChildWindows(h, [](HWND c, LPARAM l) -> BOOL {
        auto& q = *(Q*)l;
        if (IsWindowVisible(c) && !_stricmp(class_of(c).c_str(), q.cls.c_str()) && !title_of(c).compare(0, q.text.size(), q.text)) q.v.push_back(c);
        return TRUE;
    }, (LPARAM)&q);
    return q.v;
}
static RECT frame(HWND h) {                                  // what is seen of the window, without the wide border that Windows adds
    RECT r{}, a{};
    GetWindowRect(h, &r);
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &a, sizeof a)) && a.right > a.left) return a;
    return r;
}
// The window goes away from under the mouse pointer: else a button of it is lit
static void away(HWND h) {
    POINT m{};
    GetCursorPos(&m);
    RECT r{}, desk{};
    GetWindowRect(h, &r);
    if (!PtInRect(&r, m)) return;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &desk, 0);
    const int w = r.right - r.left, t = r.bottom - r.top;
    int x = r.left, y = r.top;
    if (m.x + 10 + w <= desk.right) x = m.x + 10;
    else if (m.x - 10 - w >= desk.left) x = m.x - 10 - w;
    else if (m.y + 10 + t <= desk.bottom) y = m.y + 10;
    else if (m.y - 10 - t >= desk.top) y = m.y - 10 - t;
    else { printf("the mouse pointer is on %s\n", title_of(h).c_str()); return; }
    SetWindowPos(h, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    Sleep(400);
}
static Pic take(HWND h) {
    RECT w{};
    GetWindowRect(h, &w);
    const RECT f = frame(h);
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, w.right - w.left, w.bottom - w.top);
    SelectObject(dc, bm);
    RedrawWindow(h, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
    PrintWindow(h, dc, 0);                                   // the first time a menu can still be empty, and a text half drawn
    GdiFlush();
    Sleep(300);
    if (!PrintWindow(h, dc, 2)) PrintWindow(h, dc, 0);       // 2: PW_RENDERFULLCONTENT, with the frame as it is on the screen
    GdiFlush();
    bool black = true;                                       // Wine does that for windows of another program: then from the screen
    for (int i = 1; i < 40 && black; i++) for (int k = 1; k < 40; k++) if (GetPixel(dc, (w.right - w.left) * i / 40, (w.bottom - w.top) * k / 40)) { black = false; break; }
    if (black) { static bool told = false; if (!told) puts("from the screen"); told = true; BitBlt(dc, 0, 0, w.right - w.left, w.bottom - w.top, screen, w.left, w.top, SRCCOPY); }
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP cut = CreateCompatibleBitmap(screen, f.right - f.left, f.bottom - f.top);
    const HGDIOBJ was = SelectObject(mem, cut);
    BitBlt(mem, 0, 0, f.right - f.left, f.bottom - f.top, dc, f.left - w.left, f.top - w.top, SRCCOPY);
    SelectObject(mem, was);
    Pic p(Bitmap::FromHBITMAP(cut, nullptr));
    DeleteDC(mem); DeleteDC(dc); DeleteObject(cut); DeleteObject(bm); ReleaseDC(nullptr, screen);
    return p;
}
static RECT in(HWND top, HWND child) { RECT r{}; const RECT f = frame(top); GetWindowRect(child, &r); OffsetRect(&r, -f.left, -f.top); return r; }
static Pic crop(Bitmap& p, RECT r) {
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min<LONG>(r.right, p.GetWidth()); r.bottom = std::min<LONG>(r.bottom, p.GetHeight());
    return Pic(p.Clone((INT)r.left, (INT)r.top, (INT)(r.right - r.left), (INT)(r.bottom - r.top), PixelFormat24bppRGB));
}
static void save(Bitmap& p, const Str& name) {
    static const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    Pic q(p.Clone(0, 0, (INT)p.GetWidth(), (INT)p.GetHeight(), PixelFormat24bppRGB));
    q->SetResolution((REAL)dpi, (REAL)dpi);
    const Status s = q->Save(W(out + "\\" + name + ".png").c_str(), &png, nullptr);
    printf("%s.png %u x %u%s\n", name.c_str(), p.GetWidth(), p.GetHeight(), s == Ok ? "" : " FAILED");
}

// ---------------------------------------------------------------- the program
static HWND start(std::map<Str, Str> more) {
    std::map<Str, Str> s = {{"station_callsign", "N0CALL"}, {"my_name", "Pat"}, {"my_qth", "Dayton"}, {"my_state", "OH"}, {"my_zone", "4"}, {"my_gridsquare", "EM79"}, {"my_rig", "IC-7300"}, {"my_antenna", "Dipole"},
        {"rig_type", "flrig"}, {"rig_host", "127.0.0.1"}, {"rig_port", "12399"}, {"cat_model", "Icom IC-7300MKII"}, {"cat_port", "COM5"}, {"cat_baud", "115200"}, {"cat_civ", "B6"}, {"rig_power", ""}, {"tx_pwr", "50"},
        {"sound_in", "test-radio-in"}, {"sound_out", "test-radio"}, {"level", "50"}, {"psk_level", "22"}, {"in_gain", "55"}, {"in_win", "100"}, {"squelch", "50"}, {"spk_vol", "40"}, {"spk_sq", "1"},
        {"preset", "1"}, {"preset1", "50,55,50"}, {"auto_mode", "1"}, {"lookup_on", "0"}, {"book_on", "0"}, {"olb_on", "0"}, {"net_on", "0"}, {"backup_dir", "E:\\\\Backup\\\\OpenDigi"}, {"backup_startup", "0"}, {"backup_shutdown", "0"},
        {"maximized", "0"}, {"middle", "2210"}, {"op_mode", "RTTY"}, {"time_zone", "UTC"}};
    for (auto& [k, v] : more) s[k] = v;
    Str j = "{";
    for (auto& [k, v] : s) j += (j.size() > 1 ? ", \"" : "\"") + k + "\": \"" + v + "\"";
    write(work + "\\data\\settings.json", j + "}");
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    Str cmd = "\"" + exe + "\"";
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, work.c_str(), &si, &pi)) { printf("opendigi.exe could not be started\n"); exit(1); }
    CloseHandle(pi.hThread);
    process = pi.hProcess;
    pid = pi.dwProcessId;
    HWND h = window("OpenDigiWnd", "OpenDigi");
    if (!h) { TerminateProcess(process, 1); exit(1); }
    if (HWND splash = window("OpenDigiSplash", "", 1)) PostMessageW(splash, WM_LBUTTONDOWN, 0, 0);
    SetWindowPos(h, nullptr, S(10), S(10), S(1246), S(790), SWP_NOZORDER | SWP_NOACTIVATE);
    away(h);
    return h;
}
static void stop(HWND h) {
    PostMessageW(h, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(process, 15000) != WAIT_OBJECT_0) { printf("had to end it\n"); TerminateProcess(process, 1); }   // only the one started here
    CloseHandle(process);
}
static Pic dialog(HWND h, int id, const Str& title, std::function<void(HWND)> before = nullptr) {
    PostMessageW(h, WM_COMMAND, id, 0);
    HWND d = window("OpenDigiWnd", title, 10);
    if (!d) return nullptr;
    Sleep(700);
    away(d);
    if (before) { before(d); Sleep(500); }
    Pic p = take(d);
    PostMessageW(d, WM_CLOSE, 0, 0);
    Sleep(700);
    return p;
}

// ---------------------------------------------------------------- pictures that are put together
struct Sheet {
    Bitmap bm;
    Graphics g;
    Sheet(double w, double h, Color back) : bm(S(w), S(h), PixelFormat24bppRGB), g(&bm) {
        g.Clear(back);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    }
    void put(Bitmap& p, double x, double y) { g.DrawImage(&p, Rect(S(x), S(y), (INT)p.GetWidth(), (INT)p.GetHeight()), 0, 0, (INT)p.GetWidth(), (INT)p.GetHeight(), UnitPixel); }
    void text(const wchar_t* t, double x, double y, double size, bool bold, Color c, StringAlignment a = StringAlignmentNear) {
        static const bool segoe = FontFamily(L"Segoe UI").IsAvailable();
        Font f(segoe ? L"Segoe UI" : L"Liberation Sans", (REAL)S(size), bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        StringFormat s;
        s.SetAlignment(a);
        SolidBrush b(c);
        g.DrawString(t, -1, &f, PointF((REAL)S(x), (REAL)S(y)), &s, &b);
    }
};
static void alc() {
    Sheet s(820, 300, Color(0xff, 0xff, 0xff));
    const Color black(0x20, 0x20, 0x20), gray(0x60, 0x68, 0x70), good(0x1b, 0x7a, 0x33), bad(0xb7, 0x1c, 0x1c);
    s.text(L"The ALC meter of the radio while you send", 230, 12, 17, true, black);
    struct Row { const wchar_t *name, *note; int lit; Color c; };
    const Row rows[] = {{L"RTTY, right", L"The ALC just begins to move, or stays just below that", 4, good}, {L"PSK31, right", L"The ALC does not move at all", 0, good}, {L"Too much, for both", L"Far beyond the ALC zone: turn Output down", 24, bad}};
    for (int i = 0; i < 3; i++) {
        const double y = 50 + i * 82;
        s.text(rows[i].name, 20, y, 16, true, rows[i].c);
        SolidBrush back(Color(0x20, 0x26, 0x2c)), off(Color(0x3c, 0x44, 0x4c)), on(rows[i].lit > 20 ? Color(0xe5, 0x39, 0x35) : Color(0x43, 0xa0, 0x47));
        s.g.FillRectangle(&back, S(230), S(y), S(560), S(24));
        for (int k = 0; k < 37; k++) s.g.FillRectangle(k < rows[i].lit ? &on : &off, S(234 + k * 15), S(y + 4), S(12), S(16));
        Pen p(gray, (REAL)S(1.5));
        s.g.DrawLine(&p, S(232), S(y + 32), S(484), S(y + 32));
        s.g.DrawLine(&p, S(232), S(y + 28), S(232), S(y + 36));
        s.g.DrawLine(&p, S(484), S(y + 28), S(484), S(y + 36));
        s.text(L"the ALC zone", 492, y + 23, 13, false, gray);
        s.text(rows[i].note, 230, y + 41, 14, false, black);
    }
    save(s.bm, "alc");
}

int main(int argc, char** argv) {
    if (argc < 4) { puts("guide_pictures <opendigi.exe> <empty folder> <folder for the pictures> [idle seconds]"); return 1; }
    exe = argv[1]; work = argv[2]; out = argv[3];
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    GdiplusStartupInput gi;
    ULONG_PTR token;
    GdiplusStartup(&token, &gi, nullptr);
    dpi = GetDpiForSystem();
    printf("%.0f dots an inch\n", dpi);
    for (auto d : {"", "\\data", "\\data\\recordings", "\\sound"}) CreateDirectoryA((work + d).c_str(), nullptr);
    if (GetFileAttributesA((work + "\\data\\settings.json").c_str()) != INVALID_FILE_ATTRIBUTES) { puts("the folder to work in is not empty"); return 1; }
    CreateDirectoryA(out.c_str(), nullptr);
    SetEnvironmentVariableA("OPENDIGI_DATA", (work + "\\data").c_str());
    SetEnvironmentVariableA("OPENDIGI_SOUND_TEST", (work + "\\sound").c_str());

    const Str qso = "\nRYRYRY CQ CQ CQ DE W1XYZ W1XYZ W1XYZ PSE K\nW1XYZ DE K2ABC K2ABC K2ABC KN\nK2ABC DE W1XYZ TNX FOR THE CALL. UR RST 599 599. NAME IS TOM TOM. QTH BOSTON MA. HW? K2ABC DE W1XYZ KN\n";
    const Sound main_rtty = rtty45(2125, qso);
    const auto band = std::vector<std::pair<double, Sound>>{{4200, main_rtty}, {1100, rtty45(1095, "CQ TEST DE N9XYZ N9XYZ CQ CQ TEST DE N9XYZ ")}};
    const auto psks = std::vector<std::pair<double, Sound>>{{3600, psk31(1500, "CQ CQ CQ de W1XYZ W1XYZ W1XYZ pse k\nW1XYZ de K2ABC K2ABC kn\nK2ABC de W1XYZ  Hello Ann, thanks for the call. Your RSQ is 599 599. Name is Tom Tom. QTH Boston, MA. How copy? K2ABC de W1XYZ kn\n")},
        {1500, psk31(810, "cq cq de n9xyz n9xyz pse k ")}, {900, psk31(1130, "the weather here is cloudy and cold ")}, {1700, psk31(1245, "tnx fer the nice qso, 73 and good dx ")}, {1100, psk31(2010, "antenna is a dipole at 10 m ")}, {1900, psk31(2430, "cq dx cq dx de ve3tst ve3tst ")}};
    wav(work + "\\data\\recordings\\OpenDigi_20261231_162127Z_14.085MHz.wav", band, 40);
    Str log;
    const char* rows[][8] = {{"1", "20m", "W1XYZ", "Tom", "14.082875", "RTTY", "180210", "MA"}, {"2", "20m", "K2ABC", "Ann", "14.071500", "PSK31", "181510", "NY"}, {"3", "20m", "VE3TST", "Marc", "14.071820", "PSK31", "183110", "ON"},
                             {"4", "20m", "N5TST", "Bill", "14.083210", "RTTY", "184410", "TX"}, {"5", "15m", "DL0XYZ", "Jens", "21.071340", "PSK31", "190210", ""}};
    for (auto& r : rows) {
        const Str m = r[5];
        log += Str("{\"_id\": \"") + r[0] + "\", \"_state\": \"sent\", \"band\": \"" + r[1] + "\", \"call\": \"" + r[2] + "\", \"name\": \"" + r[3] + "\", \"freq\": \"" + r[4] + "\", \"mode\": \"" + (m == "RTTY" ? m : Str("PSK\", \"submode\": \"PSK31")) +
               "\", \"qso_date\": \"20261230\", \"time_on\": \"" + r[6] + "\", \"rst_sent\": \"599\", \"rst_rcvd\": \"599\", \"tx_pwr\": \"50\", \"station_callsign\": \"N0CALL\", \"state\": \"" + r[7] + "\"}\n";
    }
    write(work + "\\data\\contacts.jsonl", log);

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(12399);
    if (bind(s, (sockaddr*)&a, sizeof a) || listen(s, 20)) { puts("port 12399 is taken"); return 1; }
    std::thread(serve, s).detach();

    const double idle = argc > 4 ? atof(argv[4]) : 0;
    for (int i = 0; idle > 0; i++) {                         // the windows come to the front: not while somebody works
        LASTINPUTINFO l{sizeof l, 0};
        GetLastInputInfo(&l);
        if (GetTickCount() - l.dwTime > idle * 1000) break;
        if (i > 1800) { puts("the computer was in use for an hour: no pictures taken"); return 2; }
        Sleep(2000);
    }

    // ---- RTTY
    wav(work + "\\sound\\radio.wav", band, 110);
    HWND h = start({});
    Sleep(31000);
    Pic p = take(h);
    save(*p, "main");
    auto boxes = children(h, "OpenDigiPaintBox");
    auto width = [&](HWND b) { return in(h, b).right - in(h, b).left; };
    std::sort(boxes.begin(), boxes.end(), [&](HWND x, HWND y) { return width(x) > width(y); });
    const RECT fall = in(h, boxes.at(0));
    HWND scope = nullptr;
    for (HWND b : boxes) if (b != boxes[0] && in(h, b).left >= fall.right - 2 && std::abs(in(h, b).top - fall.top) < 6) scope = b;
    RECT cross = in(h, scope);
    HWND text = nullptr;                                     // the received text: the upper one of the two in the same column
    for (HWND e : children(h, "RICHEDIT50W")) if (!text || in(h, e).top < in(h, text).top) text = e;
    const RECT tr = in(h, text);
    auto label = [&](const Str& t) { const auto v = children(h, "Static", t); return v.empty() ? RECT{} : in(h, v[0]); };
    const RECT spk = label("Speakers"), sql = label("Squelch");
    save(*crop(*p, {fall.left - S(4), fall.top - S(4), cross.right + S(4), tr.top + S(70)}), "controls");
    save(*crop(*p, {spk.left - S(54), tr.top - S(60), sql.right + S(6), tr.top - S(2)}), "dials");
    Pic cross_rtty = crop(*p, cross), spk_on = crop(*p, {spk.left - S(54), tr.top - S(58), spk.right + S(4), tr.top - S(2)});
    auto click = [&](const RECT& name) {                     // on the dial left of its name
        const POINT at{name.left - S(26), name.top + S(14)};
        const RECT f = frame(h);
        POINT q{at.x + f.left, at.y + f.top};
        ScreenToClient(h, &q);
        HWND dial = ChildWindowFromPointEx(h, q, CWP_SKIPINVISIBLE);
        MapWindowPoints(h, dial, &q, 1);
        PostMessageW(dial, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(q.x, q.y));
        PostMessageW(dial, WM_LBUTTONUP, 0, MAKELPARAM(q.x, q.y));
        Sleep(800);
    };
    auto dial_at = [&](const RECT& name) { return crop(*take(h), {name.left - S(54), tr.top - S(58), name.right + S(4), tr.top - S(2)}); };
    Pic by_hand = dial_at(sql);
    click(sql);
    Pic by_itself = dial_at(sql);
    click(sql);
    {
        Sheet t(640, 130, Color(0xff, 0xff, 0xff));
        t.put(*by_hand, 110, 16); t.put(*by_itself, 420, 16);
        t.text(L"By hand", 160, 88, 14, false, Color(0x20, 0x20, 0x20), StringAlignmentCenter);
        t.text(L"Automatic", 470, 88, 14, false, Color(0x20, 0x20, 0x20), StringAlignmentCenter);
        save(t.bm, "squelch");
    }
    click(spk);                                              // SQL off
    Pic spk_off = crop(*take(h), {spk.left - S(54), tr.top - S(58), spk.right + S(4), tr.top - S(2)});
    {
        Sheet t(640, 130, Color(0xff, 0xff, 0xff));
        t.put(*spk_off, 90, 16); t.put(*spk_on, 400, 16);
        t.text(L"Everything, noise too", 160, 88, 14, false, Color(0x20, 0x20, 0x20), StringAlignmentCenter);
        t.text(L"SQL: silent until text arrives", 470, 88, 14, false, Color(0x20, 0x20, 0x20), StringAlignmentCenter);
        save(t.bm, "speakers");
    }
    // the menu Radio with its bands: the menus are windows of their own
    PostMessageW(h, WM_SYSCOMMAND, SC_KEYMENU, 0);
    Sleep(500);
    for (int k : {VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_RIGHT}) { PostMessageW(h, WM_KEYDOWN, k, 0); Sleep(150); }
    Sleep(500);
    {
        Pic back = take(h);
        const RECT f = frame(h);
        std::vector<HWND> menus;
        for (HWND m = nullptr; (m = FindWindowExW(nullptr, m, L"#32768", nullptr));) { DWORD q = 0; GetWindowThreadProcessId(m, &q); if (q == pid && IsWindowVisible(m)) menus.insert(menus.begin(), m); }
        printf("%d menus\n", (int)menus.size());
        Graphics g(back.get());
        RECT all{0, 0, 0, 0};
        for (HWND m : menus) {
            Pic mp = take(m);
            const RECT r = frame(m);
            g.DrawImage(mp.get(), Rect(r.left - f.left, r.top - f.top, (INT)mp->GetWidth(), (INT)mp->GetHeight()), 0, 0, (INT)mp->GetWidth(), (INT)mp->GetHeight(), UnitPixel);
            all.right = std::max(all.right, r.right - f.left); all.bottom = std::max(all.bottom, r.bottom - f.top);
        }
        if (menus.size() > 1) save(*crop(*back, {0, 0, all.right + S(20), all.bottom + S(12)}), "places");
    }
    for (int i = 0; i < 4; i++) { PostMessageW(h, WM_KEYDOWN, VK_ESCAPE, 0); Sleep(150); }
    if (Pic d = dialog(h, 242, "Settings", [](HWND d) {      // the page Radio, as it looks for a radio on a USB port. Never saved
        for (HWND c : children(d, "ComboBox")) {
            wchar_t t[80] = L"";
            SendMessageTimeoutW(c, WM_GETTEXT, 80, (LPARAM)t, 0, 1000, nullptr);
            if (wcsncmp(t, L"flrig", 5)) continue;
            SendMessageW(c, CB_SETCURSEL, 1, 0);
            SendMessageW(GetParent(c), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(c), CBN_SELCHANGE), (LPARAM)c);
            break;
        }
    })) save(*d, "radio");
    if (Pic d = dialog(h, 243, "Settings")) save(*d, "keying");
    if (Pic d = dialog(h, 246, "Settings")) save(*d, "backup");
    // a recording is played
    PostMessageW(h, WM_COMMAND, 113, 0);
    for (HWND b : children(h, "Button", "Play Back")) PostMessageW(b, BM_CLICK, 0, 0);
    Sleep(22000);
    p = take(h);
    save(*crop(*p, {fall.left - S(4), fall.bottom + S(2), cross.right + S(4), tr.top + S(110)}), "play");
    stop(h);

    // ---- PSK31
    { std::lock_guard<std::mutex> g(radio_mx); hz = 14070000; mode = "USB-D"; }
    wav(work + "\\sound\\radio.wav", psks, 110);
    h = start({{"op_mode", "PSK31"}, {"middle", "1500"}, {"bank_psk", "3"}});
    Sleep(34000);
    p = take(h);
    save(*p, "psk31");
    Pic cross_psk = crop(*p, cross);
    if (Pic d = dialog(h, 241, "Settings")) save(*d, "sound");
    if (Pic d = dialog(h, 250, "Messages")) save(*d, "messages");
    stop(h);

    // ---- only noise
    wav(work + "\\sound\\radio.wav", {}, 60);
    h = start({{"op_mode", "PSK31"}, {"middle", "1500"}, {"auto_mode", "0"}});
    Sleep(8000);
    Pic cross_noise = crop(*take(h), cross);
    stop(h);
    {
        Sheet t(720, 175, Color(0xff, 0xff, 0xff));
        const double w = cross_rtty->GetWidth() * 96 / dpi;
        const wchar_t* names[] = {L"RTTY, tuned well", L"PSK31, tuned well", L"Only noise"};
        Bitmap* pics[] = {cross_rtty.get(), cross_psk.get(), cross_noise.get()};
        for (int i = 0; i < 3; i++) { t.put(*pics[i], 120 + i * 240 - w / 2, 12); t.text(names[i], 120 + i * 240, 142, 15, false, Color(0x20, 0x20, 0x20), StringAlignmentCenter); }
        save(t.bm, "cross");
    }
    alc();
    puts("done");
    return 0;
}

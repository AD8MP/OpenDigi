// OpenDigi (until 2027-01-01: OpenRTTY) - RTTY and PSK31 for amateur radio, a companion of OpenLogBook. Native Windows (Win32).
#include "app.h"
#include "splash.h"
#include <objbase.h>
#include <shobjidl.h>

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    SetCurrentProcessExplicitAppUserModelID(L"AD8MP.OpenDigi");
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR gtoken = 0;
    Gdiplus::GdiplusStartup(&gtoken, &gsi, nullptr);
    ui::init(hinst);
    int rc = 0;
    try {
        // two of them in the same folder would write over each other's settings and contacts
        // (the name of the mutex is that of OpenRTTY, as the program was called before: the two may not run there together either)
        const std::wstring name = u::W("OpenRTTY-" + u::fmt("%zx", std::hash<Str>()(u::lower(u::data_dir()))));
        CreateMutexW(nullptr, FALSE, name.c_str());
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            HWND w = FindWindowW(nullptr, L"OpenDigi " APP_VERSION);
            if (!w) w = FindWindowW(nullptr, L"OpenRTTY " APP_VERSION);
            if (w) { if (IsIconic(w)) ShowWindow(w, SW_RESTORE); SetForegroundWindow(w); }
            ExitProcess(0);
        }
        show_splash(5000);   // 5 seconds, or until clicked
        App* app = new App();
        splash_activate_after(app->hwnd);
        app->start();
        rc = ui::message_loop();
    } catch (std::exception& e) {
        MessageBoxW(nullptr, u::W(Str("OpenDigi could not start:\n\n") + e.what()).c_str(), L"OpenDigi", MB_OK | MB_ICONERROR);
        rc = 1;
    }
    ExitProcess(rc);
}

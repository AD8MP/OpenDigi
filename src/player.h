// Plays a recording on the computer's speakers, never on the radio's output (see speaker.h). Reads the file bit by bit, as it may last
// for hours, and hands the same sound to the decoders, 12000 points a second.
#pragma once
#include "speaker.h"
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

class Player {
public:
    ~Player() { stop(); }
    // radio_in, radio_out: the radio's devices. Throws when the file cannot be played
    void start(const Str& path, const Str& radio_in, const Str& radio_out) {
        stop();
        HANDLE h = CreateFileW(u::W(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) throw std::runtime_error("The recording cannot be opened: " + path);
        try { open(h); } catch (...) { CloseHandle(h); throw; }
        quit_ = false;
        at_ = 0;
        on_ = true;
        thread_ = std::thread([this, h, radio_in, radio_out]() { run(h, radio_in, radio_out); CloseHandle(h); on_ = false; });
    }
    void stop() { quit_ = true; if (thread_.joinable()) thread_.join(); }
    bool playing() const { return on_; }
    double seconds() const { return at_; }                  // how far it is
    double length() const { return rate_ ? (double)size_ / wide_ / rate_ : 0; }
    Str problem() { std::lock_guard<std::mutex> g(mx_); return std::exchange(problem_, {}); }
    std::atomic<double> volume{0.5};                        // 0 to 1
    std::function<void(const int16_t*, size_t)> feed;       // in its own thread
    Str side() const { return side_; }                      // the sideband it was recorded in, as the file says: LSB, USB or nothing
private:
    void open(HANDLE h) {
        LARGE_INTEGER whole{};
        GetFileSizeEx(h, &whole);
        auto get = [&](uint64_t at, size_t n) {
            LARGE_INTEGER p;
            p.QuadPart = (LONGLONG)at;
            Str b(n, 0);
            DWORD done = 0;
            if (!SetFilePointerEx(h, p, nullptr, FILE_BEGIN) || !ReadFile(h, b.data(), (DWORD)n, &done, nullptr)) done = 0;
            b.resize(done);
            return b;
        };
        auto num = [](const Str& b, size_t at, int n) { uint32_t v = 0; for (int i = 0; i < n && at + i < b.size(); i++) v |= (uint32_t)(uint8_t)b[at + i] << (8 * i); return v; };
        const Str head = get(0, 12);
        if (head.size() < 12 || head.compare(0, 4, "RIFF") || head.compare(8, 4, "WAVE")) throw std::runtime_error("This is not a WAV file.");
        rate_ = 0;
        side_.clear();
        for (uint64_t at = 12; at + 8 <= (uint64_t)whole.QuadPart;) {
            const Str c = get(at, 8);
            const uint32_t n = num(c, 4, 4);
            if (!c.compare(0, 4, "fmt ")) {
                const Str f = get(at + 8, 16);
                const uint32_t kind = num(f, 0, 2), bits = num(f, 14, 2);
                channels_ = (int)num(f, 2, 2);
                rate_ = (int)num(f, 4, 4);
                if ((kind != 1 && kind != 0xFFFE) || bits != 16 || channels_ < 1 || channels_ > 2 || rate_ < 4000 || rate_ > 192000) throw std::runtime_error("Only WAV files of 16 bits, mono or stereo, can be played.");
                wide_ = channels_ * 2;
            } else if (!c.compare(0, 4, "LIST")) {
                const Str t = get(at + 8, std::min<uint32_t>(n, 4096));   // OpenRTTY and the recorder of an Icom write the mode here
                for (auto m : {"LSB", "USB"}) if (side_.empty() && t.find(m) != Str::npos) side_ = m;
            } else if (!c.compare(0, 4, "data")) {
                if (!rate_) break;
                size_ = std::min<uint64_t>(n, (uint64_t)whole.QuadPart - at - 8) / wide_ * wide_;
                LARGE_INTEGER p;
                p.QuadPart = (LONGLONG)at + 8;
                SetFilePointerEx(h, p, nullptr, FILE_BEGIN);
                if (size_) return;
                break;
            }
            at += 8 + (uint64_t)n + (n & 1);
        }
        throw std::runtime_error("There is no sound in this file.");
    }
    void run(HANDLE h, const Str& in, const Str& out) {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        {
            Speaker s(rate_, in, out);
            Str told;
            std::vector<int16_t> raw((size_t)(rate_ / 20) * channels_);
            uint64_t done = 0;
            const double began = u::mono_seconds();
            tail_.assign(HALF, 0);
            next_ = HALF;
            for (;;) {
                const double now = u::mono_seconds() - began, given = (double)done / wide_ / rate_;
                // the last letters come a little after the sound
                at_ = std::min(now, length());
                if (quit_ || (done >= size_ && now > given + 0.9)) break;
                if (done >= size_ || given - now > 0.2) { Sleep(15); continue; }
                DWORD n = 0;
                if (!ReadFile(h, raw.data(), (DWORD)std::min<uint64_t>(raw.size() * 2, size_ - done), &n, nullptr) || n < (DWORD)wide_) break;
                done += n;
                snd::Samples x(n / wide_);
                for (size_t i = 0; i < x.size(); i++) x[i] = channels_ == 1 ? raw[i] : (int16_t)((raw[2 * i] + raw[2 * i + 1]) / 2);
                if (feed) decode(x);
                if (const Str p = s.play(x, volume, true); p != told) { told = p; std::lock_guard<std::mutex> g(mx_); problem_ = p; }   // it is read all the same
            }
        }
        if (com) CoUninitialize();
    }
    void decode(const snd::Samples& x) {                    // to 12000 a second, with a windowed sinc
        if (rate_ == 12000) { feed(x.data(), x.size()); return; }
        tail_.insert(tail_.end(), x.begin(), x.end());
        const double cut = std::min(1.0, 12000.0 / rate_);
        snd::Samples o;
        for (; next_ + HALF + 1 < (double)tail_.size(); next_ += rate_ / 12000.0) {
            double v = 0;
            for (long k = (long)next_ - HALF + 1; k <= (long)next_ + HALF; k++) {
                const double a = 3.14159265358979 * (next_ - (double)k);
                v += tail_[(size_t)k] * (std::fabs(a) < 1e-9 ? cut : std::sin(a * cut) / a) * (0.5 + 0.5 * std::cos(a / (HALF + 1)));
            }
            o.push_back((int16_t)std::clamp(v, -32767.0, 32767.0));
        }
        const long gone = (long)next_ - HALF;
        if (gone > 0) { tail_.erase(tail_.begin(), tail_.begin() + gone); next_ -= (double)gone; }
        feed(o.data(), o.size());
    }
    static constexpr long HALF = 96;                        // enough for 48000 a second as well
    snd::Samples tail_;
    double next_ = 0;
    Str side_;
    std::thread thread_;
    std::atomic<bool> quit_{false}, on_{false};
    std::atomic<double> at_{0};
    int rate_ = 0, channels_ = 1, wide_ = 2;
    uint64_t size_ = 0;
    std::mutex mx_;
    Str problem_;
};

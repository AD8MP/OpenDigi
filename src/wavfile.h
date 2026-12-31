// A WAV file that grows while it is recorded: 16 bits, mono. Its header is right again every few seconds, so that a crash loses nothing.
#pragma once
#include "shared/util.h"
#include <windows.h>
#include <stdexcept>

class WavFile {
public:
    WavFile(const Str& path, int rate, const Str& title, const Str& comment) : path_(path), rate_(rate) {
        h_ = CreateFileW(u::W(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) throw std::runtime_error("The recording could not be started: " + reason());
        // what it is, for other programs, as the recorder of an Icom writes it
        auto tag = [](const char* id, Str t) { t += '\0'; Str o = Str(id) + le((uint32_t)t.size(), 4) + t; if (t.size() & 1) o += '\0'; return o; };
        const Str list = "INFO" + tag("INAM", title) + tag("ICMT", comment) + tag("ISFT", "OpenRTTY");
        head_ = Str("fmt ") + le(16, 4) + le(1, 2) + le(1, 2) + le((uint32_t)rate, 4) + le((uint32_t)rate * 2, 4) + le(2, 2) + le(16, 2) + "LIST" + le((uint32_t)list.size(), 4) + list;
        header();
    }
    ~WavFile() { try { header(); } catch (...) {} CloseHandle(h_); }
    WavFile(const WavFile&) = delete;
    void put(const int16_t* p, size_t n) {
        write(p, n * 2);
        bytes_ += n * 2;
        if (bytes_ > 0xfff00000u) throw std::runtime_error("The recording has the largest size of a WAV file");
        if (bytes_ - told_ > (uint64_t)rate_ * 2 * 5) header();
    }
    double seconds() const { return (double)bytes_ / 2 / rate_; }
    const Str& path() const { return path_; }
private:
    static Str le(uint32_t v, int b) { Str o; for (int i = 0; i < b; i++) o += (char)(v >> (8 * i)); return o; }
    static Str reason() { const DWORD e = GetLastError(); return e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL ? Str("the disk is full") : u::fmt("Windows error %lu", e); }
    void write(const void* p, size_t n) {
        DWORD done = 0;
        if (n && (!WriteFile(h_, p, (DWORD)n, &done, nullptr) || done != n)) throw std::runtime_error("The recording stopped: " + reason());
    }
    void header() {
        const Str o = "RIFF" + le((uint32_t)(4 + head_.size() + 8 + bytes_), 4) + "WAVE" + head_ + "data" + le((uint32_t)bytes_, 4);
        LARGE_INTEGER at{};
        SetFilePointerEx(h_, at, nullptr, FILE_BEGIN);
        write(o.data(), o.size());
        SetFilePointerEx(h_, at, nullptr, FILE_END);
        told_ = bytes_;
    }
    HANDLE h_;
    Str path_, head_;
    int rate_;
    uint64_t bytes_ = 0, told_ = 0;
};

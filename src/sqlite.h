// SQLite: OpenLogBook's data, which are only read, and OpenDigi's own callbook.db. Windows 10 and 11 have it as winsqlite3.dll;
// otherwise libsqlite3-0.dll beside the program is used, as OpenLogBook has it.
#pragma once
#include "shared/util.h"
#include <windows.h>
#include <mutex>
#include <stdexcept>

struct Sqlite {
    int (*open)(const char*, void**, int, const char*) = nullptr;
    int (*close)(void*) = nullptr;
    int (*wait)(void*, int) = nullptr;
    int (*prepare)(void*, const char*, int, void**, const char**) = nullptr;
    int (*bind)(void*, int, const char*, int, void (*)(void*)) = nullptr;
    int (*step)(void*) = nullptr;
    int (*reset)(void*) = nullptr;
    int (*finish)(void*) = nullptr;
    int (*columns)(void*) = nullptr;
    const char* (*name)(void*, int) = nullptr;
    const unsigned char* (*text)(void*, int) = nullptr;
    const char* (*error)(void*) = nullptr;
    bool ready = false;
    bool load(HMODULE m) {
        if (!m) return false;
        auto get = [&](auto& f, const char* n) { f = reinterpret_cast<std::decay_t<decltype(f)>>(reinterpret_cast<void*>(GetProcAddress(m, n))); return f != nullptr; };
        return ready = get(open, "sqlite3_open_v2") && get(close, "sqlite3_close") && get(wait, "sqlite3_busy_timeout") && get(prepare, "sqlite3_prepare_v2") &&
                       get(bind, "sqlite3_bind_text") && get(step, "sqlite3_step") && get(reset, "sqlite3_reset") && get(finish, "sqlite3_finalize") && get(columns, "sqlite3_column_count") &&
                       get(name, "sqlite3_column_name") && get(text, "sqlite3_column_text") && get(error, "sqlite3_errmsg");
    }
};
inline Sqlite& sqlite(const Str& folder) {
    static std::mutex mx;
    static Sqlite s;
    std::lock_guard<std::mutex> g(mx);
    if (!s.ready) s.load(LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (!s.ready && !folder.empty()) s.load(LoadLibraryExW(u::W(u::path_join(u::dirname(folder), "libsqlite3-0.dll")).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH));
    return s;
}
class Db {
public:
    Db(const Str& folder, const Str& file, bool write = false) : s_(sqlite(folder)) {
        if (!s_.ready) throw std::runtime_error("Windows has no winsqlite3.dll to read the callbook with");
        const int READONLY = 1, READWRITE = 2, CREATE = 4;
        if (s_.open(u::path_join(folder, file).c_str(), &db_, write ? READWRITE | CREATE : READONLY, nullptr)) {
            const Str e = db_ ? s_.error(db_) : "no memory";
            if (db_) s_.close(db_);
            throw std::runtime_error(file + " could not be opened: " + e);
        }
        s_.wait(db_, write ? 20000 : 3000);
    }
    ~Db() { s_.close(db_); }
    Db(const Db&) = delete;
    Db& operator=(const Db&) = delete;
    std::vector<Row> query(const Str& sql, const StrVec& p = {}) {
        void* st = nullptr;
        if (s_.prepare(db_, sql.c_str(), -1, &st, nullptr)) throw std::runtime_error(s_.error(db_));
        for (size_t i = 0; i < p.size(); i++) s_.bind(st, (int)i + 1, p[i].c_str(), (int)p[i].size(), nullptr);
        std::vector<Row> out;
        int r;
        while ((r = s_.step(st)) == 100) {
            Row x;
            for (int i = 0; i < s_.columns(st); i++) { auto* t = s_.text(st, i); x[s_.name(st, i)] = t ? (const char*)t : ""; }
            out.push_back(std::move(x));
        }
        const Str e = r == 101 ? Str() : Str(s_.error(db_));
        s_.finish(st);
        if (!e.empty()) throw std::runtime_error(e);
        return out;
    }
    void run(const Str& sql, const StrVec& p = {}) { query(sql, p); }
    class Many {   // one statement for many rows
    public:
        Many(Db& d, const Str& sql) : d_(d) { if (d.s_.prepare(d.db_, sql.c_str(), -1, &st_, nullptr)) throw std::runtime_error(d.s_.error(d.db_)); }
        ~Many() { d_.s_.finish(st_); }
        Many(const Many&) = delete;
        Many& operator=(const Many&) = delete;
        void put(const StrVec& p) {
            for (size_t i = 0; i < p.size(); i++) d_.s_.bind(st_, (int)i + 1, p[i].c_str(), (int)p[i].size(), nullptr);
            const int r = d_.s_.step(st_);
            d_.s_.reset(st_);
            if (r != 101 && r != 100) throw std::runtime_error(d_.s_.error(d_.db_));
        }
    private:
        Db& d_;
        void* st_ = nullptr;
    };
    class Together {   // all of it or nothing
    public:
        explicit Together(Db& d) : d_(d) { d.run("BEGIN IMMEDIATE"); }
        ~Together() { if (!done_) try { d_.run("ROLLBACK"); } catch (std::exception&) {} }
        Together(const Together&) = delete;
        Together& operator=(const Together&) = delete;
        void keep() { d_.run("COMMIT"); done_ = true; }
    private:
        Db& d_;
        bool done_ = false;
    };
private:
    Sqlite& s_;
    void* db_ = nullptr;
};

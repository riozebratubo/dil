#include "dil_settings.h"

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#if defined(_WIN32)
// Declared rather than <windows.h>, whose macros the runtime headers do not
// survive: the one call that replaces a file in one step on Windows, and the
// conversion the path needs first. It is UTF-8 (the files directory under
// %LOCALAPPDATA%), which the ANSI calls read in the code page, so under a
// non-ASCII user name no settings were read or written (review 2026-11-04d).
extern "C" __declspec(dllimport) int __stdcall MoveFileExW(const wchar_t*, const wchar_t*, unsigned long);
extern "C" __declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned, unsigned long, const char*, int,
                                                                   wchar_t*, int);
#endif

// fopen, deliberately: the _s variants MSVC suggests exist nowhere else, and
// this file is compiled by three different compilers.
#ifdef _MSC_VER
#pragma warning(disable : 4996)
#endif

namespace dil {
namespace settings {
namespace {

struct Entry
{
    std::string key;
    std::string value;
};

// Sorted by key, so a lookup is a binary search and the written file is
// stable: the same settings always produce byte-identical output, which makes
// a diff of two runs mean something.
std::vector<Entry> g_entries;
std::string        g_path;
bool               g_loaded    = false;
bool               g_dirty     = false;
bool               g_autoflush = true;

#if defined(_WIN32)
std::wstring wide(const std::string& s)
{
    const int    n = MultiByteToWideChar(65001u /* CP_UTF8 */, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 0, L'\0');
    if (n > 0)
        MultiByteToWideChar(65001u, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
FILE* open_file(const std::string& path, const wchar_t* mode) { return _wfopen(wide(path).c_str(), mode); }
void  remove_file(const std::string& path) { _wremove(wide(path).c_str()); }
#define DIL_SETTINGS_RB L"rb"
#define DIL_SETTINGS_WB L"wb"
#else
FILE* open_file(const std::string& path, const char* mode) { return fopen(path.c_str(), mode); }
void  remove_file(const std::string& path) { remove(path.c_str()); }
#define DIL_SETTINGS_RB "rb"
#define DIL_SETTINGS_WB "wb"
#endif

std::vector<Entry>::iterator find_at(const char* key)
{
    return std::lower_bound(g_entries.begin(), g_entries.end(), key,
                            [](const Entry& e, const char* k) { return e.key < k; });
}

const std::string* lookup(const char* key)
{
    auto it = find_at(key);
    if (it == g_entries.end() || it->key != key)
        return nullptr;
    return &it->value;
}

void store(const char* key, const std::string& v)
{
    auto it = find_at(key);
    if (it != g_entries.end() && it->key == key)
    {
        if (it->value == v)
            return;   // unchanged: no write, no flush
        it->value = v;
    }
    else
    {
        Entry e;
        e.key   = key;
        e.value = v;
        g_entries.insert(it, std::move(e));
    }
    g_dirty = true;
    if (g_autoflush)
        flush();
}

// `\` `\n` `\r` out, so a value may hold anything and a line always ends a
// setting. Nothing else is escaped: a key never contains `=` (dilc builds it
// from two identifiers), and the value is free-form after the first one.
std::string encode(const std::string& v)
{
    std::string s;
    s.reserve(v.size());
    for (char ch : v)
    {
        if (ch == '\\')      s += "\\\\";
        else if (ch == '\n') s += "\\n";
        else if (ch == '\r') s += "\\r";
        else                 s += ch;
    }
    return s;
}

// A key as the file holds it: a value's escapes, plus '=' (which would end
// the key early) and a leading '#' (which would make the line a comment).
// Ordinary keys come out unchanged, so files written before read the same.
std::string encode_key(const std::string& k)
{
    std::string s = encode(k);
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\\' && i + 1 < s.size())
        {
            out += s[i];
            out += s[++i];   // an escape already: kept as it is
            continue;
        }
        if (s[i] == '=' || (i == 0 && s[i] == '#'))
            out += '\\';
        out += s[i];
    }
    return out;
}

// Where an encoded key ends: the first '=' that is not escaped.
size_t key_end(const std::string& line)
{
    for (size_t i = 0; i < line.size(); ++i)
    {
        if (line[i] == '\\')
            ++i;
        else if (line[i] == '=')
            return i;
    }
    return std::string::npos;
}

std::string decode(const std::string& v)
{
    std::string s;
    s.reserve(v.size());
    for (size_t i = 0; i < v.size(); ++i)
    {
        if (v[i] != '\\' || i + 1 >= v.size())
        {
            s += v[i];
            continue;
        }
        const char n = v[++i];
        if (n == 'n')      s += '\n';
        else if (n == 'r') s += '\r';
        else               s += n;   // `\\`, and anything unknown, is itself
    }
    return s;
}

} // namespace

void open(const std::string& path)
{
    g_path = path;
    g_entries.clear();
    g_loaded = false;
    g_dirty  = false;

    FILE* f = open_file(path, DIL_SETTINGS_RB);
    if (!f)
    {
        // No file, but a new one beside it: DIL before 2026-09-23 removed the
        // file and then renamed the new one over it, and a kill between the
        // two left only this -- written whole, since the removal came after
        // the write. flush() no longer removes anything first.
        const std::string tmp = path + ".new";
        f = open_file(tmp, DIL_SETTINGS_RB);
        if (!f)
            return;
        g_dirty = true;   // put back under its own name at the next flush
    }
    g_loaded = true;

    std::string line;
    for (int ch = fgetc(f); ; ch = fgetc(f))
    {
        if (ch != EOF && ch != '\n')
        {
            if (ch != '\r')
                line += (char)ch;
            continue;
        }
        if (!line.empty() && line[0] != '#')
        {
            const size_t eq = key_end(line);
            if (eq != std::string::npos && eq > 0)
            {
                Entry e;
                e.key   = decode(line.substr(0, eq));
                e.value = decode(line.substr(eq + 1));
                g_entries.push_back(std::move(e));
            }
        }
        line.clear();
        if (ch == EOF)
            break;
    }
    fclose(f);

    // The file is written sorted, but it is a text file a person may have
    // edited: sort it here so every lookup afterwards may binary-search.
    std::sort(g_entries.begin(), g_entries.end(),
              [](const Entry& a, const Entry& b) { return a.key < b.key; });
    g_entries.erase(std::unique(g_entries.begin(), g_entries.end(),
                                [](const Entry& a, const Entry& b) { return a.key == b.key; }),
                    g_entries.end());
}

bool loaded() { return g_loaded; }

bool get_bool(const char* key, bool fallback)
{
    const std::string* v = lookup(key);
    if (!v)
        return fallback;
    return *v == "true" || *v == "1";
}

int get_int(const char* key, int fallback)
{
    const std::string* v = lookup(key);
    if (!v || v->empty())
        return fallback;
    return (int)strtol(v->c_str(), nullptr, 10);
}

double get_real(const char* key, double fallback)
{
    const std::string* v = lookup(key);
    if (!v || v->empty())
        return fallback;
    return strtod(v->c_str(), nullptr);
}

float get_real(const char* key, float fallback)
{
    return (float)get_real(key, (double)fallback);
}

std::string get_string(const char* key, const std::string& fallback)
{
    const std::string* v = lookup(key);
    return v ? *v : fallback;
}

unsigned get_color(const char* key, unsigned fallback)
{
    const std::string* v = lookup(key);
    if (!v || v->empty())
        return fallback;
    return (unsigned)strtoul(v->c_str(), nullptr, 16);
}

void set_bool(const char* key, bool v) { store(key, v ? "true" : "false"); }

void set_int(const char* key, int v)
{
    char buf[24];
    snprintf(buf, sizeof buf, "%d", v);
    store(key, buf);
}

void set_real(const char* key, float v)
{
    // %g, so a whole number reads as "3" rather than "3.000000" and a real one
    // keeps enough digits to come back as the same float.
    char buf[40];
    snprintf(buf, sizeof buf, "%.9g", (double)v);
    store(key, buf);
}

void set_real(const char* key, double v)
{
    // The fewest digits that read back as the same double: "0.1", not
    // "0.10000000000000001".
    char buf[40];
    for (int digits : { 15, 16, 17 })
    {
        snprintf(buf, sizeof buf, "%.*g", digits, v);
        if (strtod(buf, nullptr) == v)
            break;
    }
    store(key, buf);
}

void set_string(const char* key, const std::string& v) { store(key, v); }

void set_color(const char* key, unsigned v)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%08x", v);
    store(key, buf);
}

void set_autoflush(bool on)
{
    g_autoflush = on;
    if (on && g_dirty)
        flush();
}

bool flush()
{
    if (!g_dirty)
        return true;
    if (g_path.empty())
        return false;

    // Written whole, to a temporary beside it and then renamed, so a kill
    // partway through leaves the old file rather than half of the new one.
    const std::string tmp = g_path + ".new";
    FILE* f = open_file(tmp, DIL_SETTINGS_WB);
    if (!f)
        return false;
    fputs("# dil settings 1\n", f);
    // Written by length, not as C strings: a value may hold a NUL byte, and
    // fputs stopped there and lost the rest (review 2026-11-02g).
    for (const Entry& e : g_entries)
    {
        const std::string k = encode_key(e.key);
        const std::string v = encode(e.value);
        fwrite(k.data(), 1, k.size(), f);
        fputc('=', f);
        fwrite(v.data(), 1, v.size(), f);
        fputc('\n', f);
    }
    // Handed to the kernel whole before the rename, which is all a killed
    // process needs. Not fsync()ed: a persisted slider writes on every frame
    // it moves, and a sync each time would stall them. Power lost in the same
    // moment is the case this does not cover.
    bool ok = fflush(f) == 0;
    ok = fclose(f) == 0 && ok;
    if (!ok)
    {
        remove_file(tmp);
        return false;
    }
    // One step that replaces the old file, so there is never a moment with no
    // file at all: rename() does that on POSIX; Windows' will not replace an
    // existing file, and MoveFileEx with REPLACE_EXISTING (1) does.
#if defined(_WIN32)
    if (!MoveFileExW(wide(tmp).c_str(), wide(g_path).c_str(), 1u))
        return false;
#else
    if (rename(tmp.c_str(), g_path.c_str()) != 0)
        return false;
#endif
    g_dirty  = false;
    g_loaded = true;
    return true;
}

void clear()
{
    g_entries.clear();
    g_dirty  = false;
    g_loaded = false;
}

// ---- instance state ---------------------------------------------------------

namespace {
std::string g_restored;
std::string (*g_saver)() = nullptr;
} // namespace

void set_restored_state(const void* bytes, size_t size)
{
    g_restored.assign(static_cast<const char*>(bytes), bytes ? size : 0);
}

const std::string& restored_state()
{
    return g_restored;
}

void set_state_saver(std::string (*fn)())
{
    g_saver = fn;
}

bool save_state(std::string& out)
{
    if (!g_saver)
        return false;
    out = g_saver();
    return true;
}

} // namespace settings
} // namespace dil

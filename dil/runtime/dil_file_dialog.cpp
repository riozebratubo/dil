// The FileDialog control's native half. See dil_file_dialog.h.

#include "dil/runtime/dil_file_dialog.h"
#include "dil/runtime/dil_ascii.h"

#include <cctype>
#include <map>

namespace dil {
namespace file_dialog {
namespace {

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a]))
        ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

std::vector<std::string> split_patterns(const std::string& s)
{
    std::vector<std::string> out;
    std::string              cur;
    for (char c : s)
    {
        if (c == ' ' || c == ';' || c == ',')
        {
            if (!cur.empty())
                out.push_back(cur);
            cur.clear();
        }
        else
        {
            cur += c;
        }
    }
    if (!cur.empty())
        out.push_back(cur);
    return out;
}

// Requests still waiting for an answer: the control, and which of its
// requests this is (a second open() supersedes the first's answer).
struct Waiting
{
    Answer   answer = nullptr;
    unsigned serial = 0;
};

std::map<void*, Waiting>& waiting()
{
    static std::map<void*, Waiting> w;
    return w;
}

unsigned g_serial = 0;

} // namespace

std::vector<platform::FileFilter> parse_filters(const std::vector<std::string>& name_filters)
{
    std::vector<platform::FileFilter> out;
    for (const std::string& raw : name_filters)
    {
        const std::string f     = trim(raw);
        const size_t      open  = f.rfind('(');
        const size_t      close = f.rfind(')');
        platform::FileFilter ff;
        if (open != std::string::npos && close != std::string::npos && close > open)
        {
            ff.label    = trim(f.substr(0, open));
            ff.patterns = split_patterns(f.substr(open + 1, close - open - 1));
            if (ff.label.empty())
                ff.label = f;
        }
        else
        {
            ff.label    = f;
            ff.patterns = split_patterns(f);
        }
        // "*" is every file; Windows spells it "*.*".
        for (std::string& p : ff.patterns)
            if (p == "*")
                p = "*.*";
        if (!ff.patterns.empty())
            out.push_back(ff);
    }
    return out;
}

std::vector<std::string> mime_types_for(const std::vector<platform::FileFilter>& filters)
{
    static const std::map<std::string, std::string> kMime = {
        { "zip", "application/zip" },   { "pdf", "application/pdf" },   { "json", "application/json" },
        { "txt", "text/plain" },         { "csv", "text/csv" },           { "xml", "text/xml" },
        { "png", "image/png" },          { "jpg", "image/jpeg" },         { "jpeg", "image/jpeg" },
        { "gif", "image/gif" },          { "webp", "image/webp" },        { "epub", "application/epub+zip" },
    };
    std::vector<std::string> out;
    for (const platform::FileFilter& f : filters)
        for (const std::string& p : f.patterns)
        {
            const size_t dot = p.rfind('.');
            const std::string ext = dot == std::string::npos ? std::string() : p.substr(dot + 1);
            std::string lower;
            for (char c : ext)
                lower += (char)dil::ascii::lower((unsigned char)c);
            auto it = kMime.find(lower);
            if (lower.empty() || lower == "*" || it == kMime.end())
                return {};   // any file: an unknown type must not hide the one asked for
            bool have = false;
            for (const std::string& m : out)
                have = have || m == it->second;
            if (!have)
                out.push_back(it->second);
        }
    return out;
}

std::string local_path(const std::string& path_or_url)
{
    const size_t scheme = path_or_url.find("://");
    if (scheme == std::string::npos)
        return path_or_url;
    if (path_or_url.compare(0, 7, "file://") != 0)
        return std::string();
    std::string out;
    for (size_t i = 7; i < path_or_url.size(); ++i)
    {
        const char ch = path_or_url[i];
        if (ch == '%' && i + 2 < path_or_url.size() && std::isxdigit((unsigned char)path_or_url[i + 1]) &&
            std::isxdigit((unsigned char)path_or_url[i + 2]))
        {
            out += (char)std::stoi(path_or_url.substr(i + 1, 2), nullptr, 16);
            i += 2;
        }
        else
            out += ch;
    }
    // "/C:/Users": the drive, not a folder called "C:" at the root.
    if (out.size() >= 3 && out[0] == '/' && std::isalpha((unsigned char)out[1]) && out[2] == ':')
        out.erase(0, 1);
    return out;
}

static Outcome outcome_of(const platform::PickResult& r)
{
    Outcome o;
    o.ok    = r.ok;
    o.path  = r.path;
    o.error = r.ok ? std::string() : r.error;
    if (r.ok)
    {
        o.paths = r.paths;
        if (o.paths.empty() && !r.path.empty())
            o.paths.push_back(r.path);
        if (o.path.empty() && !o.paths.empty())
            o.path = o.paths.front();
    }
    return o;
}

bool open(void* self, bool save, const std::string& title, const std::vector<std::string>& name_filters,
          const std::string& suggested_name, const std::string& source_file, Answer answer,
          int options, const std::string& default_suffix, bool multiple, const std::string& current_folder)
{
    const unsigned serial = ++g_serial;
    waiting()[self]       = Waiting{ answer, serial };

    auto reply = [self, serial](const platform::PickResult& r) {
        auto it = waiting().find(self);
        if (it == waiting().end() || it->second.serial != serial)
            return;   // the control went, or asked again since
        const Answer a = it->second.answer;
        waiting().erase(it);
        if (a)
            a(self, outcome_of(r));
    };

    const std::vector<platform::FileFilter> filters = parse_filters(name_filters);
    std::string suffix = default_suffix;
    while (!suffix.empty() && suffix[0] == '.')
        suffix.erase(0, 1);   // setDefaultSuffix drops a leading dot
    bool started = false;
    if (save)
    {
        platform::SaveRequest q;
        q.title          = title;
        // Offered with its extension already (the first filter's, as the
        // dialog starts on it): Android's creator has no rule of its own.
        q.suggested_name = platform::with_default_suffix(suggested_name, suffix,
                                                         filters.empty() ? nullptr : &filters.front());
        q.default_suffix = suffix;
        q.filters        = filters;
        q.source_path    = source_file;
        q.start_dir      = local_path(current_folder);
        q.confirm_overwrite = (options & 0x4) == 0;   // FileDialog.DontConfirmOverwrite
        const std::vector<std::string> mimes = mime_types_for(filters);
        q.mime_type = mimes.empty() ? "application/octet-stream" : mimes.front();
        started     = platform::save_file(q, reply);
    }
    else
    {
        platform::OpenRequest q;
        q.title      = title;
        q.filters    = filters;
        q.mime_types = mime_types_for(filters);
        q.multiple   = multiple;
        q.start_dir  = local_path(current_folder);
        started      = platform::open_file(q, reply);
    }
    if (!started)
        waiting().erase(self);
    return started;
}

bool open_folder(void* self, const std::string& title, Answer answer, const std::string& current_folder,
                 const std::string& accept_label)
{
    const unsigned serial = ++g_serial;
    waiting()[self]       = Waiting{ answer, serial };

    platform::FolderRequest q;
    q.title        = title;
    q.start_dir    = local_path(current_folder);
    q.accept_label = accept_label;
    const bool started = platform::pick_folder(q, [self, serial](const platform::PickResult& r) {
        auto it = waiting().find(self);
        if (it == waiting().end() || it->second.serial != serial)
            return;   // the control went, or asked again since
        const Answer a = it->second.answer;
        waiting().erase(it);
        if (a)
            a(self, outcome_of(r));
    });
    if (!started)
        waiting().erase(self);
    return started;
}

void leave(void* self)
{
    waiting().erase(self);
}

} // namespace file_dialog
} // namespace dil

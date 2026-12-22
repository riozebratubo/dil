// qt2dil - the conversion report: CONVERSION.md for people, conversion.json for tools.
#include "qt2dil.h"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace qt2dil {

namespace {

std::string shorten(std::string s, size_t n = 160)
{
    s = replace_all(s, "\r", "");
    s = replace_all(s, "\n", " ");
    s = replace_all(s, "\t", " ");
    while (s.find("  ") != std::string::npos)
        s = replace_all(s, "  ", " ");
    s = trim(s);
    if (s.size() > n)
        s = s.substr(0, n - 3) + "...";
    return s;
}

std::string md_cell(const std::string& s)
{
    return replace_all(replace_all(shorten(s), "|", "\\|"), "`", "'");
}

std::string pct(int a, int b)
{
    if (b <= 0)
        return "n/a";
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f %%", 100.0 * a / b);
    return buf;
}

} // namespace

int Report::todo(const std::string& tier, const std::string& rule, const std::string& file, int line,
                 const std::string& msg, const std::string& snippet)
{
    Entry e;
    e.id      = next_id_++;
    e.kind    = "todo";
    e.tier    = tier;
    e.rule    = rule;
    e.file    = file;
    e.line    = line;
    e.msg     = msg;
    e.snippet = shorten(snippet, 400);
    entries_.push_back(e);
    if (!file.empty())
        this->file(file).todos++;
    return e.id;
}

int Report::gap(const std::string& category, const std::string& name, const std::string& context,
                const std::string& file, int line, const std::string& msg, const std::string& snippet)
{
    Entry e;
    e.id      = next_id_++;
    e.kind    = "gap";
    e.tier    = "C";
    e.rule    = category + ":" + name;
    e.file    = file;
    e.line    = line;
    e.msg     = msg.empty() ? (category + " '" + name + "'" + (context.empty() ? "" : " on " + context)) : msg;
    e.snippet = shorten(snippet, 400);
    entries_.push_back(e);
    gap_sites_[category + "\t" + name].insert(e.id);
    if (!file.empty())
        this->file(file).todos++;
    return e.id;
}

void Report::note(const std::string& rule, const std::string& file, int line, const std::string& msg)
{
    Entry e;
    e.kind = "note";
    e.tier = "A";
    e.rule = rule;
    e.file = file;
    e.line = line;
    e.msg  = msg;
    entries_.push_back(e);
}

void Report::rewrite(const std::string& file, int line, const std::string& what)
{
    rewrite_log_.push_back(file + ":" + std::to_string(line) + ": " + what);
}

FileRec& Report::file(const std::string& src)
{
    for (FileRec& f : files_)
        if (f.src == src)
            return f;
    files_.push_back(FileRec());
    files_.back().src = src;
    return files_.back();
}

int Report::todo_count() const
{
    int n = 0;
    for (const Entry& e : entries_)
        n += e.id ? 1 : 0;
    return n;
}

Report::Totals Report::totals() const
{
    Totals t;
    for (const FileRec& f : files_)
    {
        ++t.files;
        t.elements += f.elements;
        t.elements_ok += f.elements_ok;
        t.members += f.members;
        t.members_ok += f.members_ok;
        t.flags += f.flags;
        t.rewrites += f.rewrites;
    }
    t.todos = todo_count();
    for (const auto& g : gap_sites_)
        t.gaps += (int)g.second.size();
    return t;
}

std::string Report::summary() const
{
    const Totals t = totals();
    std::ostringstream o;
    o << t.files << " files; QML elements " << t.elements_ok << "/" << t.elements << " ("
      << pct(t.elements_ok, t.elements) << "), members " << t.members_ok << "/" << t.members << " ("
      << pct(t.members_ok, t.members) << "); " << t.todos << " TODOs (" << t.gaps
      << " DIL-gap sites), " << t.flags << " C++ flags, " << t.rewrites << " C++ rewrites";
    return o.str();
}

std::string Report::markdown(const std::string& app, const std::string& in_dir) const
{
    const Totals       t = totals();
    std::ostringstream o;
    o << "# CONVERSION -- " << app << "\n\n";
    o << "Converted by `qt2dil` from `" << in_dir << "`. Every emitted `.dil` passes dilc; what could not\n"
      << "be converted is a `// TODO(convert:NNN)` placeholder, listed below by number.\n\n";

    o << "## Summary\n\n";
    o << "| | converted | total | |\n|---|---:|---:|---:|\n";
    o << "| QML elements | " << t.elements_ok << " | " << t.elements << " | " << pct(t.elements_ok, t.elements)
      << " |\n";
    o << "| QML members (properties, bindings, handlers, functions) | " << t.members_ok << " | "
      << t.members << " | " << pct(t.members_ok, t.members) << " |\n";
    o << "\nTODOs: **" << t.todos << "** (of which DIL-gap sites: " << t.gaps << "). C++ sites rewritten: "
      << t.rewrites << ", flagged: " << t.flags << ".\n\n";

    // Per file.
    o << "## Files\n\n| source | output | kind | elements | members | structure | TODOs | C++ flags |\n"
         "|---|---|---|---:|---:|---:|---:|---:|\n";
    for (const FileRec& f : files_)
    {
        char sbuf[16] = "";
        if (f.structure >= 0)
            std::snprintf(sbuf, sizeof sbuf, "%.2f", f.structure);
        o << "| " << md_cell(f.src) << " | " << md_cell(f.dst) << " | " << f.kind << " | " << f.elements_ok
          << "/" << f.elements << " | " << f.members_ok << "/" << f.members << " | " << sbuf << " | " << f.todos << " | "
          << f.flags << " |\n";
    }
    o << "\n";

    // TODO list.
    o << "## TODOs\n\n";
    bool any = false;
    for (const Entry& e : entries_)
    {
        if (e.kind == "note" || e.kind == "module" || !e.id)
            continue;
        any = true;
        o << "- **TODO(convert:" << e.id << ")** `" << e.rule << "` -- " << md_cell(e.msg) << " (`" << e.file
          << ":" << e.line << "`, tier " << e.tier << ")\n";
        if (!e.snippet.empty())
            o << "  - source: `" << md_cell(e.snippet) << "`\n";
    }
    if (!any)
        o << "None.\n";
    o << "\n";

    // DIL gaps, grouped.
    o << "## DIL gaps (parity candidates)\n\n";
    if (gap_sites_.empty())
        o << "None: every element, property and handler the QML uses exists in DIL.\n\n";
    else
    {
        o << "Grouped and counted; the rule is that these are fixed in DIL, never worked\n"
             "around in the app.\n\n| category | name | sites | TODOs |\n|---|---|---:|---|\n";
        std::vector<std::pair<std::string, std::set<int>>> sorted(gap_sites_.begin(), gap_sites_.end());
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const auto& a, const auto& b) { return a.second.size() > b.second.size(); });
        for (const auto& g : sorted)
        {
            const size_t tab = g.first.find('\t');
            std::string  ids;
            int          shown = 0;
            for (const int id : g.second)
            {
                if (shown++ == 12)
                {
                    ids += ", ...";
                    break;
                }
                ids += (ids.empty() ? "" : ", ") + std::to_string(id);
            }
            o << "| " << g.first.substr(0, tab) << " | `" << g.first.substr(tab + 1) << "` | "
              << g.second.size() << " | " << ids << " |\n";
        }
        o << "\n";
    }

    // Modules.
    o << "## Qt modules\n\n";
    if (modules_.empty())
        o << "No Qt modules were found in `find_package`.\n\n";
    else
    {
        o << "| Qt module | DIL | note |\n|---|---|---|\n";
        for (const ModuleRec& m : modules_)
            o << "| " << m.qt << " | " << (m.covered ? "`" + m.dil + "`" : "**none**") << " | " << md_cell(m.note)
              << " |\n";
        o << "\n";
    }

    // Notes.
    o << "## Notes\n\n";
    bool notes = false;
    for (const Entry& e : entries_)
        if (e.kind == "note")
        {
            notes = true;
            o << "- `" << e.rule << "` " << (e.file.empty() ? "" : e.file + ":" + std::to_string(e.line) + " ")
              << "-- " << md_cell(e.msg) << "\n";
        }
    if (!notes)
        o << "None.\n";
    o << "\n";

    // Rewrite log.
    o << "## C++ rewrite log\n\n";
    if (rewrite_log_.empty())
        o << "No C++ was rewritten.\n";
    else
    {
        o << "```\n";
        for (const std::string& r : rewrite_log_)
            o << r << "\n";
        o << "```\n";
    }
    return o.str();
}

std::string Report::json(const std::string& app, const std::string& in_dir) const
{
    const Totals       t = totals();
    std::ostringstream o;
    o << "{\n";
    o << "  \"app\": " << json_quote(app) << ",\n";
    o << "  \"input\": " << json_quote(in_dir) << ",\n";
    o << "  \"metrics\": {\n";
    o << "    \"files\": " << t.files << ",\n";
    o << "    \"elements\": " << t.elements << ", \"elements_ok\": " << t.elements_ok << ",\n";
    o << "    \"members\": " << t.members << ", \"members_ok\": " << t.members_ok << ",\n";
    o << "    \"todos\": " << t.todos << ", \"gap_sites\": " << t.gaps << ",\n";
    o << "    \"cpp_flags\": " << t.flags << ", \"cpp_rewrites\": " << t.rewrites << "\n  },\n";

    o << "  \"files\": [\n";
    for (size_t i = 0; i < files_.size(); ++i)
    {
        const FileRec& f = files_[i];
        o << "    {\"src\": " << json_quote(f.src) << ", \"dst\": " << json_quote(f.dst) << ", \"kind\": "
          << json_quote(f.kind) << ", \"lines\": " << f.lines << ", \"elements\": " << f.elements
          << ", \"elements_ok\": " << f.elements_ok << ", \"members\": " << f.members << ", \"members_ok\": "
          << f.members_ok << ", \"structure\": " << f.structure << ", \"todos\": " << f.todos << ", \"flags\": " << f.flags << ", \"rewrites\": "
          << f.rewrites << "}" << (i + 1 < files_.size() ? "," : "") << "\n";
    }
    o << "  ],\n";

    o << "  \"todos\": [\n";
    bool first = true;
    for (const Entry& e : entries_)
    {
        if (!e.id)
            continue;
        o << (first ? "" : ",\n") << "    {\"id\": " << e.id << ", \"kind\": " << json_quote(e.kind)
          << ", \"tier\": " << json_quote(e.tier) << ", \"rule\": " << json_quote(e.rule) << ", \"file\": "
          << json_quote(e.file) << ", \"line\": " << e.line << ", \"message\": " << json_quote(e.msg)
          << ", \"source\": " << json_quote(e.snippet) << "}";
        first = false;
    }
    o << "\n  ],\n";

    o << "  \"gaps\": [\n";
    first = true;
    for (const auto& g : gap_sites_)
    {
        const size_t tab = g.first.find('\t');
        o << (first ? "" : ",\n") << "    {\"category\": " << json_quote(g.first.substr(0, tab))
          << ", \"name\": " << json_quote(g.first.substr(tab + 1)) << ", \"count\": " << g.second.size()
          << ", \"todos\": [";
        bool f2 = true;
        for (const int id : g.second)
        {
            o << (f2 ? "" : ", ") << id;
            f2 = false;
        }
        o << "]}";
        first = false;
    }
    o << "\n  ],\n";

    o << "  \"modules\": [\n";
    for (size_t i = 0; i < modules_.size(); ++i)
        o << "    {\"qt\": " << json_quote(modules_[i].qt) << ", \"dil\": " << json_quote(modules_[i].dil)
          << ", \"covered\": " << (modules_[i].covered ? "true" : "false") << ", \"note\": "
          << json_quote(modules_[i].note) << "}" << (i + 1 < modules_.size() ? "," : "") << "\n";
    o << "  ],\n";

    o << "  \"notes\": [\n";
    first = true;
    for (const Entry& e : entries_)
        if (e.kind == "note")
        {
            o << (first ? "" : ",\n") << "    {\"rule\": " << json_quote(e.rule) << ", \"file\": " << json_quote(e.file)
              << ", \"line\": " << e.line << ", \"message\": " << json_quote(e.msg) << "}";
            first = false;
        }
    o << "\n  ],\n";

    o << "  \"rewrite_log\": [\n";
    for (size_t i = 0; i < rewrite_log_.size(); ++i)
        o << "    " << json_quote(rewrite_log_[i]) << (i + 1 < rewrite_log_.size() ? "," : "") << "\n";
    o << "  ]\n}\n";
    return o.str();
}

} // namespace qt2dil

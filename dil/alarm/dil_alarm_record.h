// dil::alarm's record: <files>/dil_alarm/<id>.txt, what a launch for an alarm
// reads back -- "key<TAB>value" lines: at, task, payload, title, body, and one
// "action<TAB>id<TAB>label" per button. Windows' and Linux's (rdil: rdil-alarm's
// lib.rs serialize / parse). Not for apps.
#pragma once

#include "dil/alarm/dil_alarm.h"

#include <cstdlib>
#include <string>

namespace dil {
namespace alarm {
namespace record {

// A field on one line: '%', tabs and line breaks escaped as %25, %09, %0A,
// %0D. They became spaces, and the payload a task, a hook and a tap are handed
// came back other than the one set (Android's arrives exactly as set).
inline std::string clean(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
    {
        if (c == '%') out += "%25";
        else if (c == '\t') out += "%09";
        else if (c == '\n') out += "%0A";
        else if (c == '\r') out += "%0D";
        else out += c;
    }
    return out;
}

inline std::string unclean(const std::string& s)
{
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0)
        {
            out += (char)(hex(s[i + 1]) * 16 + hex(s[i + 2]));
            i += 2;
        }
        else
            out += s[i];
    }
    return out;
}

inline std::string serialize(const Alarm& a)
{
    std::string s;
    s += "at\t" + std::to_string(a.at_unix_ms) + "\n";
    s += "task\t" + clean(a.task) + "\n";
    s += "payload\t" + clean(a.payload) + "\n";
    s += "title\t" + clean(a.title) + "\n";
    s += "body\t" + clean(a.body) + "\n";
    for (const Action& x : a.actions)
        s += "action\t" + clean(x.id) + "\t" + clean(x.label) + "\n";
    return s;
}

inline bool parse(const std::string& text, Alarm& a)
{
    a = Alarm();
    size_t at = 0;
    while (at < text.size())
    {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos)
            nl = text.size();
        std::string line = text.substr(at, nl - at);
        at              = nl + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const size_t tab = line.find('\t');
        if (tab == std::string::npos)
            continue;
        const std::string key = line.substr(0, tab);
        const std::string val = line.substr(tab + 1);
        if (key == "at")
            a.at_unix_ms = strtoll(val.c_str(), nullptr, 10);
        else if (key == "task")
            a.task = unclean(val);
        else if (key == "payload")
            a.payload = unclean(val);
        else if (key == "title")
            a.title = unclean(val);
        else if (key == "body")
            a.body = unclean(val);
        else if (key == "action")
        {
            Action       x;
            const size_t t2 = val.find('\t');
            x.id            = unclean(val.substr(0, t2));
            if (t2 != std::string::npos)
                x.label = unclean(val.substr(t2 + 1));
            a.actions.push_back(x);
        }
    }
    return !a.task.empty();
}

} // namespace record
} // namespace alarm
} // namespace dil

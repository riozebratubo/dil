// DIL compiler: debug-lines mode.
//
// `dilc --debug-lines` (on in debug builds) maps the C++ dilc writes for DIL's
// own code -- each statement of a handler or a function, each binding's
// recompute, each pasted native block -- back to the line of the .dil it came
// from, so a debugger stops and steps there. What dilc adds around that code
// (dirty masks, setters, constructors: the scaffolding) keeps the generated
// file's own numbering (Q6).
//
// The emitters do not count lines: they write markers, and finish() turns
// them into #line directives once the whole file is known. A marker is a line
// of its own starting with \x01 (one never appears in C++ dilc writes):
//
//   \x01S<n>   every line from here on is .dil line n (one DIL statement may be
//              several C++ lines; all of them are that statement)
//   \x01N<n>   the lines from here on are .dil lines n, n+1, ... (pasted C++)
//   \x01C      back to the generated file's own numbering
//
// Markers written by a release build would be a bug: the helpers below write
// nothing unless asked to.
#pragma once

#include <ostream>
#include <string>

namespace dilc {

namespace dl {

inline void at(std::ostream& o, bool on, int line)
{
    if (on && line > 0)
        o << '\x01' << 'S' << line << '\n';
}

inline void native(std::ostream& o, bool on, int line)
{
    if (on && line > 0)
        o << '\x01' << 'N' << line << '\n';
}

inline void cpp(std::ostream& o, bool on)
{
    if (on)
        o << '\x01' << 'C' << '\n';
}

// Markers -> #line. `dil` is the .dil the lines are in (an absolute path, so a
// debugger finds it from any build directory); `self` is the generated file's
// own path, for going back. Text with no marker comes back unchanged.
std::string finish(const std::string& text, const std::string& dil, const std::string& self);

} // namespace dl

// A JSON string literal (quotes included), for the .dilmap.
std::string json_string(const std::string& s);

} // namespace dilc

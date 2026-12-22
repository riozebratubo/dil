// DIL compiler: a regular expression written literally, as C++. See
// dil_regex_cxx.h, and dil_regex_run.cpp for the interpreter this mirrors.

#include "dil_regex_cxx.h"

#include <sstream>

#include "dil/runtime/dil_unicode.h"

namespace dilc {
namespace {

std::string hex(uint32_t v)
{
    std::ostringstream o;
    o << "0x" << std::hex << std::uppercase << v << "u";
    return o.str();
}

// A class's test of `x`, inline when it is a few ranges and no case folding.
std::string class_test(const dil::re::Program& p, int index, const std::string& name,
                       const std::string& x)
{
    const std::vector<dil::re::Range>& r     = p.classes[(size_t)index];
    const bool                         icase = (p.flags & dil::re::IgnoreCase) != 0;
    if (r.empty())
        return "false";
    if (!icase && r.size() <= 6)
    {
        std::string s;
        for (size_t i = 0; i < r.size(); ++i)
        {
            if (i)
                s += " || ";
            if (r[i].lo == r[i].hi)
                s += x + " == " + hex(r[i].lo);
            else if (r[i].lo == 0)
                s += x + " <= " + hex(r[i].hi);
            else
                s += "(" + x + " >= " + hex(r[i].lo) + " && " + x + " <= " + hex(r[i].hi) + ")";
        }
        return "(" + s + ")";
    }
    const bool unicode = (p.flags & dil::re::Unicode) != 0;
    return "dil::re::in_ranges(" + name + "c" + std::to_string(index) + ", " +
           std::to_string(r.size()) + ", " + x + ", " + (icase ? "true" : "false") + ", " +
           (unicode ? "true" : "false") + ")";
}

} // namespace

std::string regex_cxx(const dil::re::Program& p, const std::string& name)
{
    using dil::re::Op;
    const bool icase  = (p.flags & dil::re::IgnoreCase) != 0;
    const bool multi  = (p.flags & dil::re::Multiline) != 0;
    const bool dotall = (p.flags & dil::re::DotAll) != 0;
    const bool unicode = (p.flags & dil::re::Unicode) != 0;
    const char* const u = unicode ? "true" : "false";
    const char* const iu = icase && unicode ? "true" : "false";

    std::ostringstream o;

    // The classes that are not written inline.
    for (size_t k = 0; k < p.classes.size(); ++k)
    {
        const std::vector<dil::re::Range>& r = p.classes[k];
        if (r.empty() || (!icase && r.size() <= 6))
            continue;
        o << "static const dil::re::Range " << name << "c" << k << "[] = {";
        for (size_t i = 0; i < r.size(); ++i)
            o << (i ? ", " : " ") << "{ " << hex(r[i].lo) << ", " << hex(r[i].hi) << " }";
        o << " };\n";
    }

    o << "static bool " << name << "run_(dil::re::Ctx& c, int pc, int pos, int* regs)\n"
         "{\n"
         "    (void)regs;\n"
         "    dil::re::Backtrack bt(c.caps, regs);\n"
         "    for (;;)\n"
         "    {\n"
         "        if (--c.steps < 0)\n"
         "            return false;\n"
         "        switch (pc)\n"
         "        {\n";
    for (size_t i = 0; i < p.code.size(); ++i)
    {
        const dil::re::Inst& in   = p.code[i];
        const std::string    next = std::to_string(i + 1);
        o << "        case " << i << ": ";
        switch (in.op)
        {
        case Op::Char:
        {
            const uint32_t c = (uint32_t)in.a;
            // A canonical character with no other case compares as it is.
            const bool plain = !icase || (dil::uni::simple_upper(c) == c &&
                                          dil::uni::simple_lower(c) == c && !dil::uni::cased(c));
            const std::string test = plain ? "c.s[pos] == " + hex(c)
                                           : "dil::re::same_canon(c.s[pos], " + hex(c) + ", " + u + ")";
            o << "if (pos < c.n && " << test << ") { ++pos; pc = " << next << "; continue; } break;";
            break;
        }
        case Op::Any:
            o << "if (pos < c.n" << (dotall ? "" : " && !dil::re::line_end(c.s[pos])")
              << ") { ++pos; pc = " << next << "; continue; } break;";
            break;
        case Op::Class:
            o << "if (pos < c.n && " << (in.neg ? "!" : "")
              << class_test(p, in.a, name, "c.s[pos]") << ") { ++pos; pc = " << next
              << "; continue; } break;";
            break;
        case Op::Split:
            o << "bt.branch(" << in.b << ", pos); pc = " << in.a << "; continue;";
            break;
        case Op::Jmp:
            o << "pc = " << in.a << "; continue;";
            break;
        case Op::Save:
            o << "bt.save(" << in.a << ", pos); pc = " << next << "; continue;";
            break;
        case Op::Bol:
            o << "if (dil::re::at_bol(c, pos, " << (multi ? "true" : "false") << ")) { pc = "
              << next << "; continue; } break;";
            break;
        case Op::Eol:
            o << "if (dil::re::at_eol(c, pos, " << (multi ? "true" : "false") << ")) { pc = "
              << next << "; continue; } break;";
            break;
        case Op::WordB:
            o << "if (" << (in.neg ? "!" : "") << "dil::re::at_word_boundary(c, pos, " << iu << ")) { pc = "
              << next << "; continue; } break;";
            break;
        case Op::BackRef:
            o << "if (dil::re::backref(c, " << in.a << ", pos, " << (icase ? "true" : "false")
              << ", " << u << ")) { pc = " << next << "; continue; } break;";
            break;
        case Op::Mark:
            o << "bt.mark(" << in.a << ", pos); pc = " << next << "; continue;";
            break;
        case Op::Progress:
            o << "if (regs[" << in.a << "] != pos) { pc = " << next << "; continue; } break;";
            break;
        case Op::Look:
            o << "{\n"
                 "            int snap[" << 2 * p.groups << "];\n"
                 "            for (int k = 0; k < " << 2 * p.groups << "; ++k) snap[k] = c.caps[k];\n"
                 "            const bool found = " << name << "run_(c, " << next << ", pos, regs);\n";
            if (in.neg)
                o << "            if (found) for (int k = 0; k < " << 2 * p.groups
                  << "; ++k) c.caps[k] = snap[k];\n"
                     "            if (!found) { pc = " << in.a << "; continue; }\n";
            else
                // What it captured, backed up past, goes back (dil_regex_run.cpp).
                o << "            if (found) { for (int k = 0; k < " << 2 * p.groups
                  << "; ++k) if (c.caps[k] != snap[k]) bt.keep(k, snap[k]); pc = " << in.a
                  << "; continue; }\n";
            o << "            break;\n"
                 "        }";
            break;
        // Inside a lookbehind: the character before the position, moving left.
        case Op::CharB:
        {
            const uint32_t c = (uint32_t)in.a;
            const bool plain = !icase || (dil::uni::simple_upper(c) == c &&
                                          dil::uni::simple_lower(c) == c && !dil::uni::cased(c));
            const std::string test = plain ? "c.s[pos - 1] == " + hex(c)
                                           : "dil::re::same_canon(c.s[pos - 1], " + hex(c) + ", " + u + ")";
            o << "if (pos > 0 && " << test << ") { --pos; pc = " << next << "; continue; } break;";
            break;
        }
        case Op::AnyB:
            o << "if (pos > 0" << (dotall ? "" : " && !dil::re::line_end(c.s[pos - 1])")
              << ") { --pos; pc = " << next << "; continue; } break;";
            break;
        case Op::ClassB:
            o << "if (pos > 0 && " << (in.neg ? "!" : "")
              << class_test(p, in.a, name, "c.s[pos - 1]") << ") { --pos; pc = " << next
              << "; continue; } break;";
            break;
        case Op::BackRefB:
            o << "if (dil::re::backref_back(c, " << in.a << ", pos, " << (icase ? "true" : "false")
              << ", " << u << ")) { pc = " << next << "; continue; } break;";
            break;
        case Op::Reset:
            o << "for (int k = " << in.a << "; k < " << in.b
              << "; ++k) if (c.caps[k] != -1) bt.save(k, -1); pc = " << next << "; continue;";
            break;
        case Op::LookEnd:
        case Op::Match:
            o << "return true;";
            break;
        }
        o << "\n";
    }
    o << "        default: return false;\n"
         "        }\n"
         "        if (!bt.fail(pc, pos))\n"
         "            return false;\n"
         "    }\n"
         "}\n"
         "static bool " << name << "(dil::re::Ctx& c)\n"
         "{\n"
         "    int regs[" << (p.regs > 0 ? p.regs : 1) << "];\n"
         "    for (int& r : regs)\n"
         "        r = -1;\n"
         "    return " << name << "run_(c, 0, c.start, regs);\n"
         "}\n";
    return o.str();
}

} // namespace dilc

// Regular expressions built while running: RegExp(pattern, flags) with a
// pattern that is not a literal. Parsed by dil_regex_parse.cpp and run by the
// interpreter below. Linked only by an app built with the REGEX keyword; see
// dil_regex.h.

#include "dil/runtime/dil_regex.h"

namespace dil {
namespace re {
namespace {

bool run(Ctx& c, int pc, int pos, int* regs)
{
    const Program& p      = *c.prog;
    const bool     icase  = (p.flags & IgnoreCase) != 0;
    const bool     uni    = (p.flags & Unicode) != 0;   // the u flag
    const bool     iu     = icase && uni;
    const bool     multi  = (p.flags & Multiline) != 0;
    const bool     dotall = (p.flags & DotAll) != 0;
    Backtrack      bt(c.caps, regs);

    for (;;)
    {
        if (--c.steps < 0)
            return false;
        const Inst& in = p.code[(size_t)pc];
        bool        ok = true;
        switch (in.op)
        {
        case Op::Char:
            ok = pos < c.n && (icase ? same_canon(c.s[pos], (uint32_t)in.a, uni)
                                     : c.s[pos] == (uint32_t)in.a);
            if (ok) { ++pos; ++pc; }
            break;
        case Op::Any:
            ok = pos < c.n && (dotall || !line_end(c.s[pos]));
            if (ok) { ++pos; ++pc; }
            break;
        case Op::Class:
        {
            const std::vector<Range>& r = p.classes[(size_t)in.a];
            ok = pos < c.n && in_ranges(r.data(), (int)r.size(), c.s[pos], icase, uni) != in.neg;
            if (ok) { ++pos; ++pc; }
            break;
        }
        case Op::Split:
            bt.branch(in.b, pos);
            pc = in.a;
            break;
        case Op::Jmp:
            pc = in.a;
            break;
        case Op::Save:
            bt.save(in.a, pos);
            ++pc;
            break;
        case Op::Bol:
            ok = at_bol(c, pos, multi);
            if (ok) ++pc;
            break;
        case Op::Eol:
            ok = at_eol(c, pos, multi);
            if (ok) ++pc;
            break;
        case Op::WordB:
            ok = at_word_boundary(c, pos, iu) != in.neg;
            if (ok) ++pc;
            break;
        case Op::BackRef:
            ok = backref(c, in.a, pos, icase, uni);
            if (ok) ++pc;
            break;
        case Op::Mark:
            bt.mark(in.a, pos);
            ++pc;
            break;
        case Op::Progress:
            ok = regs[in.a] != pos;
            if (ok) ++pc;
            break;
        case Op::Look:
        {
            std::vector<int> snap(c.caps, c.caps + 2 * p.groups);
            const bool       found = run(c, pc + 1, pos, regs);
            if (found && in.neg)
                for (size_t i = 0; i < snap.size(); ++i)
                    c.caps[i] = snap[i];
            // What a lookaround that matched captured stays, but backing up
            // past it takes it back, as for any capture (/(?=(a))ab|ac/ on
            // "ac" leaves the group unset).
            if (found && !in.neg)
                for (size_t i = 0; i < snap.size(); ++i)
                    if (c.caps[i] != snap[i])
                        bt.keep((int)i, snap[i]);
            ok = found != in.neg;
            if (ok) pc = in.a;
            break;
        }
        case Op::CharB:
            ok = pos > 0 && (icase ? same_canon(c.s[pos - 1], (uint32_t)in.a, uni)
                                   : c.s[pos - 1] == (uint32_t)in.a);
            if (ok) { --pos; ++pc; }
            break;
        case Op::AnyB:
            ok = pos > 0 && (dotall || !line_end(c.s[pos - 1]));
            if (ok) { --pos; ++pc; }
            break;
        case Op::ClassB:
        {
            const std::vector<Range>& r = p.classes[(size_t)in.a];
            ok = pos > 0 && in_ranges(r.data(), (int)r.size(), c.s[pos - 1], icase, uni) != in.neg;
            if (ok) { --pos; ++pc; }
            break;
        }
        case Op::BackRefB:
            ok = backref_back(c, in.a, pos, icase, uni);
            if (ok) ++pc;
            break;
        case Op::Reset:
            for (int i = in.a; i < in.b; ++i)
                if (c.caps[i] != -1)
                    bt.save(i, -1);
            ++pc;
            break;
        case Op::LookEnd:
        case Op::Match:
            return true;
        }
        if (!ok && !bt.fail(pc, pos))
            return false;
    }
}

} // namespace

bool interpret(Ctx& c)
{
    std::vector<int> regs((size_t)(c.prog->regs > 0 ? c.prog->regs : 1), -1);
    return run(c, 0, c.start, regs.data());
}

} // namespace re

Regex regex_runtime(const std::string& pattern, const std::string& flags)
{
    Regex r;
    r.source = pattern;
    r.flags  = flags;
    auto prog = std::make_shared<re::Program>();
    if (!re::parse(pattern, flags, *prog, r.error))
        return r;
    r.valid  = true;
    r.groups = prog->groups;
    r.bits   = prog->flags;
    r.fn     = &re::interpret;
    if (!prog->names.empty())
        r.names = std::make_shared<const std::vector<std::string>>(prog->names);
    if (r.bits & (re::Global | re::Sticky))
        r.last = std::make_shared<int>(0);
    r.prog = std::move(prog);
    return r;
}

} // namespace dil

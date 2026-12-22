"""v9 stage 2: paths from a copy to the copies around it, and the component's
loops over its own blocks only."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

p = Patch('dil/compiler/dil_emit.cpp')

p.rep(r'''#include <algorithm>
#include <cstdio>
#include <sstream>''', r'''#include <algorithm>
#include <cstdio>
#include <functional>
#include <sstream>''')

p.rep(r'''    // Which of the two an element lives in.
    std::string of(const Element* e) const
    {
        return (repeat && e->owning_repeat == repeat) ? std::string(self) : std::string(out());
    }
};''', r'''    // Which object an element lives in: this copy, a copy it is inside, or
    // the component.
    std::string of(const Element* e) const
    {
        if (!repeat)
            return out();
        return scope(e->owning_repeat);
    }

    // The object that is `blk`'s copy, from here: this one, one this one is
    // inside, or -- for null -- the component.
    std::string copy_of(const Element* blk) const
    {
        return scope(blk);
    }

    std::string scope(const Element* blk) const
    {
        if (!blk || !repeat)
            return out();
        std::string p = self;
        for (const Element* r = repeat; r; r = r->owning_repeat)
        {
            if (r == blk)
                return p;
            p += "up_->";
        }
        return out();
    }
};''')

# refs
p.rep(r'''        case Ref::RepeatVar:
            return std::string(k.self) + "i_";

        // v9: a copy's row, read through the component that follows the model.
        case Ref::ModelRow:
            return std::string(k.out()) + "dil_row" + std::to_string(e.ref_elem->repeat_index) +
                   "_(" + k.self + "i_)";
''', r'''        case Ref::RepeatVar:
            return k.copy_of(e.ref_elem) + "i_";

        // v9: a copy's row, read through what follows the model: the
        // component, or the copy the block is written in.
        case Ref::ModelRow:
            return k.scope(e.ref_elem->owning_repeat) + "dil_row" +
                   std::to_string(e.ref_elem->repeat_index) + "_(" + k.copy_of(e.ref_elem) + "i_)";
''')
p.rep(r'''            if (e.ref_what == 'r')
                return "((int)" + std::string(k.out()) + "rep" +
                       std::to_string(e.ref_elem->repeat_index) + "_.size())";''', r'''            if (e.ref_what == 'r')
                return "((int)" + k.scope(e.ref_elem->owning_repeat) + "rep" +
                       std::to_string(e.ref_elem->repeat_index) + "_.size())";''')

# a block's count is a member of the scope whose flush runs it
p.rep(r'''            case 'm':
                // A different model starts the copies again; the same one does
                // nothing, its notices having said what changed.
                return member.out() + n + "_q_.follow(" + ex(*rep.repeat_model, member) + ");";
            case 'v':
                return "{ auto v_ = " + ex(*rep.repeat_model, member) + "; if (v_ != " + member.out() +
                       n + "_own_.rows()) " + member.out() + n + "_own_.assign(std::move(v_)); }";''', r'''            case 'm':
                // A different model starts the copies again; the same one does
                // nothing, its notices having said what changed.
                return n + "_q_.follow(" + ex(*rep.repeat_model, member) + ");";
            case 'v':
                return "{ auto v_ = " + ex(*rep.repeat_model, member) + "; if (v_ != " + n +
                       "_own_.rows()) " + n + "_own_.assign(std::move(v_)); }";''')

# anchors and key navigation targets from inside a copy
p.rep(r'''                    const std::string owner =
                        (rep && a.ref_target->owning_repeat != rep) ? "o_->" : "";''', r'''                    const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(a.ref_target)
                                                  : std::string();''')
p.rep(r'''            const std::string owner = (rep && ae.target->owning_repeat != rep) ? "o_->" : "";''',
      r'''            const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(ae.target)
                                          : std::string();''')

# an animated block, including one inside it
p.rep(r'''    static bool rep_has_anim(const Info& info, const Element* rep)
    {
        for (const AnimInfo& a : info.anims)
            if (a.elem && a.elem->owning_repeat == rep)
                return true;
        for (const Element* e : info.elements)
            if (e->owning_repeat == rep && e->instance_of && e->instance_of->has_anim)
                return true;
        return false;
    }''', r'''    static bool rep_has_anim(const Info& info, const Element* rep)
    {
        for (const AnimInfo& a : info.anims)
            if (a.elem && a.elem->owning_repeat == rep)
                return true;
        for (const Element* e : info.elements)
            if (e->owning_repeat == rep && e->instance_of && e->instance_of->has_anim)
                return true;
        for (const Element* r : info.repeats)
            if (r->owning_repeat == rep && rep_has_anim(info, r))
                return true;
        return false;
    }''')
p.rep(r'''        if (!rep)
            for (const Element* r : info.repeats)
                if (rep_has_anim(info, r))
                    o << "    for (auto& r_ : rep" << r->repeat_index << "_)\n"
                         "        if (r_->dil_step_anims_(c))\n            moved_ = true;\n";''', r'''        each_copy(o, info, rep, "if (r_->dil_step_anims_(c))\n            moved_ = true;", true);''')

# the component's own blocks, not every block
p.rep(r'''        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dil_run_later_(c);\n";''', r'''        each_copy(o, info, nullptr, "r_->dil_run_later_(c);");''')
p.rep(r'''        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dil_run_changed_(c);\n";''', r'''        each_copy(o, info, nullptr, "r_->dil_run_changed_(c);");''')
p.rep(r'''        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dil_attach_(c);\n";''', r'''        each_copy(o, info, nullptr, "r_->dil_attach_(c);");''')
p.rep(r'''    sync();\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";
        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dil_sync_(c);\n";
        o << "}\n";''', r'''    sync();\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";
        each_copy(o, info, nullptr, "r_->dil_sync_(c);");
        o << "}\n";''')
p.rep(r'''        if (any_follower(info))
            o << "    // What the models said since the last recompute, before anything reads\n"
                 "    // the copies. No handler is running here.\n"
                 "    if (level == 0)\n"
                 "        dil_models_();\n";
        if (!info.repeats.empty())
            o << "    // Every instance shares this component's slot table, so what went\n"
                 "    // dirty out here goes dirty in each of them too.\n";
        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dirty_.or_mask(dirty_.w);\n";''', r'''        if (follows_in(info, nullptr))
            o << "    // What the models said since the last recompute, before anything reads\n"
                 "    // the copies. No handler is running here.\n"
                 "    if (level == 0)\n"
                 "        dil_models_();\n";
        if (!blocks_in(info, nullptr).empty())
            o << "    // Every copy shares this component's slot table, so what went\n"
                 "    // dirty out here goes dirty in each of them too.\n";
        each_copy(o, info, nullptr, "r_->dirty_.or_mask(dirty_.w);");''')
p.rep(r'''        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        if (r_->dil_flush_(c, level))\n            need_ = true;\n";''', r'''        each_copy(o, info, nullptr, "if (r_->dil_flush_(c, level))\n            need_ = true;");''')
p.rep(r'''        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        if (r_->dil_poll_scroll_())\n            moved_ = true;\n";''', r'''        each_copy(o, info, nullptr, "if (r_->dil_poll_scroll_())\n            moved_ = true;");''')
p.rep(r'''        for (const Element* rep : info.repeats)
        {
            if (follows_model(*rep))
                o << "    if (rep" << rep->repeat_index << "_q_.pending())\n        return true;\n";
            o << "    for (const auto* r_ : rep" << rep->repeat_index << "_)\n"
                 "        if (r_->dil_pending_())\n            return true;\n";
        }''', r'''        for (const Element* rep : blocks_in(info, nullptr))
            if (follows_model(*rep))
                o << "    if (rep" << rep->repeat_index << "_q_.pending())\n        return true;\n";
        each_copy(o, info, nullptr, "if (r_->dil_pending_())\n            return true;");''')
p.rep(r'''    sync();\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";
        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dil_sync_(c);\n";
        o << "    update(c);\n";''', r'''    sync();\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";
        each_copy(o, info, nullptr, "r_->dil_sync_(c);");
        o << "    update(c);\n";''')
p.save()
print('ok')

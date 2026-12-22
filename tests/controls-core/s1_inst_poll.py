"""v10 stage 1: a binding reading an instance's property follows changes the
instance makes itself -- a Button's `pressed` and `down`, a checkable
Button's `checked` flipped by its own click -- by polling that property once a
frame, as a pointer handler's reports are polled."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

p = Patch(os.path.join(C, 'dil_ast.h'))
p.rep(r'''    bool            givable     = false;
''', r'''    bool            givable     = false;
    // v10: the component may change it itself -- a binding, its own handlers,
    // its states or an animation -- so whatever reads it from outside polls it.
    bool            inner_changes = false;
''')
p.save()

p = Patch(os.path.join(C, 'dil_sema.h'))
p.rep(r'''    const PropSpec* poll_spec = nullptr;   // is_poll: which of the element's it reads
''', r'''    const PropSpec* poll_spec = nullptr;   // is_poll: which of the element's it reads
    const PropDecl* poll_prop = nullptr;   // ...or, v10, which of an instance's properties
''')
p.save()

p = Patch(os.path.join(C, 'dil_sema.cpp'))
p.rep(r'''        // v10: which bound properties an instance may give a value to.
        for (PropDecl& p : c.props)
        {''', r'''        // v10: which bound properties an instance may give a value to, and
        // which properties the component changes itself.
        for (PropDecl& p : c.props)
        {
            p.inner_changes = p.derived || p.is_state;
            for (const auto& w : assigned_)
                if (w.second == &p)
                    p.inner_changes = true;
            for (const StateOverride& o : info.overrides)
                if (o.prop == &p)
                    p.inner_changes = true;
            for (const AnimInfo& a : info.anims)
                if (a.prop == &p)
                    p.inner_changes = true;''')
p.rep(r'''    static void summarise(Component& c, const Info& info)''',
      r'''    void summarise(Component& c, const Info& info)''')

p.rep(r'''            const std::vector<std::pair<const Element*, const PropSpec*>> polls =
                info.slots[i].poll_reads;''', r'''            // v10: an instance's property it may change itself, or one that
            // no binding here gives it -- which a handler here may then set.
            const auto preads = info.slots[i].prop_reads;
            for (const auto& r : preads)
            {
                if (!r.first->instance_of)
                    continue;
                const PropDecl* ip = instance_prop(*r.first, r.second);
                if (!ip || ip->is_alias || ip->is_default)
                    continue;
                const Assignment* a = find_assignment(*r.first, r.second);
                if (!ip->inner_changes && a && a->slot >= 0)
                    continue;
                auto it = inst_poll_for.find({ r.first, ip });
                if (it == inst_poll_for.end())
                {
                    Slot s;
                    s.index     = (int)info.slots.size();
                    s.is_poll   = true;
                    s.poll_prop = ip;
                    s.elem      = const_cast<Element*>(r.first);
                    it = inst_poll_for.emplace(std::make_pair(r.first, ip), s.index).first;
                    info.slots.push_back(std::move(s));
                }
                info.slots[i].deps.push_back(it->second);
            }

            const std::vector<std::pair<const Element*, const PropSpec*>> polls =
                info.slots[i].poll_reads;''')
p.rep(r'''        std::map<std::pair<const Element*, const PropSpec*>, int> poll_for;
''', r'''        std::map<std::pair<const Element*, const PropSpec*>, int> poll_for;
        std::map<std::pair<const Element*, const PropDecl*>, int> inst_poll_for;
''')
p.rep(r'''        if (s.is_poll)    return element_name(*s.elem) + "." + s.poll_spec->name;''',
      r'''        if (s.is_poll)    return element_name(*s.elem) + "." +
                                 (s.poll_spec ? s.poll_spec->name : s.poll_prop->name);''')
p.save()

p = Patch(os.path.join(C, 'dil_emit.cpp'))
p.rep(r'''                o << "        " << poll_type(s.poll_spec->type) << " " << poll_seen(s)
                  << "{};   // " << s.elem->var << "." << s.poll_spec->name''',
      r'''                o << "        " << poll_ctype(s) << " " << poll_seen(s)
                  << "{};   // " << s.elem->var << "." << poll_name(s)''')
p.rep(r'''                o << "    " << poll_type(s.poll_spec->type) << " " << poll_seen(s)
                  << "{};   // " << s.elem->var << "." << s.poll_spec->name''',
      r'''                o << "    " << poll_ctype(s) << " " << poll_seen(s)
                  << "{};   // " << s.elem->var << "." << poll_name(s)''')
p.rep(r'''    static std::string poll_read(const Slot& s, const std::string& self = "")
    {
        return element_item(*s.elem, self) + "." + s.poll_spec->field;
    }''', r'''    static std::string poll_read(const Slot& s, const std::string& self = "")
    {
        if (s.poll_prop)
            return self + s.elem->var + "." + s.poll_prop->name + "()";
        return element_item(*s.elem, self) + "." + s.poll_spec->field;
    }

    static std::string poll_name(const Slot& s)
    {
        return s.poll_spec ? std::string(s.poll_spec->name) : s.poll_prop->name;
    }

    std::string poll_ctype(const Slot& s) const
    {
        return s.poll_spec ? std::string(poll_type(s.poll_spec->type)) : cxx_type(s.poll_prop->type);
    }''')
p.rep(r'''                                 ident_of(s.poll_spec->name);''', r'''                                 ident_of(poll_name(s));''')
p.rep(r'''        if (s.is_poll)    return elem + "." + s.poll_spec->name;''',
      r'''        if (s.is_poll)    return elem + "." + poll_name(s);''')
p.rep(r'''        else if (s.is_poll)    d = s.elem->var + "'s " + s.poll_spec->name +
                                   ", as the pointer left it";''',
      r'''        else if (s.is_poll)    d = s.elem->var + "'s " + poll_name(s) +
                                   (s.poll_prop ? ", as the instance left it" : ", as the pointer left it");''')
p.save()
print('ok')

# v11 stage 4: `visible` is inherited. Writing it still writes
# the element's own flag; READING it in a binding now gives the effective
# value -- false when anything holding the item is hidden, or is a page its
# StackLayout is not showing. That is what stops a control on a page nobody can
# see from animating, which is what kept the app drawing 60 frames a second
# while idle.
#
# Built exactly like v6's `enabled`: a polled slot per element read, compared
# after tick(), dirtying whatever read it.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:70])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

# ---- runtime -----------------------------------------------------------------
patch('dil/runtime/dil.h', [
    ("    bool laid_out() const { return visible && !no_layout; }\n",
     "    bool laid_out() const { return visible && !no_layout; }\n"
     "\n"
     "    // `visible` as the reference reads it, which is inherited: false when the item is\n"
     "    // hidden, when anything holding it is, or when it is a page the thing\n"
     "    // holding it is not showing -- a StackLayout's other pages, a\n"
     "    // SwipeView's. What a binding reads; the flag itself stays as written,\n"
     "    // so a page keeps its own `visible` while it waits its turn.\n"
     "    bool effective_visible() const\n"
     "    {\n"
     "        for (const Item* it = this; it; it = it->parent)\n"
     "        {\n"
     "            if (!it->visible)\n"
     "                return false;\n"
     "            if (it->parent && !it->parent->shows(it))\n"
     "                return false;\n"
     "        }\n"
     "        return true;\n"
     "    }\n"),
])

# ---- compiler: the read ------------------------------------------------------
patch('dil/compiler/dil_ast.h', [
    ("    Enabled,    // an element's `enabled` as the reference reads it, polled: ref_elem\n",
     "    Enabled,    // an element's `enabled` as the reference reads it, polled: ref_elem\n"
     "    Shown,      // ...and its `visible`, which is inherited the same way\n"),
])

patch('dil/compiler/dil_sema.h', [
    ("    bool is_enabled = false;  // an element's effective `enabled`, polled after tick()\n",
     "    bool is_enabled = false;  // an element's effective `enabled`, polled after tick()\n"
     "    bool is_shown   = false;  // ...and its effective `visible`, the same way\n"),
    ("    std::vector<const Element*>                             enabled_reads;\n",
     "    std::vector<const Element*>                             enabled_reads;\n"
     "    std::vector<const Element*>                             shown_reads;\n"),
])

S = 'dil/compiler/dil_sema.cpp'
patch(S, [
    ('        if (name == "enabled" && !el.is_handler && kind_of(el) != "Shortcut")\n'
     '        {\n'
     '            e.ref      = Ref::Enabled;\n'
     '            e.ref_elem = &el;\n'
     '            if (s)\n'
     '                s->enabled_reads.push_back(&el);\n'
     '            e.type = Type::Bool;\n'
     '            return true;\n'
     '        }\n',
     '        if (name == "enabled" && !el.is_handler && kind_of(el) != "Shortcut")\n'
     '        {\n'
     '            e.ref      = Ref::Enabled;\n'
     '            e.ref_elem = &el;\n'
     '            if (s)\n'
     '                s->enabled_reads.push_back(&el);\n'
     '            e.type = Type::Bool;\n'
     '            return true;\n'
     '        }\n'
     '\n'
     '        // v11 stage 4: `visible` is inherited, as the reference has it, so reading one\n'
     '        // is polled too -- a page a StackLayout is not showing is not\n'
     '        // visible, however its own flag reads.\n'
     '        if (name == "visible" && !el.is_handler && !el.instance_of)\n'
     '        {\n'
     '            e.ref      = Ref::Shown;\n'
     '            e.ref_elem = &el;\n'
     '            if (s)\n'
     '                s->shown_reads.push_back(&el);\n'
     '            e.type = Type::Bool;\n'
     '            return true;\n'
     '        }\n'),
    ("        into.enabled_reads.insert(into.enabled_reads.end(), from.enabled_reads.begin(),\n"
     "                                  from.enabled_reads.end());\n",
     "        into.enabled_reads.insert(into.enabled_reads.end(), from.enabled_reads.begin(),\n"
     "                                  from.enabled_reads.end());\n"
     "        into.shown_reads.insert(into.shown_reads.end(), from.shown_reads.begin(),\n"
     "                                from.shown_reads.end());\n"),
    ("        std::sort(s.enabled_reads.begin(), s.enabled_reads.end());\n"
     "        s.enabled_reads.erase(std::unique(s.enabled_reads.begin(), s.enabled_reads.end()),\n"
     "                              s.enabled_reads.end());\n",
     "        std::sort(s.enabled_reads.begin(), s.enabled_reads.end());\n"
     "        s.enabled_reads.erase(std::unique(s.enabled_reads.begin(), s.enabled_reads.end()),\n"
     "                              s.enabled_reads.end());\n"
     "        std::sort(s.shown_reads.begin(), s.shown_reads.end());\n"
     "        s.shown_reads.erase(std::unique(s.shown_reads.begin(), s.shown_reads.end()),\n"
     "                            s.shown_reads.end());\n"),
    ("        std::map<const Element*, int>                            enabled_for;\n",
     "        std::map<const Element*, int>                            enabled_for;\n"
     "        std::map<const Element*, int>                            shown_for;\n"),
    ("            const std::vector<const Element*> reads = info.slots[i].enabled_reads;\n"
     "            for (const Element* el : reads)\n"
     "            {\n"
     "                auto it = enabled_for.find(el);\n"
     "                if (it == enabled_for.end())\n"
     "                {\n"
     "                    Slot s;\n"
     "                    s.index      = (int)info.slots.size();\n"
     "                    s.is_enabled = true;\n"
     "                    s.elem       = const_cast<Element*>(el);\n"
     "                    it = enabled_for.emplace(el, s.index).first;\n"
     "                    info.slots.push_back(std::move(s));\n"
     "                }\n"
     "                info.slots[i].deps.push_back(it->second);\n"
     "            }\n",
     "            const std::vector<const Element*> reads = info.slots[i].enabled_reads;\n"
     "            for (const Element* el : reads)\n"
     "            {\n"
     "                auto it = enabled_for.find(el);\n"
     "                if (it == enabled_for.end())\n"
     "                {\n"
     "                    Slot s;\n"
     "                    s.index      = (int)info.slots.size();\n"
     "                    s.is_enabled = true;\n"
     "                    s.elem       = const_cast<Element*>(el);\n"
     "                    it = enabled_for.emplace(el, s.index).first;\n"
     "                    info.slots.push_back(std::move(s));\n"
     "                }\n"
     "                info.slots[i].deps.push_back(it->second);\n"
     "            }\n"
     "\n"
     "            const std::vector<const Element*> shown = info.slots[i].shown_reads;\n"
     "            for (const Element* el : shown)\n"
     "            {\n"
     "                auto it = shown_for.find(el);\n"
     "                if (it == shown_for.end())\n"
     "                {\n"
     "                    Slot s;\n"
     "                    s.index    = (int)info.slots.size();\n"
     "                    s.is_shown = true;\n"
     "                    s.elem     = const_cast<Element*>(el);\n"
     "                    it = shown_for.emplace(el, s.index).first;\n"
     "                    info.slots.push_back(std::move(s));\n"
     "                }\n"
     "                info.slots[i].deps.push_back(it->second);\n"
     "            }\n"),
    ("            c.has_scroll = c.has_scroll || s.is_scroll || s.is_enabled || s.is_poll ||",
     "            c.has_scroll = c.has_scroll || s.is_scroll || s.is_enabled || s.is_shown || s.is_poll ||"),
    ("               !s.enabled_reads.empty() || !s.poll_reads.empty();",
     "               !s.enabled_reads.empty() || !s.shown_reads.empty() || !s.poll_reads.empty();"),
    ('        if (s.is_enabled) return element_name(*s.elem) + ".enabled";',
     '        if (s.is_enabled) return element_name(*s.elem) + ".enabled";\n'
     '        if (s.is_shown)   return element_name(*s.elem) + ".visible";'),
])

# Every place a slot takes over what checking an expression collected needs the
# shown reads too: a binding, a copy's own property, and a state override.
s = open(S, encoding='utf-8').read()
for a, b in (
    ("            s.enabled_reads  = std::move(tmp.enabled_reads);\n",
     "            s.enabled_reads  = std::move(tmp.enabled_reads);\n"
     "            s.shown_reads    = std::move(tmp.shown_reads);\n"),
    ("                sl.enabled_reads = std::move(tmp.enabled_reads);\n",
     "                sl.enabled_reads = std::move(tmp.enabled_reads);\n"
     "                sl.shown_reads   = std::move(tmp.shown_reads);\n"),
    ("            s.enabled_reads  = std::move(ov_reads[i].enabled_reads);\n",
     "            s.enabled_reads  = std::move(ov_reads[i].enabled_reads);\n"
     "            s.shown_reads    = std::move(ov_reads[i].shown_reads);\n"),
):
    assert a in s, a[:50]
    s = s.replace(a, b)
open(S, 'w', encoding='utf-8').write(s)

# ---- compiler: emission ------------------------------------------------------
E = 'dil/compiler/dil_emit.cpp'
patch(E, [
    ("        if (s.is_scroll || s.is_enabled || s.is_poll ||",
     "        if (s.is_scroll || s.is_enabled || s.is_shown || s.is_poll ||"),
    ("        case Ref::Enabled:\n"
     "            return \"(\" + element_item(*e.ref_elem, self) + \".effective_enabled())\";\n",
     "        case Ref::Enabled:\n"
     "            return \"(\" + element_item(*e.ref_elem, self) + \".effective_enabled())\";\n"
     "\n"
     "        case Ref::Shown:\n"
     "            return \"(\" + element_item(*e.ref_elem, self) + \".effective_visible())\";\n"),
    ("            if (s.is_enabled)\n"
     "                o << \"        bool            seen_enabled_\" << s.elem->var\n"
     "                  << \" = true;   // last polled effective enabled\\n\";\n",
     "            if (s.is_enabled)\n"
     "                o << \"        bool            seen_enabled_\" << s.elem->var\n"
     "                  << \" = true;   // last polled effective enabled\\n\";\n"
     "            if (s.is_shown)\n"
     "                o << \"        bool            seen_shown_\" << s.elem->var\n"
     "                  << \" = true;   // last polled effective visible\\n\";\n"),
    ("        for (const Slot& s : info.slots)\n"
     "            if (s.is_enabled && !s.elem->owning_repeat)\n"
     "                o << \"    bool            seen_enabled_\" << s.elem->var\n"
     "                  << \" = true;   // last polled effective enabled\\n\";\n",
     "        for (const Slot& s : info.slots)\n"
     "            if (s.is_enabled && !s.elem->owning_repeat)\n"
     "                o << \"    bool            seen_enabled_\" << s.elem->var\n"
     "                  << \" = true;   // last polled effective enabled\\n\";\n"
     "\n"
     "        for (const Slot& s : info.slots)\n"
     "            if (s.is_shown && !s.elem->owning_repeat)\n"
     "                o << \"    bool            seen_shown_\" << s.elem->var\n"
     "                  << \" = true;   // last polled effective visible\\n\";\n"),
    ("            s.is_state_set || s.is_enabled || s.is_poll || s.is_motion || s.is_row ||",
     "            s.is_state_set || s.is_enabled || s.is_shown || s.is_poll || s.is_motion || s.is_row ||"),
    ('        if (s.is_enabled) return "S_enabled_" + s.elem->var;',
     '        if (s.is_enabled) return "S_enabled_" + s.elem->var;\n'
     '        if (s.is_shown)   return "S_shown_" + s.elem->var;'),
    ('        if (s.is_enabled) return elem + ".enabled";',
     '        if (s.is_enabled) return elem + ".enabled";\n'
     '        if (s.is_shown)   return elem + ".visible";'),
    ("        if (s.is_scale || s.is_bounds || s.is_global || s.is_scroll || s.is_enabled ||",
     "        if (s.is_scale || s.is_bounds || s.is_global || s.is_scroll || s.is_enabled || s.is_shown ||"),
    ('        else if (s.is_enabled) d = "whether " + s.elem->var + " is enabled";',
     '        else if (s.is_enabled) d = "whether " + s.elem->var + " is enabled";\n'
     '        else if (s.is_shown)   d = "whether " + s.elem->var + " is shown";'),
])

# The two pollers: one for the component, one inside a repeated block's copy.
s = open(E, encoding='utf-8').read()
for owner, indent in (("!s.elem->owning_repeat", "    "), ("s.elem && s.elem->owning_repeat == rep", "    ")):
    old = ('                if (s.is_enabled && ' + owner + ')\n'
           if owner.startswith('!') else
           '            if (s.is_enabled && ' + owner + ')\n')
    assert s.count(old) == 1, old
    lead = old[:len(old) - len('if (s.is_enabled && ' + owner + ')\n')]
    block = (lead + 'if (s.is_shown && ' + ('s.elem && ' if not owner.startswith('!') else '') +
             (owner if not owner.startswith('!') else owner) + ')\n' +
             lead + '{\n' +
             lead + '    const std::string seen = "seen_shown_" + s.elem->var;\n' +
             lead + '    o << "    if (" << element_item(*s.elem, "") << ".effective_visible() != " << seen\n' +
             lead + '      << ")\\n    {\\n"\n' +
             lead + '         "        " << seen << " = !" << seen << ";\\n"\n' +
             lead + '         "        dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\\n"\n' +
             lead + '         "        moved = true;\\n"\n' +
             lead + '         "    }\\n";\n' +
             lead + '    continue;\n' +
             lead + '}\n')
    s = s.replace(old, block + old, 1)
open(E, 'w', encoding='utf-8').write(s)
print('ok')

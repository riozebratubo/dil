# One-off edit (2026-10-20): dilc treats a `transform:` entry's own numbers --
# Translate's x/y, Rotation's angle, Scale's xScale/yScale -- as drawn-only
# fields for fast frames: the fast writer touches the item the entry belongs
# to, and the runtime's transform rewrite moves what it drew. Run once.
import sys

p = 'dil/compiler/dil_emit.cpp'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'


def rep(old, new):
    global s
    old = old.replace('\n', nl)
    new = new.replace('\n', nl)
    if s.count(old) != 1:
        sys.exit('expected one of: ' + old[:80])
    s = s.replace(old, new)


rep('''    static uint8_t fast_field(const std::string& name)
    {
        return name == "opacity" ? 2 : name == "scale" ? 4 : 1;
    }
''', '''    static uint8_t fast_field(const std::string& name)
    {
        return name == "opacity" ? 2 : name == "scale" ? 4 : 1;
    }

    // A `transform:` entry's own number -- a Translate's x or y, a Rotation's
    // angle, a Scale's xScale or yScale -- is drawn and never laid out, as an
    // item's rotation is: its bits as fast_field()'s (a Translate's and a
    // Rotation's 1, a Scale's 4), or 0 for anything else. `f` is the spec's
    // field or the name written.
    static uint8_t fast_step(const Element& e, const std::string& f)
    {
        if (!e.parent)
            return 0;
        if (e.kind == "Translate" && (f == "dx" || f == "dy" || f == "x" || f == "y"))
            return 1;
        if (e.kind == "Rotation" && f == "angle")
            return 1;
        if (e.kind == "Scale" && (f == "sx" || f == "sy" || f == "xScale" || f == "yScale"))
            return 4;
        return 0;
    }

    // What a fast frame moves for a write to `e`: the item, or for a
    // `transform:` entry the item it belongs to.
    static const Element& fast_owner(const Element& e)
    {
        return (e.kind == "Translate" || e.kind == "Rotation" || e.kind == "Scale") && e.parent ? *e.parent : e;
    }
''')
rep('''            const std::string field = r.spec->field;
            if (r.spec->sink != Sink::Field || (field != "rotation" && field != "scale" && field != "opacity"))
                return false;
            if (anim_of(info, r.elem, r.spec))
                return false;
            f |= fast_field(field);''', '''            const std::string field = r.spec->field;
            const uint8_t     step  = fast_step(*r.elem, field);
            if (r.spec->sink != Sink::Field ||
                (!step && field != "rotation" && field != "scale" && field != "opacity"))
                return false;
            if (anim_of(info, r.elem, r.spec))
                return false;
            f |= step ? step : fast_field(field);''')
rep('''                for (const Slot* s : readers)
                    f |= fast_field(s->assign->name);''', '''                for (const Slot* s : readers)
                {
                    const uint8_t step = fast_step(*s->elem, s->assign->name);
                    f |= step ? step : fast_field(s->assign->name);
                }''')
rep('''            const std::string& n = s.assign->name;
            if (n != "rotation" && n != "scale" && n != "opacity")
                return false;''', '''            const std::string& n = s.assign->name;
            if (!fast_step(*s.elem, n) && n != "rotation" && n != "scale" && n != "opacity")
                return false;''')
# anim_store's fast branch: the owning item.
rep('''        if (fast)
            s += "    dil::fast_touch(&" + item + ");\\n";''', '''        if (fast)
            s += "    dil::fast_touch(&" + element_item(fast_owner(t), "self.") + ");\\n";''')
rep('''                    s += "    dil::fast_touch(&" + element_item(*rs->elem, "self.") + ");\\n";''',
    '''                    s += "    dil::fast_touch(&" + element_item(fast_owner(*rs->elem), "self.") + ");\\n";''')
rep('''                        for (const Slot* s : readers)
                            move("&" + element_item(*s->elem, ""));
                    else if (r.elem)
                        move("&" + element_item(*r.elem, ""));''', '''                        for (const Slot* s : readers)
                            move("&" + element_item(fast_owner(*s->elem), ""));
                    else if (r.elem)
                        move("&" + element_item(fast_owner(*r.elem), ""));''')
open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')

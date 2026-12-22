# `onClicked` written on an instance of a component:
#   - it hooks the instance's root item, not the component object, which has no
#     such field (the C++ did not compile before this)
#   - unless the component declares a `clicked` callback, in which case it is
#     that signal: a component that says what clicking it means owns the answer,
#     which is how a Button can refuse a tap when it is disabled
import io

NL = chr(92) + 'n'

# ---- sema ------------------------------------------------------------------
p = 'dil/compiler/dil_sema.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''        if (h.name == "onClicked")
        {
            if (kind_of(el) == "Timer")
            {
                d_.error(h.loc, "a Timer is not something to tap; it has onTriggered");
                return false;
            }
            h.kind = HandlerKind::Clicked;
            return true;
        }
'''
assert old in s, 'sema onClicked anchor'
new = '''        // A component that declares a `clicked` callback has said what clicking
        // it means -- a Button that is disabled ignores the tap -- so `onClicked`
        // on an instance of it is that signal rather than a tap on its root.
        const Element* click_on = el.instance_of ? &el
                                : (el.conn_target ? el.conn_target : nullptr);
        if (h.name == "onClicked" && click_on)
        {
            for (const CallbackDecl& k : click_on->instance_of->callbacks)
                if (k.name == "clicked")
                {
                    h.kind      = HandlerKind::Signal;
                    h.signal_of = &k;
                    return true;
                }
        }

        if (h.name == "onClicked")
        {
            if (kind_of(el) == "Timer")
            {
                d_.error(h.loc, "a Timer is not something to tap; it has onTriggered");
                return false;
            }
            if (el.pseudo && !el.conn_target)
            {
                d_.error(h.loc, "'" + el.kind + "' is not something to tap");
                return false;
            }
            h.kind = HandlerKind::Clicked;
            return true;
        }
'''
s = s.replace(old, new, 1)

old = '''        // A signal of the component this element is an instance of, or of the
        // one a Connections points at.
        const Element* sig_on = el.instance_of ? &el
                              : (el.conn_target ? el.conn_target : nullptr);
        if (sig_on)'''
assert old in s, 'sema sig_on anchor'
new = '''        // A signal of the component this element is an instance of, or of the
        // one a Connections points at.
        const Element* sig_on = click_on;
        if (sig_on)'''
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('sema ok')

# ---- emit ------------------------------------------------------------------
p = 'dil/compiler/dil_emit.cpp'
s = io.open(p, encoding='utf-8').read()

old = ('''        case HandlerKind::Clicked:
            o << "    " << e.var << ".on_click  = &" << cls << "::h" << h.index << "_;@N@"
              << "    " << e.var << ".click_ctx = " << self << ";@N@";
            return;''').replace('@N@', NL)
assert old in s, 'emit clicked anchor'
new = ('''        case HandlerKind::Clicked:
        {
            // What a parent can tap is the item, which for an instance is the
            // root it contributes and for a Connections is the target's.
            const Element&    on   = e.conn_target ? *e.conn_target : e;
            const std::string item = element_item(on, "");
            o << "    " << item << ".on_click  = &" << cls << "::h" << h.index << "_;@N@"
              << "    " << item << ".click_ctx = " << self << ";@N@";
            return;
        }''').replace('@N@', NL)
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('emit ok')

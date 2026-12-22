"""Found by navtest: an element value read inside a const
function -- `function placeOf(r) -> element { return left }` -- emitted
`&n_left_.root()` on a const member, which does not compile for an instance of
a component (root() is not const). Inside a const function only, the element
is reached through a const_cast; everywhere else the text is unchanged, so
apps that never hit this generate byte for byte what they did."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))
p = os.path.join(root, 'dil/compiler/dil_emit.cpp')
s = open(p, encoding='utf-8').read()


def rep(a, b):
    global s
    if b in s:
        return
    assert s.count(a) == 1, a[:80]
    s = s.replace(a, b, 1)


rep("""    mutable bool stop_returns_value_ = false;
""", """    mutable bool stop_returns_value_ = false;
    // Emitting the body of a function the C++ declares const: an element read
    // as a value is reached through a const_cast there (Ref::ElemRef).
    mutable bool const_fn_ = false;
""")

rep("""            return "&" + element_item(*e.ref_elem, k.of(e.ref_elem));

        // What a pointer handler reports.""", """            // In a const function the members are const, and an instance's
            // root() is not: what the function hands back is the same item.
            if (const_fn_)
                return e.ref_elem->instance_of
                           ? "&const_cast<" + element_type(*e.ref_elem) + "&>(" + k.of(e.ref_elem) +
                                 e.ref_elem->var + ").root()"
                           : "const_cast<dil::Item*>(static_cast<const dil::Item*>(&" +
                                 k.of(e.ref_elem) + e.ref_elem->var + "))";
            return "&" + element_item(*e.ref_elem, k.of(e.ref_elem));

        // What a pointer handler reports.""")

rep("""                stop_returns_value_ = fn.ret != Type::Void;
                block(o, fn.body.stmts, fn.body, Ek{}, info, 1);
                dl::cpp(o, opt_.debug_lines);   // the rest is dilc's own
                stop_returns_value_ = false;""", """                stop_returns_value_ = fn.ret != Type::Void;
                const_fn_           = !fn.writes;
                block(o, fn.body.stmts, fn.body, Ek{}, info, 1);
                dl::cpp(o, opt_.debug_lines);   // the rest is dilc's own
                stop_returns_value_ = false;
                const_fn_           = false;""")

open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')

"""Teaches dilc's emitter EditableToolBar.*.

Sink::Piece writes go through dil::toolbar_piece_<field>(item, value); an
element with has_piece gets a dil::ToolPieceAttached member that attaches to
its item in the constructor. Run once from the repo root.
"""
import sys

P = "dil/compiler/dil_emit.cpp"

PAIRS = [
    (r'''        if (any_tip)
            o << "#include \"dil/runtime/dil_tip.h\"\n";
''', r'''        if (any_tip)
            o << "#include \"dil/runtime/dil_tip.h\"\n";

        // EditableToolBar.*, which only a file that writes one pulls in.
        bool any_piece = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_piece = any_piece || e->has_piece;
        if (any_piece)
            o << "#include \"dil/runtime/dil_toolbar.h\"\n";
'''),
    (r'''                if (e->has_tip)
                    o << "        dil::TipAttached " << e->var << "tip_;\n";
''', r'''                if (e->has_tip)
                    o << "        dil::TipAttached " << e->var << "tip_;\n";
                if (e->has_piece)
                    o << "        dil::ToolPieceAttached " << e->var << "piece_;\n";
'''),
    (r'''                if (e->has_tip)
                    o << "    dil::TipAttached " << e->var << "tip_;\n";
''', r'''                if (e->has_tip)
                    o << "    dil::TipAttached " << e->var << "tip_;\n";
                if (e->has_piece)
                    o << "    dil::ToolPieceAttached " << e->var << "piece_;\n";
'''),
    (r'''        if (e.has_tip)
            o << "    " << element_item(e, "") << ".tip = &" << e.var << "tip_;\n";
''', r'''        if (e.has_tip)
            o << "    " << element_item(e, "") << ".tip = &" << e.var << "tip_;\n";
        // EditableToolBar.*: found by the item in a side table, not a field.
        if (e.has_piece)
            o << "    " << e.var << "piece_.attach(" << element_item(e, "") << ");\n";
'''),
    ('''        else if (s.spec->sink == Sink::DragActive || s.spec->sink == Sink::Focus ||
                 s.spec->sink == Sink::Accessor || s.spec->sink == Sink::Tip)
''', '''        else if (s.spec->sink == Sink::DragActive || s.spec->sink == Sink::Focus ||
                 s.spec->sink == Sink::Accessor || s.spec->sink == Sink::Tip || s.spec->sink == Sink::Piece)
'''),
    ('''        if (a.spec->sink == Sink::DragActive || a.spec->sink == Sink::Focus ||
            a.spec->sink == Sink::Accessor || a.spec->sink == Sink::Tip)
        {
            if (a.spec->sink == Sink::Tip)''', '''        if (a.spec->sink == Sink::DragActive || a.spec->sink == Sink::Focus ||
            a.spec->sink == Sink::Accessor || a.spec->sink == Sink::Tip || a.spec->sink == Sink::Piece)
        {
            if (a.spec->sink == Sink::Tip)'''),
    ('''        if (a.spec->sink == Sink::DragActive || a.spec->sink == Sink::Focus ||
            a.spec->sink == Sink::Accessor || a.spec->sink == Sink::Tip)
            return write_value(a.spec, e, *a.value, nullptr, "", member);''', '''        if (a.spec->sink == Sink::DragActive || a.spec->sink == Sink::Focus ||
            a.spec->sink == Sink::Accessor || a.spec->sink == Sink::Tip || a.spec->sink == Sink::Piece)
            return write_value(a.spec, e, *a.value, nullptr, "", member);'''),
    ('''        if (spec->sink == Sink::Tip)
            return tip_write(spec, e, on, v, k, "c");
''', '''        if (spec->sink == Sink::Tip)
            return tip_write(spec, e, on, v, k, "c");
        if (spec->sink == Sink::Piece)
            return "dil::toolbar_piece_" + std::string(spec->field) + "(" + element_item(e, on) + ", " +
                   ex(v, k.plain()) + ");";
'''),
]


def main():
    s = open(P, encoding="utf-8", newline="").read()
    for old, new in PAIRS:
        n = s.count(old)
        if n != 1:
            sys.exit("expected one match, found %d:\n%s" % (n, old[:120]))
        s = s.replace(old, new)
    open(P, "w", encoding="utf-8", newline="").write(s)
    print("patched", P)


if __name__ == "__main__":
    main()

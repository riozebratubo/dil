import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/compiler/dil_sema.cpp'

edit(C,
'''        if (spec.sink == Sink::TileEnum)
        {''',
'''        if (spec.sink == Sink::CapEnum)
        {
            if (v.kind == ExprKind::Member && v.a.size() == 1 &&
                v.a[0]->kind == ExprKind::Ident && v.a[0]->text == "ShapePath")
            {
                if (v.text == "FlatCap")   a.literal = "Flat";
                if (v.text == "SquareCap") a.literal = "Square";
                if (v.text == "RoundCap")  a.literal = "Round";
            }
            if (a.literal.empty())
                d_.error(v.loc, "'capStyle' takes ShapePath.FlatCap, ShapePath.SquareCap or "
                                "ShapePath.RoundCap, written literally");
            return;
        }
        if (spec.sink == Sink::JoinEnum)
        {
            if (v.kind == ExprKind::Member && v.a.size() == 1 &&
                v.a[0]->kind == ExprKind::Ident && v.a[0]->text == "ShapePath")
            {
                if (v.text == "MiterJoin") a.literal = "Miter";
                if (v.text == "BevelJoin") a.literal = "Bevel";
                if (v.text == "RoundJoin") a.literal = "Round";
            }
            if (a.literal.empty())
                d_.error(v.loc, "'joinStyle' takes ShapePath.MiterJoin, ShapePath.BevelJoin or "
                                "ShapePath.RoundJoin, written literally");
            return;
        }
        if (spec.sink == Sink::RuleEnum)
        {
            if (v.kind == ExprKind::Member && v.a.size() == 1 &&
                v.a[0]->kind == ExprKind::Ident && v.a[0]->text == "ShapePath")
            {
                if (v.text == "OddEvenFill") a.literal = "OddEven";
                if (v.text == "WindingFill") a.literal = "Winding";
            }
            if (a.literal.empty())
                d_.error(v.loc, "'fillRule' takes ShapePath.OddEvenFill or "
                                "ShapePath.WindingFill, written literally");
            return;
        }
        if (spec.sink == Sink::TileEnum)
        {''')

print('ok')

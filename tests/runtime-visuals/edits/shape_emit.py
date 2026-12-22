import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

E = 'dil/compiler/dil_emit.cpp'

edit(E,
'''std::string tile_enum(const std::string& s)
{
    return s == "Repeat" ? "dil::BorderImage::TileMode::Repeat"
                         : "dil::BorderImage::TileMode::Stretch";
}''',
'''std::string tile_enum(const std::string& s)
{
    return s == "Repeat" ? "dil::BorderImage::TileMode::Repeat"
                         : "dil::BorderImage::TileMode::Stretch";
}

std::string cap_enum(const std::string& s)
{
    if (s == "Square") return "dil::Cap::Square";
    if (s == "Round")  return "dil::Cap::Round";
    return "dil::Cap::Flat";
}

std::string join_enum(const std::string& s)
{
    if (s == "Bevel") return "dil::Join::Bevel";
    if (s == "Round") return "dil::Join::Round";
    return "dil::Join::Miter";
}

std::string rule_enum(const std::string& s)
{
    return s == "Winding" ? "dil::FillRule::Winding" : "dil::FillRule::OddEven";
}

// What a path element sets `kind` to. PathMove and the rest are one struct at
// run time, so this is the only thing that tells them apart.
std::string path_step_kind(const std::string& kind)
{
    if (kind == "PathMove")  return "dil::PathStep::Kind::Move";
    if (kind == "PathQuad")  return "dil::PathStep::Kind::Quad";
    if (kind == "PathCubic") return "dil::PathStep::Kind::Cubic";
    if (kind == "PathArc")   return "dil::PathStep::Kind::Arc";
    if (kind == "PathSvg")   return "dil::PathStep::Kind::Svg";
    return "dil::PathStep::Kind::Line";
}''')

edit(E,
'''        if (a.spec->sink == Sink::FillEnum || a.spec->sink == Sink::TileEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << (a.spec->sink == Sink::FillEnum ? fill_enum(v) : tile_enum(v))
              << ";\\n";
            return;
        }''',
'''        if (a.spec->sink == Sink::FillEnum || a.spec->sink == Sink::TileEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << (a.spec->sink == Sink::FillEnum ? fill_enum(v) : tile_enum(v))
              << ";\\n";
            return;
        }

        // A ShapePath's three: not items, so they are written on the object
        // itself rather than through element_item().
        if (a.spec->sink == Sink::CapEnum || a.spec->sink == Sink::JoinEnum ||
            a.spec->sink == Sink::RuleEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << e.var << "." << a.spec->field << " = "
              << (a.spec->sink == Sink::CapEnum    ? cap_enum(v)
                  : a.spec->sink == Sink::JoinEnum ? join_enum(v)
                                                   : rule_enum(v))
              << ";\\n";
            return;
        }''')

# ---- wiring, beside the gradient's ----------------------------------------
edit(E,
'''        // A gradient goes on the element it fills, and its stops on it, in the
        // order they were written.
        if (e.attached_as == "gradient" && e.parent)
            o << "    " << element_item(*e.parent, "") << ".gradient = &" << e.var << ";\\n";
        if (e.kind == "GradientStop" && e.parent)
            o << "    " << e.parent->var << ".stops.push_back(&" << e.var << ");\\n";''',
'''        // A gradient goes on the element it fills, and its stops on it, in the
        // order they were written.
        if (e.attached_as == "gradient" && e.parent)
            o << "    " << element_item(*e.parent, "") << ".gradient = &" << e.var << ";\\n";
        if (e.kind == "GradientStop" && e.parent)
            o << "    " << e.parent->var << ".stops.push_back(&" << e.var << ");\\n";

        // A path goes on the Shape that paints it, and each of its elements on
        // the path, both in the order they were written. A step's kind is the
        // only thing that tells one from another at run time.
        if (e.attached_as == "shapePath" && e.parent)
            o << "    " << element_item(*e.parent, "") << ".paths.push_back(&" << e.var
              << ");\\n";
        if (e.attached_as == "pathStep" && e.parent)
        {
            o << "    " << e.var << ".kind = " << path_step_kind(e.kind) << ";\\n"
              << "    " << e.parent->var << ".steps.push_back(&" << e.var << ");\\n";
        }''')

print('ok')

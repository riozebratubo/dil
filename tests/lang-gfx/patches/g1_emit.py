"""emitter + literal-sink list for dashes, containsMode and the new path elements."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/compiler/dil_sema.cpp', [
("""            spec->sink == Sink::RuleEnum || spec->sink == Sink::FxEnum ||
            spec->sink == Sink::WrapEnum || spec->sink == Sink::EasingEnum ||""",
 """            spec->sink == Sink::RuleEnum || spec->sink == Sink::FxEnum ||
            spec->sink == Sink::DashEnum || spec->sink == Sink::ContainsEnum ||
            spec->sink == Sink::WrapEnum || spec->sink == Sink::EasingEnum ||"""),
])

patch('dil/compiler/dil_emit.cpp', [
("""           at == "states" || at == "stateItem" || at == "groups" || at == "path" || at == "pathMark" ||""",
 """           at == "states" || at == "stateItem" || at == "groups" || at == "path" || at == "pathMark" ||
           at == "pathIgnored" ||"""),
("""    if (kind == "PathSvg")   return "dil::PathStep::Kind::Svg";
    return "dil::PathStep::Kind::Line";
}""", """    if (kind == "PathSvg")   return "dil::PathStep::Kind::Svg";
    if (kind == "PathLine" || kind == "PathMove") return "dil::PathStep::Kind::Line";
    return "dil::PathStep::Kind::Ext";
}

// The function an extended path element is added by (PathStep::ext), or empty for
// the six the runtime knows itself. Written only where the element is, so an
// app links only the ones its screens use.
std::string path_step_ext(const std::string& kind)
{
    if (kind == "PathAngleArc")  return "&dil::path_step_angle_arc";
    if (kind == "PathRectangle") return "&dil::path_step_rectangle";
    if (kind == "PathPolyline")  return "&dil::path_step_polyline";
    if (kind == "PathMultiline") return "&dil::path_step_multiline";
    if (kind == "PathCurve")     return "&dil::path_step_curve";
    if (kind == "PathText")      return "&dil::path_step_text";
    return "";
}"""),
("""            o << "    " << e.var << ".kind = " << path_step_kind(e.kind) << ";\\n";
            if (e.parent->kind == "Path")""",
 """            o << "    " << e.var << ".kind = " << path_step_kind(e.kind) << ";\\n";
            const std::string ext = path_step_ext(e.kind);
            if (!ext.empty())
                o << "    " << e.var << ".ext = " << ext << ";\\n";
            if (e.parent->kind == "Path")"""),
("""        if (a.spec->sink == Sink::CapEnum || a.spec->sink == Sink::JoinEnum ||
            a.spec->sink == Sink::RuleEnum)
        {""", """        // strokeStyle: a dashed stroke is the only thing that links the dasher.
        if (a.spec->sink == Sink::DashEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            if (v == "Dash")
                o << "    " << e.var << ".dashed = true;\\n"
                  << "    " << e.var << ".dasher = &dil::shape_path_dash;\\n";
            else
                o << "    " << e.var << ".dashed = false;\\n";
            return;
        }
        // containsMode: Shape.FillContains is the only thing that links the
        // fill hit test.
        if (a.spec->sink == Sink::ContainsEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << ".contains_fn = "
              << (v == "Fill" ? "&dil::shape_fill_contains" : "nullptr") << ";\\n";
            return;
        }

        if (a.spec->sink == Sink::CapEnum || a.spec->sink == Sink::JoinEnum ||
            a.spec->sink == Sink::RuleEnum)
        {"""),
])
print('ok')

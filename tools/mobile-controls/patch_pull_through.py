"""A Flickable's pull read through an element value.

    python tools/mobile-controls/patch_pull_through.py

`property element t` -> t.pullDistance (dp), t.refreshCount (int),
t.refreshing (bool): what PullToRefresh follows. Run once.
"""
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]


def edit(p, pairs):
    path = ROOT / p
    s = path.read_text(encoding="utf-8")
    nl = "\r\n" if "\r\n" in s else "\n"
    for a, b in pairs:
        a = a.replace("\n", nl)
        b = b.replace("\n", nl)
        assert s.count(a) == 1, (p, a[:80])
        s = s.replace(a, b)
    path.write_bytes(s.encode("utf-8"))


edit("dil/runtime/dil_window.cpp", [
    ("""    case 'b': return f->at_y_beginning() ? 1.0 : 0.0;
    default:  return 0.0;""", """    case 'b': return f->at_y_beginning() ? 1.0 : 0.0;
    case 'P': return f->pull_px();
    case 'Q': return (double)f->refresh_count();
    case 'R': return f->refreshing ? 1.0 : 0.0;
    default:  return 0.0;"""),
])
edit("dil/runtime/dil_window.h", [
    ("""// vertically, 'm' moving vertically, 'b' atYBeginning. No element, or a""",
     """// vertically, 'm' moving vertically, 'b' atYBeginning; its pull to refresh's
// 'P' pullDistance (px), 'Q' refreshCount, 'R' refreshing. No element, or a"""),
])
edit("dil/compiler/dil_sema.cpp", [
    ("""            { "atYBeginning", 'b', TypeKind::Bool },
        };""", """            { "atYBeginning", 'b', TypeKind::Bool },
            { "pullDistance", 'P', TypeKind::Real }, { "refreshCount", 'Q', TypeKind::Int },
            { "refreshing", 'R', TypeKind::Bool },
        };"""),
])
edit("dil/compiler/dil_emit.cpp", [
    ("""            if (e.ref_what == 'v' || e.ref_what == 'd' || e.ref_what == 'm' || e.ref_what == 'b')
                return "(dil::through_read(" + b + ", '" + w + "') != 0.0)";""",
     """            if (e.ref_what == 'v' || e.ref_what == 'd' || e.ref_what == 'm' || e.ref_what == 'b' ||
                e.ref_what == 'R')
                return "(dil::through_read(" + b + ", '" + w + "') != 0.0)";
            if (e.ref_what == 'Q')
                return "((int)dil::through_read(" + b + ", 'Q'))";"""),
])
print("patched")

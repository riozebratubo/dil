"""v9 stage 4, slice E compiler: GridView, which is a ListView to the compiler
except for its own cellWidth, cellHeight and flow, and having no sections."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

t = Patch('tests/runtime-models-views/view-runtime-test.cpp')
for line in ('    printf("grid\\n");\n', '    printf("grid scroll\\n");\n', '    printf("grid keys\\n");\n',
             '    printf("grid flow\\n");\n'):
    t.rep(line, '')
t.save()

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''const PropSpec* find_spec(const std::string& kind, const std::string& name)
{
    if (kind == "ListView")''', r'''// GridView's own; the rest are a ListView's, but for spacing and orientation.
const PropSpec kGridView[] = {
    { "cellWidth",  TypeKind::Real, true,  true, Sink::Field, "cell_width"  },
    { "cellHeight", TypeKind::Real, true,  true, Sink::Field, "cell_height" },
    { "flow",       TypeKind::Int,  false, true, Sink::Field, "flow"        },
};

const PropSpec* find_spec(const std::string& kind, const std::string& name)
{
    if (kind == "GridView")
    {
        if (const PropSpec* p = look(kGridView, name))
            return p;
        if (name == "spacing" || name == "orientation")
            return nullptr;
        return find_spec("ListView", name);
    }
    if (kind == "ListView")''')
s.rep(r'''bool flick_kind(const std::string& kind)
{
    return kind == "Flickable" || kind == "ListView";
}''', r'''bool flick_kind(const std::string& kind)
{
    return kind == "Flickable" || kind == "ListView" || kind == "GridView";
}

// ListView, or GridView, which the compiler treats alike.
bool view_kind(const std::string& kind)
{
    return kind == "ListView" || kind == "GridView";
}''')
s.rep(r'''    return kind == "MouseArea" || kind == "DropArea" || kind == "Flickable" ||
           kind == "ListView" ||''', r'''    return kind == "MouseArea" || kind == "DropArea" || kind == "Flickable" ||
           kind == "ListView" || kind == "GridView" ||''')
s.rep(r'''                    const bool list = e->parent && !e->parent->instance_of && e->parent->kind == "ListView";''', r'''                    const bool list = e->parent && !e->parent->instance_of && view_kind(e->parent->kind);''')
s.rep(r'''                if (!e->parent || e->parent->instance_of || e->parent->kind != "ListView")''', r'''                if (!e->parent || e->parent->instance_of || !view_kind(e->parent->kind))''')
s.rep(r'''        if (e.kind != "ListView" || e.repeat)
            return;''', r'''        if (!view_kind(e.kind) || e.repeat)
            return;''')
s.rep(r'''            if (e->kind != "ListView" || e->instance_of || e->section_role.empty())
                continue;''', r'''            if (!view_kind(e->kind) || e->instance_of || e->section_role.empty())
                continue;
            if (e->kind == "GridView")
            {
                d_.error(e->section_loc, "a GridView has no sections; a ListView does");
                continue;
            }''')
s.rep(r'''            s.target->a[0]->kind == ExprKind::Ident && s.target->a[0]->text == "ListView" &&
            !is_local_or_param(env, "ListView"))''', r'''            s.target->a[0]->kind == ExprKind::Ident &&
            view_kind(s.target->a[0]->text) && !is_local_or_param(env, s.target->a[0]->text))''')
s.rep(r'''            base.a[0]->kind == ExprKind::Ident && base.a[0]->text == "ListView" &&
            !is_local_or_param(env, "ListView"))''', r'''            base.a[0]->kind == ExprKind::Ident && view_kind(base.a[0]->text) &&
            !is_local_or_param(env, base.a[0]->text))''')
s.rep(r'''        if (base.text == "ListView" && !find_id(*env.info, "ListView", env.elem) &&
            e.text != "Horizontal" && e.text != "Vertical")''', r'''        if (view_kind(base.text) && !find_id(*env.info, base.text, env.elem) &&
            e.text != "Horizontal" && e.text != "Vertical")''')
s.rep(r'''                { "InlineFooter", 0 }, { "OverlayFooter", 1 }, { "PullBackFooter", 2 },
            };''', r'''                { "InlineFooter", 0 }, { "OverlayFooter", 1 }, { "PullBackFooter", 2 },
                { "FlowLeftToRight", 0 }, { "FlowTopToBottom", 1 },
            };''')
s.rep(r'''        if (!el.instance_of && el.kind == "ListView" && name == "currentItem")''', r'''        if (!el.instance_of && view_kind(el.kind) && name == "currentItem")''')
s.rep(r'''        if (!on.instance_of && on.kind == "ListView")
            return view_method(e, on, env);''', r'''        if (!on.instance_of && view_kind(on.kind))
            return view_method(e, on, env);''')
s.rep(r'''               e.kind != "ListView" && is_container(e.kind);''', r'''               !view_kind(e.kind) && is_container(e.kind);''')
s.rep(r'''    if (kind == "ListView")         return "dil::ListView";''', r'''    if (kind == "ListView")         return "dil::ListView";
    if (kind == "GridView")         return "dil::GridView";''')
s.rep(r'''bool is_flick_kind(const std::string& kind)
{
    return flick_kind(kind);
}''', r'''bool is_flick_kind(const std::string& kind)
{
    return flick_kind(kind);
}

bool is_view_kind(const std::string& kind)
{
    return view_kind(kind);
}''')
s.save()

sh = Patch('dil/compiler/dil_sema.h')
sh.rep(r'''bool is_flick_kind(const std::string& kind);''', r'''bool is_flick_kind(const std::string& kind);

// ListView or GridView.
bool is_view_kind(const std::string& kind);''')
sh.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''                any_list = any_list || (!e->instance_of && e->kind == "ListView");''', r'''                any_list = any_list || (!e->instance_of && is_view_kind(e->kind));''')
e.rep(r'''                el->kind == "Loader" || el->kind == "ListView" || !holds_children(el->kind) ||''', r'''                el->kind == "Loader" || is_view_kind(el->kind) || !holds_children(el->kind) ||''')
e.rep(r'''                if (e->motion_slot >= 0 && e->kind != "ListView")''', r'''                if (e->motion_slot >= 0 && !is_view_kind(e->kind))''')
e.rep(r'''                    o << "    " << pos.var << (pos.kind == "ListView" ? ".transitions = &" : ".hook = &")''', r'''                    o << "    " << pos.var << (is_view_kind(pos.kind) ? ".transitions = &" : ".hook = &")''')
e.rep(r'''        if (rep.in_view)
            return "ListView " + (rep.parent && !rep.parent->id.empty() ? rep.parent->id : std::string("delegate"));''', r'''        if (rep.in_view)
            return (rep.parent ? rep.parent->kind : std::string("ListView")) + " " +
                   (rep.parent && !rep.parent->id.empty() ? rep.parent->id : std::string("delegate"));''')
e.save()
print('ok')

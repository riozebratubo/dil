"""v9 stage 4, slice D compiler: a ListView's add, remove, move, displaced,
addDisplaced, removeDisplaced, moveDisplaced and populate transitions;
ListView.onAdd / onRemove; ListView.delayRemove."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    ViewSection, // ListView.section / previousSection / nextSection: ref_elem the view's block,''', r'''    ViewDelay,   // ListView.delayRemove in a delegate: ref_elem the view's block
    ViewSection, // ListView.section / previousSection / nextSection: ref_elem the view's block,''')
a.rep(r'''    HandleParent, // `h.parent = container`: elem is the container''', r'''    HandleParent, // `h.parent = container`: elem is the container
    ViewDelay,  // `ListView.delayRemove = v` in a delegate: elem is the view's block''')
a.save()

p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''                 t.text == "add" || t.text == "move" || t.text == "populate" ||''', r'''                 t.text == "add" || t.text == "move" || t.text == "populate" ||
                 t.text == "remove" || t.text == "displaced" || t.text == "addDisplaced" ||
                 t.text == "removeDisplaced" || t.text == "moveDisplaced" ||''')
p.save()

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''            const bool view_slot = e->attached_as == "add" || e->attached_as == "move" ||
                                   e->attached_as == "populate";
            if (e->kind == "Transition")
            {
                if (view_slot)
                {
                    // A positioner's: what it plays for each item it places.
                    e->view_role = e->attached_as[0];
                    if (!e->parent || !is_positioner(e->parent->kind))
                        d_.error(e->loc, "'" + e->attached_as + "' is a transition a Row, a Column, "
                                         "a Flow or a Grid plays for the items it places");''', r'''            const bool list_slot = e->attached_as == "remove" || e->attached_as == "displaced" ||
                                   e->attached_as == "addDisplaced" ||
                                   e->attached_as == "removeDisplaced" ||
                                   e->attached_as == "moveDisplaced";
            const bool view_slot = e->attached_as == "add" || e->attached_as == "move" ||
                                   e->attached_as == "populate" || list_slot;
            if (e->kind == "Transition")
            {
                if (view_slot)
                {
                    // A positioner's, or a ListView's: what it plays for each
                    // item it places.
                    const std::string& at = e->attached_as;
                    e->view_role = at == "addDisplaced" ? 'A' : at == "removeDisplaced" ? 'R'
                                 : at == "moveDisplaced" ? 'M' : at[0];
                    const bool list = e->parent && !e->parent->instance_of && e->parent->kind == "ListView";
                    if (!e->parent || (list_slot && !list) || (!list && !is_positioner(e->parent->kind)))
                        d_.error(e->loc, list_slot
                                             ? "'" + at + "' is a transition a ListView plays for its rows"
                                             : "'" + at + "' is a transition a Row, a Column, a Flow, a "
                                               "Grid or a ListView plays for the items it places");''')
s.rep(r'''        if (h.name == "ListView.onPooled" || h.name == "ListView.onReused")
        {''', r'''        if (h.name == "ListView.onPooled" || h.name == "ListView.onReused" ||
            h.name == "ListView.onAdd" || h.name == "ListView.onRemove")
        {''')
# ListView.delayRemove, read and written
s.rep(r'''            if (v < 0 && e.text == "isCurrentItem")
                return view_current(e, env);''', r'''            if (v < 0 && e.text == "isCurrentItem")
                return view_current(e, env);
            if (v < 0 && e.text == "delayRemove")
            {
                Element* blk = delegate_view(env.elem);
                if (!blk)
                {
                    d_.error(e.loc, "'ListView.delayRemove' is a ListView delegate's");
                    return e.type = Type::Unknown;
                }
                if (in_binding(env))
                    d_.error(e.loc, "a binding cannot read ListView.delayRemove; read it in a handler");
                e.kind     = ExprKind::Ident;
                e.a.clear();
                e.ref      = Ref::ViewDelay;
                e.ref_elem = blk;
                return e.type = Type::Bool;
            }''')
s.rep(r'''        // v9: `card.title = ...` and `card.parent = board`, through a handle.
        if (s.target->kind == ExprKind::Member &&''', r'''        // v9: `ListView.delayRemove = true`, in a delegate's handler.
        if (s.target->kind == ExprKind::Member && s.target->text == "delayRemove" &&
            s.target->a[0]->kind == ExprKind::Ident && s.target->a[0]->text == "ListView" &&
            !is_local_or_param(env, "ListView"))
        {
            Element* blk = delegate_view(env.elem);
            if (!blk)
            {
                d_.error(s.target->loc, "'ListView.delayRemove' is a ListView delegate's");
                return;
            }
            s.tgt  = Target::ViewDelay;
            s.elem = blk;
            wrote(env, "holds a row's copy back");
            const Type got = check(*s.value, env, Type::Bool);
            reject_percent(*s.value);
            require_assignable(got, Type::Bool, s.value->loc, "'ListView.delayRemove'");
            return;
        }

        // v9: `card.title = ...` and `card.parent = board`, through a handle.
        if (s.target->kind == ExprKind::Member &&''')
s.save()

e = Patch('dil/compiler/dil_emit.cpp')
# delayRemove
e.rep(r'''        case Ref::ViewCurrent:
            return "(" + k.copy_of(e.ref_elem) + "i_ == " + k.of(e.ref_elem->parent) +''', r'''        case Ref::ViewDelay:
            return k.of(e.ref_elem->parent) + e.ref_elem->parent->var + ".delay_remove(" +
                   pointer_to(k.copy_of(e.ref_elem)) + ")";

        case Ref::ViewCurrent:
            return "(" + k.copy_of(e.ref_elem) + "i_ == " + k.of(e.ref_elem->parent) +''')
e.rep(r'''        case Target::HandleParent:''', r'''        case Target::ViewDelay:
            o << in << k.of(s.elem->parent) << s.elem->parent->var << ".set_delay_remove("
              << pointer_to(k.copy_of(s.elem)) << ", " << ex(*s.value, plain) << ");\n";
            return;

        case Target::HandleParent:''')
# a ListView's transitions
e.rep(r'''            const char* const kind = e.view_role == 'a' ? "Add" : e.view_role == 'm' ? "Move" : "Populate";''', r'''            const char r = e.view_role;
            const char* const kind = r == 'a' ? "Add" : r == 'm' ? "Move" : r == 'p' ? "Populate"
                                   : r == 'r' ? "Remove" : r == 'd' ? "Displaced"
                                   : r == 'A' ? "AddDisplaced" : r == 'R' ? "RemoveDisplaced"
                                              : "MoveDisplaced";''')
e.rep(r'''                if (first)
                {
                    o << "    " << pos.var << ".hook = &" << vt << ";\n";''', r'''                if (first)
                {
                    o << "    " << pos.var << (pos.kind == "ListView" ? ".transitions = &" : ".hook = &")
                      << vt << ";\n";''')
e.rep(r'''        // A positioner's children on their way into place.
        if (!rep)
            for (const Element* e : info.elements)
                if (e->motion_slot >= 0)''', r'''        // A positioner's children on their way into place. A ListView moves its
        // own on.
        if (!rep)
            for (const Element* e : info.elements)
                if (e->motion_slot >= 0 && e->kind != "ListView")''')
# onAdd, onRemove: hooks, the copy's members, and the scope's run
e.rep(r'''            if (rep->in_view && view_reuses(*rep))''', r'''            if (rep->in_view && view_event(*rep, "onAdd"))
                o << ind << "static void dil_view" << n << "_added_(void* r_);\n";
            if (rep->in_view && view_event(*rep, "onRemove"))
                o << ind << "static void dil_view" << n << "_removing_(void* r_);\n";
            if (rep->in_view && view_reuses(*rep))''')
e.rep(r'''            if (!rep->parent->section_role.empty() && follows_model(*rep))
                o << "    " << v << "section = &dil_label" << n << "_;\n";''', r'''            if (!rep->parent->section_role.empty() && follows_model(*rep))
                o << "    " << v << "section = &dil_label" << n << "_;\n";
            if (view_event(*rep, "onAdd"))
                o << "    " << v << "added = &dil_view" << n << "_added_;\n";
            if (view_event(*rep, "onRemove"))
                o << "    " << v << "removing = &dil_view" << n << "_removing_;\n";''')
e.rep(r'''        if (follows_model(rep))
            o << "\nvoid " << scope << "::dil_view" << n << "_changed_(void* r_, uint64_t fields_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_row_changed_(fields_);\n}\n";
        if (view_reuses(rep))''', r'''        if (follows_model(rep))
            o << "\nvoid " << scope << "::dil_view" << n << "_changed_(void* r_, uint64_t fields_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_row_changed_(fields_);\n}\n";
        if (view_event(rep, "onAdd"))
            o << "\nvoid " << scope << "::dil_view" << n << "_added_(void* r_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_view_event_(0);\n}\n";
        if (view_event(rep, "onRemove"))
            o << "\nvoid " << scope << "::dil_view" << n << "_removing_(void* r_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_view_event_(1);\n}\n";
        if (view_reuses(rep))''')
e.rep(r'''             "        dil::Item& dil_item_() override { return item(); }\n"
          << (view_reuses(blk) ? "        void dil_pooled_();\n        void dil_reused_();\n" : "") <<''', r'''             "        dil::Item& dil_item_() override { return item(); }\n"
          << (view_reuses(blk) ? "        void dil_pooled_();\n        void dil_reused_();\n" : "")
          << ((view_event(blk, "onAdd") || view_event(blk, "onRemove"))
                  ? "        void dil_view_event_(int which);   // 0 onAdd, 1 onRemove\n" : "") <<''')
e.rep(r'''        // ---- the index ----
        o << "\nvoid " << cls << "::dil_set_index_(int i)\n{\n"''', r'''        if (view_event(blk, "onAdd") || view_event(blk, "onRemove"))
        {
            o << "\nvoid " << cls << "::dil_view_event_(int which)\n{\n";
            if (const Handler* h = view_event(blk, "onAdd"))
                o << "    if (which == 0)\n        h" << h->index << "_(this);\n";
            if (const Handler* h = view_event(blk, "onRemove"))
                o << "    if (which == 1)\n        h" << h->index << "_(this);\n";
            o << "    (void)which;\n}\n";
        }

        // ---- the index ----
        o << "\nvoid " << cls << "::dil_set_index_(int i)\n{\n"''')
e.rep(r'''    void block_events_run(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {''', r'''    void block_events_run(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        // A ListView's onAdd and onRemove, and the removals its transitions play.
        for (const Element* rep : blocks_in(info, scope))
            if (rep->in_view && rep->parent &&
                (view_event(*rep, "onAdd") || view_event(*rep, "onRemove") ||
                 rep->parent->motion_slot >= 0))
                o << "    if (" << rep->parent->var << ".run_events())\n        ran_ = true;\n";
        for (const Element* rep : blocks_in(info, scope))
        {''')
e.save()
print('ok')

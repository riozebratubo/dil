"""v9 stage 3, slice B4: a Loader's item, a Repeater's onItemAdded item and an
Instantiator's onObjectAdded object, as handles."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    // `onClicked: native { ... }`
    bool        is_native   = false;''', r'''    // v9: the parameters a handler is given when they are its own -- a block's
    // onItemAdded, whose item is typed by what the block makes. signal_of
    // points here then.
    std::shared_ptr<CallbackDecl> own_decl;

    // `onClicked: native { ... }`
    bool        is_native   = false;''')
a.rep(r'''    Handle,     // through a handle, a[0]: ref_what 'v' valid, 'p' a property (handle_prop)''', r'''    Handle,     // through a handle, a[0]: ref_what 'v' valid, 'p' a property (handle_prop);
                // or 'l', a Loader's item: ref_elem is the Loader''')
a.save()

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''        h.kind      = HandlerKind::Signal;
        h.signal_of = &decl;
        if (h.is_native)
            return;
        std::vector<std::pair<std::string, int>> scope;
        Env env;
        env.comp   = &c;
        env.info   = &info;
        env.elem   = rep.parent;
        env.body   = &h.body;
        env.scope  = &scope;
        env.params = &decl.params;''', r'''        h.kind      = HandlerKind::Signal;
        h.signal_of = &decl;
        // v9 stage 3: what was added, as a handle -- typed when the block makes
        // an instance of a component.
        if ((h.name == "onItemAdded" || h.name == "onObjectAdded") && !rep.children.empty())
        {
            auto d = std::make_shared<CallbackDecl>(decl);
            Param p;
            p.name = h.name == "onItemAdded" ? "item" : "object";
            p.type = copy_handle_type(rep);
            d->params.push_back(p);
            h.own_decl  = d;
            h.signal_of = d.get();
        }
        if (h.is_native)
            return;
        std::vector<std::pair<std::string, int>> scope;
        Env env;
        env.comp   = &c;
        env.info   = &info;
        env.elem   = rep.parent;
        env.body   = &h.body;
        env.scope  = &scope;
        env.params = &h.signal_of->params;''')
s.rep(r'''        if (kind_of(el) == "Loader" && name == "item")
        {
            d_.error(e.loc, "a Loader's item is a handle, which v9 stage 3 brings; until then, "
                            "give the Component properties and read what it shows");
            e.type = Type::Unknown;
            return true;
        }''', r'''        // v9 stage 3: what a Loader shows, as a handle.
        if (kind_of(el) == "Loader" && name == "item")
        {
            if (in_binding(env))
            {
                d_.error(e.loc, "a Loader's item is a handle, which a binding cannot follow; read it "
                                "in onLoaded or another handler, or give the Component properties");
                e.type = Type::Unknown;
                return true;
            }
            e.ref      = Ref::Handle;
            e.ref_what = 'l';
            e.ref_elem = &el;
            const Type* one = nullptr;
            bool        same = true;
            Type        t;
            for (const ElementPtr& ch : el.children)
                if (ch->repeat && ch->loader_choice && !ch->children.empty())
                {
                    t = copy_handle_type(*ch);
                    if (one && *one != t)
                        same = false;
                    if (!one)
                        one = &t;
                }
            e.type = (one && same && t.comp) ? t : handle_type("Item", nullptr);
            wrote(env, "reads a Loader's item");
            return true;
        }''')
s.rep(r'''    // A binding: something recording reads that is not a function's body.''', r'''    // What a copy of a block is, as a handle: an instance of a component when
    // that is what the block makes, and otherwise an Item.
    static Type copy_handle_type(const Element& blk)
    {
        const Element* root = blk.children.empty() ? nullptr : blk.children[0].get();
        if (root && root->instance_of)
            return handle_type(root->instance_of->name, root->instance_of);
        return handle_type("Item", nullptr);
    }

    // A binding: something recording reads that is not a function's body.''')
s.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''        case Ref::Handle:
        {
            const std::string h = ex(*e.a[0], k.plain());''', r'''        case Ref::Handle:
        {
            // A Loader's item: the copy of whichever of its blocks has one.
            if (e.ref_what == 'l')
            {
                const std::string t = cxx_type(e.type);
                std::string       s = "[&]() -> " + t + " {";
                for (const ElementPtr& ch : e.ref_elem->children)
                    if (ch->repeat && ch->loader_choice && !ch->children.empty())
                    {
                        const std::string v = k.scope(ch->owning_repeat) + rep_vec(*ch);
                        s += " if (!" + v + ".empty()) return " + t + "(" + copy_handle(*ch, v + "[0]") + ");";
                    }
                return s + " return " + t + "(); }()";
            }
            const std::string h = ex(*e.a[0], k.plain());''')
e.rep(r'''    static const Handler* block_handler_of(const Element& rep, bool added)
    {''', r'''    // A handle to one copy of a block, `ptr`: the component instance it makes,
    // or the copy itself.
    static std::string copy_handle(const Element& blk, const std::string& ptr)
    {
        const Element* root = blk.children.empty() ? nullptr : blk.children[0].get();
        if (root && root->instance_of)
            return ptr + "->" + root->var + ".dil_handle_()";
        return ptr + "->dil_handle_()";
    }

    static const Handler* block_handler_of(const Element& rep, bool added)
    {''')
e.rep(r'''                const std::string v = rep_vec(*rep) + (added ? "added_" : "removed_");
                o << "    if (!" << v << ".empty())\n    {\n"
                     "        const std::vector<int> due_ = std::move(" << v << ");\n"
                     "        " << v << ".clear();\n"
                     "        for (int at_ : due_)\n"
                     "            h" << h->index << "_(this, at_);\n"
                     "        ran_ = true;\n    }\n";''', r'''                const std::string v = rep_vec(*rep) + (added ? "added_" : "removed_");
                std::string item;
                if (h->signal_of && h->signal_of->params.size() > 1)
                {
                    // What was added, if it is still there.
                    const std::string t = cxx_type(h->signal_of->params[1].type);
                    item = ", (size_t)at_ < " + rep_vec(*rep) + ".size() ? " + t + "(" +
                           copy_handle(*rep, rep_vec(*rep) + "[(size_t)at_]") + ") : " + t + "()";
                }
                o << "    if (!" << v << ".empty())\n    {\n"
                     "        const std::vector<int> due_ = std::move(" << v << ");\n"
                     "        " << v << ".clear();\n"
                     "        for (int at_ : due_)\n"
                     "            h" << h->index << "_(this, at_" << item << ");\n"
                     "        ran_ = true;\n    }\n";''')
e.save()

import os
case = os.path.join('tests', 'runtime-models-views', 'cases', 'err_loader_item.dil')
with open(case, 'w', encoding='utf-8', newline='\n') as f:
    f.write(r'''// expect: a Loader's item is a handle, which a binding cannot follow
Screen : VerticalLayout {
    Component { id: c; Text { } }
    Loader { id: l; sourceComponent: c }
    Text { text: "{l.item.width}" }
}
''')
with open(os.path.join('tests', 'runtime-models-views', 'cases', 'ok_items_as_handles.dil'), 'w', encoding='utf-8', newline='\n') as f:
    f.write(r'''// expect: ok
// v9 stage 3: a Loader's item, typed when every choice is one component, and
// what onItemAdded and onObjectAdded hand over, as handles.
Card : Rectangle {
    property string title: "c"
    function poke() { title = "poked" }
    width: 10; height: 10
}

Screen : VerticalLayout {
    property bool   wide: false
    property string seen
    property Card   loaded
    property Item   other

    Component { id: small; Card { title: "small" } }
    Component { id: big; Card { title: "big" } }
    Component { id: plain; Text { text: "p" } }

    Loader {
        id: cards
        sourceComponent: wide ? big : small
        onLoaded: {
            loaded = cards.item
            cards.item.poke()
            seen = cards.item.title
        }
    }
    Loader {
        id: mixed
        sourceComponent: wide ? plain : small
        onLoaded: other = mixed.item
    }

    Repeater {
        model: 3
        delegate: Card { title: "r" }
        onItemAdded: {
            item.title = "added {index}"
            seen = item.title
        }
        onItemRemoved: seen = "removed {index}"
    }
    Row {
        Repeater {
            model: 2
            delegate: Text { text: "t" }
            onItemAdded: other = item
        }
    }
    Instantiator {
        model: 2
        delegate: Card { }
        onObjectAdded: object.poke()
    }
}
''')
print('ok')

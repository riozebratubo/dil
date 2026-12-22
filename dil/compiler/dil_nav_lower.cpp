// dilc - `Navigator { routes: Nav ... }`, lowered before sema.
//
// The element a component writes stays, as the generic Navigator control
// (controls/nav/navigator.dil: it hears the stacks and keeps the back stack
// true). What is particular to the app is generated beside it, as .dil text
// parsed by the ordinary parser and spliced into the component:
//
//   * a Connections on the table's global, one handler per route signal;
//   * per route, a native function: write the arguments into the page, push
//     the held page (or pop back to it), or create one into the stack's box;
//   * placeOf's answer turned into a stack number, the stack moves by number,
//     the setup (stacks, persist, how `current` reaches the global) and the
//     replay of what was persisted.
//
// Everything checkable about a route against the app's components is checked
// here, where the pages and the stacks are in sight.
#include "dil_nav.h"

#include <cstdlib>
#include <functional>
#include <iostream>
#include <set>
#include <sstream>

#include "dil_parser.h"

namespace dilc {

namespace {

struct Held
{
    Element* page = nullptr;
    int      k    = -1;   // the managed stack it is written in
};

void walk(Element& e, const std::function<void(Element&)>& f)
{
    f(e);
    for (ElementPtr& c : e.children)
        if (c)
            walk(*c, f);
}

Element* find_id(Element& root, const std::string& id)
{
    Element* hit = nullptr;
    walk(root, [&](Element& e) {
        if (!hit && e.has_id(id))
            hit = &e;
    });
    return hit;
}

// The element `e` sits in, searched from `root`.
Element* parent_of(Element& root, const Element* e, size_t& index)
{
    Element* hit = nullptr;
    walk(root, [&](Element& p) {
        for (size_t i = 0; !hit && i < p.children.size(); ++i)
            if (p.children[i].get() == e)
            {
                hit   = &p;
                index = i;
            }
    });
    return hit;
}

const Component* find_component(const File& f, const std::string& name)
{
    for (const Component& c : f.components)
        if (c.name == name)
            return &c;
    return nullptr;
}

// Whether component `kind` is built on `base`, at any distance.
bool derives(const File& f, const std::string& kind, const std::string& base)
{
    const Component* c = find_component(f, kind);
    if (!c)
        return false;
    if (c->base == base)
        return true;
    for (const std::string& a : c->ancestors)
        if (a == base)
            return true;
    return false;
}

const FuncDecl* find_func(const Component& c, const std::string& name)
{
    for (const FuncDecl& f : c.funcs)
        if (f.name == name)
            return &f;
    return nullptr;
}

const PropDecl* find_prop(const Component& c, const std::string& name)
{
    for (const PropDecl& p : c.props)
        if (p.name == name && !p.hidden)
            return &p;
    return nullptr;
}

// The ids every `return x` in placeOf names, in order; false when one returns
// something else.
bool returned_ids(const Block& b, std::vector<std::string>& out, Loc& bad)
{
    for (const StmtPtr& s : b)
    {
        if (!s)
            continue;
        if (s->kind == StmtKind::Return)
        {
            if (!s->value || s->value->kind != ExprKind::Ident)
            {
                bad = s->loc;
                return false;
            }
            bool seen = false;
            for (const std::string& n : out)
                seen = seen || n == s->value->text;
            if (!seen)
                out.push_back(s->value->text);
        }
        if (!returned_ids(s->body, out, bad) || !returned_ids(s->else_body, out, bad))
            return false;
    }
    return true;
}

// DILC_NAV_DUMP=1 prints the generated text, for whoever is changing it.
bool nav_dump()
{
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* v = std::getenv("DILC_NAV_DUMP");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    return v && *v && *v != '0';
}

std::string cxx_quote(const std::string& s)
{
    std::string o = "\"";
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            o += '\\';
        o += c;
    }
    return o + "\"";
}

struct Lowering
{
    File&             file;
    const NavCatalog& cat;
    Diags&            d;
    std::vector<std::string>& notes;

    bool one(Component& comp, Element& nav)
    {
        // routes: Nav -- the table, read here and taken out: the control has
        // no such property.
        const NavFile* table = nullptr;
        for (size_t i = 0; i < nav.props.size(); ++i)
        {
            Assignment& a = nav.props[i];
            if (a.name != "routes")
                continue;
            if (!a.value || a.value->kind != ExprKind::Ident)
            {
                d.error(a.loc, "a Navigator's `routes:` names the table a .nav declares, as in "
                               "`routes: Nav`");
                return false;
            }
            table = cat.find(a.value->text);
            if (!table)
            {
                std::string known;
                for (const auto& f : cat.files)
                    known += (known.empty() ? "" : ", ") + f->name;
                d.error(a.loc, "no .nav declares `routes " + a.value->text + "`" +
                               (known.empty() ? std::string("; the app lists none (dil_app ROUTES)")
                                              : "; the app's tables are " + known));
                return false;
            }
            nav.props.erase(nav.props.begin() + (long)i);
            break;
        }
        if (!table)
        {
            d.error(nav.loc, "a Navigator says which routes it serves: `routes: Nav`, the name a "
                             ".nav's `routes` line gives");
            return false;
        }
        // (Two Navigators for one table in one component cannot happen: a
        // component holds one Navigator, nav_lower() says so.)

        // stack:, persist: and reload:
        std::string stack_id;
        bool        persist = false;
        bool        reload  = false;
        for (const Assignment& a : nav.props)
        {
            if (a.name == "stack")
            {
                if (!a.value || a.value->kind != ExprKind::Ident)
                {
                    d.error(a.loc, "a Navigator's `stack:` is a StackView's id");
                    return false;
                }
                stack_id = a.value->text;
            }
            else if (a.name == "persist")
            {
                if (!a.value || a.value->kind != ExprKind::BoolLit)
                {
                    d.error(a.loc, "a Navigator's `persist:` is true or false as written: whether "
                                   "the back stack is kept is decided when the app is built");
                    return false;
                }
                persist = a.value->bval;
            }
            else if (a.name == "reload")
            {
                if (!a.value || a.value->kind != ExprKind::BoolLit)
                {
                    d.error(a.loc, "a Navigator's `reload:` is true or false as written: what "
                                   "reopening a page does is decided when the app is built");
                    return false;
                }
                reload = a.value->bval;
            }
        }
        if (stack_id.empty())
        {
            d.error(nav.loc, "a Navigator names the stack its routes go on: `stack: <StackView id>`");
            return false;
        }

        // The managed stacks: `stack:` first, then each placeOf returns.
        std::vector<std::string> stacks{ stack_id };
        const FuncDecl* place = nullptr;
        for (const FuncDecl& fn : nav.local_func_decls)
            if (fn.name == "placeOf")
                place = &fn;
        if (place)
        {
            if (place->params.size() != 1)
            {
                d.error(place->loc, "placeOf takes the route: `function placeOf(route: " +
                                        table->name + ".Route) -> element`");
                return false;
            }
            Loc bad;
            if (!returned_ids(place->body.stmts, stacks, bad))
            {
                d.error(bad, "placeOf returns one of the stacks by its id, as in `return "
                             "landscapeStack`: those are the stacks the Navigator manages");
                return false;
            }
        }
        std::vector<Element*> stack_elems;
        for (const std::string& s : stacks)
        {
            Element* e = find_id(*comp.root, s);
            if (!e)
            {
                d.error(nav.loc, "the Navigator's stack '" + s + "' is no element of " + comp.name);
                return false;
            }
            if (e->kind != "StackView")
            {
                d.error(e->loc, "'" + s + "' is a " + e->kind + "; a Navigator's routes go on a "
                                "StackView");
                return false;
            }
            stack_elems.push_back(e);
        }

        if (nav.id.empty())
        {
            nav.id      = "dilnavNavigator";
            nav.made_id = true;
        }

        // Each route: held (written inside a managed stack) or created.
        std::vector<Held> held(table->routes.size());
        std::vector<char> creatable(table->routes.size(), 1);
        std::vector<char> routed(table->routes.size(), 0);
        bool ok = true;
        for (size_t ri = 0; ri < table->routes.size(); ++ri)
        {
            const NavRoute&  r = table->routes[ri];
            const Component* t = find_component(file, r.target);
            if (!t)
            {
                d.error(nav.loc, table->source + ":" + std::to_string(r.target_loc.line) + ": route '" +
                                     r.name + "' shows " + r.target + ", which is not a component " +
                                     comp.name + " can see; import the file that declares it");
                ok = false;
                continue;
            }
            for (size_t k = 0; k < stack_elems.size(); ++k)
                for (ElementPtr& ch : stack_elems[k]->children)
                    if (ch && ch->kind == r.target)
                    {
                        if (held[ri].page && held[ri].page != ch.get())
                        {
                            d.error(ch->loc, "two " + r.target + " pages are written in the "
                                             "Navigator's stacks; route '" + r.name +
                                             "' would not know which one it opens");
                            ok = false;
                        }
                        held[ri].page = ch.get();
                        held[ri].k    = (int)k;
                    }
            // None of exactly that kind: a page DERIVED from the target holds
            // the route (`MyBook : BookPage { }` written in the stack for
            // `-> BookPage`; dilc review 2026-10-19, user decision) -- unless
            // another route shows that kind exactly and holds it itself.
            if (!held[ri].page)
                for (size_t k = 0; k < stack_elems.size(); ++k)
                    for (ElementPtr& ch : stack_elems[k]->children)
                    {
                        if (!ch || ch->kind == r.target || !derives(file, ch->kind, r.target))
                            continue;
                        bool exact_elsewhere = false;
                        for (const NavRoute& other : table->routes)
                            exact_elsewhere = exact_elsewhere || (!other.popup && other.target == ch->kind);
                        if (exact_elsewhere)
                            continue;
                        if (held[ri].page && held[ri].page != ch.get())
                        {
                            d.error(ch->loc, "two pages derived from " + r.target + " are written "
                                             "in the Navigator's stacks (" + held[ri].page->kind + " and " +
                                             ch->kind + "); route '" + r.name +
                                             "' would not know which one it opens");
                            ok = false;
                        }
                        held[ri].page = ch.get();
                        held[ri].k    = (int)k;
                    }
            // `-> X popup`: a Popup, Dialog, Drawer or Menu,
            // made over whatever page is up.
            if (r.popup)
            {
                bool popupish = false;
                for (const char* k : { "Popup", "Dialog", "Drawer", "Menu" })
                {
                    popupish = popupish || t->base == k;
                    for (const std::string& a : t->ancestors)
                        popupish = popupish || a == k;
                }
                if (!popupish)
                {
                    d.error(nav.loc, table->source + ":" + std::to_string(r.target_loc.line) + ": route '" +
                                         r.name + "' opens " + r.target + " as a popup, and it is a " +
                                         t->base + "; a popup route shows a Popup, a Dialog, a Drawer or a "
                                         "Menu");
                    ok = false;
                }
                if (held[ri].page)
                {
                    d.error(held[ri].page->loc, "route '" + r.name + "' is a popup, made when it is opened; "
                                                "its " + r.target + " is not written in a stack");
                    ok = false;
                }
            }
            // `function routed()`: called each time the route is served.
            if (const FuncDecl* fn = find_func(*t, "routed"))
            {
                if (!fn->params.empty())
                {
                    d.error(fn->loc, r.target + "'s routed() is called by the Navigator with nothing; "
                                     "the route's arguments are its properties by then");
                    ok = false;
                }
                routed[ri] = 1;
            }
            for (const NavParam& p : r.params)
            {
                const PropDecl* pd = find_prop(*t, p.name);
                const std::string where = table->source + ":" + std::to_string(p.loc.line) + ": ";
                if (!pd)
                {
                    d.error(nav.loc, where + "route '" + r.name + "' passes '" + p.name + "', but " +
                                         r.target + " has no property of that name; a route's "
                                         "parameters are written into the page's properties");
                    ok = false;
                    continue;
                }
                const bool named = p.type.kind == TypeKind::Named || pd->type.kind == TypeKind::Named;
                if (named ? pd->type.name != p.type.name : pd->type != p.type)
                {
                    d.error(nav.loc, where + "route '" + r.name + "' passes '" + p.name + "' as " +
                                         nav_dil_type(p.type) + ", but " + r.target + "." + p.name +
                                         " is " + type_name(pd->type));
                    ok = false;
                }
                if (pd->readonly)
                {
                    d.error(nav.loc, where + r.target + "." + p.name + " is readonly; a route "
                                         "writes its parameters into the page");
                    ok = false;
                }
            }
            for (const PropDecl& pd : t->props)
            {
                if (!pd.required)
                    continue;
                bool covered = false;
                for (const NavParam& p : r.params)
                    covered = covered || p.name == pd.name;
                if (covered)
                    continue;
                creatable[ri] = 0;
                if (!held[ri].page)
                {
                    d.error(nav.loc, table->source + ":" + std::to_string(r.loc.line) + ": route '" +
                                         r.name + "' creates its " + r.target + ", whose required "
                                         "property '" + pd.name + "' no parameter of the route gives");
                    ok = false;
                }
            }
            if (held[ri].page && held[ri].page->id.empty())
            {
                held[ri].page->id      = "dilnavPage_" + r.name;
                held[ri].page->made_id = true;
            }
        }
        if (!ok)
            return false;

        for (size_t ri = 0; ri < table->routes.size(); ++ri)
        {
            const NavRoute& r = table->routes[ri];
            if (r.popup)
                notes.push_back("route " + r.name + " -> " + r.target + ": a popup over the top page" +
                                (r.over.empty() ? std::string() : ", opened over " + r.over + " by a link"));
            else if (held[ri].page)
            {
                // A held page that is its stack's first never leaves it, so
                // `reload` has nothing to do there (RN-17).
                const Element* stack_el = stack_elems[(size_t)held[ri].k];
                bool first = false;
                for (const ElementPtr& ch : stack_el->children)
                    if (ch)
                    {
                        first = ch.get() == held[ri].page;
                        break;
                    }
                const bool reloads = r.reload > 0 || (r.reload < 0 && reload);
                notes.push_back("route " + r.name + " -> " + r.target + ": held by " +
                                held[ri].page->id + (held[ri].page->made_id ? " (unnamed)" : "") +
                                (held[ri].page->kind != r.target ? " (a " + held[ri].page->kind + ")"
                                                                 : std::string()) +
                                (reloads ? (first ? ", the first page of its stack, so never "
                                                    "reloaded (it never leaves)"
                                                  : ", reloaded when up")
                                         : "") +
                                (creatable[ri] ? "" : "; " + table->name + "." + r.name +
                                                        ".push() opens it too, since a new one would "
                                                        "lack a required property"));
            }
            else
                notes.push_back("route " + r.name + " -> " + r.target + ": created on demand" +
                                (r.reload >= 0 ? std::string(", so its `") +
                                                     (r.reload ? "reload" : "keep") +
                                                     "` does nothing: no page is held to reload "
                                                     "or keep"
                                               : std::string()));
        }

        return splice(comp, nav, *table, stacks, held, creatable, routed, persist, reload, place != nullptr);
    }

    // The generated text, parsed and moved into the component.
    bool splice(Component& comp, Element& nav, const NavFile& t, const std::vector<std::string>& stacks,
                const std::vector<Held>& held, const std::vector<char>& creatable,
                const std::vector<char>& routed, bool persist, bool reload, bool place)
    {
        const std::string& G   = t.name;
        const std::string  E   = t.enum_name();
        const std::string& N   = nav.id;
        const size_t       n_s = stacks.size();

        std::ostringstream o;
        o << "DilnavGen : Item {\n"
             "    Connections {\n"
             "        target: " << G << "\n";
        for (const NavRoute& r : t.routes)
        {
            o << "        onDilnav_" << r.name << ": { dilnav_go_" << r.name << "(";
            for (size_t i = 0; i < r.params.size(); ++i)
                o << "a" << i << ", ";
            o << "mode, target) }\n";
        }
        o << "        onDilnav_back: { dilnav_back() }\n"
             "    }\n"
             "    Item { Component.onCompleted: { dilnav_setup() } }\n";

        if (place)
        {
            o << "    function dilnav_where(route: " << E << ") -> int {\n"
                 "        let s: element = " << N << ".placeOf(route)\n";
            for (size_t k = 1; k < n_s; ++k)
                o << "        if s == " << stacks[k] << " { return " << k << " }\n";
            o << "        return 0\n"
                 "    }\n";
        }

        // The stacks' moves, by number: 0 push, 1 push without the slide,
        // 2 pop back to `index`, 3 the same without the slide, 4 that without
        // telling the new top it came up (a reload's), 5 tell it after all
        // when no push followed on this stack.
        o << "    function dilnav_op(k: int, op: int, page: element, index: int) native {\n"
             "        switch (k)\n        {\n";
        for (size_t k = 0; k < n_s; ++k)
        {
            const std::string& s = stacks[k];
            o << "        case " << k << ":\n"
                 "            if (op == 0) " << s << ".fn_push(c, page);\n"
                 "            else if (op == 1) " << s << ".fn_pushImmediate(c, page);\n"
                 "            else if (op == 2) " << s << ".fn_popToIndex(c, index);\n"
                 "            else if (op == 4) { if (dil::stack_pop_to_quiet(&" << s << ", index)) " << s
              << ".fn_settled(c); }\n"
                 "            else if (op == 5) dil::stack_quiet_end(&" << s << ");\n"
                 "            else if (dil::stack_pop_to(&" << s << ", index)) " << s << ".fn_settled(c);\n"
                 "            break;\n";
        }
        o << "        default:\n            break;\n        }\n    }\n";

        o << "    function dilnav_setup() native {\n"
             "        void* const stacks_[] = { ";
        for (size_t k = 0; k < n_s; ++k)
            o << (k ? ", " : "") << "&" << stacks[k];
        o << " };\n"
             "        dil::navigator_place(&" << N << ", &" << N << ".root());\n"
             "        if (!dil::navigator_setup(&" << N << ", " << cxx_quote(G) << ", stacks_, " << n_s
          << ", " << (persist ? "true" : "false") << ", +[](int cur_, int dep_) {\n"
             "                " << G << "::set_current((" << E << ")cur_);\n"
             "                " << G << "::set_depth(dep_);\n"
             "            }))\n"
             "            return;\n";
        if (persist)
            o << "        // What was up when the app was last here, opened again without the slide.\n"
                 "        std::vector<std::string> lines_;\n"
                 "        dil::nav_split(dil::navigator_saved(&" << N << "), '\\n', lines_);\n"
                 "        for (const std::string& l_ : lines_)\n"
                 "            if (!l_.empty())\n"
                 "                " << G << "::fn_dilnav_replay(l_);\n";
        o << "    }\n";

        o << "    function dilnav_back() native {\n"
             "        dil::navigator_back(&" << N << ", c);\n"
             "    }\n";

        for (size_t ri = 0; ri < t.routes.size(); ++ri)
        {
            const NavRoute& r = t.routes[ri];
            o << "    function dilnav_go_" << r.name << "(";
            for (size_t i = 0; i < r.params.size(); ++i)
                o << "a" << i << ": " << nav_dil_type(r.params[i].type) << ", ";
            o << "mode: int, target: int) native {\n";
            o << "        // " << r.name << " -> " << r.target
              << (held[ri].page ? ", held by " + held[ri].page->id : std::string(", created on demand"))
              << "\n";
            // Which stack: placeOf's answer, asked once a held page has its
            // arguments, so it may read them.
            const std::string where =
                place ? "        const int w_ = dil::nav_where(self, c, " + E + "::" + r.name + ", 0);\n"
                        "        const int k_ = w_ >= 0 && w_ < " + std::to_string(n_s) + " ? w_ : 0;\n"
                      : std::string("        const int k_ = 0;\n");
            o << "        self.fn_dilnav_setup(c);\n"
                 "        // Another window's Navigator serves it.\n"
                 "        if (!dil::navigator_serves(&" << N << ", target))\n"
                 "            return;\n";
            // A route served before its stacks are built -- the link that
            // started the app, delivered in the first frame -- is held and
            // asked again at the next frame's start. The held call carries
            // its own frame count: two pending routes, or two windows'
            // Navigators, never share one the way a function-local static
            // made them, and a fresh call starts at zero. A stack that never
            // builds (behind a container that never shows) must not keep the
            // frame loop awake forever, so after a few seconds' worth of
            // frames the hold says so and gives up (dilc review pass 2,
            // 2026-10-18).
            o << "        {\n"
                 "            void* const all_[] = { ";
            for (size_t k = 0; k < n_s; ++k)
                o << (k ? ", " : "") << "&" << stacks[k];
            o << " };\n"
                 "            bool built_ = true;\n"
                 "            for (void* s_ : all_)\n"
                 "                built_ = built_ && dil::stack_for(s_).box != nullptr;\n"
                 "            if (!built_)\n"
                 "            {\n"
                 "                struct Held_\n"
                 "                {\n"
                 "                    ";
            for (size_t i = 0; i < r.params.size(); ++i)
                o << nav_cxx_value(r.params[i].type) << " a" << i << "; ";
            o << "int mode; int target; void* all[" << n_s << "]; int tries;\n"
                 "                    static void retry_(void* v_)\n"
                 "                    {\n"
                 "                        Held_* h_ = static_cast<Held_*>(v_);\n"
                 "                        bool built_ = true;\n"
                 "                        for (void* s_ : h_->all)\n"
                 "                            built_ = built_ && dil::stack_for(s_).box != nullptr;\n"
                 "                        if (!built_ && ++h_->tries <= 600)\n"
                 "                        {\n"
                 "                            dil::defer_to_frame(&Held_::retry_, h_);\n"
                 "                            return;\n"
                 "                        }\n"
                 "                        if (!built_)\n"
                 "                            dil::log_warning(\"dil\", \"" << G << "." << r.name
              << ": dropped after 600 frames; a managed stack never built\");\n"
                 "                        else\n"
                 "                            " << G << "::dilnav_" << r.name << "(";
            for (size_t i = 0; i < r.params.size(); ++i)
                o << "h_->a" << i << ", ";
            o << "h_->mode, h_->target);\n"
                 "                        delete h_;\n"
                 "                    }\n"
                 "                };\n"
                 "                dil::defer_to_frame(&Held_::retry_, new Held_{ ";
            for (size_t i = 0; i < r.params.size(); ++i)
                o << "a" << i << ", ";
            o << "mode, target, { ";
            for (size_t k = 0; k < n_s; ++k)
                o << (k ? ", " : "") << "&" << stacks[k];
            o << " }, 0 });\n"
                 "                return;\n"
                 "            }\n"
                 "        }\n"
                 "        std::string line_;\n";
            if (persist && !r.popup)
            {
                o << "        line_ = " << cxx_quote(r.name) << ";\n";
                for (size_t i = 0; i < r.params.size(); ++i)
                    o << "        line_ += '\\t';\n"
                         "        line_ += dil::nav_text(a" << i << ");\n";
            }
            auto writes = [&](const std::string& to, const char* pad = "            ") {
                std::string s;
                for (size_t i = 0; i < r.params.size(); ++i)
                    s += pad + to + "set_" + r.params[i].name + "(a" + std::to_string(i) + ");\n";
                if (routed[ri])
                {
                    // what `to` names, as an object: "page." or "p_->"
                    const std::string obj = to.size() > 2 && to.compare(to.size() - 2, 2, "->") == 0
                                                ? "*" + to.substr(0, to.size() - 2)
                                                : to.substr(0, to.size() - 1);
                    s += pad + std::string("dil::nav_routed(") + obj + ", c, 0);\n";
                }
                return s;
            };
            if (r.popup)
            {
                // Over whatever page is up: made into the first stack's box (a
                // popup draws in the overlay wherever it is written), opened,
                // and its entry gone with it when it closes.
                o << "        {\n"
                     "            void* const stacks_[] = { ";
                for (size_t k = 0; k < n_s; ++k)
                    o << (k ? ", " : "") << "&" << stacks[k];
                o << " };\n"
                     "            dil::Item* const box_ = dil::stack_for(stacks_[0]).box;\n"
                     "            if (!box_)\n"
                     "                return;\n"
                     "            dil::Handle<" << r.target << "> h_ = dil::nav_create<" << r.target
                  << ">(self, *box_, &c);\n"
                     "            " << r.target << "* const p_ = h_.get();\n"
                     "            if (!p_)\n"
                     "                return;\n"
                  << writes("p_->") <<
                     "            p_->dil_set_on_closed_(+[](void* n_) { dil::navigator_popup_closed(n_); }, &" << N
                  << ");\n"
                     "            dil::nav_popup_open(*p_, c, 0);\n"
                     "            dil::navigator_opened_popup(&" << N << ", " << r.value
                  << ", &p_->root(), &dil::popup_for(p_), h_.ref);\n"
                     "        }\n"
                     "    }\n";
                continue;
            }
            if (held[ri].page)
            {
                const std::string& h = held[ri].page->id;
                // mode 1 is `.push()` and 3 its persisted copy replayed: a
                // fresh page, unless none can be made.
                o << "        if (mode != 1 && mode != 3" << (creatable[ri] ? "" : " || true") << ")\n"
                     "        {\n"
                     "            dil::Item* const page_ = &" << h << ".root();\n"
                     "            int on_ = 0, at_ = 0;\n"
                     "            if (dil::navigator_find(&" << N << ", page_, on_, at_))\n"
                     "            {\n";
                // `reload`: off its stack at once, with what was above it,
                // then the arguments, then on again with the slide -- unless
                // it is the stack's first page, which never leaves, or a
                // replay, which slides nothing. The page beneath is not told
                // it came up and went down again (op 4 / 5; dilc review
                // 2026-10-19 RN-16, user decision).
                if (r.reload > 0 || (r.reload < 0 && reload))
                    o << "                if (mode < 2 && at_ > 0)\n"
                         "                {\n"
                         "                    self.fn_dilnav_op(c, on_, 4, page_, at_ - 1);\n"
                      << writes(h + ".", "                    ")
                      << "        " << where <<
                         "                    self.fn_dilnav_op(c, k_, 0, page_, 0);\n"
                         "                    self.fn_dilnav_op(c, on_, 5, page_, 0);\n"
                         "                    dil::navigator_opened(&" << N << ", " << r.value
                      << ", page_, k_, dil::HandleRef{}, line_);\n"
                         "                    return;\n"
                         "                }\n";
                o << writes(h + ".", "                ") <<
                     "                self.fn_dilnav_op(c, on_, mode >= 2 ? 3 : 2, page_, at_);\n"
                     "                dil::navigator_opened(&" << N << ", " << r.value
                  << ", page_, on_, dil::HandleRef{}, line_);\n"
                     "                return;\n"
                     "            }\n"
                  << writes(h + ".")
                  << "    " << where <<
                     "            self.fn_dilnav_op(c, k_, mode >= 2 ? 1 : 0, page_, 0);\n"
                     "            dil::navigator_opened(&" << N << ", " << r.value
                  << ", page_, k_, dil::HandleRef{}, line_);\n"
                     "            return;\n"
                     "        }\n";
            }
            if (creatable[ri])
            {
                o << "        {\n"
                  << "    " << where <<
                     "            void* const stacks_[] = { ";
                for (size_t k = 0; k < n_s; ++k)
                    o << (k ? ", " : "") << "&" << stacks[k];
                o << " };\n"
                     "            dil::Item* const box_ = dil::stack_for(stacks_[k_]).box;\n"
                     "            if (!box_)\n"
                     "                return;   // the stack is not built yet\n"
                     "            dil::Handle<" << r.target << "> h_ = dil::nav_create<" << r.target
                  << ">(self, *box_, &c);\n"
                     "            " << r.target << "* const p_ = h_.get();\n"
                     "            if (!p_)\n"
                     "                return;\n"
                  << writes("p_->");
                // A fresh copy of a held page is persisted as `name+`, so a
                // replay makes a fresh copy again instead of finding the held
                // page (dilc review 2026-10-19 RN-19).
                if (held[ri].page && persist)
                    o << "            if (!line_.empty())\n"
                         "                line_.insert(" << r.name.size() << ", 1, '+');\n";
                o << "            self.fn_dilnav_op(c, k_, mode >= 2 ? 1 : 0, &p_->root(), 0);\n"
                     "            dil::navigator_opened(&" << N << ", " << r.value
                  << ", &p_->root(), k_, h_.ref, line_);\n"
                     "        }\n";
            }
            o << "    }\n";
        }
        o << "}\n";

        const std::string text = o.str();
        Diags                    gd(t.source + " (generated for " + comp.name + ")");
        const std::vector<Token> toks = lex(text, gd);
        File                     gen  = parse(toks, gd);
        if (gd.failed() || gen.components.size() != 1 || !gen.components[0].root)
        {
            for (const Diag& it : gd.items())
                d.error(nav.loc, "internal: the Navigator's generated code: line " +
                                     std::to_string(it.loc.line) + ": " + it.msg);
            if (nav_dump())
                std::cerr << text;
            return false;
        }
        if (nav_dump())
            std::cerr << text;

        Component& g = gen.components[0];

        // Where the Navigator is written, its siblings get the Connections;
        // the element itself gets the setup handler.
        size_t   at     = 0;
        Element* parent = parent_of(*comp.root, &nav, at);
        Element* holder = parent ? parent : comp.root.get();
        for (ElementPtr& ch : g.root->children)
        {
            if (!ch)
                continue;
            if (ch->kind == "Item")
            {
                for (Handler& h : ch->handlers)
                {
                    h.loc = nav.loc;
                    nav.handlers.push_back(std::move(h));
                }
                continue;
            }
            ch->loc = nav.loc;
            holder->children.push_back(std::move(ch));
        }
        for (FuncDecl& fn : g.funcs)
        {
            fn.loc         = nav.loc;
            fn.native_line = nav.loc.line > 0 ? nav.loc.line : 1;
            comp.funcs.push_back(std::move(fn));
        }

        // What the generated bodies call, in this file's .cpp.
        const std::string inc = "#include \"dil/runtime/dil_navigator.h\"\n"
                                "#include \"dil/runtime/dil_nav.h\"\n"
                                "#include \"dil/runtime/dil_popup.h\"\n"
                                "#include \"dil/runtime/dil_log.h\"\n";
        if (file.native.find(inc) == std::string::npos)
        {
            file.natives.push_back(NativeBlock{ nav.loc.line > 0 ? nav.loc.line : 1, inc });
            file.native += inc;
        }
        return true;
    }
};

} // namespace

bool nav_lower(File& file, const NavCatalog& cat, Diags& d, std::vector<std::string>* out_notes)
{
    std::vector<std::string> notes;
    Lowering                 L{ file, cat, d, notes };
    bool                     ok = true;
    for (Component& c : file.components)
    {
        if (!c.root)
            continue;
        // Imported, it was lowered where it is written; here only `routes:`
        // goes, which the control has no property for.
        if (c.imported)
        {
            walk(*c.root, [&](Element& e) {
                if (e.kind != "Navigator")
                    return;
                for (size_t i = 0; i < e.props.size(); ++i)
                    if (e.props[i].name == "routes")
                    {
                        e.props.erase(e.props.begin() + (long)i);
                        break;
                    }
            });
            continue;
        }
        std::vector<Element*> navs;
        walk(*c.root, [&](Element& e) {
            if (e.kind == "Navigator")
                navs.push_back(&e);
        });
        // One per component: the lowering splices fixed names (dilnav_op,
        // dilnav_setup, ...) into the component, and a second Navigator --
        // even for ANOTHER table -- collided with them in baffling
        // duplicate-function errors (dilc review 2026-10-18).
        if (navs.size() > 1)
        {
            d.error(navs[1]->loc, "a component holds one Navigator (one per app); "
                                  "give each its own component");
            ok = false;
        }
        else
        {
            for (Element* e : navs)
                ok = L.one(c, *e) && ok;
        }
    }
    // What each route does, for whoever asks (`--nav-notes`, or the
    // DILC_NAV_NOTES variable): printed on every compile it was noise in every
    // build log (dilc review 2026-10-19). The generated dilnav_go_<route>
    // says the same in its first comment.
    if (out_notes)
        out_notes->insert(out_notes->end(), notes.begin(), notes.end());
    return ok;
}

} // namespace dilc

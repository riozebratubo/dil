"""A page's `function routed()`, called by the Navigator after
it writes the arguments, every time the route is served (the user's answer
during an app's port)."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))


def patch(rel, pairs):
    p = os.path.join(root, rel)
    s = open(p, encoding='utf-8').read()
    for a, b in pairs:
        if b in s:
            continue
        assert s.count(a) == 1, (rel, a[:90])
        s = s.replace(a, b, 1)
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('patched', rel)


patch('dil/runtime/dil_navigator.h', [(
"""// For a suite: how many entries the Navigator holds, and each one's route.""",
"""// A page's `function routed()`, called after the route wrote its arguments:
// with the frame context when the generated function takes one, without when
// it does not -- which dilc decides after the Navigator's code is written.
template <class T>
auto nav_routed(T& page, const Ctx& c, int) -> decltype(page.fn_routed(c), void())
{
    page.fn_routed(c);
}
template <class T>
auto nav_routed(T& page, const Ctx&, long) -> decltype(page.fn_routed(), void())
{
    page.fn_routed();
}

// For a suite: how many entries the Navigator holds, and each one's route.""")])

patch('dil/compiler/dil_nav_lower.cpp', [
    ("""const PropDecl* find_prop(const Component& c, const std::string& name)""",
     """const FuncDecl* find_func(const Component& c, const std::string& name)
{
    for (const FuncDecl& f : c.funcs)
        if (f.name == name)
            return &f;
    return nullptr;
}

const PropDecl* find_prop(const Component& c, const std::string& name)"""),
    # remember which targets have routed()
    ("""        std::vector<Held> held(table->routes.size());
        std::vector<char> creatable(table->routes.size(), 1);""",
     """        std::vector<Held> held(table->routes.size());
        std::vector<char> creatable(table->routes.size(), 1);
        std::vector<char> routed(table->routes.size(), 0);"""),
    ("""            for (const NavParam& p : r.params)
            {
                const PropDecl* pd = find_prop(*t, p.name);""",
     """            // `function routed()`: called each time the route is served.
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
                const PropDecl* pd = find_prop(*t, p.name);"""),
    ("""        return splice(comp, nav, *table, stacks, held, creatable, persist, place != nullptr);""",
     """        return splice(comp, nav, *table, stacks, held, creatable, routed, persist, place != nullptr);"""),
    ("""    bool splice(Component& comp, Element& nav, const NavFile& t, const std::vector<std::string>& stacks,
                const std::vector<Held>& held, const std::vector<char>& creatable, bool persist,
                bool place)""",
     """    bool splice(Component& comp, Element& nav, const NavFile& t, const std::vector<std::string>& stacks,
                const std::vector<Held>& held, const std::vector<char>& creatable,
                const std::vector<char>& routed, bool persist, bool place)"""),
    ("""            auto writes = [&](const std::string& to) {
                std::string s;
                for (size_t i = 0; i < r.params.size(); ++i)
                    s += "            " + to + "set_" + r.params[i].name + "(a" + std::to_string(i) + ");\\n";
                return s;
            };""",
     """            auto writes = [&](const std::string& to) {
                std::string s;
                for (size_t i = 0; i < r.params.size(); ++i)
                    s += "            " + to + "set_" + r.params[i].name + "(a" + std::to_string(i) + ");\\n";
                if (routed[ri])
                {
                    // what `to` names, as an object: "page." or "p_->"
                    const std::string obj = to.size() > 2 && to.compare(to.size() - 2, 2, "->") == 0
                                                ? "*" + to.substr(0, to.size() - 2)
                                                : to.substr(0, to.size() - 1);
                    s += "            dil::nav_routed(" + obj + ", c, 0);\\n";
                }
                return s;
            };"""),
])

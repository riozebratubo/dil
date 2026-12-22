"""PlaceOf is asked after a held page's arguments are written
(and its routed() ran), so it may read them -- an app's profile text editor
opens in the list's pane or beside it by its useCase."""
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
"""// The stack placeOf chose, by the dispatch's number: the generated
// dilnav_where(), with the frame context or without, as dilc decided.
template <class S, class R>
auto nav_where(S& self, const Ctx& c, R route, int) -> decltype(self.fn_dilnav_where(c, route))
{
    return self.fn_dilnav_where(c, route);
}
template <class S, class R>
auto nav_where(S& self, const Ctx&, R route, long) -> decltype(self.fn_dilnav_where(route))
{
    return self.fn_dilnav_where(route);
}

// For a suite: how many entries the Navigator holds, and each one's route.""")])

patch('dil/compiler/dil_nav_lower.cpp', [
    ("""            o << "mode, " << (place ? "dilnav_where(" + E + "." + r.name + ")" : std::string("0"))
              << ") }\\n";""",
     """            o << "mode) }\\n";"""),
    ("""            o << "mode: int, k: int) native {\\n";""",
     """            o << "mode: int) native {\\n";"""),
    ("""            o << "        self.fn_dilnav_setup(c);\\n"
                 "        const int k_ = k >= 0 && k < " << n_s << " ? k : 0;\\n"
                 "        std::string line_;\\n";""",
     """            // Which stack: placeOf's answer, asked once a held page has its
            // arguments, so it may read them.
            const std::string where =
                place ? "        const int w_ = dil::nav_where(self, c, " + E + "::" + r.name + ", 0);\\n"
                        "        const int k_ = w_ >= 0 && w_ < " + std::to_string(n_s) + " ? w_ : 0;\\n"
                      : std::string("        const int k_ = 0;\\n");
            o << "        self.fn_dilnav_setup(c);\\n"
                 "        std::string line_;\\n";"""),
    ("""                     "                return;\\n"
                     "            }\\n"
                     "            self.fn_dilnav_op(c, k_, mode == 2 ? 1 : 0, page_, 0);\\n\"""",
     """                     "                return;\\n"
                     "            }\\n"
                  << "    " << where <<
                     "            self.fn_dilnav_op(c, k_, mode == 2 ? 1 : 0, page_, 0);\\n\""""),
    ("""                o << "        {\\n"
                     "            void* const stacks_[] = { ";""",
     """                o << "        {\\n"
                  << "    " << where <<
                     "            void* const stacks_[] = { ";"""),
])

# v2.5 front end: `ms`/`s` units, the AST for `animate` and `states [ ]`, the
# sema structures that carry them, and the parser.
import io

ROOT = '.'

def patch(path, pairs):
    p = ROOT + path
    s = io.open(p, encoding='utf-8').read()
    for i, (old, new) in enumerate(pairs):
        assert s.count(old) == 1, '%s: anchor %d found %d times' % (path, i, s.count(old))
        s = s.replace(old, new, 1)
    io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
    print('patched', path)

# ---- lexer ------------------------------------------------------------------
patch('dil/compiler/dil_lexer.cpp', [(
'''        else if (s_.compare(i_, 2, "dp") == 0 && (i_ + 2 >= s_.size() || !is_ident_char(s_[i_ + 2])))
        {
            t.unit = Unit::Dp;
            advance(); advance();
        }
        return t;''',
'''        else if (s_.compare(i_, 2, "dp") == 0 && (i_ + 2 >= s_.size() || !is_ident_char(s_[i_ + 2])))
        {
            t.unit = Unit::Dp;
            advance(); advance();
        }
        // A duration, which only an animation takes: 200ms, 0.3s.
        else if (s_.compare(i_, 2, "ms") == 0 && (i_ + 2 >= s_.size() || !is_ident_char(s_[i_ + 2])))
        {
            t.unit = Unit::Ms;
            advance(); advance();
        }
        else if (i_ < s_.size() && s_[i_] == 's' && (i_ + 1 >= s_.size() || !is_ident_char(s_[i_ + 1])))
        {
            t.unit = Unit::Sec;
            advance();
        }
        return t;''')])

# ---- AST --------------------------------------------------------------------
patch('dil/compiler/dil_ast.h', [
('''enum class Unit
{
    None,
    Dp,
    Px,
    Percent,
};''',
'''enum class Unit
{
    None,
    Dp,
    Px,
    Percent,
    Ms,    // a duration, 200ms: only an animation's `duration` takes one
    Sec,   // 0.3s
};'''),
('''    RepeatVar,  // the loop variable of a repeated block: ref_elem is the block
};''',
'''    RepeatVar,  // the loop variable of a repeated block: ref_elem is the block
    StateSet,   // the state a handler last assigned; only in the `state` sema builds
};'''),
('''    Path,       // part of a local or a property, as in p.a or xs[i]: local or prop, then path
};''',
'''    Path,       // part of a local or a property, as in p.a or xs[i]: local or prop, then path
    State,      // `state = muted`: the assigned state, which a `when` may still outrank
};'''),
('''    bool is_default = false;
''',
'''    bool is_default = false;

    // The `state` sema declares for a component with `states [ ]`: readonly,
    // typed as the enum of its state names, computed from every `when` and
    // from what a handler last assigned.
    bool is_state = false;
'''),
('''    std::string dir;       // the directory of the .dil it came from, for images
''',
'''    std::string dir;       // the directory of the .dil it came from, for images
    std::string state_enum;   // "MainScreenState", when it declares states
'''),
('''    bool                     has_later  = false;
''',
'''    bool                     has_later  = false;
    bool                     has_anim   = false;   // it, or something inside it, animates
'''),
('''struct Element
{
    Loc                     loc;''',
'''//-----------------------------------------------------------------------------
// Animation and states
//-----------------------------------------------------------------------------

enum class Easing { Linear, EaseIn, EaseOut, EaseInOut };

// One property named by an `animate`: `width`, `border.width`, `band.color`, or
// a component property. Which it is, sema decides.
struct AnimTarget
{
    Loc                      loc;
    std::vector<std::string> path;

    // Filled in by sema: an element's property, or a component's own.
    Element*        elem = nullptr;
    const PropSpec* spec = nullptr;
    PropDecl*       prop = nullptr;
    int             anim = -1;   // index into Info::anims
};

// `animate width, color { duration: 200ms; easing: ease-out }`
struct AnimateDecl
{
    Loc                     loc;
    std::vector<AnimTarget> targets;
    bool                    has_duration = false;
    double                  ms           = 0.0;
    Easing                  easing       = Easing::Linear;
};

// `band.width: 240` inside a state.
struct StateChange
{
    Loc                      loc;
    std::vector<std::string> path;
    ExprPtr                  value;

    // Filled in by sema.
    Element*        elem = nullptr;
    const PropSpec* spec = nullptr;
    int             ov   = -1;   // index into Info::overrides
};

// `open when root.expanded : { band.width: 240; in { animate ... } }`
struct StateDecl
{
    Loc                      loc;
    std::string              name;
    ExprPtr                  when;      // moved into `state`'s computation by sema
    bool                     has_when = false;
    std::vector<StateChange> changes;
    std::vector<AnimateDecl> in;        // entering this state
    std::vector<AnimateDecl> out;       // leaving it
    int                      value = 0; // in the state enum; `base` is 0
};

struct Element
{
    Loc                     loc;'''),
('''    char                    image_force = 0;   // `decode:` -- 'b'uild, 'l'oad, or 0
''',
'''    char                    image_force = 0;   // `decode:` -- 'b'uild, 'l'oad, or 0

    // `animate ... { }` written in this element's body, and `states [ ]`, which
    // only a component's root element may hold.
    std::vector<AnimateDecl> animates;
    std::vector<StateDecl>   states;
    bool                     has_states = false;
    Loc                      states_loc;
'''),
])

# ---- sema.h -----------------------------------------------------------------
patch('dil/compiler/dil_sema.h', [
('''    bool is_index  = false;   // a repeated block's loop variable, one per instance
''',
'''    bool is_index  = false;   // a repeated block's loop variable, one per instance
    bool is_state_set = false;   // the state a handler last assigned
    int  state_ov     = -1;      // a property states change: index into Info::overrides
'''),
('''struct Info
{''',
'''// One property something animates: an element's, or the component's own. It
// has its own `animate`, is named by a state's `in` or `out`, or both.
struct AnimInfo
{
    Element*           elem = nullptr;
    const PropSpec*    spec = nullptr;
    PropDecl*          prop = nullptr;
    const AnimateDecl* own  = nullptr;
    std::vector<std::pair<const StateDecl*, const AnimateDecl*>> ins;
    std::vector<std::pair<const StateDecl*, const AnimateDecl*>> outs;
    int                ov   = -1;   // the state override that writes it, if one does
    std::string        var;         // its C++ member
};

// Every value the states give one element property, and what it goes back to
// when none of them is active: the element's own binding, recomputed, or the
// value it had when the component was built.
struct StateOverride
{
    Element*        elem = nullptr;
    const PropSpec* spec = nullptr;
    std::vector<std::pair<const StateDecl*, const StateChange*>> values;
    int             slot       = -1;
    int             anim       = -1;
    int             own_slot   = -1;      // the element's own binding, if it has one
    bool            rest_bound = false;   // go back by recomputing that binding
    std::string     rest_var;             // ...or to this, captured at construction
};

struct Info
{'''),
('''    int bounds_slot = 1;
};''',
'''    int bounds_slot = 1;

    std::vector<AnimInfo>      anims;
    std::vector<StateOverride> overrides;
    PropDecl*                  state_prop     = nullptr;   // `state`, with states
    int                        state_set_slot = -1;
    bool                       transitions    = false;     // some state has in or out
};'''),
])

# ---- parser -----------------------------------------------------------------
patch('dil/compiler/dil_parser.cpp', [
('''            if (t.text == "function" && peek(1).kind == Tok::Ident)
            {''',
'''            // `animate width, color { duration: 200ms; easing: ease-out }`
            if (t.text == "animate" && peek(1).kind == Tok::Ident)
            {
                el.animates.push_back(animate_decl());
                continue;
            }

            // `states [ open when root.expanded : { band.width: 240 } ]`
            if (t.text == "states" && is_punct("[", 1))
            {
                states_block(el);
                continue;
            }

            if (t.text == "function" && peek(1).kind == Tok::Ident)
            {'''),
('''    PropDecl property_decl()''',
'''    // `animate width, border.color { duration: 200ms; easing: ease-out }`. What
    // the names mean is sema's business; here they are only dotted paths.
    AnimateDecl animate_decl()
    {
        AnimateDecl a;
        a.loc = next().loc;   // 'animate'
        do
        {
            AnimTarget t;
            t.loc = peek().loc;
            t.path.push_back(expect_ident("a property to animate"));
            while (is_punct(".") && peek(1).kind == Tok::Ident)
            {
                next();
                t.path.push_back(next().text);
            }
            a.targets.push_back(std::move(t));
        } while (accept_punct(","));

        if (!is_punct("{"))
        {
            err(peek().loc, "expected '{' after what to animate, as in "
                            "animate width { duration: 200ms }");
            return a;
        }
        next();

        while (!at_end() && !is_punct("}"))
        {
            if (peek().kind != Tok::Ident || !is_punct(":", 1))
            {
                err(peek().loc, "an animation takes `duration` and `easing`, as in "
                                "{ duration: 200ms; easing: ease-out }");
                recover();
                continue;
            }
            const Token key = next();
            next();   // ':'

            if (key.text == "duration")
            {
                a.has_duration = true;
                if (peek().kind == Tok::Number && (peek().unit == Unit::Ms || peek().unit == Unit::Sec))
                {
                    const Token n = next();
                    a.ms = n.unit == Unit::Sec ? n.num * 1000.0 : n.num;
                }
                else if (peek().kind == Tok::Number)
                {
                    err(peek().loc, "a duration needs a unit, ms or s, as in 200ms or 0.3s; "
                                    "a bare number could mean either");
                    next();
                }
                else
                {
                    err(peek().loc, "a duration is written as a number with a unit, as in "
                                    "200ms or 0.3s");
                    ExprPtr skipped = expr();
                }
            }
            else if (key.text == "easing")
            {
                const Loc   at   = peek().loc;
                std::string name = expect_ident("an easing curve");
                while (is_punct("-") && peek(1).kind == Tok::Ident)
                {
                    next();
                    name += "-" + next().text;
                }
                if (name == "linear")           a.easing = Easing::Linear;
                else if (name == "ease-in")     a.easing = Easing::EaseIn;
                else if (name == "ease-out")    a.easing = Easing::EaseOut;
                else if (name == "ease-in-out") a.easing = Easing::EaseInOut;
                else if (!name.empty())
                    err(at, "unknown easing '" + name + "'; DIL has linear, ease-in, ease-out "
                            "and ease-in-out");
            }
            else
            {
                err(key.loc, "an animation takes `duration` and `easing`, not '" + key.text + "'");
                ExprPtr skipped = expr();
            }
            accept_punct(";");
        }
        expect_punct("}");

        if (!a.has_duration)
            err(a.loc, "an animation needs a duration, as in animate width { duration: 200ms }");
        return a;
    }

    // `states [ open when root.expanded : { band.width: 240; in { ... } } ... ]`
    void states_block(Element& el)
    {
        if (el.has_states)
            err(peek().loc, "one `states [ ]` per component; put every state in it");
        el.has_states = true;
        el.states_loc = next().loc;   // 'states'
        next();                       // '['

        while (!at_end() && !is_punct("]"))
        {
            StateDecl st;
            st.loc = peek().loc;
            if (peek().kind != Tok::Ident)
            {
                err(peek().loc, "expected a state, as in open when root.expanded : { band.width: 240 }");
                recover();
                continue;
            }
            st.name = next().text;
            if (is_ident("when"))
            {
                next();
                st.when     = expr();
                st.has_when = true;
            }
            expect_punct(":");
            expect_punct("{");

            while (!at_end() && !is_punct("}"))
            {
                // `in { animate ... }` and `out { animate ... }`
                if ((is_ident("in") || is_ident("out")) && is_punct("{", 1))
                {
                    const bool entering = next().text == "in";
                    next();   // '{'
                    while (!at_end() && !is_punct("}"))
                    {
                        if (!is_ident("animate") || peek(1).kind != Tok::Ident)
                        {
                            err(peek().loc, std::string("a transition holds animations, as in ") +
                                            (entering ? "in" : "out") +
                                            " { animate band.width { duration: 200ms } }");
                            recover();
                            continue;
                        }
                        (entering ? st.in : st.out).push_back(animate_decl());
                        accept_punct(";");
                    }
                    expect_punct("}");
                    continue;
                }

                if (peek().kind != Tok::Ident)
                {
                    err(peek().loc, "expected a property this state changes, as in "
                                    "band.color: \\"#7a5af0\\"");
                    recover();
                    continue;
                }
                StateChange ch;
                ch.loc = peek().loc;
                ch.path.push_back(next().text);
                while (is_punct(".") && peek(1).kind == Tok::Ident)
                {
                    next();
                    ch.path.push_back(next().text);
                }
                if (!accept_punct(":"))
                {
                    err(peek().loc, "expected ':' after the property, as in band.width: 240");
                    recover();
                    continue;
                }
                ch.value = expr();
                accept_punct(";");
                st.changes.push_back(std::move(ch));
            }
            expect_punct("}");
            accept_punct(",");
            accept_punct(";");
            el.states.push_back(std::move(st));
        }
        expect_punct("]");
    }

    PropDecl property_decl()'''),
])

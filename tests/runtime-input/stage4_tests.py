# v6 stage 4: focus, Keys, KeyNavigation, the tab chain and Shortcut in the
# input test.
#
#   python tests/runtime-input/stage4_tests.py
from patchlib import patch

TESTS = r'''
//-----------------------------------------------------------------------------
// Focus and keys
//-----------------------------------------------------------------------------

// What a Keys handler heard, and what it does with `accepted`: -1 leaves it as
// the handler found it.
struct KeyProbe
{
    const char* name;
    int         accept;
    int         key    = 0;
    int         mods   = 0;
    bool        repeat = false;
    std::string text;

    explicit KeyProbe(const char* n, int a = -1) : name(n), accept(a) {}
};

std::string g_heard;   // the probes that heard each key, in order

void probe_key(void* ctx, dil::KeyEvent& ev)
{
    KeyProbe& p = *static_cast<KeyProbe*>(ctx);
    p.key    = ev.key;
    p.mods   = ev.modifiers;
    p.repeat = ev.auto_repeat;
    p.text   = ev.text;
    if (!g_heard.empty())
        g_heard += ' ';
    g_heard += p.name;
    if (p.accept >= 0)
        ev.accepted = p.accept != 0;
}

void count_int(void* ctx)
{
    ++*static_cast<int*>(ctx);
}

// Whether routing accepted the key input::key() numbered `serial`, in the
// frame just routed.
bool accepted(uint32_t serial)
{
    for (const dil::input::KeyResult& r : dil::input::key_results())
        if (r.serial == serial)
            return r.accepted;
    return false;
}

void test_focus_scopes()
{
    World w;
    dil::ItemContainer root;
    dil::Rectangle     a, b, c, d;
    dil::FocusScope    scope;
    root.add(&a);
    root.add(&b);
    root.add(&scope);
    scope.add(&c);
    scope.add(&d);

    check(dil::focus::active(root) == nullptr, "focus: nobody has it at first");
    a.set_focus(true);
    check(a.has_focus() && a.active_focus(), "focus: asked for, a has it");
    b.set_focus(true);
    check(!a.has_focus() && !a.active_focus() && b.has_focus() && b.active_focus(),
          "focus: the last to ask in a scope has it");

    d.set_focus(true);
    check(d.has_focus() && !d.active_focus() && b.active_focus(),
          "focus: in a scope without focus, focus but not active focus");
    scope.set_focus(true);
    check(d.active_focus() && scope.active_focus() && !b.has_focus(),
          "focus: the scope takes it, and its own item has active focus");
    c.force_active_focus();
    check(c.active_focus() && !d.has_focus() && scope.has_focus(),
          "focus: forceActiveFocus inside the scope");
    b.force_active_focus();
    check(b.active_focus() && !scope.has_focus() && c.has_focus() && !c.active_focus(),
          "focus: leaving the scope keeps the focus inside it");

    w.idle(root, 1);
    b.visible = false;
    check(dil::focus::active(root) == nullptr && b.has_focus(),
          "focus: hidden, focus kept and active focus gone");
    b.visible = true;
    check(b.active_focus(), "focus: shown again, active focus back");

    scope.force_active_focus();
    check(c.active_focus(), "focus: back into the scope, to what had focus there");
    c.enabled = false;
    check(dil::focus::active(root) == &scope && scope.active_focus() && !c.active_focus(),
          "focus: disabled inside a scope, the scope keeps active focus");
    c.enabled = true;

    w.idle(root, 1);
    scope.set_focus(false);
    check(dil::focus::active(root) == nullptr && !b.has_focus(),
          "focus: taken, not queued -- b does not get it back");
}

void test_focus_destroyed()
{
    World w;
    dil::ItemContainer root;
    dil::Rectangle     keep;
    root.add(&keep);
    keep.set_focus(true);
    std::unique_ptr<dil::Rectangle> gone(new dil::Rectangle);
    root.add(gone.get());
    gone->set_focus(true);
    w.idle(root, 1);
    check(dil::focus::active(root) == gone.get(), "focus: the later item has it");

    root.children.pop_back();
    gone.reset();
    w.idle(root, 1);
    check(dil::focus::active(root) == nullptr && !keep.has_focus(),
          "focus: destroyed, it takes focus with it");
}

void test_keys()
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root, outer;
    dil::Rectangle     inner;
    root.add(&outer);
    outer.add(&inner);

    dil::KeysAttached ko, ki;
    KeyProbe po("outer"), pi("inner"), pl("inner.left"), pr("released");
    outer.keys      = &ko;
    inner.keys      = &ki;
    ko.on_pressed   = &probe_key;
    ko.pressed_ctx  = &po;
    ki.on_pressed   = &probe_key;
    ki.pressed_ctx  = &pi;
    ki.on_released  = &probe_key;
    ki.released_ctx = &pr;
    ki.add(Key_Left, &probe_key, &pl);

    g_heard.clear();
    uint32_t s = w.key_down(root, Key_Space);
    check(g_heard.empty() && !accepted(s) && !dil::input::wants_keys(),
          "keys: without focus a key reaches nobody");
    w.key_up(root, Key_Space);

    inner.set_focus(true);
    w.idle(root, 1);
    check(dil::input::wants_keys(), "keys: with an item focused, keys are wanted");

    g_heard.clear();
    s = w.key_down(root, Key_Space, 0, " ");
    check(g_heard == "inner outer" && !accepted(s),
          "keys: onPressed leaves a key unaccepted, and it goes on up");
    check(pi.text == " " && pi.key == Key_Space, "keys: key and text reach the handler");
    g_heard.clear();
    s = w.key_up(root, Key_Space);
    check(g_heard == "released" && !accepted(s), "keys: onReleased hears the release");

    g_heard.clear();
    s = w.key_down(root, Key_Left);
    check(g_heard == "inner.left" && accepted(s),
          "keys: a handler for the key accepts it, and nothing else hears it");

    pl.accept = 0;
    g_heard.clear();
    s = w.key_down(root, Key_Left);
    check(g_heard == "inner.left inner outer" && !accepted(s),
          "keys: a handler for the key that refuses it passes it to onPressed and up");

    pi.accept = 1;
    g_heard.clear();
    s = w.key_down(root, Key_Right, ShiftModifier, nullptr, true);
    check(g_heard == "inner" && accepted(s), "keys: onPressed that accepts stops the key");
    check(pi.mods == ShiftModifier && pi.repeat, "keys: modifiers and auto-repeat reach the handler");

    ki.enabled = false;
    g_heard.clear();
    s = w.key_down(root, Key_Right);
    check(g_heard == "outer" && !accepted(s), "keys: Keys.enabled false is passed over");
    ki.enabled = true;

    inner.enabled = false;
    g_heard.clear();
    s = w.key_down(root, Key_Right);
    check(g_heard.empty() && !accepted(s), "keys: a disabled item has no active focus, so nobody hears");
    inner.enabled = true;
}

void test_key_navigation()
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root;
    dil::Rectangle     a, b, c;
    root.add(&a);
    root.add(&b);
    root.add(&c);

    dil::KeyNavigationAttached na, nb, nc;
    na.right = &b;
    nb.left  = &a;
    nb.right = &c;
    nc.left  = &b;
    a.keynav = &na;
    b.keynav = &nb;
    c.keynav = &nc;

    a.set_focus(true);
    w.idle(root, 1);
    uint32_t s = w.key_down(root, Key_Right);
    check(b.active_focus() && accepted(s), "keynav: right moves focus and accepts");
    w.key(root, Key_Right);
    check(c.active_focus(), "keynav: right again");
    s = w.key_down(root, Key_Right);
    check(c.active_focus() && !accepted(s), "keynav: nowhere to go, the key goes on");
    w.key(root, Key_Left);
    w.key(root, Key_Left);
    check(a.active_focus(), "keynav: left back to the start");

    a.mirror = 1;
    a.resolve_mirror(false, false);
    s = w.key_down(root, Key_Right);
    check(a.active_focus() && !accepted(s), "keynav: mirrored, right reads KeyNavigation.left");
    w.key(root, Key_Left);
    check(b.active_focus(), "keynav: mirrored, left reads KeyNavigation.right");
    a.mirror = -1;
    a.resolve_mirror(false, false);

    a.force_active_focus();
    b.visible = false;
    w.key(root, Key_Right);
    check(c.active_focus(), "keynav: a hidden target is passed through, the same way");
    b.visible = true;

    s = w.key_up(root, Key_Left);
    check(accepted(s) && c.active_focus(), "keynav: the release of a key it navigates is accepted");

    dil::KeysAttached ka;
    KeyProbe          pa("a.right");
    ka.add(Key_Right, &probe_key, &pa);
    a.keys = &ka;
    a.force_active_focus();
    g_heard.clear();
    w.key(root, Key_Right);
    check(g_heard == "a.right" && a.active_focus(), "keynav: Keys written first hear the key first");
    na.before_keys = true;
    g_heard.clear();
    w.key(root, Key_Right);
    check(g_heard.empty() && b.active_focus(), "keynav: KeyNavigation written after Keys hears it first");
}

void test_tab_chain()
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root;
    dil::Rectangle     a, b, hidden, d, c, x;
    dil::FocusScope    scope;
    root.add(&a);
    root.add(&b);
    root.add(&hidden);
    root.add(&scope);
    scope.add(&d);
    root.add(&c);
    root.add(&x);
    for (dil::Item* it : { (dil::Item*)&a, (dil::Item*)&b, (dil::Item*)&hidden, (dil::Item*)&d, (dil::Item*)&c })
        it->active_focus_on_tab = true;
    hidden.visible = false;

    uint32_t s = w.key_down(root, Key_Tab);
    check(a.active_focus() && accepted(s), "tab: with nothing focused, the first in the chain");
    w.key(root, Key_Tab);
    check(b.active_focus(), "tab: the next");
    w.key(root, Key_Tab);
    check(d.active_focus() && scope.has_focus(), "tab: past what is hidden, into a scope");
    w.key(root, Key_Tab);
    check(c.active_focus(), "tab: out of the scope");
    w.key(root, Key_Tab);
    check(a.active_focus(), "tab: round to the first");
    w.key(root, Key_Backtab, ShiftModifier);
    check(c.active_focus(), "tab: backtab goes back, round to the last");
    w.key(root, Key_Tab, ShiftModifier);
    check(d.active_focus(), "tab: shift+tab goes back too");
    s = w.key_down(root, Key_Tab, ControlModifier);
    check(d.active_focus() && !accepted(s), "tab: ctrl+tab is not the chain's");

    x.force_active_focus();
    w.key(root, Key_Tab);
    check(a.active_focus(), "tab: from outside the chain, the first");

    dil::KeysAttached kb;
    KeyProbe          pb("b.tab");
    kb.add(Key_Tab, &probe_key, &pb);
    b.keys = &kb;
    b.force_active_focus();
    g_heard.clear();
    w.key(root, Key_Tab);
    check(b.active_focus() && g_heard == "b.tab", "tab: a handler for Tab keeps it");
}

void test_shortcuts()
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root, holder, other_root;
    dil::Rectangle     a;
    dil::Shortcut      save, inside, amb1, amb2, stray, back;
    root.add(&a);
    root.add(&holder);
    holder.add(&inside);
    root.add(&save);
    root.add(&amb1);
    root.add(&amb2);
    root.add(&back);
    other_root.add(&stray);

    int saves = 0, insides = 0, amb1_n = 0, amb2_n = 0, amb_act = 0, strays = 0, backs = 0;
    save.combos = { { 'S', ControlModifier } };
    save.on_activated = &count_int;
    save.activated_ctx = &saves;
    inside.combos = { { Key_F3, 0 } };
    inside.on_activated = &count_int;
    inside.activated_ctx = &insides;
    for (dil::Shortcut* sc : { &amb1, &amb2 })
    {
        sc->combos = { { Key_F2, 0 } };
        sc->on_activated = &count_int;
        sc->activated_ctx = &amb_act;
    }
    amb1.on_activated_ambiguously = &count_int;
    amb1.ambiguous_ctx = &amb1_n;
    amb2.on_activated_ambiguously = &count_int;
    amb2.ambiguous_ctx = &amb2_n;
    stray.combos = { { Key_F4, 0 } };
    stray.on_activated = &count_int;
    stray.activated_ctx = &strays;
    back.combos = { { Key_Tab, ShiftModifier } };
    back.on_activated = &count_int;
    back.activated_ctx = &backs;

    dil::KeysAttached ka;
    KeyProbe          pa("a", 1);
    ka.on_pressed  = &probe_key;
    ka.pressed_ctx = &pa;
    a.keys = &ka;
    a.set_focus(true);
    w.idle(root, 1);

    g_heard.clear();
    uint32_t s = w.key_down(root, 'S', ControlModifier);
    check(saves == 1 && g_heard.empty() && accepted(s), "shortcut: before the focused item");
    w.key(root, 's', ControlModifier);
    check(saves == 2, "shortcut: a letter in either case");
    g_heard.clear();
    w.key(root, 'S');
    check(saves == 2 && g_heard == "a", "shortcut: without its modifier, the key is an ordinary one");

    save.enabled = false;
    g_heard.clear();
    w.key(root, 'S', ControlModifier);
    check(saves == 2 && g_heard == "a", "shortcut: disabled, it does not hear it");
    save.enabled = true;

    holder.visible = false;
    holder.enabled = false;
    w.key(root, Key_F3);
    check(insides == 1, "shortcut: what holds it hidden and disabled does not matter");

    save.auto_repeat = false;
    g_heard.clear();
    s = w.key_down(root, 'S', ControlModifier, nullptr, true);
    check(saves == 2 && g_heard.empty() && accepted(s), "shortcut: a repeat it does not want is still taken");
    save.auto_repeat = true;

    w.key(root, Key_F2);
    w.key(root, Key_F2);
    w.key(root, Key_F2);
    check(amb1_n == 2 && amb2_n == 1 && amb_act == 0, "shortcut: ambiguous presses go to each in turn");

    g_heard.clear();
    w.key(root, Key_F4);
    check(strays == 0 && g_heard == "a", "shortcut: one in another tree does not hear it");

    w.key(root, Key_Backtab, ShiftModifier);
    check(backs == 1, "shortcut: backtab is shift+tab");

    a.set_focus(false);
    w.idle(root, 1);
    check(dil::input::wants_keys(), "shortcut: with nothing focused, keys are still wanted");
}
'''

patch('tests/runtime-input/input-test.cpp', [
    ("#include <memory>\n",
     "#include <memory>\n#include <string>\n"),

    ("    // A straight drag in `steps` moves, a frame apart. The point stays down.\n",
     "    // A key down or up, routed in a frame of its own; the key's serial, which\n"
     "    // key_results() reports it by.\n"
     "    uint32_t key_down(dil::Item& root, int code, int mods = 0, const char* text = nullptr,\n"
     "                      bool repeat = false)\n"
     "    {\n"
     "        const uint32_t s = dil::input::key(true, code, mods, text, repeat, c.time);\n"
     "        frame(root);\n"
     "        return s;\n"
     "    }\n"
     "\n"
     "    uint32_t key_up(dil::Item& root, int code, int mods = 0)\n"
     "    {\n"
     "        const uint32_t s = dil::input::key(false, code, mods, nullptr, false, c.time);\n"
     "        frame(root);\n"
     "        return s;\n"
     "    }\n"
     "\n"
     "    void key(dil::Item& root, int code, int mods = 0)\n"
     "    {\n"
     "        key_down(root, code, mods);\n"
     "        key_up(root, code, mods);\n"
     "    }\n"
     "\n"
     "    // A straight drag in `steps` moves, a frame apart. The point stays down.\n"),

    ("\nint main()\n{\n",
     TESTS + "\nint main()\n{\n"),

    ("    test_scroll_indicator();\n",
     "    test_scroll_indicator();\n"
     "    test_focus_scopes();\n"
     "    test_focus_destroyed();\n"
     "    test_keys();\n"
     "    test_key_navigation();\n"
     "    test_tab_chain();\n"
     "    test_shortcuts();\n"),
])

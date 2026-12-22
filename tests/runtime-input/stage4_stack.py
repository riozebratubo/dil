# v6 stage 4: a StackLayout's hidden pages keep `visible` as written, so focus
# asks the holder instead: Item::shows(child), false for a page not shown. An
# item there has no active focus and is not in the tab chain.
#
#   python tests/runtime-input/stage4_stack.py
from patchlib import patch

patch('dil/runtime/dil.h', [
    ("    virtual const std::vector<Item*>* child_list() const { return nullptr; }\n",
     "    virtual const std::vector<Item*>* child_list() const { return nullptr; }\n"
     "\n"
     "    // Whether it shows `child`, one of the items it holds: false for the pages\n"
     "    // a StackLayout is not showing, which keep `visible` as written.\n"
     "    virtual bool shows(const Item* child) const\n"
     "    {\n"
     "        (void)child;\n"
     "        return true;\n"
     "    }\n"),

    ("    Item* current() const;\n",
     "    Item* current() const;\n"
     "\n"
     "    bool shows(const Item* child) const override { return child->no_layout || child == current(); }\n"),
])

patch('dil/runtime/dil_focus.cpp', [
    ("// Shown and enabled, and so is everything holding it.\n"
     "bool can_hold(const Item* it)\n"
     "{\n"
     "    for (; it; it = it->parent)\n"
     "        if (!it->visible || !it->enabled)\n"
     "            return false;\n"
     "    return true;\n"
     "}\n",
     "// Shown and enabled, and so is everything holding it -- shown by what holds\n"
     "// it, too, which a StackLayout's other pages are not.\n"
     "bool can_hold(const Item* it)\n"
     "{\n"
     "    for (; it; it = it->parent)\n"
     "        if (!it->visible || !it->enabled || (it->parent && !it->parent->shows(it)))\n"
     "            return false;\n"
     "    return true;\n"
     "}\n"),

    ("        for (Item* ch : *kids)\n"
     "            collect_tab(ch, out);\n",
     "        for (Item* ch : *kids)\n"
     "            if (it->shows(ch))\n"
     "                collect_tab(ch, out);\n"),
])

patch('tests/runtime-input/input-test.cpp', [
    ("\nint main()\n{\n",
     "\n"
     "void test_focus_stack_pages()\n"
     "{\n"
     "    using namespace dil::keys;\n"
     "    World w;\n"
     "    dil::StackLayout   pages;\n"
     "    dil::ItemContainer first, second;\n"
     "    dil::Rectangle     a, b;\n"
     "    pages.add(&first);\n"
     "    pages.add(&second);\n"
     "    first.add(&a);\n"
     "    second.add(&b);\n"
     "    a.active_focus_on_tab = true;\n"
     "    b.active_focus_on_tab = true;\n"
     "\n"
     "    b.set_focus(true);\n"
     "    pages.current_index = 0;\n"
     "    check(dil::focus::active(pages) == nullptr && b.has_focus(),\n"
     "          \"focus: on a page a StackLayout is not showing, no active focus\");\n"
     "    w.key(pages, Key_Tab);\n"
     "    check(a.active_focus(), \"tab: the chain is the page shown\");\n"
     "    w.key(pages, Key_Tab);\n"
     "    check(a.active_focus(), \"tab: ...and only it\");\n"
     "\n"
     "    pages.current_index = 1;\n"
     "    check(!a.active_focus() && dil::focus::active(pages) == nullptr,\n"
     "          \"focus: its page hidden, a loses active focus\");\n"
     "    b.force_active_focus();\n"
     "    check(b.active_focus(), \"focus: on the page shown, active focus\");\n"
     "}\n"
     "\nint main()\n{\n"),

    ("    test_shortcuts();\n",
     "    test_shortcuts();\n"
     "    test_focus_stack_pages();\n"),
])

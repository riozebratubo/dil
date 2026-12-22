"""On Apple: a pane opening or closing moves VoiceOver -- iOS's
screen-changed notification with the element to land on, the Mac's focused
element. Kept as the record of the edit; run once from the repo root. Built on
the next Mac build (none here)."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:70]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/support/ios/dil_a11y_uikit.mm', [
('''    std::vector<dil::a11y::Node> old = g_nodes;
    const bool changed = dil::a11y::rebuild(root, g_nodes);''', '''    std::vector<dil::a11y::Node> old = g_nodes;
    dil::a11y::Change change;   // a popup, menu or drawer opened or closed
    const bool changed = dil::a11y::rebuild(root, g_nodes, change);'''),
('''        if (structure)
            UIAccessibilityPostNotification(UIAccessibilityLayoutChangedNotification, nil);
    }''', '''        // A pane: the screen changed, and VoiceOver lands on its first element,
        // or back on what opened it.
        if ((change.opened || change.closed) && change.focus >= 0 && (size_t)change.focus < g_elements.count)
            UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,
                                            g_elements[(NSUInteger)change.focus]);
        else if (structure)
            UIAccessibilityPostNotification(UIAccessibilityLayoutChangedNotification, nil);
    }'''),
])

patch('dil/support/macos/dil_a11y_cocoa.mm', [
('''    std::vector<a11y::Node> old = g_nodes;
    const bool changed = a11y::rebuild(root, g_nodes);
    int focus = -1;
    for (size_t i = 0; i < g_nodes.size(); ++i)
        if (g_nodes[i].focused)
            focus = (int)i;''', '''    std::vector<a11y::Node> old = g_nodes;
    a11y::Change change;   // a popup, menu or drawer opened or closed
    const bool changed = a11y::rebuild(root, g_nodes, change);
    int focus = -1;
    for (size_t i = 0; i < g_nodes.size(); ++i)
        if (g_nodes[i].focused)
            focus = (int)i;
    // A pane that opened takes VoiceOver's focus unless the keyboard's is in it;
    // one that closed hands it back to its opener.
    if (change.focus >= 0 &&
        (change.closed || focus < 0 || g_nodes[(size_t)focus].layer != g_nodes[(size_t)change.focus].layer))
        focus = change.focus;'''),
])
print('patched')

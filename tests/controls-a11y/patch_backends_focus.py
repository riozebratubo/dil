"""In the backends: a pane opening or closing (dil::a11y::Change)
moves accessibility focus -- TalkBack through DilAccessView, Narrator through
UIA's focus -- and announces the pane on Android. Kept as the record of the
edit; run once from the repo root."""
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

patch('dil/support/dil_android.cpp', [
('''    b.set_tree_m = env->GetStaticMethodID(cls, "setTree",
        "(Landroid/app/Activity;[I[Ljava/lang/String;[Ljava/lang/String;)V");''',
'''    b.set_tree_m = env->GetStaticMethodID(cls, "setTree",
        "(Landroid/app/Activity;[I[Ljava/lang/String;[Ljava/lang/String;IILjava/lang/String;)V");'''),
('''    if (!dil::a11y::rebuild(root, b.last))
        return;   // unchanged since the last push: nothing to tell Java''',
'''    // A popup, menu or drawer opening or closing: TalkBack's
    // focus moves into it, or back to what opened it, and the pane is said.
    dil::a11y::Change change;
    if (!dil::a11y::rebuild(root, b.last, change))
        return;   // unchanged since the last push: nothing to tell Java'''),
('''    env->CallStaticVoidMethod(b.view_class, b.set_tree_m, g_state.activity->clazz, jpacked, names, descs);
    jni_failed(env);''', '''    jstring const jpane = java_string(env, change.pane);
    env->CallStaticVoidMethod(b.view_class, b.set_tree_m, g_state.activity->clazz, jpacked, names, descs,
                              (jint)change.focus, (jint)(change.opened ? 1 : change.closed ? 2 : 0), jpane);
    jni_failed(env);
    env->DeleteLocalRef(jpane);'''),
])

patch('dil/support/android/dil/DilAccessView.java', [
('''    public static void setTree(final Activity activity, final int[] packed, final String[] names,
                               final String[] descriptions)
    {
        activity.runOnUiThread(new Runnable() {
            public void run() {
                if (sView == null)
                    return;
                sView.mPacked = packed;
                sView.mNames  = names;
                sView.mDescs  = descriptions;''', '''    // focus: the node accessibility focus moves to, or -1; pane: 1 a popup,
    // menu or drawer opened (paneTitle what to say), 2 the top one closed, 0
    // neither.
    public static void setTree(final Activity activity, final int[] packed, final String[] names,
                               final String[] descriptions, final int focus, final int pane,
                               final String paneTitle)
    {
        activity.runOnUiThread(new Runnable() {
            public void run() {
                if (sView == null)
                    return;
                sView.mPacked = packed;
                sView.mNames  = names;
                sView.mDescs  = descriptions;
                if (pane != 0) {
                    AccessibilityEvent e = AccessibilityEvent.obtain(AccessibilityEvent.TYPE_WINDOW_STATE_CHANGED);
                    e.setPackageName(sView.getContext().getPackageName());
                    e.setClassName(DilAccessView.class.getName());
                    if (pane == 1 && paneTitle != null && paneTitle.length() > 0)
                        e.getText().add(paneTitle);
                    sView.sendAccessibilityEventUnchecked(e);
                }
                if (focus >= 0 && focus < sView.count())
                    sView.focusVirtual(focus);'''),
('''    // ---- the node count, read by the provider ----------------------------------''',
'''    // Accessibility focus on a virtual node, as TalkBack would put it there:
    // the node says it is focused, and the event comes from that node.
    private void focusVirtual(int id)
    {
        mFocused = id;
        if (getParent() == null)
            return;
        AccessibilityEvent e = AccessibilityEvent.obtain(AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED);
        e.setPackageName(getContext().getPackageName());
        e.setClassName(classNameOf(roleOf(id)));
        e.setSource(this, id);
        getParent().requestSendAccessibilityEvent(this, e);
    }

    // ---- the node count, read by the provider ----------------------------------'''),
])

patch('dil/support/dil_win32_uia.cpp', [
('''    std::vector<a11y::Node> fresh = a11y::tree(root);
    int                     focus = -1;
    for (size_t i = 0; i < fresh.size(); ++i)
        if (fresh[i].focused)
            focus = (int)i;''', '''    // Rebuilt into one vector kept for it: dil::a11y remembers by it which
    // panes were open, to say which opened or closed.
    static std::vector<a11y::Node> work;
    a11y::Change            change;
    a11y::rebuild(root, work, change);
    std::vector<a11y::Node> fresh = work;
    int                     focus = -1;
    for (size_t i = 0; i < fresh.size(); ++i)
        if (fresh[i].focused)
            focus = (int)i;
    // A pane that opened takes focus unless the keyboard's is in it already;
    // one that closed gives it back to its opener. Narrator follows the focus
    // event below.
    if (change.focus >= 0 && (change.closed || focus < 0 || fresh[(size_t)focus].layer != fresh[(size_t)change.focus].layer))
    {
        if (focus >= 0)
            fresh[(size_t)focus].focused = false;
        focus = change.focus;
        fresh[(size_t)focus].focused = true;
    }'''),
])
print('patched')

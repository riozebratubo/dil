# Controls audit (2026-10-18): generates one probe .dil per public control and
# the driver's registry tables. Each probe is a screen holding `n` copies of
# one control inside a repeated block, so the driver can measure the marginal
# cost of an instance: memory (CRT debug heap), items, frame time (build and
# end separately), and the draw list it produces; and exercise it under ASAN.
#
#   python tests/regress/controls-audit-1018/gen_probes.py
#
# Writes probes/probe_*.dil, probes/registry.inc (AUDIT_PROBE lines the driver
# X-macros over) and probes/sizes.inc (AUDIT_SIZE for sizeof of every common
# control type).

import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
OUT = os.path.join(HERE, "probes")

# name, K, container ('flow' | 'col'), body lines, extra root lines, flags set
# flags: animated (never idles), opener (fn_openMain exists), typed (text entry),
#        dragx/dragy (exercise drags across it)
PROBES = []


def probe(name, k, container, body, extra=None, flags=(), sel=None, pre=None):
    PROBES.append((name, k, container, body, extra or [], set(flags), sel or name, pre or []))


# ---- buttons ---------------------------------------------------------------
probe("Button", 32, "flow", ['Button { text: "Save {i}" }'])
probe("RoundButton", 32, "flow", ['RoundButton { text: "+" }'])
probe("ToolButton", 32, "flow", ['ToolButton { text: "Tool {i}" }'])
probe("DelayButton", 12, "flow", ['DelayButton { text: "Hold {i}"; delay: 800 }'])
probe("CheckBox", 32, "flow", ['CheckBox { text: "Wrap {i}"; checked: true }'])
probe("RadioButton", 32, "flow", ['RadioButton { text: "R {i}" }'])
probe("Switch", 32, "flow", ['Switch { text: "S {i}"; checked: true }'])

# ---- delegates -------------------------------------------------------------
probe("ItemDelegate", 24, "col", ['ItemDelegate { text: "Row {i}" }'])
probe("CheckDelegate", 24, "col", ['CheckDelegate { text: "Pick {i}"; checked: true }'])
probe("SwipeDelegate", 12, "col", [
    'SwipeDelegate {',
    '    text: "Swipe {i}"',
    '    swipe.right: Rectangle {',
    '        color: Theme.error',
    '        Text { text: "Delete"; color: Theme.onError; verticalAlignment: "center" }',
    '    }',
    '}',
], flags=("dragx",))

# ---- values ----------------------------------------------------------------
probe("Slider", 16, "col", ['Slider { width: fill; from: 0; to: 100; value: 40 }'],
      flags=("dragx",))
probe("RangeSlider", 12, "col",
      ['RangeSlider { width: fill; from: 0; to: 100; first.value: 20; second.value: 70 }'],
      flags=("dragx",))
probe("Dial", 8, "flow", ['Dial { from: 0; to: 100; value: 30 }'], flags=("dragy",))
probe("SpinBox", 12, "flow", ['SpinBox { from: 0; to: 20; value: 2 }'])
probe("ProgressBar", 24, "col", ['ProgressBar { width: fill; from: 0; to: 100; value: 40 }'])
probe("ProgressBarBusy", 8, "col", ['ProgressBar { width: fill; indeterminate: true }'],
      flags=("animated",), sel="ProgressBar")
probe("BusyIndicator", 8, "flow", ['BusyIndicator { running: true }'], flags=("animated",))
probe("LoadingIndicator", 8, "flow", ['LoadingIndicator { running: true }'], flags=("animated",))
probe("PageIndicator", 16, "flow", ['PageIndicator { count: 5; currentIndex: 1 }'])
probe("Tumbler", 4, "flow",
      ['Tumbler { width: 80; height: 160; model: ["One", "Two", "Three", "Four", "Five"] }'],
      flags=("dragy",))
probe("TimePicker", 1, "flow", ["TimePicker { }"], flags=("dragy", "opener"), extra=[
    'TimePicker { id: main }',
    'Button { id: opener; text: "Type"; onClicked: '
    '{ main.inputMode = main.inputMode == "dial" ? "keyboard" : "dial" } }',
    'function openMain() { main.inputMode = main.inputMode == "dial" ? "keyboard" : "dial" }',
])

# ---- text ------------------------------------------------------------------
probe("Label", 32, "flow", ['Label { text: "Label {i}" }'])
probe("TextField", 12, "col", ['TextField { width: fill; placeholderText: "Name {i}" }'],
      flags=("typed",))
probe("TextArea", 6, "col",
      ['TextArea { width: fill; height: 60; placeholderText: "Notes {i}" }'], flags=("typed",))
probe("CodeView", 2, "col", [
    'CodeView {',
    '    width: fill',
    '    height: 120',
    '    lines: [{ text: "main : Item \\{", spans: [] },',
    '            { text: "    x: 1", spans: [] },',
    '            { text: "}", spans: [] }]',
    '}',
])

# ---- containers ------------------------------------------------------------
probe("Pane", 8, "col", [
    'Pane { VerticalLayout { width: fill; height: fill; Label { text: "Pane {i}" } } }',
])
probe("Frame", 8, "col", [
    'Frame { VerticalLayout { width: fill; height: fill; Label { text: "Frame {i}" } } }',
])
probe("GroupBox", 8, "col", ['GroupBox { title: "Group {i}"; Switch { text: "On" } }'])
probe("ToolBar", 6, "col", [
    'ToolBar {',
    '    width: fill',
    '    ToolButton { text: "One" }',
    '    ToolButton { text: "Two" }',
    '}',
])
probe("TabBar", 6, "col", [
    'TabBar {',
    '    width: fill',
    '    TabButton { text: "Inbox" }',
    '    TabButton { text: "Sent" }',
    '    TabButton { text: "Trash" }',
    '}',
])
probe("MenuBar", 4, "col", [
    'MenuBar {',
    '    width: fill',
    '    Menu { title: "File"; MenuItem { text: "New" } MenuItem { text: "Open" } }',
    '    Menu { title: "Edit"; MenuItem { text: "Copy" } }',
    '}',
])
probe("SplitView", 3, "col", [
    'SplitView {',
    '    width: fill',
    '    height: 80',
    '    Pane { implicitWidth: 100; minWidth: 40; Label { text: "L" } }',
    '    Pane { Label { text: "R" } }',
    '}',
], flags=("dragx",))
probe("StackView", 3, "col", [
    'StackView {',
    '    width: fill',
    '    height: 80',
    '    Page { Label { text: "Home {i}" } }',
    '}',
])
probe("SwipeView", 4, "col", [
    'SwipeView {',
    '    width: fill',
    '    height: 48',
    '    Label { text: "A {i}"; alignment: "center" }',
    '    Label { text: "B {i}"; alignment: "center" }',
    '    Label { text: "C {i}"; alignment: "center" }',
    '}',
], flags=("dragx",))
probe("Page", 6, "col",
      ['Page { width: fill; height: 90; title: "Page {i}"; Label { text: "Content {i}" } }'])

# ---- what opens over the screen -------------------------------------------
# The repeated copies stay closed (what carrying one costs); `main` is opened
# by fn_openMain/#opener, and closed with Back in the exercise.
probe("Popup", 4, "col", [
    'Popup { width: 150; VerticalLayout { width: fill; Label { text: "P {i}" } } }',
], extra=[
    'Button { id: opener; text: "Open"; onClicked: { main.open() } }',
    'Popup {',
    '    id: main',
    '    modal: true',
    '    width: 220',
    '    VerticalLayout { width: fill; height: fill; Label { text: "Over the screen" } }',
    '}',
    'function openMain() { main.open() }',
], flags=("opener",))
probe("Dialog", 4, "col", [
    'Dialog { title: "D {i}"; Label { text: "Body {i}" } }',
], extra=[
    'Button { id: opener; text: "Open"; onClicked: { main.open() } }',
    'Dialog {',
    '    id: main',
    '    title: "Delete this?"',
    '    acceptText: "Delete"',
    '    rejectText: "Cancel"',
    '    modal: true',
    '    Label { text: "It cannot be brought back." }',
    '}',
    'function openMain() { main.open() }',
], flags=("opener",))
probe("MessageDialog", 2, "col", [
    'MessageDialog { title: "M {i}"; text: "Sure?" }',
], extra=[
    'Button { id: opener; text: "Open"; onClicked: { main.open() } }',
    'MessageDialog { id: main; title: "Save changes?"; text: "The file was edited." }',
    'function openMain() { main.open() }',
], flags=("opener",))
probe("Menu", 2, "col", [
    'Menu {',
    '    MenuItem { text: "Copy {i}" }',
    '    MenuItem { text: "Paste {i}" }',
    '    MenuSeparator { }',
    '    MenuItem { text: "Wrap {i}"; checkable: true }',
    '}',
], extra=[
    'Button { id: opener; text: "Open"; onClicked: { main.open() } }',
    'Menu {',
    '    id: main',
    '    MenuItem { text: "Copy" }',
    '    MenuItem { text: "Paste" }',
    '    MenuSeparator { }',
    '    MenuItem { text: "Wrap lines"; checkable: true }',
    '}',
    'function openMain() { main.open() }',
], flags=("opener",))
probe("Drawer", 1, "col", [
    'Drawer {',
    '    drawerWidth: 200',
    '    VerticalLayout { width: fill; height: fill; Label { text: "Drawer {i}" } }',
    '}',
], extra=[
    'Button { id: opener; text: "Open"; onClicked: { main.open() } }',
    'Drawer {',
    '    id: main',
    '    drawerWidth: 220',
    '    VerticalLayout {',
    '        width: fill',
    '        height: fill',
    '        Label { text: "Drawer" }',
    '        ItemDelegate { text: "Inbox" }',
    '        ItemDelegate { text: "Sent" }',
    '    }',
    '}',
    'function openMain() { main.open() }',
], flags=("opener",))
probe("ToolTip", 4, "col", [
    'ToolTip { text: "Tip {i}" }',
], extra=[
    'Button { id: opener; text: "Open"; onClicked: { main.show("Hold for a tooltip", 2000) } }',
    'ToolTip { id: main; text: "A tooltip" }',
    'function openMain() { main.show("Hold for a tooltip", 2000) }',
], flags=("opener",))
probe("ComboBox", 8, "col", [
    'ComboBox { model: ["Small", "Medium", "Large", "Enormous"] }',
], flags=("opener",), extra=[
    'ComboBox { id: main; model: ["One", "Two", "Three"] }',
    'Button { id: opener; text: "Open"; onClicked: { main.open() } }',
    'function openMain() { main.open() }',
])
probe("ColorDialog", 1, "col", [
    'ColorDialog { title: "C {i}" }',
], extra=[
    'Button { id: opener; text: "Open"; onClicked: { main.open() } }',
    'ColorDialog { id: main; title: "Pick a colour"; selectedColor: "#3f51b5" }',
    'function openMain() { main.open() }',
], flags=("opener",))
probe("FileDialog", 1, "col", [
    'FileDialog { title: "F {i}" }',
], extra=[
    'Button { id: opener; text: "Open"; onClicked: { main.open() } }',
    'FileDialog { id: main; title: "Open a file" }',
    'function openMain() { main.open() }',
], flags=("opener",))
probe("ToastManager", 1, "col", [
    'ToastManager { }',
], extra=[
    'Button { id: opener; text: "Toast"; onClicked: { main.show("Saved", 1200) } }',
    'ToastManager { id: main }',
    'function openMain() { main.show("Saved", 1200) }',
], flags=("opener", "animated"))

# ---- the rest --------------------------------------------------------------
probe("ButtonGroup", 8, "col", [
    'RadioButton { text: "Pick {i}"; ButtonGroup.group: grp }',
], extra=['ButtonGroup { id: grp }'], sel="RadioButton")
probe("PianoKeyboard", 2, "col",
      ['PianoKeyboard { width: fill; height: 120; octaves: 2 }'], flags=("dragx",))
probe("Checkers", 8, "flow", ['Checkers { width: 80; height: 80 }'])
probe("IconLabel", 32, "flow", ['IconLabel { text: "Icon {i}" }'])

# ---- Shape micro-benches (LoadingIndicator cost attribution) ---------------
SHAPE_PRE = [
    "native {",
    '#include "dil/runtime/dil_expressive.h"',
    "}",
]
SHAPE_FN = ('function pts(t: real) -> list<point> reads() native '
            '{ return dil::expressive::loading_points(t, 48.0f, 48.0f, 38.0f / 48.0f); }')


def shape_bench(name, fill, animated):
    path_expr = "root.phase" if animated else "3.0"
    probe(name, 8, "flow", [
        'Shape {',
        '    width: 48',
        '    height: 48',
        '    ShapePath {',
        '        strokeColor: "#00000000"',
        '        fillColor: "%s"' % fill,
        '        PathPolyline { path: root.pts(%s) }' % path_expr,
        '    }',
        '}',
    ], extra=[SHAPE_FN, 'property real phase: (root.tick % 455) / 65.0'],
        sel="Shape", pre=SHAPE_PRE)


shape_bench("ShapeBenchFill", "#ff4040", True)
shape_bench("ShapeBenchNoFill", "#00000000", True)
shape_bench("ShapeBenchStatic", "#ff4040", False)


def snake(name):
    return re.sub(r"(?<!^)(?=[A-Z])", "_", name).lower()


def write_probe(name, k, container, body, extra, flags, sel, pre):
    root = "Flow" if container == "flow" else "VerticalLayout"
    lines = [
        "// Generated by gen_probes.py (controls audit 2026-10-18): %d x %s." % (k, name),
    ] + pre + [
        "Probe%s : %s {" % (name, root),
        "    id: root",
        "    property int n: 1",
        "    // The driver bumps `tick` to keep steady frames from idling out:",
        "    // a colour change repaints without any relayout.",
        "    property int tick: 0",
        "    spacing: 4",
        '    Rectangle { width: 1; height: 1; color: (root.tick % 2) == 1 ? "#01000000" : "#02000000" }',
    ]
    for e in extra:
        lines += ["    " + e]
    lines += ["    for i in 0..root.n {"]
    for b in body:
        lines += ["        " + b]
    lines += ["    }", "}", ""]
    path = os.path.join(OUT, "probe_%s.dil" % snake(name))
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(lines))


def control_types():
    # Every type the common controls declare, with its file stem, for the
    # sizeof table and the includes it needs.
    out = []
    common = os.path.join(ROOT, "dil", "controls", "common")
    for fn in sorted(os.listdir(common)):
        if not fn.endswith(".dil"):
            continue
        with open(os.path.join(common, fn), "r", encoding="utf-8") as f:
            for line in f:
                m = re.match(r"^(?:global\s+)?([A-Z][A-Za-z0-9_]*)\s*:\s*[A-Z]", line)
                if m:
                    out.append((fn[:-4], m.group(1)))
                    break
    return out


def main():
    os.makedirs(OUT, exist_ok=True)
    for p in PROBES:
        write_probe(*p)
    with open(os.path.join(OUT, "registry.inc"), "w", newline="\n") as f:
        f.write("// Generated by gen_probes.py. AUDIT_PROBE(type, name, selector, K, animated,\n"
                "//                              opener, typed, dragx, dragy)\n")
        for name, k, container, body, extra, flags, sel, pre in PROBES:
            f.write("AUDIT_PROBE(Probe%s, \"%s\", \"%s\", %d, %d, %d, %d, %d, %d)\n" % (
                name, name, sel, k,
                1 if "animated" in flags else 0,
                1 if "opener" in flags else 0,
                1 if "typed" in flags else 0,
                1 if "dragx" in flags else 0,
                1 if "dragy" in flags else 0))
    with open(os.path.join(OUT, "includes.inc"), "w", newline="\n") as f:
        f.write("// Generated by gen_probes.py.\n")
        for name, *_ in PROBES:
            f.write("#include \"probe_%s.dil.h\"\n" % snake(name))
    types = control_types()
    with open(os.path.join(OUT, "sizes.inc"), "w", newline="\n") as f:
        f.write("// Generated by gen_probes.py. AUDIT_SIZE(ControlType)\n")
        for _, t in types:
            f.write("AUDIT_SIZE(%s)\n" % t)
    with open(os.path.join(OUT, "sizes_includes.inc"), "w", newline="\n") as f:
        f.write("// Generated by gen_probes.py: every common control's header.\n")
        for stem, _ in types:
            f.write("#include \"%s.dil.h\"\n" % stem)
    print("wrote %d probes + registry.inc + includes.inc + sizes.inc" % len(PROBES))


if __name__ == "__main__":
    main()

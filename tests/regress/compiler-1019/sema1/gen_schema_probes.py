#!/usr/bin/env python3
"""sema1 review (compiler-1019): property-table vs runtime check.

For every element kind `dilc --dump-schema` lists, writes a .dil that assigns
each writable plain-typed property (Sink::Field / Sink::Accessor / Sink::Size
with an int/real/bool/string/color type) a literal of its type and reads every
polled one (Sink::Poll) into a typed property, wrapped in the context the kind
needs (a validator inside a TextInput, a path step inside a ShapePath, ...).
Then compiles each with build\\dilc-host\\dilc.exe and syntax-checks the
generated C++ with the NDK clang: a PropSpec whose `field` names a runtime
member that does not exist (or has another type) shows up as a clang error,
and a spec sema itself refuses shows up as a dilc error.

Types and sinks are read from the PropSpec tables in dil/compiler/dil_sema.cpp
(lines 1..3200); a name that appears in several tables with different
type/sink is skipped (noted in the summary).

Usage: python gen_schema_probes.py [--only Kind,Kind] [--no-clang]
Outputs: tests/regress/compiler-1019/sema1/schema/schema_<Kind>.dil
         build/compiler-1019/sema1/schema-out/  (dilc output + clang logs)
         build/compiler-1019/sema1/schema-summary.txt
"""
import os, re, subprocess, sys, glob

ROOT = r"."
SEMA = os.path.join(ROOT, "dil", "compiler", "dil_sema.cpp")
DILC = os.path.join(ROOT, "build", "dilc-host", "dilc.exe")
HERE = os.path.join(ROOT, "tests", "review", "compiler-1019", "sema1")
PROBES = os.path.join(HERE, "schema")
OUT = os.path.join(ROOT, "build", "compiler-1019", "sema1", "schema-out")
CONTROLS_OUT = os.path.join(ROOT, "build", "compiler-1019", "sema1", "out")  # generated controls live here

SPEC_RE = re.compile(
    r'\{\s*"([^"]+)",\s*TypeKind::(\w+),\s*(true|false),\s*(true|false),\s*Sink::(\w+),\s*"([^"]*)"'
)
TABLE_RE = re.compile(r'const PropSpec (k\w+)\[\]')

# The tables find_spec() reads for a kind, nearest first (mirrors dil_sema.cpp
# find_spec, ~3177). A name is looked up here before falling back to "every
# table agrees". kCommon last, for the item kinds.
ITEM_COMMON = ["kAttached", "kAnchors", "kMirroring", "kAccessible", "kToolTip", "kCommon"]
KIND_TABLES = {
    "Item": ["kFree"], "Rectangle": ["kFree", "kPanel"], "Text": ["kText"], "TextInput": ["kTextInput"],
    "TextEdit": ["kTextEdit"], "MouseArea": ["kMouseArea", "kFree"], "MultiPointTouchArea": ["kMultiPointTouchArea", "kFree"],
    "DropArea": ["kDropArea", "kFree"], "Loader": ["kLoader", "kFree"], "Canvas": ["kCanvas", "kFree"],
    "Flickable": ["kFlickable", "kFlickState", "kFree", "kPanel"],
    "ListView": ["kListView", "kFlickable", "kFlickState", "kFree", "kPanel"],
    "GridView": ["kGridView", "kListView", "kFlickable", "kFlickState", "kFree", "kPanel"],
    "MasonryView": ["kMasonryView", "kListView", "kFlickable", "kFlickState", "kFree", "kPanel"],
    "ScrollView": ["kScrollView", "kFlickState", "kFlickable", "kPanel"], "StackLayout": ["kStackLayout", "kPanel"],
    "Row": ["kPositioner", "kDirection", "kPanel"], "Column": ["kPositioner", "kPanel"],
    "Flow": ["kPositioner", "kDirection", "kFlowOnly", "kPanel"], "Grid": ["kPositioner", "kDirection", "kGridOnly", "kPanel"],
    "VerticalLayout": ["kBoxLayout", "kPanel"], "HorizontalLayout": ["kBoxLayout", "kPanel"],
    "ColumnLayout": ["kBoxLayout", "kPanel"], "RowLayout": ["kBoxLayout", "kPanel"], "GridLayout": ["kGridLayout", "kPanel"],
    "Image": ["kImage"], "BorderImage": ["kBorderImage"], "AnimatedImage": ["kAnimatedImage"],
    "RectangularGlow": ["kGlow"], "DocumentPage": ["kDocumentPage"], "MultiEffect": ["kMultiEffectItem", "kMultiEffect"],
    "LayerMultiEffect": ["kMultiEffect"], "LinearGradient": ["kLinearGradientItem"],
    "RadialGradient": ["kRadialGradientItem"], "ConicalGradient": ["kConicalGradientItem"],
    "Timer": ["kTimer"], "Shortcut": ["kShortcut"], "FontLoader": ["kFontLoader"], "FontMetrics": ["kFontMetrics"],
    "TextMetrics": ["kTextMetrics"], "Gradient": ["kGradient"], "GradientStop": ["kGradientStop"], "Shape": ["kShape"],
    "ShapePath": ["kShapePath"], "PathMove": ["kPathPoint"], "PathLine": ["kPathPoint"], "PathCurve": ["kPathPoint"],
    "PathQuad": ["kPathQuad"], "PathCubic": ["kPathCubic"], "PathArc": ["kPathArc"], "PathSvg": ["kPathSvg"],
    "PathAngleArc": ["kPathAngleArc"], "PathRectangle": ["kPathRectangle"], "PathPolyline": ["kPathPolyline"],
    "PathMultiline": ["kPathMultiline"], "PathText": ["kPathText"], "ShapeLinearGradient": ["kShapeLinearGradient"],
    "ShapeRadialGradient": ["kShapeRadialGradient"], "ShapeConicalGradient": ["kShapeConicalGradient"],
    "TapHandler": ["kHandlerCommon", "kTapHandler"], "DragHandler": ["kHandlerCommon", "kDragHandler"],
    "PinchHandler": ["kHandlerCommon", "kPinchHandler"], "WheelHandler": ["kHandlerCommon", "kWheelHandler"],
    "HoverHandler": ["kHandlerCommon", "kHoverHandler"], "IntValidator": ["kIntValidator"],
    "DoubleValidator": ["kDoubleValidator"], "ScrollBar": ["kScrollBar"], "ScrollIndicator": ["kScrollBar"],
    "NumberAnimation": ["kPropertyAnim", "kAnimation", "kNumberAnim"], "PropertyAnimation": ["kPropertyAnim", "kAnimation", "kNumberAnim"],
    "ColorAnimation": ["kPropertyAnim", "kAnimation", "kColorAnim"], "RotationAnimation": ["kRotationAnim", "kPropertyAnim", "kAnimation", "kNumberAnim"],
    "SpringAnimation": ["kSpringAnim", "kPropertyAnim", "kAnimation"], "SmoothedAnimation": ["kSmoothedAnim", "kPropertyAnim", "kAnimation"],
    "PauseAnimation": ["kAnimation", "kPauseAnim"], "SequentialAnimation": ["kAnimation"], "ParallelAnimation": ["kAnimation"],
    "Behavior": ["kBehavior"], "Transition": ["kTransition"],
}
NOT_ITEMS = {"Timer", "Shortcut", "FontLoader", "FontMetrics", "TextMetrics", "Gradient", "GradientStop", "ShapePath",
             "PathMove", "PathLine", "PathCurve", "PathQuad", "PathCubic", "PathArc", "PathSvg", "PathAngleArc",
             "PathRectangle", "PathPolyline", "PathMultiline", "PathText", "ShapeLinearGradient", "ShapeRadialGradient",
             "ShapeConicalGradient", "TapHandler", "DragHandler", "PinchHandler", "WheelHandler", "HoverHandler",
             "IntValidator", "DoubleValidator", "ScrollBar", "ScrollIndicator", "NumberAnimation", "PropertyAnimation",
             "ColorAnimation", "RotationAnimation", "SpringAnimation", "SmoothedAnimation", "PauseAnimation",
             "SequentialAnimation", "ParallelAnimation", "Behavior", "Transition", "LayerMultiEffect"}
# Refused together with `radius` (one of four bars cannot follow a rounded corner): tested by hand.
SIDE_BORDERS = {"border.left", "border.top", "border.right", "border.bottom"}

# Names shared by every item kind: tested by hand elsewhere, skipped here so the
# per-kind files stay about the kind's own table.
SHARED_PREFIXES = ("anchors.", "Layout.", "Accessible.", "Drag.", "Keys.", "KeyNavigation.",
                   "ToolTip.", "LayoutMirroring.", "layer.")
SHARED_NAMES = {"clipRadius", "topLeftClipRadius", "topRightClipRadius", "bottomRightClipRadius",
                "bottomLeftClipRadius"}

LIT = {"Int": "1", "Real": "1.5", "Bool": "true", "String": '"x"', "Color": '"#ff0000"'}
DILTYPE = {"Int": "int", "Real": "real", "Bool": "bool", "String": "string", "Color": "color"}

# How each kind is written: a template with {ID}, {PROPS} (assignments, one per
# line) and the surrounding context. {READS} go on the root as typed properties.
WRAP = {}
def item(kind, extra=""):
    WRAP[kind] = "    " + kind + " {\n        id: {ID}\n" + extra + "{PROPS}    }\n"
for k in ["Rectangle", "Item", "Text", "Image", "BorderImage", "AnimatedImage", "TextInput", "TextEdit",
          "MouseArea", "MultiPointTouchArea", "DropArea", "Flickable", "ListView", "GridView", "MasonryView",
          "StackLayout", "Row", "Column", "Flow", "Grid", "VerticalLayout", "HorizontalLayout", "GridLayout",
          "ColumnLayout", "RowLayout", "Loader", "Canvas", "RectangularGlow", "DocumentPage",
          "LinearGradient", "RadialGradient", "ConicalGradient", "Timer", "Shortcut", "FontLoader",
          "FontMetrics", "TextMetrics"]:
    item(k)
WRAP["ListView"] = "    ListView {\n        id: {ID}\n        model: 3\n        delegate: Text { text: \"r\" }\n{PROPS}    }\n"
WRAP["GridView"] = "    GridView {\n        id: {ID}\n        model: 3\n        delegate: Text { text: \"r\" }\n{PROPS}    }\n"
WRAP["MasonryView"] = "    MasonryView {\n        id: {ID}\n        model: 3\n        delegate: Text { text: \"r\" }\n{PROPS}    }\n"
WRAP["ScrollView"] = "    ScrollView {\n        id: {ID}\n{PROPS}        Rectangle { width: 10; height: 10 }\n    }\n"
WRAP["Shape"] = "    Shape {\n        id: {ID}\n{PROPS}        ShapePath { PathLine { x: 10; y: 10 } }\n    }\n"
WRAP["MultiEffect"] = "    Rectangle { id: srcr; width: 10; height: 10 }\n    MultiEffect {\n        id: {ID}\n        source: srcr\n{PROPS}    }\n"
WRAP["ShapePath"] = "    Shape {\n        ShapePath {\n            id: {ID}\n{PROPS}            PathLine { x: 10; y: 10 }\n        }\n    }\n"
for k in ["PathMove", "PathLine", "PathQuad", "PathCubic", "PathArc", "PathSvg", "PathAngleArc",
          "PathRectangle", "PathPolyline", "PathMultiline", "PathCurve", "PathText"]:
    WRAP[k] = "    Shape {\n        ShapePath {\n            " + k + " {\n                id: {ID}\n{PROPS}            }\n        }\n    }\n"
for k in ["ShapeLinearGradient", "ShapeRadialGradient", "ShapeConicalGradient"]:
    WRAP[k] = ("    Shape {\n        ShapePath {\n            fillGradient: " + k[5:] +
               " {\n                id: {ID}\n{PROPS}                GradientStop { position: 0; color: \"red\" }\n"
               "                GradientStop { position: 1; color: \"blue\" }\n            }\n            PathLine { x: 10; y: 10 }\n        }\n    }\n")
WRAP["Gradient"] = "    Rectangle {\n        gradient: Gradient {\n            id: {ID}\n{PROPS}            GradientStop { position: 0; color: \"red\" }\n        }\n    }\n"
WRAP["GradientStop"] = "    Rectangle {\n        gradient: Gradient {\n            GradientStop {\n                id: {ID}\n{PROPS}            }\n        }\n    }\n"
for k in ["TapHandler", "DragHandler", "PinchHandler", "WheelHandler", "HoverHandler"]:
    WRAP[k] = "    Rectangle {\n        width: 10; height: 10\n        " + k + " {\n            id: {ID}\n{PROPS}        }\n    }\n"
for k in ["IntValidator", "DoubleValidator"]:
    WRAP[k] = "    TextInput {\n        validator: " + k + " {\n            id: {ID}\n{PROPS}        }\n    }\n"
WRAP["RegularExpressionValidator"] = "    TextInput {\n        validator: RegularExpressionValidator {\n            id: {ID}\n            regularExpression: /a+/\n        }\n    }\n"
for k in ["ScrollBar", "ScrollIndicator"]:
    WRAP[k] = "    Flickable {\n        width: 10; height: 10\n        " + k + ".vertical: " + k + " {\n            id: {ID}\n{PROPS}        }\n    }\n"
WRAP["LayerMultiEffect"] = "    Rectangle {\n        width: 10; height: 10\n        layer.enabled: true\n        layer.effect: MultiEffect {\n            id: {ID}\n{PROPS}        }\n    }\n"
WRAP["NumberAnimation"] = "    Rectangle { id: anr; width: 10; height: 10 }\n    NumberAnimation {\n        id: {ID}\n        target: anr\n        property: \"x\"\n        to: 10\n{PROPS}    }\n"
WRAP["PropertyAnimation"] = WRAP["NumberAnimation"].replace("NumberAnimation", "PropertyAnimation")
WRAP["SpringAnimation"] = WRAP["NumberAnimation"].replace("NumberAnimation", "SpringAnimation")
WRAP["SmoothedAnimation"] = WRAP["NumberAnimation"].replace("NumberAnimation", "SmoothedAnimation")
WRAP["ColorAnimation"] = WRAP["NumberAnimation"].replace("NumberAnimation", "ColorAnimation").replace('"x"', '"color"').replace("to: 10", 'to: "#00ff00"')
WRAP["RotationAnimation"] = WRAP["NumberAnimation"].replace("NumberAnimation", "RotationAnimation").replace('"x"', '"rotation"')
WRAP["PauseAnimation"] = "    SequentialAnimation {\n        PauseAnimation {\n            id: {ID}\n{PROPS}        }\n    }\n"
WRAP["SequentialAnimation"] = "    SequentialAnimation {\n        id: {ID}\n{PROPS}        PauseAnimation { duration: 10 }\n    }\n"
WRAP["ParallelAnimation"] = "    ParallelAnimation {\n        id: {ID}\n{PROPS}        PauseAnimation { duration: 10 }\n    }\n"
WRAP["Behavior"] = "    Rectangle {\n        width: 10; height: 10\n        Behavior on x {\n            id: {ID}\n{PROPS}            NumberAnimation { duration: 10 }\n        }\n    }\n"
WRAP["Transition"] = ("    Rectangle {\n        id: trr; width: 10; height: 10\n        states: [ State { name: \"a\" } ]\n"
                      "        transitions: [ Transition {\n            id: {ID}\n{PROPS}            PauseAnimation { duration: 10 }\n        } ]\n    }\n")

# Reads of polled properties: `property <t> r_<n>: <id>.<name>` on the root.
def main():
    only = None
    no_clang = False
    for i, a in enumerate(sys.argv[1:]):
        if a == "--only":
            only = set(sys.argv[i + 2].split(","))
        if a == "--no-clang":
            no_clang = True

    specs = {}   # name -> set of (type, sink)
    tables = {}  # table -> {name: (type, sink)}
    table = "k?"
    with open(SEMA, encoding="utf-8", errors="replace") as f:
        for n, line in enumerate(f, 1):
            if n > 3200:
                break
            tm = TABLE_RE.search(line)
            if tm:
                table = tm.group(1)
            for m in SPEC_RE.finditer(line):
                specs.setdefault(m.group(1), set()).add((m.group(2), m.group(5)))
                tables.setdefault(table, {}).setdefault(m.group(1), (m.group(2), m.group(5)))
    # The font fields shared through DIL_FONT_HOLDER_PROPS sit on one #define line.
    for t in ("kFontMetrics", "kTextMetrics"):
        for nm, ts in tables.get("kFontLoader", {}).items():
            if nm.startswith("font.") or nm == "pixelSize":
                tables.setdefault(t, {}).setdefault(nm, ts)

    def lookup(kind, name):
        order = list(KIND_TABLES.get(kind, [])) + ([] if kind in NOT_ITEMS else ITEM_COMMON)
        for t in order:
            if name in tables.get(t, {}):
                return tables[t][name]
        cands = specs.get(name)
        if cands and len(cands) == 1:
            return next(iter(cands))
        return None

    schema = {}
    out = subprocess.run([DILC, "--dump-schema"], capture_output=True, text=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 2:
            schema.setdefault(parts[0], []).append(parts[1])

    os.makedirs(PROBES, exist_ok=True)
    os.makedirs(OUT, exist_ok=True)
    summary = []
    skipped_amb = {}
    clang = None
    if not no_clang:
        sdk = os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or \
              os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk")
        ndks = sorted(glob.glob(os.path.join(sdk, "ndk", "*")), key=lambda p: [int(x) for x in os.path.basename(p).split(".") if x.isdigit()])
        if ndks:
            clang = os.path.join(ndks[-1], "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "clang++.exe")

    for kind in sorted(schema):
        if only and kind not in only:
            continue
        if kind not in WRAP:
            summary.append(f"{kind}: no wrapper (not generated)")
            continue
        props, reads, amb = [], [], []
        for name in schema[kind]:
            if name.startswith(SHARED_PREFIXES) or name in SHARED_NAMES or name in SIDE_BORDERS:
                continue
            found = lookup(kind, name)
            if not found:
                if name in specs:
                    amb.append(name)
                continue
            t, sink = found
            if t not in LIT:
                continue
            # The wrapper writes these itself (an animation's `to`), or the
            # kind refuses them in the wrapper's context (a PauseAnimation
            # inside a SequentialAnimation runs when the sequence does).
            if name == "to" and "to:" in WRAP[kind]:
                continue
            if kind == "PauseAnimation" and name in ("running", "paused"):
                continue
            if sink in ("Field", "Accessor", "Size"):
                props.append(f"        {name}: {LIT[t]}\n")
                if sink == "Accessor":
                    reads.append((name, t))
            elif sink == "Poll":
                reads.append((name, t))
        if amb:
            skipped_amb[kind] = amb
        eid = "e_" + kind.lower()
        body = WRAP[kind].replace("{ID}", eid).replace("{PROPS}", "".join(props))
        read_lines = ""
        for i, (name, t) in enumerate(reads):
            read_lines += f"    property {DILTYPE[t]} r_{i}: {eid}.{name}\n"
        text = ("// Generated by gen_schema_probes.py (sema1 review): every plain-typed property of "
                + kind + "\n// assigned a literal of its type, every polled one read back.\n"
                "Main : Item {\n    width: 300; height: 300\n" + read_lines + body + "}\n")
        path = os.path.join(PROBES, f"schema_{kind}.dil")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        r = subprocess.run([DILC, path, "-o", OUT, "--controls", os.path.join(ROOT, "dil", "controls"),
                            "--style", "material", "--accessibility"], capture_output=True, text=True)
        log = (r.stdout + r.stderr).strip()
        with open(os.path.join(OUT, f"schema_{kind}.dilc.txt"), "w", encoding="utf-8") as f:
            f.write(log + "\n")
        if r.returncode != 0:
            first = log.splitlines()[0] if log else ""
            summary.append(f"{kind}: dilc exit {r.returncode}: {first}")
            continue
        if clang:
            cpp = os.path.join(OUT, f"schema_{kind}.dil.cpp")
            c = subprocess.run([clang, "--target=aarch64-linux-android24", "-fsyntax-only", "-std=c++17",
                                "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-I" + ROOT, "-I" + OUT,
                                "-I" + CONTROLS_OUT, cpp], capture_output=True, text=True)
            clog = (c.stdout + c.stderr).strip()
            with open(os.path.join(OUT, f"schema_{kind}.clang.txt"), "w", encoding="utf-8") as f:
                f.write(clog + "\n")
            if c.returncode != 0 or clog:
                errs = [l for l in clog.splitlines() if "error:" in l]
                summary.append(f"{kind}: clang exit {c.returncode}: {len(errs)} error line(s): " + (errs[0] if errs else clog.splitlines()[0]))
                continue
        summary.append(f"{kind}: ok ({len(props)} writes, {len(reads)} reads)")

    with open(os.path.join(ROOT, "build", "compiler-1019", "sema1", "schema-summary.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(summary) + "\n\nskipped (ambiguous name across tables):\n")
        for k, v in skipped_amb.items():
            f.write(f"  {k}: {', '.join(v)}\n")
    print("\n".join(summary))
    print("\nambiguous names skipped:", sum(len(v) for v in skipped_amb.values()))

if __name__ == "__main__":
    main()

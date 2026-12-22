# Writes the pass-2 regression cases that are too bulky or too byte-exact to
# keep by hand (dilc review pass 2, 2026-10-18). The rest of cases\parse_*.dil
# is written directly. Run from anywhere; writes next to itself into cases\.
import os

here  = os.path.dirname(os.path.abspath(__file__))
cases = os.path.join(here, "cases")
os.makedirs(cases, exist_ok=True)

# Finding 2: element-level else-if chains capped at 400, like `?:` chains, while
# each branch cloned every condition before it; since the dilc review of
# 2026-11-01 a chain is picked once, linearly, and 410 branches compile.
parts = ["// expect: ok\n",
         "// Was refused past 400 branches while each branch cloned every condition before it;\n",
         "// chains of three or more are picked once now, linear (dilc review 2026-11-01).\n",
         "Main : Item {\n    property int n: 0\n",
         "    if n == 0 { Item { } }\n"]
for i in range(1, 410):
    parts.append("    else if n == %d { Item { } }\n" % i)
parts.append("}\n")
with open(os.path.join(cases, "parse_ifchain_cap.dil"), "w", newline="\n") as f:
    f.write("".join(parts))

# Finding 9: >256 independent sibling DelegateModels with Package delegates
# used to trip "DelegateModel Packages nest without end" with zero nesting.
parts = ["// expect: ok\n",
         "struct R { name: string }\n\n",
         "Case : Item {\n",
         "    id: root\n",
         "    property list<R> rows: [R { name: \"a\" }]\n"]
for i in range(260):
    parts.append("    DelegateModel { id: dm%d\n"
                 "        model: root.rows\n"
                 "        delegate: Package { Item { Package.name: \"col\"; width: 10; height: 10 } }\n"
                 "    }\n"
                 "    ListView { width: 10; height: 10; model: dm%d.parts.col }\n" % (i, i))
parts.append("}\n")
with open(os.path.join(cases, "parse_pkg_siblings_ok.dil"), "w", newline="\n") as f:
    f.write("".join(parts))

# Finding 7: a template literal in a CRLF file keeps no '\r'. Written in
# binary so no checkout or editor quietly reverts the line endings.
crlf = ("// expect: ok\r\n"
        "Case : Item {\r\n"
        "    property string s: `line1\r\n"
        "line2`\r\n"
        "}\r\n")
with open(os.path.join(cases, "parse_crlf_template.dil"), "wb") as f:
    f.write(crlf.encode("ascii"))

print("written")

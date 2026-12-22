# P2 probe generator (pass 2 of the dilc compiler review, 2026-10-18).
# Writes three inputs next to itself:
#   parse_ifchain_<n>.dil   - n element-level `else if` branches; if_blocks()
#                             has no kChainLimit and clones all earlier
#                             conditions into each branch -> O(n^2) suspected.
#   parse_many_dms.dil      - 300 sibling DelegateModels, each with a Package
#                             delegate; split_packages() serves ONE DM per
#                             round and errors past 256 rounds, so 300
#                             independent DMs should spuriously say
#                             "Packages nest without end". Since the fix each
#                             DM is written complete -- a model, and a view
#                             over its part -- so the file compiles clean
#                             rather than stopping at sema's "needs a model".
#   parse_crlf_template.dil - CRLF file with a template literal across lines;
#                             template_lit() escapes '\n' but passes the '\r'
#                             through raw into the string value.
import os

here = os.path.dirname(os.path.abspath(__file__))

for n in (1000, 2000, 4000):
    parts = ["Main : Item {\n    property int n: 0\n"]
    parts.append("    if n == 0 { Item { } }\n")
    for i in range(1, n):
        parts.append("    else if n == %d { Item { } }\n" % i)
    parts.append("}\n")
    with open(os.path.join(here, "parse_ifchain_%d.dil" % n), "w", newline="\n") as f:
        f.write("".join(parts))

parts = ["struct R { name: string }\n\n"
         "Main : Item {\n"
         "    id: root\n"
         "    property list<R> rows: [R { name: \"a\" }]\n"]
for i in range(300):
    parts.append("    DelegateModel { id: dm%d\n"
                 "        model: root.rows\n"
                 "        delegate: Package { Item { Package.name: \"col\"; width: 10; height: 10 } }\n"
                 "    }\n"
                 "    ListView { width: 10; height: 10; model: dm%d.parts.col }\n" % (i, i))
parts.append("}\n")
with open(os.path.join(here, "parse_many_dms.dil"), "w", newline="\n") as f:
    f.write("".join(parts))

crlf = ("Main : Item {\r\n"
        "    property string s: `line1\r\n"
        "line2`\r\n"
        "}\r\n")
with open(os.path.join(here, "parse_crlf_template.dil"), "wb") as f:
    f.write(crlf.encode("ascii"))

print("written")

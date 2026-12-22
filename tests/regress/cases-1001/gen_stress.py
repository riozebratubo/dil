# Writes generated probes: a component with 300 chained properties (masks
# wider than one word), an expression 20000 terms long and nesting 20000
# deep (dilc's recursion), a file with a BOM and one with CRLF.
import os
here = os.path.dirname(os.path.abspath(__file__))
gen = os.path.join(here, "..", "..", "..", "build", "dil-review-1001", "gen")
os.makedirs(gen, exist_ok=True)

def write(name, text, newline="\n", bom=False):
    data = text.replace("\n", newline).encode("utf-8")
    if bom:
        data = b"\xef\xbb\xbf" + data
    with open(os.path.join(gen, name), "wb") as f:
        f.write(data)

props = ["    property int p0: 1"]
for i in range(1, 300):
    props.append("    property int p%d: p%d + 1" % (i, i - 1))
write("g01_many_props.dil", "G01 : Item {\n" + "\n".join(props) +
      "\n    Text { text: \"{p299}\" }\n}\n")

for n in (2000, 20000, 200000):
    write("g02_long_sum_%d.dil" % n, "G02 : Item {\n    property int s: " +
          " + ".join(["1"] * n) + "\n}\n")
    write("g03_deep_parens_%d.dil" % n, "G03 : Item {\n    property int s: " +
          "(" * n + "1" + ")" * n + "\n}\n")
    write("g04_deep_unary_%d.dil" % n, "G04 : Item {\n    property int s: " +
          "-" + " -" * n + "1\n}\n")
    write("g05_deep_elements_%d.dil" % n, "G05 : Item {\n" + "Item {\n" * n +
          "}\n" * n + "}\n")
    write("g06_deep_blocks_%d.dil" % n, "G06 : Item {\n    function f() {\n" +
          "{" * n + "}" * n + "\n    }\n}\n")
    write("g07_deep_ternary_%d.dil" % n, "G07 : Item {\n    property bool b: true\n"
          "    property int s: " + "b ? 1 : " * n + "0\n}\n")
    write("g08_deep_list_%d.dil" % n, "G08 : Item {\n    function f() { let x = " +
          "[" * n + "]" * n + " }\n}\n")
    write("g13_deep_index_%d.dil" % n, "G13 : Item {\n    property list<int> xs\n"
          "    property int s: " + "xs[" * n + "0" + "]" * n + "\n}\n")

write("g09_bom.dil", "G09 : Item {\n    property int a: 1\n}\n", bom=True)
write("g10_crlf.dil", "// comment\nG10 : Item {\n    property string a: \"x\"\n"
      "    function f() -> int {\n        return\n    }\n"
      "    /* block\n comment */\n    Text { text: `a\n${a}` }\n}\n", newline="\r\n")
write("g11_empty.dil", "")
write("g12_only_comment.dil", "// nothing\n/* at all */\n")
print("written to", gen)

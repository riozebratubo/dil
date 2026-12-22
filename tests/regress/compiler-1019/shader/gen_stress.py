"""dilc compiler review 2026-10-19, area `shader`: writes the robustness probes
(deep recursion in the shader front end / writers, and a large token count for
the HLSL rewrite's quadratic close-flush) next to this script. Each is a
complete .dil with one ShaderEffect fragment.

    python -I gen_stress.py
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))

HEAD = """// stress probe, written by gen_stress.py (dilc review 2026-10-19, shader)
Case : Item {
    Rectangle {
        width: 40; height: 40
        ShaderEffect {
            u0: 0.5
            fragment {
void main()
{
"""
TAIL = """}
            }
        }
    }
}
"""


def write(name, body):
    path = os.path.join(HERE, name)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(HEAD + body + TAIL)
    print("wrote", name, os.path.getsize(path), "bytes")


# 1. nested parentheses: parse_binary -> parse_unary -> parse_postfix ->
#    parse_primary -> parse_expr -> parse_assign -> parse_cond -> parse_binary
#    recurse once per level, then rv() in every writer.
for n in (200, 500, 2000, 10000):
    write("stress_parens_%d.dil" % n,
          "    float x = u0;\n    float y = %sx%s;\n    fColor = vec4(y);\n" % ("(" * n, ")" * n))

# 2. a left-deep sum: parse is a loop, but has_side_effect(), the GLES
#    writer's rv(), const_expr(), the SPIR-V and MSL rv() all recurse down the
#    left spine.
for n in (2000, 5000, 20000):
    write("stress_chain_%d.dil" % n,
          "    float x = u0;\n    float y = " + " + ".join(["x"] * n) + ";\n    fColor = vec4(y);\n")

# 3. unary chains: parse_unary recurses directly.
for n in (2000, 20000):
    write("stress_unary_%d.dil" % n,
          "    float x = u0;\n    float y = " + "- " * n + "x;\n    fColor = vec4(y);\n")

# 4. nested blocks / ifs: parse_stmt -> parse_block recursion, then stmt().
for n in (500, 5000):
    write("stress_blocks_%d.dil" % n,
          "    float x = u0;\n" + "    if (x > 0.0) {\n" * n + "        x += 1.0;\n" + "    }\n" * n +
          "    fColor = vec4(x);\n")

# 5. many tokens, shallow: the HLSL rewrite's flush_closes() walks every
#    earlier token for each token (O(n^2)); the other backends are linear.
for stmts in (3000, 12000):
    write("stress_tokens_%d.dil" % stmts,
          "    float x = u0;\n" + "    x = x * 1.0 + 0.5;\n" * stmts + "    fColor = vec4(x);\n")

# Splices a block of new code into a file between two markers (the start
# marker's line through the line before the end marker). Used for the
# controls-1121c EditableToolBar fixes.
#   python splice.py <file> <new-code-file> "<start marker>" "<end marker>"
import sys

path, inc, start, end = sys.argv[1:5]
src = open(path, encoding="utf-8", newline="").read()
new = open(inc, encoding="utf-8", newline="").read()
a = src.index(start)
b = src.index(end, a)
if not new.endswith("\n"):
    new += "\n"
out = src[:a] + new + "\n" + src[b:]
open(path, "w", encoding="utf-8", newline="").write(out)
print("replaced", b - a, "chars with", len(new))

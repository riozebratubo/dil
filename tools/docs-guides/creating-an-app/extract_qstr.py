"""A stand-in for `dilc --extract-strings` on screens that use routes or
requests.

dilc's --extract-strings checks each file the way a build does, but it takes no
--routes/--requests/--queries, so a screen that calls Nav.* or names a Request
fails with "unknown name 'Nav'" and no .pot is written (noted 2026-10-19).
This reads the literal dTr("...") calls with a regular expression instead.

    python tools/docs-guides/creating-an-app/extract_qstr.py out.pot ui/*.dil

A call with a third argument (dTr("%n day(s)", "", n)) is written as a plural
entry. dTranslate() is not handled; Habits does not use it.
"""

import re
import sys

CALL = re.compile(r'dTr\(\s*"((?:[^"\\]|\\.)*)"\s*(,\s*"((?:[^"\\]|\\.)*)"\s*,)?')


def main() -> int:
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    seen = {}
    order = []
    for path in sys.argv[2:]:
        with open(path, encoding="utf-8") as f:
            for n, line in enumerate(f, 1):
                for m in CALL.finditer(line):
                    key = (m.group(1), m.group(3) or "", m.group(2) is not None)
                    if key not in seen:
                        seen[key] = []
                        order.append(key)
                    seen[key].append(f"{path.replace(chr(92), '/')}:{n}")
    with open(sys.argv[1], "w", encoding="utf-8", newline="\n") as out:
        out.write('msgid ""\nmsgstr ""\n"Content-Type: text/plain; charset=UTF-8\\n"\n\n')
        for text, comment, plural in order:
            out.write("#: " + " ".join(seen[(text, comment, plural)]) + "\n")
            if comment:
                out.write(f'msgctxt "{comment}"\n')
            out.write(f'msgid "{text}"\n')
            if plural:
                out.write(f'msgid_plural "{text}"\nmsgstr[0] ""\nmsgstr[1] ""\n\n')
            else:
                out.write('msgstr ""\n\n')
    print(f"{sys.argv[1]}: {len(order)} strings")
    return 0


if __name__ == "__main__":
    sys.exit(main())

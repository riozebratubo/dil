"""Fails when a Qt or QML name is in a file or a file's path outside the places
that are allowed to name them.

    python dil/convert/no-qt-check.py                 counts per folder
    python dil/convert/no-qt-check.py --list dil/app  the lines, under a path
    python dil/convert/no-qt-check.py --names         how often each name occurs

Looks at every file git tracks or would add (not ignored ones). Exit 1 when
anything is found.
"""
import argparse
import collections
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# The converter, its guides and tools, and the Qt Test lookalike.
ALLOWED_PREFIXES = ("dil/convert/",)
# The last one is Spanish hyphenation data, where "2qt" is a pattern.
ALLOWED_FILES = {"dil/test/compat/qtest.h", "tests/text-layout/hyph/hyph-es.pat.txt"}

NAME = re.compile(
    r"""
    (?=[Qq])(?:                                   # every name starts so: a fast way past the rest
    Qt(?![a-z])                                   # Qt, QtQuick, Qt6
  | (?<![A-Za-z])qt(?![a-z])                      # qt, qt_Matrix, qt2dil, qt-golden
  | (?<![A-Za-z])[Qq]t(?=material|quick|core|gui|test|widgets|declarative)
  | (?<![A-Za-z])QT(?![A-Za-z])                   # QT_VERSION, DILC_BUILD_QT2DIL
  | (?i:qml)
  | (?<![A-Za-z0-9])Q_[A-Z_]{3,}                  # Q_OBJECT, Q_PROPERTY
  | (?<![A-Za-z0-9_])Q[A-Z][a-z]\w*               # QString, QColor: see is_qt_name()
  | (?<![A-Za-z0-9_])qsTr(?:Id)?(?![a-z])
  | (?<![A-Za-z0-9_])qreal(?![a-z])
  | (?<![A-Za-z0-9_])q(?:Round|Bound|Max|Min|Abs|Ceil|Floor|FuzzyCompare|FuzzyIsNull|Debug|Warning|Critical|Fatal)(?![a-z])
  | (?<![A-Za-z0-9_])qrc(?![a-z])
    )
    """,
    re.VERBOSE,
)

# A name of a class's shape counts only when Qt has it (qt-class-names.txt: the
# class headers of Qt 6.11) or it is in one of Qt's own families; the query
# compiler's QExpr, QKind and the like are not Qt's.
CLASSES = frozenset((Path(__file__).parent / "qt-class-names.txt").read_text(encoding="utf-8").split())
FAMILIES = ("QQuick", "QQml", "QAbstract", "QJni", "QPlatform")
CLASS_SHAPE = re.compile(r"Q[A-Z][a-z]")


def is_qt_name(name):
    if not CLASS_SHAPE.match(name) or name.startswith("Qml"):
        return True
    return name in CLASSES or name.startswith(FAMILIES)


def allowed(path):
    return (path in ALLOWED_FILES or path.startswith(ALLOWED_PREFIXES)
            or "third_party/" in path)


def files():
    out = subprocess.check_output(
        ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"], cwd=ROOT)
    return sorted(p for p in out.decode("utf-8").split("\0") if p and not allowed(p))


# A desktop environment's own name, which only looks like one.
NOT_QT = re.compile(r"\b(?:LXQt|IN_Q_OVERFLOW)\b")


def names_in(text):
    text = NOT_QT.sub("", text)
    return [m.group(0) for m in NAME.finditer(text) if is_qt_name(m.group(0))]


def hits():
    """(path, line number or 0 for the path itself, line, names)."""
    for path in files():
        found = names_in(path)
        if found:
            yield path, 0, path, found
        try:
            data = (ROOT / path).read_bytes()
        except OSError:
            continue  # deleted but not yet staged
        if b"\0" in data:
            continue  # binary
        for number, line in enumerate(data.decode("utf-8", "replace").split("\n"), 1):
            found = names_in(line)
            if found:
                yield path, number, line.rstrip("\r"), found


def folder(path):
    parts = path.split("/")
    return "/".join(parts[:2]) if len(parts) > 2 else parts[0] if len(parts) > 1 else "(root)"


def main():
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    args.add_argument("--list", metavar="PATH", help="print the lines under this path")
    args.add_argument("--names", action="store_true", help="count each name")
    opts = args.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")

    lines = collections.Counter()
    paths = collections.Counter()
    seen = collections.defaultdict(set)
    names = collections.Counter()
    total = 0
    for path, number, line, found in hits():
        total += 1
        names.update(found)
        f = folder(path)
        (lines if number else paths)[f] += 1
        seen[f].add(path)
        under = opts.list and (path == opts.list or path.startswith(opts.list.rstrip("/") + "/"))
        if under:
            print(f"{path}:{number}: {line[:200]}" if number else f"{path} (the path)")

    if opts.names:
        for name, n in names.most_common():
            print(f"{n:7}  {name}")
    elif not opts.list:
        print(f"{'folder':40}{'files':>7}{'lines':>8}{'paths':>7}")
        for f in sorted(seen):
            print(f"{f:40}{len(seen[f]):7}{lines[f]:8}{paths[f]:7}")
        print(f"{'total':40}{sum(map(len, seen.values())):7}{sum(lines.values()):8}{sum(paths.values()):7}")
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Stage only some hunks of a file, leaving the working copy as it is.

Reads `git diff -U0 <file>` (hunks with no context, so unrelated changes never
share one), builds the file as HEAD plus only the hunks picked, and writes that
into the index (git hash-object -w + git update-index --cacheinfo). The working
file is never touched, so what was not picked stays as an unstaged change.

    python tools/git/stage_hunks.py --list an app's files
        numbers every hunk, with its header and first lines
    python tools/git/stage_hunks.py an app's files 3 4 5 9:4-25
        stages hunks 3, 4 and 5 whole, and of hunk 9 (an addition only) its
        added lines 4 to 25

Written 2026-12-01 to split an app's review-80 fixes from the sessions feature.
"""

import re
import subprocess
import sys

HDR = re.compile(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@")


def git(*args, data=None):
    return subprocess.run(["git", *args], input=data, capture_output=True, check=True).stdout


def hunks_of(path):
    text = git("diff", "-U0", "--no-color", "--", path).decode("utf-8", "surrogateescape")
    out, cur = [], None
    for line in text.split("\n"):
        m = HDR.match(line)
        if m:
            cur = {
                "header": line,
                "old": int(m.group(1)),
                "old_n": int(m.group(2)) if m.group(2) is not None else 1,
                "minus": [],
                "plus": [],
            }
            out.append(cur)
        elif cur is not None and line.startswith("-") and not line.startswith("---"):
            cur["minus"].append(line[1:])
        elif cur is not None and line.startswith("+") and not line.startswith("+++"):
            cur["plus"].append(line[1:])
        elif line.startswith("\\"):
            continue
    return out


def main():
    args = sys.argv[1:]
    if args and args[0] == "--list":
        for i, h in enumerate(hunks_of(args[1]), 1):
            first = (h["plus"] or h["minus"] or [""])[0].strip()
            print(f"{i:3}  {h['header'][:90]}  -{len(h['minus'])} +{len(h['plus'])}  {first[:70]}")
        return
    path, picks = args[0], args[1:]
    hunks = hunks_of(path)
    chosen = {}
    for p in picks:
        if ":" in p:
            n, span = p.split(":")
            a, b = (int(x) for x in span.split("-"))
            chosen[int(n)] = (a, b)
        else:
            chosen[int(p)] = None
    head = git("show", f"HEAD:{path}").decode("utf-8", "surrogateescape").split("\n")
    result, at = [], 1   # `at`: the next HEAD line (1-based) not yet copied
    for i, h in enumerate(hunks, 1):
        if i not in chosen:
            continue
        span = chosen[i]
        # An addition (-N,0) goes after HEAD line N; a change starts at line N.
        start = h["old"] + 1 if h["old_n"] == 0 else h["old"]
        result.extend(head[at - 1:start - 1])
        at = start
        if span is not None:
            if h["minus"]:
                sys.exit(f"hunk {i} removes lines: only whole, or an addition's lines, can be picked")
            result.extend(h["plus"][span[0] - 1:span[1]])
            continue
        if head[at - 1:at - 1 + h["old_n"]] != h["minus"]:
            sys.exit(f"hunk {i} does not match HEAD")
        at += h["old_n"]
        result.extend(h["plus"])
    result.extend(head[at - 1:])
    data = "\n".join(result).encode("utf-8", "surrogateescape")
    sha = git("hash-object", "-w", "--no-filters", "--stdin", data=data).decode().strip()
    mode = git("ls-files", "-s", "--", path).decode().split()[0]
    git("update-index", "--cacheinfo", f"{mode},{sha},{path}")
    print(f"{path}: staged {len(chosen)} of {len(hunks)} hunks")


if __name__ == "__main__":
    main()

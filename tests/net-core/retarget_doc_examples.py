# v13 stage 1: doc-examples.ps1 borrowed the demo's pictures and components from
# ui\, which is samples\demo\ now.
#
#     python tests\net-core\retarget_doc_examples.py

import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATH = os.path.join(ROOT, "tests", "runtime-platform", "doc-examples.ps1")

EDITS = [
    ("(Join-Path $root 'ui\\images')", "(Join-Path $root 'samples\\demo\\images')"),
    ('(Join-Path $root "ui\\$f")', '(Join-Path $root "samples\\demo\\$f")'),
    ('throw "dilc failed on ui\\$f"', 'throw "dilc failed on samples\\demo\\$f"'),
]


def main():
    text = open(PATH, encoding="utf-8").read()
    missed = 0
    for old, new in EDITS:
        if new in text:
            print("already applied:", new)
            continue
        if old not in text:
            print("NOT FOUND:", old)
            missed += 1
            continue
        text = text.replace(old, new)
        print("updated:", old)
    open(PATH, "w", encoding="utf-8", newline="\r\n").write(text)
    print(missed, "edit(s) not found")


if __name__ == "__main__":
    main()

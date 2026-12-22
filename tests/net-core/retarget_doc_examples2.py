# v13 stage 1, second pass: doc-examples.ps1 compiled the examples with src\ on
# the include path, for the one example whose `native` block includes
# "app_state.h". That header is samples\demo\app_state.h now.
#
#     python tests\net-core\retarget_doc_examples2.py

import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATH = os.path.join(ROOT, "tests", "runtime-platform", "doc-examples.ps1")

OLD = """"-I$root" "-I$out" "-I$(Join-Path $root 'src')" `"""
NEW = """"-I$root" "-I$out" "-I$(Join-Path $root 'samples\\demo')" `"""


def main():
    text = open(PATH, encoding="utf-8").read()
    if NEW in text:
        print("already applied")
        return
    if OLD not in text:
        print("NOT FOUND:", OLD)
        return
    open(PATH, "w", encoding="utf-8", newline="\r\n").write(text.replace(OLD, NEW))
    print("updated the example include path")


if __name__ == "__main__":
    main()

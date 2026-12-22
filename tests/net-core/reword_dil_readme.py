# v13 stage 1: the concrete claims in dil/README.md that named src/main.cpp or
# the old build directory.
#
# The illustrative example paths (ui/main_screen.dil and the like) are left as
# they are -- they read as "your screen" rather than as a claim about this
# repository. These six are claims, and they were wrong after the host moved.
#
#     python tests\net-core\reword_dil_readme.py

import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATH = os.path.join(ROOT, "dil", "README.md")

EDITS = [
    (
        "at once, for when the screen or the input queue goes away: `src/main.cpp` wraps\n"
        "the glue's command pump to call it before `APP_CMD_INPUT_CHANGED`,",
        "at once, for when the screen or the input queue goes away: `dil::Application`\n"
        "wraps the glue's command pump to call it before `APP_CMD_INPUT_CHANGED`,",
    ),
    (
        "changes the scale without a restart. src/main.cpp is the whole of it, including\n"
        "the surfaceless frame on `APP_CMD_STOP`.",
        "changes the scale without a restart. `dil/app/dil_app.cpp` is the whole of it,\n"
        "including the surfaceless frame on `APP_CMD_STOP`.",
    ),
    (
        "dil_add_preview(\n"
        "    ${CMAKE_CURRENT_SOURCE_DIR}/ui/main_screen.dil\n"
        "    NAMESPACE ui\n"
        "    INCLUDES  ${CMAKE_CURRENT_SOURCE_DIR}/src)\n"
        "```\n"
        "\n"
        "```\n"
        "cmake --build build/arm64-v8a --target preview\n"
        "```",
        "dil_add_preview(\n"
        "    ${CMAKE_CURRENT_SOURCE_DIR}/main_screen.dil\n"
        "    NAMESPACE ui\n"
        "    INCLUDES  ${CMAKE_CURRENT_SOURCE_DIR})\n"
        "```\n"
        "\n"
        "`dil_android_app()` calls it for an app's own `.dil` files already, so an app\n"
        "project writes none of this; it is here for a host that is not one.\n"
        "\n"
        "```\n"
        "cmake --build build/arm64-v8a-demo --target preview\n"
        "```",
    ),
    (
        "dilc ui/main_screen.dil -o build/arm64-v8a/gen --emit-to scratch/",
        "dilc main_screen.dil -o build/arm64-v8a-demo/gen --emit-to scratch/",
    ),
]


def main():
    text = open(PATH, encoding="utf-8").read()
    missed = 0
    for old, new in EDITS:
        if new in text:
            print("already applied:", new.splitlines()[0][:60])
            continue
        if old not in text:
            print("NOT FOUND:", old.splitlines()[0][:60])
            missed += 1
            continue
        text = text.replace(old, new)
        print("updated:", old.splitlines()[0][:60])
    open(PATH, "w", encoding="utf-8", newline="\n").write(text)
    print(missed, "edit(s) not found")


if __name__ == "__main__":
    main()

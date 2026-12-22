# v13 stage 1: reword the places that describe the old shared host.
#
# Until v13 every app ran on src/main.cpp, a host told which app it was by a
# compile definition. The host is DIL's now (dil/app/dil_app.h) and each app has
# five lines of main.cpp of its own, so the sentences that explained the old
# arrangement are wrong rather than merely dated.
#
#     python tests\net-core\reword_host_refs.py

import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

EDITS = [
    (
        "samples/notes/README.md",
        "own. It runs on the same host as the demo (`src/main.cpp`), which knows nothing\n"
        "about notes.",
        "own. The host is DIL's own `dil::Application` (`dil/app/dil_app.h`); all this\n"
        "app writes of C++ is the five lines of `main.cpp` that name its screen.",
    ),
    (
        "samples/notes/notes.dil",
        "// is `persist`. The host that runs it (src/main.cpp) is the same one the demo\n"
        "// uses, and knows nothing about notes.",
        "// is `persist`. The host is DIL's (dil::Application), and the app's own C++ is\n"
        "// the five lines of main.cpp that name this component.",
    ),
    (
        "samples/demo/main_screen.preview.cpp",
        "// The screen's `native { #include \"app_state.h\" }` block names app code that the\n"
        "// Android app defines in src/main.cpp. The preview does not compile main.cpp --\n"
        "// it is EGL, JNI and a NativeActivity -- so anything that block reaches for has\n"
        "// to come from somewhere, and this is it.",
        "// The screen's `native { #include \"app_state.h\" }` block names app code that the\n"
        "// Android app defines in demo.cpp. The preview does not compile the app's\n"
        "// main.cpp -- it is EGL, JNI and a NativeActivity -- so anything that block\n"
        "// reaches for has to come from somewhere, and this is it.",
    ),
    (
        "samples/demo/main_screen.preview.cpp",
        "// The address book the models page shows. The app compiles it from src/;\n"
        "// the preview does not build src/, so it is compiled here, into the same\n"
        "// place as the screen that names it.",
        "// The address book the models page shows. The app compiles it as one of its\n"
        "// own SOURCES; the preview builds no app code, so it is compiled here, into\n"
        "// the same place as the screen that names it.",
    ),
    (
        "samples/notes/README.md",
        "notes.dil       the app: its state, what changes it, and the screen\n"
        "note_row.dil    one note in the list, as a SwipeDelegate",
        "CMakeLists.txt  imports DIL and calls dil_android_app()\n"
        "AndroidManifest.xml  the package and the label\n"
        "main.cpp        dil::Application app(a); app.run<ui::Notes>();\n"
        "notes.dil       the app: its state, what changes it, and the screen\n"
        "note_row.dil    one note in the list, as a SwipeDelegate",
    ),
    (
        "samples/notes/README.md",
        "Each app builds in a directory of its own (`build\\arm64-v8a-notes` here), so the\n"
        "demo and the sample never share generated code, and the two APKs install side\n"
        "by side.",
        "Each app builds in a directory of its own (`build\\arm64-v8a-notes` here), so no\n"
        "two apps share generated code, and their APKs install side by side.",
    ),
]


def main():
    missed = 0
    for rel, old, new in EDITS:
        path = os.path.join(ROOT, rel)
        text = open(path, encoding="utf-8").read()
        if new in text:
            print("already applied:", rel)
            continue
        if old not in text:
            print("NOT FOUND in", rel, "->", old.splitlines()[0][:60])
            missed += 1
            continue
        open(path, "w", encoding="utf-8", newline="\n").write(text.replace(old, new))
        print("updated:", rel)
    print(missed, "edit(s) not found")


if __name__ == "__main__":
    main()

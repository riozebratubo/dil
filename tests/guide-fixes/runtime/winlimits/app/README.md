# Blank — the DIL app template

The smallest complete DIL app: a window with a title bar, a label and a button
that counts. Five files, and nothing in them that is not needed.

```
CMakeLists.txt        imports DIL and calls dil_android_app()
AndroidManifest.xml   the package, the label, the permissions
main.cpp              int dil_main(dil::Application& app) { return app.run<ui::Blank>(); }
blank.dil             the screen
```

## Build and run

```powershell
.\build.ps1 samples\blank              # -> out\blank.apk, package com.example.dil.blank
.\build.ps1 samples\blank -Install     # ...and start it on the attached phone
.\tools\preview.ps1 -Project samples\blank      # the same app on the desktop
```

## Starting an app of your own

1. Copy this directory anywhere — it does not have to live in this repository.
   `build.ps1 -Project <dir>` builds a project wherever it is; the only thing
   tying it to DIL is the `include()` line in its `CMakeLists.txt`.
2. Rename `blank.dil`, and the component inside it, to your app's name. The
   component's name is the file's with a capital: `notes.dil` holds `Notes`.
3. Point `main.cpp` at it: the include is `<your file>.dil.h` and the type is
   `ui::<YourComponent>`.
4. In `CMakeLists.txt`, change `project(blank ...)` and the `DIL` list. The
   first `.dil` is the screen — the one `run<>()` is given and the one the
   preview opens first.
5. In `AndroidManifest.xml`, change `package` and `android:label`. Leave
   `android.app.lib_name` as `main`: that is the library the build makes.
   Delete the `INTERNET` permission if the app makes no network request.

## Adding C++

An app needs none — `samples/notes` is a real app with no C++ but these five
lines. When it does, there are two places for it:

```cpp
int dil_main(dil::Application& app)
{
    // Once, with the platform already live: providers, settings, anything
    // that has to exist before the first frame.
    my_app::install();

    // Every frame that is drawn -- not the ones that are skipped, because an
    // idle app draws none.
    return app.run<ui::Blank>([](dil::Application& app) {
        ++my_app::state.frames;
    });
}
```

Add the file to `SOURCES` in `CMakeLists.txt`, and reach it from the screen
with `bind` or a `native { }` block. `samples/demo` is the worked example.

## Where the rest is

- The language and every element: [dil/README.md](../../dil/README.md)
- `dil::Application` and what it gives an app: `dil/app/dil_app.h`
- What an app costs, per feature: `.\tools\size-report.ps1`

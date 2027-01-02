# App Skeleton

The app `dil --create <folder> --from-skeleton` copies and renames: a start with more in it than
[`blank`](../blank). A window with a top bar and a menu, a settings page (immersive fullscreen, dark or
light, eight accent colours, the font size), settings kept in SQLite, toasts, and an app font packed with it.

```powershell
.\dil.exe --create ..\myapp --from-skeleton --name "My App" --id org.example.myapp
.\build.ps1 samples\appskeleton -Install              # or build the skeleton itself
.\tools\preview.ps1 -Project samples\appskeleton     # its desktop preview
```

| | |
|---|---|
| `main.cpp` | where the files go, and `bridge::ensure()` before the first frame |
| `src/bridge.*` | the C++ behind the `App` global: settings, version, theme presets, the app font |
| `src/database.*`, `src/skeleton.qry` | the SQLite file and every statement it runs |
| `src/settings.*` | the settings' defaults, over them what the database holds |
| `src/app_paths.*`, `src/log.h` | the data directory, and the debug log |
| `ui/globals.dil` | the `App` and `UI` globals |
| `ui/main.dil`, `ui/toolbar.dil`, `ui/app.nav` | the window, the top bar, the routes |
| `ui/settings_screen.dil`, `ui/settings_switch.dil` | the settings page |
| `ui/toast.dil` | `toast.show(...)`; the skeleton itself shows none |
| `ui/fonts/` | Open Sans, under the Apache License 2.0 (`LICENSE-Apache-2.0.txt` beside it) |

To add a setting: give it a default in `src/settings.cpp`, read it with `App.setting("name")` and save it
with `App.saveSetting("name", value)`.

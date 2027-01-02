# `dil`, the command-line tool

Starts an app, lists the DIL versions on the machine, and installs them.

```
dil --create myapp                                   an app for every platform, built with the local DIL
dil --create myapp --add-db                          ...with a SQLite database
dil --create myapp --from-skeleton                   a copy of samples/appskeleton, renamed
dil --create myapp --from-skeleton ../myskeleton     a copy of another app, renamed
dil --list                                           the versions installed
dil --install 1.0.0.7                                a version, from GitHub
dil --install-local 1.0.0.8                          this checkout's files, as they are, as 1.0.0.8
dil --set-dil-root                                   keep DIL_ROOT set to this checkout
```

## Getting it

Each machine builds its own copy, which git ignores. Run this again after an update:

| | | |
| --- | --- | --- |
| Windows | `.\update-dil-cli.ps1` (or `update-dil-cli.bat`) | `dil.exe` |
| Linux | `./update-dil-cli.sh` | `dil-linux-x86_64`, `dil-linux-aarch64` |
| macOS | `./update-dil-cli.sh` | `dil-macos` |

It is put at the root of the checkout. (On Linux and macOS it can't be called `dil` there: that is the
source folder's name.) `-Clean` / `--clean` builds from scratch.

To run it as `dil` from anywhere, put the checkout's root on `PATH` on Windows; on Linux and macOS link to
it from a folder that is: `ln -s "$PWD/dil-macos" ~/.local/bin/dil`. Don't move or copy the program out of
the checkout, because where it is tells it which DIL it belongs to.

**Which checkout it works with:** `--dil-root <folder>`, else `DIL_ROOT`, else the one the program is
in, else the nearest found from the current folder up to the root of the drive (a `dil-root.txt`, a
checkout, or a folder named `dil` that is one).

## `--create <folder>`

Writes a complete app into a new (or empty) folder: the screen, `main.cpp`, `CMakeLists.txt`,
`Manifest.json` and each platform's own manifest, `build.ps1`, `build.bat` and `build.sh`, a README and
git's files. `Manifest.json` says `"dil": "local"` and lists all five platforms.

| option | |
| --- | --- |
| `--name <title>` | the title people see; the folder's name by default |
| `--id <id>` | `com.example.<folder>` by default. Change it before you publish: stores know an app by it |
| `--dil <version>` | `local`, or a version or selector ([DIL_VERSIONS.md](../../DIL_VERSIONS.md)) |
| `--add-db` | a database: `src/store.qry` (the schema and the statements), `src/store.cpp` (which runs them), and a screen that lists, adds and deletes notes |
| `--from-skeleton [<folder>]` | start from a copy of an app instead of the built-in template: that one, or [`samples/appskeleton`](../../samples/appskeleton) |

The app's build scripts take the options of DIL's `build.ps1` / `build.sh` and hand them over. With no
option at all they build every platform the machine can. They look for DIL as `find-dil.cmake` does, from
the app's folder up to the root of the drive; when that would not lead to this checkout, `--create`
also writes a `dil-root.txt` that names it.

### `--from-skeleton`

Any DIL app can be the skeleton. Its files are copied without `build/`, `out/`, `tools/`, `chats/`,
`.git/` and its README, and the new app's names take the place of the old:

- the id and the title, as the skeleton's manifests have them. A title of one word is changed only in
  manifests and where it is a whole string, because it is often a component's name too;
- the folder's name, wherever it stands as a word, in file names too.

`"dil"` becomes `local` (or what `--dil` says), and the app finds DIL with a `find-dil.cmake` of its own.
Comments about the old app stay.

With no folder, the skeleton is [`samples/appskeleton`](../../samples/appskeleton): settings in a SQLite
database, a settings page, themes, toasts and an app font. To have one of your own by default, name its
folder in `DIL_SKELETON`, or in a `dil-skeleton.txt` (one line, relative to the file) at or above the folder
you work in or at the root of the DIL checkout, where git ignores it.

`--add-db` with a skeleton that has a database changes nothing; with one that has none, it is refused.

## `--list`, `--install`, `--install-local`

Versions live in `DIL_HOME`, else `C:\DIL` or `~/.dil`. `--force` replaces one that is there already.

- **`--install`** reads the version tags of DIL's GitHub repository (or the one `DIL_GITHUB_REPO` names)
  and fetches that tag alone. `1.0` is the newest `1.0.x.x`, and so is `1.0.0` the newest `1.0.0.x`.
- **`--install-local`** needs no tag and no commit: it takes the checkout's files as they are, new ones
  included and ignored ones not, and has the installed copy's `dil_version.h` say the version you gave. The
  checkout is not changed. An app whose `"dil"` selects that version then builds with it.

Both are `dil-install.ps1` / `dil-install.sh`'s `-GitHub` / `-Local`, which work without this tool.

## `--set-dil-root [<folder>]`

Keeps `DIL_ROOT` set for you, to the checkout given or else the one the program is in. Running it again
replaces what it set before.

| | where it is written |
| --- | --- |
| Windows | your user environment variables (`HKEY_CURRENT_USER\Environment`), no administrator needed |
| Linux | `~/.profile`; `~/.bashrc`, `~/.zshenv` or fish's `conf.d/dil.fish` for your shell, and for the others that have files; `~/.bash_profile` when there is one |
| macOS | `~/.zshenv`, `~/.bash_profile` or fish's, the same way; and `launchctl`, for programs started from the Dock until you log out |

Terminals already open keep the old value; the command prints the line that sets it in one. In a shell's
file it is one line, which ends in `# set by dil --set-dil-root`: delete it to undo.

`DIL_ROOT` comes before everything but `-DilRoot` / `--dil-root`: with it set, an app's `dil-root.txt` and
the checkout whose `build.ps1` you ran no longer decide, and another checkout's `dil` works with this one too.
Set it when you have one checkout for everything.

## Changing it

`dil_cli.cpp` is the whole program. What `--create` writes is in `template/`: `common` goes into every
app, `app` is the built-in one, and `db` goes over it for `--add-db`. `.in` comes off each file's name, and
`@SLUG@`, `@TITLE@`, `@ID@` and `@DIL@` are filled in. The templates are read when the tool runs, so changing
one needs no rebuild. The tests are `tests/dil-cli/cli-test.ps1` (`-Part quick` for the ones that take seconds).

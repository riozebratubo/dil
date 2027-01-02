# DIL versions

How a DIL version is written, how two are compared, and how an app's `Manifest.json`
picks one. The code is `dil-install.cmake` (`dil_version_compare`, `dil_version_max`,
`dil_version_selector`, `dil_version_resolve`) and `dil-use.cmake`; installing and
using versions is in `dil/README.md`, "Installed versions".

## Writing a version

A version is three or four whole numbers joined by dots:

```
major.minor.patch           1.0.0   1.2.10
major.minor.patch.build     1.0.0.1 1.2.10.3
```

- Each part is `0` or a number with no leading zero: `1.02.0` and `01.0.0` are not
  versions. (They would compare equal to `1.2.0` and `1.0.0` while being other tags
  and other install folders.)
- No `v` prefix, no suffix: `v1.0.0`, `1.0.0-rc1` and `1.0.0.0.0` are not versions.
- A version is the git tag of the same name, and the folder `<DIL_HOME>/<version>`
  it is installed in. `dil/dil_version.h` at that tag must say the same version.

## Comparing versions

Versions are compared part by part, left to right, each part as a number:

- A three-part version has build `0`: `1.2.3` and `1.2.3.0` are **the same
  version** (while still being two tags and two install folders, if both exist).
- Parts are numbers, not text: `1.2.10` is newer than `1.2.9`, and `1.10.0` is newer
  than `1.9.9.9`.
- A part may be any size. A longer part (no leading zeros) is the larger one, and
  parts of the same length compare digit by digit, so no machine-integer overflow
  is possible.

| a | b | a vs b |
|---|---|---|
| `1.2.3` | `1.2.10` | older |
| `1.10.0` | `1.9.9.9` | newer |
| `1.0.0` | `1.0.0.0` | same |
| `1.0.0.1` | `1.0.0` | newer |

### The newest of several

`dil_version_max` makes one pass over the list and compares each version once with
the newest found so far. That is O(n), with no sort. When two names are the same
version (`1.0.0` and `1.0.0.0`), **the four-part one wins**, whatever order they
came in, so the result never depends on how git or the file system listed them.

## Choosing a version in `Manifest.json`

```json
"dil": "1.2"
```

`"dil"` is a version, a **selector**, or `"local"`:

| `"dil"` | picks |
|---|---|
| `"1"`, `"1."`, `"1.*"` | the newest `1.x.x.x` |
| `"1.2"`, `"1.2."`, `"1.2.*"` | the newest `1.2.x.x` |
| `"1.2.3"`, `"1.2.3."`, `"1.2.3.*"` | the newest `1.2.3.x`; `1.2.3` itself counts as `1.2.3.0`, so with no `1.2.3.N` tag it is `1.2.3` |
| `"1.2.3.4"` | exactly `1.2.3.4` (and `1.2.3` when the build is `0`: `"1.2.3.0"` finds a tag `1.2.3`) |
| `"local"`, or no `"dil"` | the working tree's `dil/` |

So a bare three-part version is a selector too: `"1.0.0"` moves to `1.0.0.1` once
that exists. Only a four-part version is exact.

The three spellings of a prefix (`1.2`, `1.2.`, `1.2.*`) mean the same thing. Use
whichever reads best. Not accepted: a wildcard anywhere but at the end (`1.*.3`), a
lone `*`, anything after a fourth part (`1.2.3.4.`, `1.2.3.4.*`), leading zeros
(`1.02`).

### Where the candidates come from

A selector is resolved against **both**:

1. the tags of this repository (`DIL_INSTALL_REPO` when set), from one `git tag -l`;
2. the versions installed in `DIL_HOME`: folders with an `installed.txt`. A
   half-made install is not one.

Names that are not versions (`v2.0`, `release`, `05.0.0`) are skipped. Of the
versions whose leading parts equal the selector's, the newest wins (the four-part
one on a tie, as above). An installed version still counts when this clone never
fetched its tag. A tag not installed yet is installed by the same configure. When
nothing matches, the configure fails and names the repository and the `DIL_HOME`
it looked in.

### Resolved once

`dil-use.cmake` resolves the selector once, at the start of the configure, and
everything after that works on the resolved version: installing it,
`DIL_DIR`, the toolchain file, the shared `dil_support`, and the cache clean-up.
It sets `DIL_USE_VERSION` (the version) and `DIL_USE_SELECTOR` (what the manifest
said), and says both:

```
-- DIL: 1.2.10.3 for Manifest.json's "1.2" (C:/DIL/1.2.10.3)
```

`dil-install.ps1` / `dil-install.sh` take a selector too, and install the version
it picks.

They install from two other places as well, and so does the [`dil` tool](dil/cli/README.md):

- **`-Local`** (`--local`; `dil --install-local 1.0.0.8`): the checkout's files as they are now, with
  no tag or commit needed. The installed copy's `dil_version.h` is made to say that version.
- **`-GitHub`** (`--github`; `dil --install 1.0.0`): the tags on GitHub, whatever this clone has fetched.

Things to know:

- **A new tag is picked up at the next configure.** A plain `cmake --build` doesn't
  configure again just because a tag was added. The build scripts always configure.
- **Two machines can resolve differently** if they have different tags fetched or
  different versions installed. Use an exact four-part version where that matters
  (a release build).
- **The chosen version's own manifest reader reads `"dil"` again.** A version from
  before selectors (one whose `dil/cmake/dil_manifest.cmake` lacks
  `set(DIL_MANIFEST_DIL_SELECTORS ON)`) accepts only an exact `x.y.z`. `dil-use.cmake`
  checks this before handing it the selector, and if it fails it says to write the
  exact version, or to reinstall the version with `-Force` if its tag has since
  moved to a commit that has selectors.

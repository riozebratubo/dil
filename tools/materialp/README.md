# materialp tools

How the `materialp` style (dil/controls/materialp) was
matched to the earlier Material look. The style started as a copy of
`material2`; its Theme values and its switch were then tuned page by page until
the gallery looked like the recording. Nothing was read but `material2`'s own
files and the pictures.

| file | does |
|---|---|
| `shoot.ps1` | builds the controls gallery's preview in a style and shoots every recorded page into `shots/<style>/` (no docs images written) |
| `side_by_side.py` | old, new and an amplified difference, page by page, with each page's mean difference |
| `score.py` | the mean difference of every page for one or more styles: `python tools/materialp/score.py materialp material2` |
| `probe.py` | colours at points, runs of one colour along a row or column, zoomed crops |
| `bounds.py` | the box a colour covers in a shot |
| `set_knobs.py` | sets Theme properties by name in materialp's theme.dil |

rdil's copy of the style is generated from these files: rdil's
`tools/materialp/sync_from_dil.py` brings a change across.

Result on 2026-12-20 (mean absolute difference per pixel, 0 to 255, over the
29 pages): materialp 1.56, material2 14.13. What is left is mostly animation
phase (busy and loading indicators) and 1 to 2 px shifts.

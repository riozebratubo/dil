"""Inputs that could make dil::doc's layout hang, crash or run out of memory.

    python hostile.py OUTDIR

Writes OUTDIR/*.html. To run them, put OUTDIR in place of doc/probes in a
scratch copy of tests/snapshots and run `doc_snapshot -update-goldens probes`.
"""
import pathlib
import sys

out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)

cases = {
    "nested-tables": "<table border=1><tr><td>x" * 300,
    "nested-avoid": '<div style="page-break-inside:avoid;border:1px solid">' * 200 + "word " * 400,
    "nested-quotes": "<blockquote>" * 600 + "deep text that has nowhere to go",
    "nested-boxes": '<div style="border:1px solid"><blockquote>' * 3000 + "innermost",
    "deeper-tables": "<table><tr><td>" * 5000 + "innermost",
    "spans": "<table><tr><td colspan=1000 rowspan=65534>a</td><td>b</td></tr>" + "<tr><td>c</td></tr>" * 200,
    "wide-table": "<table><tr>" + "<td>c</td>" * 2000 + "</tr></table>",
    "long-word": "<p>" + "a" * 20000,
    "many-rows": "<table border=1><thead><tr><th>h</th></tr></thead>" + "<tr><td>row</td></tr>" * 2000,
    "tall-row": "<table border=1><tr><td>" + "word " * 8000 + "</td><td>x</td></tr></table>",
    "huge-values": '<p style="margin:1e9px;font-size:1e9px;width:-5px;text-indent:1e9px">x</p><img width=999999999 height=999999999 src=a>'
                   '<div style="height:1e9px">y</div><table width=999999999 cellpadding=999999><tr><td>z</td></tr></table>',
    "keep-chain": '<style>p{page-break-after:avoid;page-break-inside:avoid}</style>' + "<p>line</p>" * 3000,
    "orphans": '<style>p{orphans:100;widows:100}</style>' + ("<p>" + "word " * 700 + "</p>") * 5,
    "empty": "",
    "only-space": "   \n  ",
}
for name, html in cases.items():
    (out / (name + ".html")).write_text(html, encoding="utf-8")
(out / "images.txt").write_text("a 10 10\n", encoding="utf-8")
print(len(cases), "cases in", out)

#!/usr/bin/env python3
"""Writes a variant's copy of an AndroidManifest.xml: the application's literal
android:label gets " (<variant>)". An @string label is left as it is. The
package is not touched here: build.sh renames it with aapt2's
--rename-manifest-package, which keeps relative class names right.

    tools/linux/manifest_variant.py <AndroidManifest.xml> <variant> <out> [--label <text>]

--label sets the application's android:label to <text> as it is instead,
adding the attribute when the manifest has none: the label build.sh took from
Manifest.json's name (dil/cmake/dil_manifest.cmake), any variant already in it.

build.ps1 does the same with the XML DOM (dil/cmake/dil_variants.cmake has the
rule for every platform).
"""
import re
import sys

src, variant, out = sys.argv[1], sys.argv[2], sys.argv[3]
label = sys.argv[5] if len(sys.argv) > 5 and sys.argv[4] == '--label' else None
with open(src, encoding='utf-8') as f:
    text = f.read()


def relabel(m):
    tag = m.group(0)
    return re.sub(r'(android:label\s*=\s*")([^"@][^"]*)(")',
                  lambda l: l.group(1) + l.group(2) + ' (' + variant + ')' + l.group(3), tag, count=1)


def set_label(m):
    tag = m.group(0)
    # aapt2 takes a value starting with @ or ? as a resource reference: a name is text.
    shown = '\\' + label if label[:1] in ('@', '?') else label
    value = shown.replace('&', '&amp;').replace('"', '&quot;').replace('<', '&lt;')
    attr = 'android:label="' + value + '"'
    if re.search(r'android:label\s*=\s*"[^"]*"', tag):
        return re.sub(r'android:label\s*=\s*"[^"]*"', lambda _: attr, tag, count=1)
    return re.sub(r'^<application\b', lambda a: a.group(0) + '\n        ' + attr, tag, count=1)


text = re.sub(r'<application\b[^>]*>', relabel if label is None else set_label, text, count=1)
with open(out, 'w', encoding='utf-8') as f:
    f.write(text)

#!/usr/bin/env python3
"""Merges DIL manifest fragments into a copy of an app's AndroidManifest.xml.

The counterpart of build.ps1's Merge-DilManifest: usage

    merge_manifest.py <base.xml> <fragments.txt> <package> <has_code 0|1> <out.xml>

fragments.txt lists one fragment file per line (gen/dil_manifest_additions.txt).
"""
import sys
import xml.etree.ElementTree as ET

ANDNS = 'http://schemas.android.com/apk/res/android'
TOOLS = 'http://schemas.android.com/tools'
ET.register_namespace('android', ANDNS)
ET.register_namespace('tools', TOOLS)


def local(tag):
    return tag.rsplit('}', 1)[-1]


def key(e):
    return f"{local(e.tag)}|{e.get('{%s}name' % ANDNS, '')}"


def clean(e, package):
    for a in list(e.attrib):
        if a.startswith('{%s}' % TOOLS):
            del e.attrib[a]
        elif '${applicationId}' in e.attrib[a]:
            e.attrib[a] = e.attrib[a].replace('${applicationId}', package)
    for c in e:
        clean(c, package)


def copy(e):
    return ET.fromstring(ET.tostring(e))


def main():
    base, frag_list, package, has_code, out = sys.argv[1:6]
    tree = ET.parse(base)
    man = tree.getroot()
    app = man.find('application')
    if app is None:
        raise SystemExit(f'{base} has no <application>')

    have = {}
    for e in list(man) + list(app):
        have[key(e)] = e

    def merge_children(src, into):
        there = {key(c): c for c in into}
        for c in src:
            k = key(c)
            if local(c.tag) == 'intent-filter':
                k = 'intent-filter|' + ET.tostring(c).decode()
                k2 = [ET.tostring(x).decode() for x in into if local(x.tag) == 'intent-filter']
                if ET.tostring(c).decode() in k2:
                    continue
            if k in there:
                continue
            n = copy(c)
            clean(n, package)
            into.append(n)
            there[k] = n

    def add_all(src, to):
        for e in list(src):
            if not isinstance(e.tag, str):
                continue
            if e.get('{%s}node' % TOOLS) == 'remove':
                continue
            if e.get('{%s}name' % ANDNS) == 'com.google.firebase.provider.FirebaseInitProvider':
                continue
            k = key(e)
            if k in have:
                merge_children(e, have[k])
                continue
            n = copy(e)
            clean(n, package)
            to.append(n)
            have[k] = n

    for f in open(frag_list).read().splitlines():
        f = f.strip()
        if not f:
            continue
        root = ET.parse(f).getroot()
        r = local(root.tag)
        if r == 'dil-manifest-additions':
            m = root.find('manifest')
            if m is not None:
                add_all(m, man)
            a = root.find('application')
            if a is not None:
                add_all(a, app)
        elif r == 'manifest':
            add_all([c for c in root if local(c.tag) not in ('application', 'uses-sdk')], man)
            a = root.find('application')
            if a is not None:
                add_all(a, app)
        else:
            raise SystemExit(f'{f}: not a manifest fragment')

    man.remove(app)
    man.append(app)
    if has_code == '1':
        app.set('{%s}hasCode' % ANDNS, 'true')
    tree.write(out, encoding='utf-8', xml_declaration=True)


main()

#!/usr/bin/env python3
"""Prints three lines about an AndroidManifest.xml: the package and the label, tab separated; the
application's hasCode; and the activity to start, its launcher one, by its full class name (a
variant's renamed package does not rename its classes)."""
import sys
import xml.etree.ElementTree as ET
ANDNS = 'http://schemas.android.com/apk/res/android'
m = ET.parse(sys.argv[1]).getroot()
a = m.find('application')
print(m.get('package', '') + '\t' + (a.get('{%s}label' % ANDNS, '') if a is not None else ''))
print(a.get('{%s}hasCode' % ANDNS, '') if a is not None else '')
activities = a.findall('activity') if a is not None else []
launchers = [x for x in activities
             if any(c.get('{%s}name' % ANDNS) == 'android.intent.category.LAUNCHER' for c in x.iter('category'))]
name = next((x.get('{%s}name' % ANDNS) for x in launchers + activities if x.get('{%s}name' % ANDNS)),
            'android.app.NativeActivity')
if name.startswith('.'):
    name = m.get('package', '') + name
elif '.' not in name:
    name = m.get('package', '') + '.' + name
print(name)

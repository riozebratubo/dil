#!/usr/bin/env python3
"""Prints the package and the label of an AndroidManifest.xml, tab separated."""
import sys
import xml.etree.ElementTree as ET
ANDNS = 'http://schemas.android.com/apk/res/android'
m = ET.parse(sys.argv[1]).getroot()
a = m.find('application')
print(m.get('package', '') + '\t' + (a.get('{%s}label' % ANDNS, '') if a is not None else ''))
print(a.get('{%s}hasCode' % ANDNS, '') if a is not None else '')

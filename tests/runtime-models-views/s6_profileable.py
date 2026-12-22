"""v9 stage 6 investigation: makes the app profileable from the shell, for
simpleperf (`python tests/runtime-models-views/s6_profileable.py on`), and takes that out
again (`... off`)."""
import sys

PATH = 'AndroidManifest.xml'
ON = '''        android:allowBackup="false">

        <!-- v9 stage 6 investigation: simpleperf may profile this app. -->
        <profileable android:shell="true" />
'''
OFF = '''        android:allowBackup="false">
'''

s = open(PATH, encoding='utf-8').read()
want = sys.argv[1] if len(sys.argv) > 1 else 'on'
if want == 'on' and ON not in s:
    assert s.count(OFF) == 1
    s = s.replace(OFF, ON)
elif want == 'off' and ON in s:
    s = s.replace(ON, OFF)
open(PATH, 'w', encoding='utf-8', newline='\n').write(s)
print('profileable', want)

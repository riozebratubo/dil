# One-off edit (2026-10-20): drive-logs.ps1 takes the foreground properly and
# never clicks unless the app is in front (a run's clicks once landed on the
# terminal). Run once from the repo root.
import sys

p = 'tests/runtime-fast-frames/drive-logs.ps1'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'


def rep(old, new):
    global s
    old = old.replace('\n', nl)
    new = new.replace('\n', nl)
    if s.count(old) != 1:
        sys.exit('expected one of: ' + old[:80])
    s = s.replace(old, new)


rep('''    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);''',
    '''    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);''')
rep('''    [void][DL]::SetForegroundWindow($h)
    Start-Sleep -Milliseconds 800''', '''    # Windows refuses a background process the foreground unless it just had
    # input: an Alt press first is the usual way round. Never click unless the
    # app is in front -- the clicks would land on whatever is.
    function Front {
        for ($t = 0; $t -lt 10; $t++) {
            if ([DL]::GetForegroundWindow() -eq $h) { return $true }
            [DL]::keybd_event(0x12, 0, 0, [IntPtr]::Zero); [DL]::keybd_event(0x12, 0, 2, [IntPtr]::Zero)
            [void][DL]::SetForegroundWindow($h)
            Start-Sleep -Milliseconds 300
        }
        return ([DL]::GetForegroundWindow() -eq $h)
    }
    if (-not (Front)) { throw 'the app would not come to the front; no clicks sent' }
    Start-Sleep -Milliseconds 500''')
rep('''        $y = $RowsY[$i % $RowsY.Count]''', '''        if ([DL]::GetForegroundWindow() -ne $h) { throw "the app lost the front after $i clicks; stopped" }
        $y = $RowsY[$i % $RowsY.Count]''')
open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')

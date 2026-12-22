<#
.SYNOPSIS
    Drives a Windows DIL app with POSTED messages and reads its windows back
    with PrintWindow -- what works while the session is locked, where real
    input (drive.ps1) arrives nowhere and the screen reads black. For the
    multi-window round (2026-09-29): Window elements and popups in windows of
    their own.

    Run with Windows PowerShell (powershell.exe), which has System.Drawing.

.PARAMETER Steps
    Separated by ';'. Coordinates are client px of the window named by title
    ('main' is the app's own window; 'popup1', 'popup2'... are the untitled
    popup windows in the order they are listed):
      click:<w>:x,y   rclick:<w>:x,y   move:<w>:x,y   wheel:<w>:x,y,notches
      cwheel:<w>:x,y,notches   (the wheel with Ctrl in its key flags)
      hold:<w>:x,y,ms   rhold:<w>:x,y,ms   (a press held that long)
      drag:<w>:x,y,x2,y2   left press, ten moves to x2,y2, release
      size:<w>:W,H         the window's outer size, SetWindowPos (no move, no activate)
      key:<w>:VK[+ctrl][+shift]   a key down and up, with WM_CHAR for a printable one
      text:<w>:string             WM_CHAR-bearing key presses, letters and digits
      close:<w>                   WM_CLOSE, as the close button
      wait:ms   list:label   shot:<w>:name (its client area, PrintWindow)
      screen:<w>:name (the screen over its rect and 12 px round it, as DWM composed it)
.EXAMPLE
    powershell -File tools\multiwindow\drive-posted.ps1 -Exe out\multiwin-win64\multiwin.exe -Out tools\multiwindow\shots -Steps "list:start;shot:main:start"
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$Out,
    [string]$Steps = "list:start;shot:main:start",
    [string]$Args = "--log",
    # How long to wait after the launch before the first step: 3 s as always by
    # default; less to act while the app still starts (a titled window is then
    # waited for, at most 5 s, polled every 10 ms).
    [int]$StartMs = 3000
)
Add-Type -ReferencedAssemblies System.Drawing @"
using System; using System.Text; using System.Drawing; using System.Collections.Generic; using System.Runtime.InteropServices;
public class MP {
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool on);
  [DllImport("user32.dll")] public static extern bool GetKeyboardState(byte[] k);
  [DllImport("user32.dll")] public static extern bool SetKeyboardState(byte[] k);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l, t, r, b; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
  public static bool All = false;   // hidden ones too (list:all)
  public static List<IntPtr> Of(uint pid) {
    var list = new List<IntPtr>();
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid && (All || IsWindowVisible(h)) && Class(h).StartsWith("Dil")) list.Add(h); return true; }, IntPtr.Zero);
    return list; }
  // Every top-level window of the process with that class, shown or not (a system menu is "#32768").
  public static List<IntPtr> ByClass(uint pid, string cls) {
    var list = new List<IntPtr>();
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid && Class(h) == cls) list.Add(h); return true; }, IntPtr.Zero);
    return list; }
  public static string Title(IntPtr h) { var s = new StringBuilder(256); GetWindowText(h, s, 256); return s.ToString(); }
  public static string Class(IntPtr h) { var s = new StringBuilder(256); GetClassName(h, s, 256); return s.ToString(); }
  public static IntPtr L(int x, int y) { return (IntPtr)((y << 16) | (x & 0xFFFF)); }
  public static Bitmap Print(IntPtr h) {
    RECT r; GetClientRect(h, out r);
    Bitmap b = new Bitmap(Math.Max(1, r.r), Math.Max(1, r.b));
    using (Graphics g = Graphics.FromImage(b)) { IntPtr dc = g.GetHdc(); PrintWindow(h, dc, 3); g.ReleaseHdc(dc); }
    return b; }
  // Ctrl or Shift held, as GetKeyState reads it in the app's thread.
  // Attached for as long as a modifier is held, so the state set is the one
  // the app's thread reads; says whether each call worked.
  static uint attached = 0;
  public static string Hold(IntPtr h, byte vk, bool down) {
    uint pid; uint t = GetWindowThreadProcessId(h, out pid);
    bool a = true;
    if (down && attached == 0) { a = AttachThreadInput(GetCurrentThreadId(), t, true); attached = t; }
    byte[] k = new byte[256]; bool g = GetKeyboardState(k); k[vk] = (byte)(down ? 0x80 : 0); bool s = SetKeyboardState(k);
    if (!down && attached != 0) { AttachThreadInput(GetCurrentThreadId(), attached, false); attached = 0; }
    return "attach " + a + " get " + g + " set " + s; }
}
"@
[void][MP]::SetThreadDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force $Out | Out-Null

$exePath = (Resolve-Path $Exe).Path
$p = Start-Process $exePath -ArgumentList $Args -PassThru -WorkingDirectory (Split-Path $exePath)
if ($StartMs -ge 3000) {
    Start-Sleep -Milliseconds $StartMs
} else {
    $until = (Get-Date).AddMilliseconds(5000)
    while ((Get-Date) -lt $until) {
        $titled = $false
        foreach ($h in [MP]::Of([uint32]$p.Id)) { if ([MP]::Title($h) -ne '') { $titled = $true } }
        if ($titled) { break }
        Start-Sleep -Milliseconds 10
    }
    if ($env:DIL_ZTRACE) { Add-Content $env:DIL_ZTRACE ("{0,10} driver: window up" -f [Environment]::TickCount) }
    Start-Sleep -Milliseconds $StartMs
}
$p.Refresh()
$main = $p.MainWindowHandle

function Find([string]$title) {
    if ($title -eq 'main') { return $main }
    # 'big': the largest untitled window -- an open menu, whatever tips are up
    # (tools/editable-toolbar's copy of this driver).
    if ($title -eq 'big') {
        $best = [IntPtr]::Zero; $ba = 0
        foreach ($h in [MP]::Of([uint32]$p.Id)) {
            if ([MP]::Title($h) -ne '' -or $h -eq $main) { continue }
            $r = New-Object MP+RECT; [void][MP]::GetWindowRect($h, [ref]$r)
            $a = ($r.r - $r.l) * ($r.b - $r.t)
            if ($a -gt $ba) { $ba = $a; $best = $h }
        }
        if ($best -ne [IntPtr]::Zero) { return $best }
        throw "no popup"
    }
    # '@': the first window with a title, whatever it is (a title with ':' in it, as "C:\", cannot be written in a step).
    if ($title -eq '@') { foreach ($h in [MP]::Of([uint32]$p.Id)) { if ([MP]::Title($h) -ne '') { return $h } }; throw "no titled window" }
    $n = 0
    foreach ($h in [MP]::Of([uint32]$p.Id)) {
        if ($title -like 'popup*' -and [MP]::Title($h) -eq '' -and $h -ne $main) {
            ++$n; if ("popup$n" -eq $title) { return $h }
        }
        elseif ([MP]::Title($h) -eq $title) { return $h }
    }
    throw "no window '$title'"
}
function XY($spec) { $t, $xy = $spec.Split(':', 2); $c = $xy.Split(','); return @((Find $t), [int]$c[0], [int]$c[1], $c) }
function Post($h, $m, $w, $l) { [void][MP]::PostMessage($h, [uint32]$m, [IntPtr]$w, $l) }

foreach ($s in $Steps.Split(';')) {
    $k, $v = $s.Split(':', 2)
    switch ($k) {
        'wait'   { Start-Sleep -Milliseconds ([int]$v) }
        # mark:<text> -- the tick (GetTickCount) and the text into $env:DIL_ZTRACE, beside the app's own trace
        'mark'   { if ($env:DIL_ZTRACE) { Add-Content $env:DIL_ZTRACE ("{0,10} driver: {1}" -f [Environment]::TickCount, $v) } }
        # ps:<file.ps1> -- runs a script between steps (changes on disk for the watch tests)
        'ps'     { & $v | ForEach-Object { Write-Output "--- ps: $_" } }
        'move'   { $h, $x, $y, $c = XY $v; Post $h 0x200 0 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 250 }
        'click'  { $h, $x, $y, $c = XY $v; Post $h 0x200 0 ([MP]::L($x, $y)); Post $h 0x201 1 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 60; Post $h 0x202 0 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 400 }
        # tap: a click with no wait after it; burst:<w>:name:n -- n shots one after the other (name-0.png ...),
        # to see the frames right after something changed.
        'tap'    { $h, $x, $y, $c = XY $v; Post $h 0x200 0 ([MP]::L($x, $y)); Post $h 0x201 1 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 30; Post $h 0x202 0 ([MP]::L($x, $y)) }
        # keytap:<w>:VK -- a key down and up with no wait after (a burst next catches the frames it makes)
        'keytap' { $t, $k = $v.Split(':', 2); $h = Find $t; Post $h 0x100 ([int]$k) ([IntPtr]1); Post $h 0x101 ([int]$k) ([IntPtr]0xC0000001) }
        'burst'  { $t, $name, $n = $v.Split(':', 3); $h = Find $t; for ($i = 0; $i -lt [int]$n; ++$i) { $b = [MP]::Print($h); $b.Save((Join-Path $Out "$name-$i.png"), [System.Drawing.Imaging.ImageFormat]::Png); $b.Dispose() } }
        'dclick' { $h, $x, $y, $c = XY $v; Post $h 0x200 0 ([MP]::L($x, $y)); Post $h 0x201 1 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 40; Post $h 0x202 0 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 90; Post $h 0x201 1 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 40; Post $h 0x202 0 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 500 }
        'rclick' { $h, $x, $y, $c = XY $v; Post $h 0x200 0 ([MP]::L($x, $y)); Post $h 0x204 2 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 60; Post $h 0x205 0 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 400 }
        'hold'   { $h, $x, $y, $c = XY $v; Post $h 0x200 0 ([MP]::L($x, $y)); Post $h 0x201 1 ([MP]::L($x, $y)); Start-Sleep -Milliseconds ([int]$c[2]); Post $h 0x202 0 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 400 }
        'rhold'  { $h, $x, $y, $c = XY $v; Post $h 0x200 0 ([MP]::L($x, $y)); Post $h 0x204 2 ([MP]::L($x, $y)); Start-Sleep -Milliseconds ([int]$c[2]); Post $h 0x205 0 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 400 }
        'drag'   { $h, $x, $y, $c = XY $v; $x2 = [int]$c[2]; $y2 = [int]$c[3]; Post $h 0x200 0 ([MP]::L($x, $y)); Post $h 0x201 1 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 60
                   for ($i = 1; $i -le 10; ++$i) { $mx = $x + [int](($x2 - $x) * $i / 10); $my = $y + [int](($y2 - $y) * $i / 10); Post $h 0x200 1 ([MP]::L($mx, $my)); Start-Sleep -Milliseconds 30 }
                   Post $h 0x202 0 ([MP]::L($x2, $y2)); Start-Sleep -Milliseconds 400 }
        'wheel'  { $h, $x, $y, $c = XY $v; $o = New-Object MP+POINT; $o.x = $x; $o.y = $y; [void][MP]::ClientToScreen($h, [ref]$o); Post $h 0x20A ([int]$c[2] * 120 -shl 16) ([MP]::L($o.x, $o.y)); Start-Sleep -Milliseconds 300 }
        # The same with MK_CONTROL in the message's key flags: Ctrl+wheel.
        'cwheel' { $h, $x, $y, $c = XY $v; $o = New-Object MP+POINT; $o.x = $x; $o.y = $y; [void][MP]::ClientToScreen($h, [ref]$o); Post $h 0x20A (([int]$c[2] * 120 -shl 16) -bor 0x0008) ([MP]::L($o.x, $o.y)); Start-Sleep -Milliseconds 300 }
        'close'  { Post (Find $v) 0x10 0 ([IntPtr]::Zero); Start-Sleep -Milliseconds 400 }
        'size'   { $t, $wh = $v.Split(':', 2); $h = Find $t; $c = $wh.Split(','); [void][MP]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, [int]$c[0], [int]$c[1], 0x0002 -bor 0x0004 -bor 0x0010); Start-Sleep -Milliseconds 400 }
        'nudge'  { $h = Find $v; $r = New-Object MP+RECT; [void][MP]::GetWindowRect($h, [ref]$r); [void][MP]::SetWindowPos($h, [IntPtr]::Zero, $r.l + 20, $r.t, 0, 0, 0x0001 -bor 0x0004 -bor 0x0010); Start-Sleep -Milliseconds 400 }
        # hasclass:<class>            how many windows of that class the process has
        # postclass:<class>:<msg>     a message (decimal) posted to each of them
        'hasclass'  { Write-Output "--- class $v : $([MP]::ByClass([uint32]$p.Id, $v).Count)" }
        'postclass' { $cls, $m = $v.Split(':', 2); foreach ($h in [MP]::ByClass([uint32]$p.Id, $cls)) { Post $h ([int]$m) 0 ([IntPtr]::Zero) }; Start-Sleep -Milliseconds 400 }
        'alive'  { Start-Sleep -Milliseconds 300; Write-Output "--- $v : process running $(-not $p.HasExited)" }
        # waitwin:<w>:ms -- until that window exists (a popup the app opens by itself), at most ms.
        'waitwin' {
            $t, $ms = $v.Split(':', 2); $until = (Get-Date).AddMilliseconds([int]$ms); $found = $false
            while ((Get-Date) -lt $until -and -not $found) {
                try { [void](Find $t); $found = $true } catch { Start-Sleep -Milliseconds 250 }
            }
            Write-Output "--- waitwin $t : $found"; Start-Sleep -Milliseconds 600
        }
        # cdb attached to the app (Windows SDK debuggers): on an access violation,
        # stack overflow or other crash it writes the stacks to <Out>\<v>.txt and quits.
        'cdb'    {
            $cdb = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\Debuggers\x64\cdb.exe'
            $cl = Join-Path $Out "$v.txt"
            $on = '.lines -e; r; kn 40; ub @rip L12; u @rip L6; ~*kn 30; q'
            $cf = Join-Path $Out "$v.cdb"
            Set-Content -Path $cf -Encoding ASCII -Value @(
                "sxe -c `"$on`" av", "sxe -c `"$on`" sov", "sxe -c `"$on`" c0000409",
                "sxe -c `"$on`" ii", "sxe -c `"$on`" c0000374", "sxe -c `"$on`" bpe", "g",
                # A fail-fast (abort) comes as a second chance, past the handlers above: what follows g runs then.
                ".lines -e", "kn 40", "q")
            # Symbols from beside the exe only: the symbol server stalls the attach.
            Start-Process $cdb -ArgumentList @('-p', $p.Id, '-y', "`"$(Split-Path $exePath)`"", '-logo', "`"$cl`"", '-cf', "`"$cf`"") -WindowStyle Minimized | Out-Null
            Start-Sleep 8
        }
        # altdown:<w> / altup:<w> -- Alt alone held down / let go (a shot between sees what Alt shows)
        'altdown' { $h = Find $v; [void][MP]::Hold($h, 0x12, $true); Post $h 0x104 0x12 ([IntPtr]0x20000001); Start-Sleep -Milliseconds 200 }
        'altup'   { $h = Find $v; [void][MP]::Hold($h, 0x12, $false); Post $h 0x105 0x12 ([IntPtr]0xC0000001); Start-Sleep -Milliseconds 200 }
        # cclick:<w>:x,y  a click with Ctrl held (key state + MK_CONTROL in the mouse messages).
        'cclick' { $h, $x, $y, $c = XY $v; [void][MP]::Hold($h, 0x11, $true); Post $h 0x100 0x11 ([IntPtr]0x001D0001); Start-Sleep -Milliseconds 80
                   Post $h 0x200 8 ([MP]::L($x, $y)); Post $h 0x201 9 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 60; Post $h 0x202 8 ([MP]::L($x, $y)); Start-Sleep -Milliseconds 150
                   [void][MP]::Hold($h, 0x11, $false); Post $h 0x101 0x11 ([IntPtr]0xC01D0001); Start-Sleep -Milliseconds 400 }
        'key'    {
            $t, $spec = $v.Split(':', 2); $h = Find $t; $parts = $spec.Split('+')
            $vk = [int]$parts[0]; $ctrl = $parts -contains 'ctrl'; $shift = $parts -contains 'shift'; $alt = $parts -contains 'alt'
            if ($ctrl) { Write-Output ("ctrl down: " + [MP]::Hold($h, 0x11, $true)) }
            if ($shift) { Write-Output ("shift down: " + [MP]::Hold($h, 0x10, $true)) }
            if ($alt) {
                # With Alt a key comes as WM_SYSKEYDOWN, bit 29 of lParam set; Alt itself goes down first.
                Write-Output ("alt down: " + [MP]::Hold($h, 0x12, $true))
                Post $h 0x104 0x12 ([IntPtr]0x20000001); Start-Sleep -Milliseconds 80
                Post $h 0x104 $vk ([IntPtr]0x20000001)
                Start-Sleep -Milliseconds 150
                Post $h 0x105 $vk ([IntPtr]0xE0000001)
                Start-Sleep -Milliseconds 80
                [void][MP]::Hold($h, 0x12, $false)
                Post $h 0x101 0x12 ([IntPtr]0xC0000001)
            } else {
            Post $h 0x100 $vk ([IntPtr]1)
            Start-Sleep -Milliseconds 150
            Post $h 0x101 $vk ([IntPtr]0xC0000001)
            }
            Start-Sleep -Milliseconds 250
            if ($shift) { [void][MP]::Hold($h, 0x10, $false) }
            if ($ctrl) { [void][MP]::Hold($h, 0x11, $false) }
        }
        'text'   {
            $t, $str = $v.Split(':', 2); $h = Find $t
            foreach ($ch in $str.ToCharArray()) {
                $vk = [int][char]::ToUpper($ch)
                Post $h 0x102 ([int]$ch) ([IntPtr]1)   # the character only: the app's TranslateMessage would make a second from a key down
                Start-Sleep -Milliseconds 60
            }
            Start-Sleep -Milliseconds 300
        }
        'list'   {
            [MP]::All = $v -like 'all*'
            Write-Output "--- $v"
            foreach ($h in [MP]::Of([uint32]$p.Id)) {
                $r = New-Object MP+RECT; [void][MP]::GetWindowRect($h, [ref]$r)
                $own = [MP]::GetWindow($h, 4)
                $ex = [MP]::GetWindowLong($h, -20)
                $ownName = if ($own -eq $main) { 'main' } elseif ($own -eq [IntPtr]::Zero) { 'none' } else { "'" + [MP]::Title($own) + "'" }
                Write-Output ("  {0,-24} '{1}' rect {2},{3} {4}x{5} owner {6} enabled {7} visible {10} ex 0x{8:x} dpi {9}" -f [MP]::Class($h), [MP]::Title($h), $r.l, $r.t, ($r.r - $r.l), ($r.b - $r.t), $ownName, [MP]::IsWindowEnabled($h), $ex, [MP]::GetDpiForWindow($h), [MP]::IsWindowVisible($h))
            }
            [MP]::All = $false
        }
        'shot'   {
            $t, $name = $v.Split(':', 2); $b = [MP]::Print((Find $t))
            $b.Save((Join-Path $Out "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png); $b.Dispose()
        }
        # What the screen shows over the window's rect, 12 px round it: what
        # DWM composed (a see-through popup's corners), which PrintWindow
        # cannot show. Black while the session is locked.
        'screen' {
            $t, $name = $v.Split(':', 2); $r = New-Object MP+RECT; [void][MP]::GetWindowRect((Find $t), [ref]$r)
            $m = 12; $w = $r.r - $r.l + 2 * $m; $hh = $r.b - $r.t + 2 * $m
            $b = New-Object System.Drawing.Bitmap $w, $hh
            $g = [System.Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($r.l - $m, $r.t - $m, 0, 0, (New-Object System.Drawing.Size $w, $hh)); $g.Dispose()
            $b.Save((Join-Path $Out "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png); $b.Dispose()
        }
    }
}
Start-Sleep -Milliseconds 300
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
$id = [IO.Path]::GetFileNameWithoutExtension($exePath)
$log = Join-Path $env:LOCALAPPDATA "$id\logs\$id.log"
if (Test-Path $log) { Write-Output "--- log tail"; Get-Content $log -Tail 15 }

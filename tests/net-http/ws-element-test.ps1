<#
.SYNOPSIS
    Builds and runs ws_element_dtest.cpp -- a screen holding a
    WebSocket { }, compiled by dilc and driven headless through
    dil::test::Screen, over WinHTTP's WebSocket, against ws_server.py.

.DESCRIPTION
    Builds the host dilc (tests\net-req\req-build-dilc.ps1) unless -NoBuildDilc,
    generates the style's controls (web_socket.dil among them), compiles
    ws_element.dil, links the runtime with dil::net's WinHTTP backend and
    WebSocket, starts tests\net-http\ws_server.py on 18190 and runs the suite.

.EXAMPLE
    .\tests\net-http\ws-element-test.ps1
    .\tests\net-http\ws-element-test.ps1 -NoBuildDilc
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoBuildDilc, [string] $Style = 'material')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net2-ws-element'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $NoBuildDilc) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
}
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc" }

$controls = Join-Path $root 'dil\controls'
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared

# The controls are generated once per style into build\dt-objs, for every suite; a copy an

# older run generated here would shadow them on /I$gen.

$ctlGen = Get-DilControls -Dilc $dilc -Style $Style
Clear-DilControlsCopy -Gen $gen -Controls $ctlGen

$dil = Join-Path $here 'ws_element.dil'
& $dilc $dil -o $gen --controls $controls --style $Style
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile ws_element.dil' }

$own  = @(Join-Path $gen 'ws_element.dil.cpp')
$gens = @(Get-ChildItem $ctlGen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })

$exe = Join-Path $work 'ws-element-test.exe'

# The same runtime as tests\net-req\req-element-dtest.ps1, less the Request
# node (this screen holds none, and it would want the .req layer).
$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick',
             'dil_fling', 'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen',
             'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_after', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table',
             'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif', 'dil_reflect') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }

$net = @('dil_net', 'dil_net_body', 'dil_net_cookies', 'dil_net_psl', 'dil_net_digest', 'dil_net_ntlm',
         'dil_net_proxyauth', 'dil_net_h1', 'dil_net_win32', 'dil_net_ws', 'dil_net_ws_win32', 'dil_net_ws_frame', 'dil_ws_object') |
    ForEach-Object { Join-Path $root "dil\net\$_.cpp" }
$net += (Join-Path $root 'dil\platform\dil_platform_desktop.cpp')

$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'ws_element_dtest.cpp')) + $own + $gens + $runtime + $net + $render + $support + $dtest
$def  = '/DDIL_STYLE_' + $Style.ToUpper() + ' /DDIL_TEST_HOOKS'

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS $def " +
      "/I$root /I$gen /I$ctlGen /I$here " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

$wsSrv = Start-Process -FilePath python -PassThru -WindowStyle Hidden -ArgumentList @(
    (Join-Path $here 'ws_server.py'), '--port', '18190', '--log', (Join-Path $work 'ws.log'), '--seconds', '300')
try {
    $ready = $false
    for ($i = 0; $i -lt 50 -and -not $ready; $i++) {
        try { $c = New-Object Net.Sockets.TcpClient('127.0.0.1', 18190); $c.Close(); $ready = $true }
        catch { Start-Sleep -Milliseconds 100 }
    }
    if (-not $ready) { throw 'ws_server.py did not start' }
    & $exe 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally {
    Stop-Process -Id $wsSrv.Id -Force -ErrorAction SilentlyContinue
}
exit $code

# v6 stage 1 in the preview: nested scrolling, the hand-off at a list's end, a
# strip across a list, and taps on overlapping and disabled items, each played
# as scripted gestures on the "v6 input" page and saved as a screenshot whose
# status line says what moved.
#
#   tests\runtime-input\stage1-preview-checks.ps1
#
# Coordinates are device px on the preview's default preset (1220 x 2712,
# 450 dpi); screenshots go to build\v6s1-*.png, cropped to the page's top half.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root

$exe    = 'build\arm64-v8a\dil-preview\bin\dil-preview.exe'
$common = @('--no-watch', '--no-panel', '--set', 'page=3', '--frame-time', '16ms', '--frames', '140')

# Up inside the inner list: it moves, the outer list does not.
& $exe @common --swipe '586,1698,586,1347,400' --shot build\v6s1-inner.bmp

# The outer list scrolled 100 dp, so the inner one is at its start; down inside
# it: the outer list moves back, the inner one stays at 0.
& $exe @common --scroll 'outer=100' --swipe '586,1050,586,1250,400' --shot build\v6s1-handoff.bmp

# Along the strip, then up across it: the strip moves, then only the outer list.
& $exe @common --swipe '1025,1124,293,1124,400' --swipe '586,1150,586,870,400' --shot build\v6s1-strip.bmp

# Where the cards overlap (front 1), Disable, the same place again (back 1), and
# Gated while its row is disabled (gated stays 0).
& $exe @common --tap '483,732' --tap '126,902' --tap '483,732' --tap '305,902' --shot build\v6s1-taps.bmp

foreach ($n in 'inner', 'handoff', 'strip', 'taps') {
    python -c "from PIL import Image; im=Image.open(r'build\v6s1-$n.bmp'); im.crop((0,160,417,620)).save(r'build\v6s1-$n.png')"
}

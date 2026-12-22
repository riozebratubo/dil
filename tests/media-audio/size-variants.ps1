<#
.SYNOPSIS
    Builds tests\media-audio\sizeprobe for Android once per audio
    variant and prints the stripped libmain.so of each, so what every AUDIO word
    costs is a measured number. Restores the probe's files afterwards.

.EXAMPLE
    .\tests\media-audio\size-variants.ps1
#>
$ErrorActionPreference = 'Stop'
$root  = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$probe = Join-Path $PSScriptRoot 'sizeprobe'
$cm    = Join-Path $probe 'CMakeLists.txt'
$dil   = Join-Path $probe 'probe.dil'
$origCm = Get-Content $cm -Raw

$button = 'Probe : Item { Button { text: "x" } }'
$effect = 'Probe : Item { SoundEffect { id: s; source: "a.wav" } Button { text: "x"; onClicked: { s.play() } } }'
$player = 'Probe : Item { Audio { id: s; source: "a.wav" } Button { text: "x"; onClicked: { s.play() } } }'
$both   = 'Probe : Item { Audio { id: s; source: "a.wav" } SoundEffect { id: e; source: "b.wav" } Button { text: "x"; onClicked: { s.play(); e.play() } } }'
$rec    = 'Probe : Item { Audio { id: s; source: "a.wav" } AudioRecorder { id: r } Button { text: "x"; onClicked: { s.play(); r.record() } } }'

$variants = [ordered]@{
    'no audio'              = @($button, '')
    'AUDIO, SoundEffect'    = @($effect, 'AUDIO')
    'AUDIO, Audio'          = @($player, 'AUDIO')
    'AUDIO, both'           = @($both, 'AUDIO')
    'AUDIO mp3'             = @($player, 'AUDIO mp3')
    'AUDIO ogg'             = @($player, 'AUDIO ogg')
    'AUDIO flac'            = @($player, 'AUDIO flac')
    'AUDIO mp3 ogg flac'    = @($player, 'AUDIO mp3 ogg flac')
    'AUDIO record'          = @($rec, 'AUDIO record')
    'AUDIO opensl'          = @($player, 'AUDIO opensl')
}
$rows = @()
try {
    foreach ($k in $variants.Keys) {
        Set-Content $dil $variants[$k][0]
        $new = $origCm -replace '(?s)    \)\s*$', ("    " + $variants[$k][1] + ")`n")
        Set-Content $cm $new -NoNewline
        $out = & (Join-Path $root 'build.ps1') -Project $probe *>&1
        $line = $out | Select-String 'libmain.so \(stripped\)'
        if (-not $line) { $out | Select-String 'error' | Select-Object -First 5 | ForEach-Object { "$_" }; throw "$k did not build" }
        $bytes = [int64](("$line" -replace '[^0-9]', ''))
        $rows += [pscustomobject]@{ Variant = $k; Bytes = $bytes }
        "{0,-22} {1,10:N0}" -f $k, $bytes
    }
} finally {
    Set-Content $cm $origCm -NoNewline
    Set-Content $dil $button
}
""
$base = $rows[0].Bytes
foreach ($r in $rows) { "{0,-22} {1,10:N0}  {2,9:N0}" -f $r.Variant, $r.Bytes, ($r.Bytes - $base) }

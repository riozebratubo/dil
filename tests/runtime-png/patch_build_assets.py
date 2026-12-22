# build.ps1 packs every picture dilc listed into the APK's assets/.
import io

p = 'build.ps1'
s = io.open(p, encoding='utf-8').read()

old = """Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open($apkRaw, 'Update')
try {
    [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
        $zip, $soOut, "lib/$Abi/libmain.so",
        [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
} finally { $zip.Dispose() }"""
assert old in s, 'zip anchor'

new = """#
#    The same pass packs the pictures. dilc writes one <name>.dil.assets beside
#    each generated source, listing "<the path the .dil asked for>TAB<the file on
#    this machine>"; each goes in at assets/<path>, which is exactly what
#    AAssetManager_open() is handed at run time. A picture dilc embedded is
#    packed too: it costs a few KB and it means the same source works whether it
#    was written as a literal or built from data.
Add-Type -AssemblyName System.IO.Compression.FileSystem

$assets = @{}
foreach ($list in (Get-ChildItem -Path (Join-Path $build 'gen') -Filter '*.dil.assets' -ErrorAction SilentlyContinue)) {
    foreach ($line in (Get-Content $list.FullName)) {
        if (-not $line.Trim()) { continue }
        $parts = $line -split "`t", 2
        if ($parts.Count -ne 2) { continue }
        $path, $file = $parts[0], $parts[1]
        if (-not (Test-Path $file)) { throw "$($list.Name): there is no image at $file" }
        if ($assets.ContainsKey($path) -and $assets[$path] -ne $file) {
            throw "two .dil files both want assets/$path`: $($assets[$path]) and $file"
        }
        $assets[$path] = $file
    }
}

$zip = [System.IO.Compression.ZipFile]::Open($apkRaw, 'Update')
try {
    [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
        $zip, $soOut, "lib/$Abi/libmain.so",
        [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null

    foreach ($path in ($assets.Keys | Sort-Object)) {
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $zip, $assets[$path], "assets/$path",
            [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
    }
} finally { $zip.Dispose() }

if ($assets.Count) {
    Write-Host ("packed {0} image(s) into assets/" -f $assets.Count)
}"""
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('ok')

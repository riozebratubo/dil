<#
.SYNOPSIS
    Converts a preview screenshot from .bmp to .png.

.DESCRIPTION
    dil-preview's --shot writes a .bmp. This turns one (or several) into .png
    beside it, which is what the plan's build\v13s*-*.png files are and what
    most viewers would rather be handed.

.EXAMPLE
    .\tests\net-core\bmp-to-png.ps1 build\v13s5-json-get.bmp
    .\tests\net-core\bmp-to-png.ps1 build\v13s5-*.bmp
#>
[CmdletBinding()]
param([Parameter(Mandatory = $true, ValueFromRemainingArguments = $true)] [string[]] $Path)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

foreach ($p in $Path) {
    foreach ($f in (Get-ChildItem -Path $p -File)) {
        $out = [System.IO.Path]::ChangeExtension($f.FullName, '.png')
        $img = [System.Drawing.Image]::FromFile($f.FullName)
        try   { $img.Save($out, [System.Drawing.Imaging.ImageFormat]::Png) }
        finally { $img.Dispose() }
        "$($f.Name) -> $([System.IO.Path]::GetFileName($out))"
    }
}

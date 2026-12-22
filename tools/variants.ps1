# tools/variants.ps1 -- a project's variants, as its CMakeLists.txt lists them
# (dil/cmake/dil_variants.cmake):
#
#     set(DIL_APP_VARIANTS ${DIL_STYLES})
#     set(DIL_APP_VARIANTS lite full)
#
# Dot-source it and call Get-DilVariants <project dir> <repo root>. A ${NAME}
# in the list is expanded from a set(NAME ...) in the project's CMakeLists.txt
# or in dil/CMakeLists.txt (DIL_STYLES is there). build.ps1 -Variant all and
# build.sh --variant all (which has its own copy of this in shell) use it.

function Get-DilCMakeSets([string] $file) {
    $sets = @{}
    if (-not (Test-Path $file)) { return $sets }
    # Comments out, then every set(NAME values...) -- the last one wins, as in CMake.
    $text = ((Get-Content $file) | ForEach-Object { $_ -replace '#.*$', '' }) -join "`n"
    foreach ($m in [regex]::Matches($text, '(?is)\bset\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s+([^)]*)\)')) {
        $sets[$m.Groups[1].Value] = @($m.Groups[2].Value -split '\s+' | Where-Object { $_ })
    }
    return $sets
}

function Get-DilVariants([string] $projectDir, [string] $root) {
    $own = Get-DilCMakeSets (Join-Path $projectDir 'CMakeLists.txt')
    $dil = Get-DilCMakeSets (Join-Path $root 'dil\CMakeLists.txt')
    if (-not $own.ContainsKey('DIL_APP_VARIANTS')) {
        throw "$projectDir\CMakeLists.txt lists no variants: -Variant all needs a set(DIL_APP_VARIANTS ...) there"
    }
    $expand = $null
    $expand = {
        param([string[]] $items, [int] $depth)
        foreach ($it in $items) {
            if ($it -match '^\$\{([A-Za-z_][A-Za-z0-9_]*)\}$') {
                $n = $Matches[1]
                $vals = if ($own.ContainsKey($n)) { $own[$n] } elseif ($dil.ContainsKey($n)) { $dil[$n] } else { $null }
                if ($null -eq $vals) { throw "DIL_APP_VARIANTS names `${$n}, which neither CMakeLists.txt sets" }
                if ($depth -gt 8) { throw "DIL_APP_VARIANTS: `${$n} expands too deep" }
                & $expand $vals ($depth + 1)
            } else {
                $it.Trim('"')
            }
        }
    }
    $list = @(& $expand $own['DIL_APP_VARIANTS'] 0 | Select-Object -Unique)
    if (-not $list.Count) { throw "$projectDir\CMakeLists.txt: DIL_APP_VARIANTS is empty" }
    return $list
}

<#
.SYNOPSIS
    Runs every sema2 probe through run-probe.ps1 with the flags each needs,
    writes build\compiler-1019\sema2\<probe>.log, and prints one line per probe.

.EXAMPLE
    .\run-all.ps1
    .\run-all.ps1 -Only 'q_*','r_*'
#>
[CmdletBinding()]
param([string[]] $Only = @('*'))

$dir = $PSScriptRoot
$out = 'build\compiler-1019\sema2'

# probe -> @{ Extra = ...; OutSub = ...; Check = $true }
$special = @{
    'a11y_instance.dil'  = @{ Extra = @('--accessibility'); OutSub = 'a11y' }
    'a11y_derived.dil'   = @{ Extra = @('--accessibility'); OutSub = 'a11y' }
    'q_elem.dil'         = @{ Extra = @('--queries', 'q_elem.qry') }
    'q_elem_errors.dil'  = @{ Extra = @('--queries', 'q_elem.qry'); Check = $true }
    'q_rerun.dil'        = @{ Extra = @('--queries', 'q_elem.qry') }
    'r_elem.dil'         = @{ Extra = @('--requests', 'r_elem.req') }
    'r_elem_errors.dil'  = @{ Extra = @('--requests', 'r_elem.req'); Check = $true }
    'affine_errors.dil'  = @{ Check = $true }
}

foreach ($f in Get-ChildItem $dir -Filter *.dil | Sort-Object Name) {
    $take = $false
    foreach ($pat in $Only) { if ($f.Name -like $pat) { $take = $true } }
    if (-not $take) { continue }
    $s = if ($special.ContainsKey($f.Name)) { $special[$f.Name] } else { @{} }
    $args = @{ Case = $f.Name }
    if ($s.Extra)  { $args.Extra  = $s.Extra }
    if ($s.OutSub) { $args.OutSub = $s.OutSub }
    if ($s.Check)  { $args.Check  = $true }
    $log = & "$dir\run-probe.ps1" @args *>&1 | Out-String
    $log | Set-Content (Join-Path $out ($f.BaseName + '.log'))
    $lines = $log -split "`n"
    $exit  = "$(($lines | Where-Object { $_ -match '^dilc exit' } | Select-Object -First 1))".Trim()
    $cl    = "$(($lines | Where-Object { $_ -match '^clang' } | Select-Object -First 1))".Trim()
    $errs  = @($lines | Where-Object { $_ -match 'error:' }).Count
    Write-Host ("{0,-34} {1,-12} {2,-12} errors:{3}" -f $f.Name, $exit, $cl, $errs)
}

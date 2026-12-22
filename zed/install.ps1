<#
.SYNOPSIS
    Installs the DIL integration for Zed: the dilc language server, the grammars
    and the project's Zed settings and tasks.

.DESCRIPTION
    1. Stages the newest dilc.exe under build\ as zed\bin\dilc.exe (a stable path
       the settings can name; a rebuild of dilc is picked up by running this again).
    2. Generates the tree-sitter parsers (needs `npm install` in zed\, done here).
    3. Commits the grammars into zed\.grammar-repo, a local git repository Zed
       builds them from, and writes zed\extension\extension.toml with its address.
    4. Writes <Project>\.zed\settings.json and tasks.json (default: the repository
       root), merging into settings that are already there.

    What is left is one step only Zed can do: command palette ->
    "zed: install dev extension" -> choose <repo>\zed\extension. Zed compiles the
    extension and the grammars itself (it installs the wasm Rust target on its own).

.EXAMPLE
    .\zed\install.ps1
    .\zed\install.ps1 -Project D:\work\my-dil-app
#>
[CmdletBinding()]
param(
    # The folder opened in Zed, which gets the .zed\ directory.
    [string] $Project = '',

    # Skip regenerating the parsers (they are only rebuilt when a grammar changed).
    [switch] $NoGrammars,

    # Also add the DIL key bindings (zed\keymap.json) to your user keymap.
    [switch] $Keymap
)

# The settings merge needs PowerShell 7 (ConvertFrom-Json -AsHashtable). Windows
# PowerShell 5.1 -- what `zed/install.ps1` runs in from a plain `powershell`
# prompt -- would fail there with a misleading "not plain JSON": run again in pwsh.
if ($PSVersionTable.PSVersion.Major -lt 7) {
    $pwsh = Get-Command pwsh -ErrorAction SilentlyContinue
    if (-not $pwsh) { throw 'zed\install.ps1 needs PowerShell 7 (pwsh); install it from https://aka.ms/powershell' }
    $again = @('-NoProfile', '-File', $PSCommandPath)
    if ($Project)    { $again += @('-Project', $Project) }
    if ($NoGrammars) { $again += '-NoGrammars' }
    if ($Keymap)     { $again += '-Keymap' }
    & $pwsh.Source @again
    exit $LASTEXITCODE
}

$ErrorActionPreference = 'Stop'
$zed  = $PSScriptRoot
$root = Split-Path $zed -Parent
if (-not $Project) { $Project = $root }
$Project = (Resolve-Path $Project).Path

function Fwd([string] $p) { return ($p -replace '\\', '/') }

# ---- 1. dilc ---------------------------------------------------------------
$dilc = Get-ChildItem (Join-Path $root 'build') -Recurse -Filter 'dilc.exe' -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime | Select-Object -Last 1
if (-not $dilc) { throw 'no dilc.exe under build\. Run .\tests\net-req\req-build-dilc.ps1 first.' }
$help = & $dilc.FullName --help 2>&1 | Out-String
if ($help -notmatch '--lsp') { throw "$($dilc.FullName) predates --lsp. Rebuild it: .\tests\net-req\req-build-dilc.ps1" }
$bin = Join-Path $zed 'bin'
New-Item -ItemType Directory -Force $bin | Out-Null
$stagedDilc = Join-Path $bin 'dilc.exe'
Get-ChildItem $bin -Filter 'dilc-*.old' -ErrorAction SilentlyContinue | ForEach-Object { Remove-Item $_.FullName -Force -ErrorAction SilentlyContinue }
try { Copy-Item $dilc.FullName $stagedDilc -Force -ErrorAction Stop }
catch {
    # Zed is running the language server from it. Windows lets a running exe be renamed,
    # so the old one keeps serving until the server is restarted, and the new one is in place.
    Rename-Item $stagedDilc ("dilc-{0}.old" -f (Get-Date -Format 'HHmmss')) -Force
    Copy-Item $dilc.FullName $stagedDilc -Force
    Write-Host 'dilc was running (Zed): the new one is in place; restart the language server (command palette: "editor: restart language server").'
}
Write-Host "dilc:      $stagedDilc  (from $($dilc.FullName))"

# ---- 2 + 3. grammars ---------------------------------------------------------
$repo = Join-Path $zed '.grammar-repo'
if (-not $NoGrammars) {
    Push-Location $zed
    try {
        if (-not (Test-Path (Join-Path $zed 'node_modules\.bin'))) { npm install --no-audit --no-fund | Out-Null }
        foreach ($g in 'tree-sitter-dil', 'tree-sitter-dilblocks', 'tree-sitter-dilnav') {
            Push-Location (Join-Path $zed $g)
            try { npx tree-sitter generate 2>&1 | Where-Object { $_ -match 'rror' } | ForEach-Object { throw "generate $g failed: $_" } }
            finally { Pop-Location }
        }
    } finally { Pop-Location }
}

New-Item -ItemType Directory -Force $repo | Out-Null
foreach ($g in 'tree-sitter-dil', 'tree-sitter-dilblocks', 'tree-sitter-dilnav') {
    $dst = Join-Path $repo $g
    if (Test-Path $dst) { Remove-Item $dst -Recurse -Force }
    New-Item -ItemType Directory -Force $dst | Out-Null
    Copy-Item (Join-Path $zed "$g\src") (Join-Path $dst 'src') -Recurse
    Copy-Item (Join-Path $zed "$g\grammar.js") $dst
    Copy-Item (Join-Path $zed "$g\tree-sitter.json") $dst
}
Push-Location $repo
try {
    if (-not (Test-Path '.git')) { git init -q; git config user.email 'dil@localhost'; git config user.name 'dil' }
    git add -A
    git diff --cached --quiet
    if ($LASTEXITCODE -ne 0) { git commit -q -m 'grammars' }
    $rev = (git rev-parse HEAD).Trim()
} finally { Pop-Location }
Write-Host "grammars:  $repo @ $rev"

$toml = Get-Content (Join-Path $zed 'extension\extension.toml.in') -Raw
$toml = $toml.Replace('@GRAMMAR_REPO@', 'file:///' + (Fwd $repo)).Replace('@GRAMMAR_REV@', $rev)
Set-Content (Join-Path $zed 'extension\extension.toml') $toml -Encoding utf8

# ---- 4. the project's .zed ---------------------------------------------------------
$dotZed = Join-Path $Project '.zed'
New-Item -ItemType Directory -Force $dotZed | Out-Null

$settingsPath = Join-Path $dotZed 'settings.json'
$settings = @{}
if (Test-Path $settingsPath) {
    try { $settings = Get-Content $settingsPath -Raw | ConvertFrom-Json -AsHashtable }
    catch { throw "$settingsPath could not be read as JSON ($($_.Exception.Message)); add the entries from zed\project\settings.json by hand." }
}
$template = Get-Content (Join-Path $zed 'project\settings.json') -Raw
$template = $template.Replace('@DILC@', (Fwd $stagedDilc))
$tpl = $template | ConvertFrom-Json -AsHashtable
foreach ($k in $tpl.Keys) {
    if ($settings.ContainsKey($k) -and $settings[$k] -is [System.Collections.IDictionary]) {
        foreach ($k2 in $tpl[$k].Keys) { $settings[$k][$k2] = $tpl[$k][$k2] }
    } else { $settings[$k] = $tpl[$k] }
}
$settings | ConvertTo-Json -Depth 20 | Set-Content $settingsPath -Encoding utf8
Write-Host "settings:  $settingsPath"

$tasks = (Get-Content (Join-Path $zed 'project\tasks.json') -Raw).Replace('@REPO@', (Fwd $root)).Replace('@DILC@', (Fwd $stagedDilc))
Set-Content (Join-Path $dotZed 'tasks.json') $tasks -Encoding utf8
Write-Host "tasks:     $(Join-Path $dotZed 'tasks.json')"

# ---- debugger: one launch scenario per desktop preview that has been built --------
# (Zed debugger -> CodeLLDB. A preview built the normal way has no PDB, so there is
# nothing to step through; the "build debug preview" task makes one with symbols.)
$scenarios = @()
foreach ($exe in (Get-ChildItem (Join-Path $root 'build') -Directory -Filter 'arm64-v8a-*' -ErrorAction SilentlyContinue |
        ForEach-Object { Join-Path $_.FullName 'dil-preview\bin\dil-preview.exe' } | Where-Object { Test-Path $_ })) {
    $appName = (Split-Path (Split-Path (Split-Path (Split-Path $exe -Parent) -Parent) -Parent) -Leaf) -replace '^arm64-v8a-', ''
    # Only real apps, not the probes and test builds that also live under build\.
    if (-not (Test-Path (Join-Path $root "samples\$appName"))) { continue }
    $hasPdb  = Get-ChildItem (Split-Path $exe -Parent) -Filter '*.pdb' -ErrorAction SilentlyContinue
    $scenarios += [ordered]@{
        label   = "DIL preview: $appName" + $(if ($hasPdb) { '' } else { ' (no PDB: run "build debug preview" first)' })
        adapter = 'CodeLLDB'
        request = 'launch'
        program = (Fwd $exe)
        args    = @()
        cwd     = (Fwd (Split-Path $exe -Parent))
    }
}
if ($scenarios.Count -gt 0) {
    ConvertTo-Json -InputObject @($scenarios) -Depth 6 | Set-Content (Join-Path $dotZed 'debug.json') -Encoding utf8
    Write-Host "debugger:  $(Join-Path $dotZed 'debug.json')  ($($scenarios.Count) scenario(s))"
} else {
    Write-Host 'debugger:  no preview built yet; build one, then re-run this script.'
}

# ---- snippets (Zed's user snippet folder) ---------------------------------------------
$snipDir = Join-Path $env:APPDATA 'Zed\snippets'
New-Item -ItemType Directory -Force $snipDir | Out-Null
Copy-Item (Join-Path $zed 'snippets\*.json') $snipDir -Force
Write-Host "snippets:  $snipDir  (dil, dil-requests, dil-queries)"

# ---- keymap: only when asked, and only by adding to the file ---------------------------
$keymapPath = Join-Path $env:APPDATA 'Zed\keymap.json'
if ($Keymap) {
    $ours = Get-Content (Join-Path $zed 'keymap.json') -Raw
    if ((Test-Path $keymapPath) -and ((Get-Content $keymapPath -Raw) -match 'DIL: check this file')) {
        Write-Host 'keymap:    already has the DIL bindings'
    } elseif (Test-Path $keymapPath) {
        Copy-Item $keymapPath "$keymapPath.bak" -Force
        $cur = (Get-Content $keymapPath -Raw).TrimEnd()
        $block = $ours.Trim().TrimStart('[').TrimEnd(']').Trim()
        $close = $cur.LastIndexOf(']')
        $head  = $cur.Substring(0, $close).TrimEnd()
        $sep   = if ($head.EndsWith('[') -or $head.EndsWith(',')) { '' } else { ',' }
        Set-Content $keymapPath ($head + $sep + "`n" + $block + "`n]`n") -Encoding utf8
        Write-Host "keymap:    added to $keymapPath (backup: keymap.json.bak)"
    } else {
        Copy-Item (Join-Path $zed 'keymap.json') $keymapPath
        Write-Host "keymap:    wrote $keymapPath"
    }
} else {
    Write-Host "keymap:    not touched (run with -Keymap to add zed\keymap.json to $keymapPath)"
}

Write-Host ''
Write-Host 'Last step, in Zed: command palette -> "zed: install dev extension" -> choose:'
Write-Host "    $(Join-Path $zed 'extension')"
Write-Host "then open $Project and a .dil file."

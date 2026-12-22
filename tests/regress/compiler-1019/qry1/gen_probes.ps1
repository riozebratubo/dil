<#
.SYNOPSIS
    Writes the qry1 probes that cannot be typed by hand: deep nesting (stack
    depth of the recursive-descent expression parser and of qry_type_of /
    qry_expr_text / alts_of) and a CRLF file written byte for byte (a checkout
    could quietly turn a hand-written one back to LF).

    p13_deep_parens.qry     require (((((...1...))))) > 0, N deep
    p13b_deep_unary.qry     require !!!!...b, N deep
    p13c_deep_ternary.qry   {{ a ? (a ? (a ? ... 'x' : 'y') : 'y') : 'y' }}, N deep
    p13d_deep_plus.qry      {{ 'a' + 'a' + ... }} N terms (left-assoc chain)
    p14_crlf.qry            CRLF everywhere; a multi-line query with an error
                            on its third line, and a hole on line 2 of a string

.EXAMPLE
    .\gen_probes.ps1 -Depth 20000
#>
param([int] $Depth = 20000)

$here = $PSScriptRoot
$pre = "Database { id: d`n    Migration { version: 1; sql: `"CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT, n INTEGER)`" }`n}`n`n"

# p13: deep parentheses in a require
$open  = '(' * $Depth
$close = ')' * $Depth
$src = $pre + "Q { property int x: 1`n    require ${open}x${close} > 0 `"deep`"`n    query: `"SELECT id FROM t`" }`n"
[IO.File]::WriteAllText((Join-Path $here 'p13_deep_parens.qry'), $src, [Text.UTF8Encoding]::new($false))

# p13b: deep unary chain
$bangs = '!' * $Depth
$src = $pre + "Q { property bool b: true`n    require ${bangs}b `"deep`"`n    query: `"SELECT id FROM t`" }`n"
[IO.File]::WriteAllText((Join-Path $here 'p13b_deep_unary.qry'), $src, [Text.UTF8Encoding]::new($false))

# p13c: deep ternary inside a hole (the hole is lexed and parsed on its own)
$d3 = [Math]::Min($Depth, 5000)
$sb = [Text.StringBuilder]::new()
for ($i = 0; $i -lt $d3; $i++) { [void]$sb.Append("a ? (") }
[void]$sb.Append("'1'")
for ($i = 0; $i -lt $d3; $i++) { [void]$sb.Append(") : '1'") }
$src = $pre + "Q { property bool a: true`n    query: `"SELECT {{ " + $sb.ToString() + " }} FROM t`" }`n"
[IO.File]::WriteAllText((Join-Path $here 'p13c_deep_ternary.qry'), $src, [Text.UTF8Encoding]::new($false))

# p13d: a long + chain of literals in a hole
$d4 = [Math]::Min($Depth, 5000)
$sb = [Text.StringBuilder]::new()
[void]$sb.Append("'1'")
for ($i = 0; $i -lt $d4; $i++) { [void]$sb.Append(" + '1'") }
$src = $pre + "Q { query: `"SELECT {{ " + $sb.ToString() + " }} FROM t`" }`n"
[IO.File]::WriteAllText((Join-Path $here 'p13d_deep_plus.qry'), $src, [Text.UTF8Encoding]::new($false))

# p14: CRLF file
$lines = @(
    '// qry1 probe: CRLF line endings, written byte for byte by gen_probes.ps1.',
    'Database { id: d',
    '    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT, n INTEGER)" }',
    '}',
    '',
    'Multi { property int x',
    '    query: "SELECT id',
    '            FROM t',
    '            WHERE n = {nope}',
    '              AND id = {x}" }',
    '',
    'Hole { property bool b: true',
    '    query: "SELECT id FROM t',
    '            WHERE {{ b ? ''n = 1''',
    '                     : nope }}" }',
    '',
    'Ok { property bool b: true',
    '    query: "SELECT id FROM t',
    '            WHERE {{ b ? ''n = 1'' : ''n = 2'' }}',
    '              AND name IS NOT NULL" }',
    ''
)
$text = ($lines -join "`r`n")
[IO.File]::WriteAllText((Join-Path $here 'p14_crlf.qry'), $text, [Text.UTF8Encoding]::new($false))

# p14b: the same with a UTF-8 BOM in front
[IO.File]::WriteAllText((Join-Path $here 'p14b_bom_crlf.qry'), $text, [Text.UTF8Encoding]::new($true))

Write-Host "wrote p13*.qry (depth $Depth), p14_crlf.qry, p14b_bom_crlf.qry"

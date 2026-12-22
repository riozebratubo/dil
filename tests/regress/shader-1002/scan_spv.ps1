# dilc review 2026-10-02: scan a .spv for OpBranch/OpBranchConditional whose
# target id is 0 (invalid: SPIR-V ids start at 1). Usage: scan_spv.ps1 <file.spv>
param([string]$Path = "out/shader0.spv")
$bytes = [System.IO.File]::ReadAllBytes($Path)
$n = $bytes.Length / 4
$w = New-Object uint32[] $n
[System.Buffer]::BlockCopy($bytes, 0, $w, 0, $bytes.Length)
"magic={0:x8} version={1:x8} bound={2} words={3}" -f $w[0], $w[1], $w[3], $n
$i = 5
$bad = @()
while ($i -lt $n) {
    $op = $w[$i] -band 0xFFFF
    $len = $w[$i] -shr 16
    if ($len -eq 0) { "zero-length instruction at $i"; break }
    if ($op -eq 249 -and $w[$i+1] -eq 0) { $bad += "OpBranch %0 at word $i" }
    if ($op -eq 250 -and ($w[$i+2] -eq 0 -or $w[$i+3] -eq 0)) { $bad += "OpBranchConditional with %0 at word $i" }
    $i += $len
}
if ($bad.Count) { $bad } else { "no branch to id 0" }

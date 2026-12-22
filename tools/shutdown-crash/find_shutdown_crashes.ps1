# Lists every recent shutdown/restart and the errors, warnings, app crashes and
# "Application popup" (Event 26) entries logged around it. Used 2026-11-23 to
# pin the "app crashes when Windows shuts down" box on adb.exe 0xc0000142,
# launched by an app's server from WM_QUERYENDSESSION.
#
#   pwsh tools/shutdown-crash/find_shutdown_crashes.ps1 [-Days 14] [-Before 5] [-After 30]
param([int]$Days = 14, [int]$Before = 5, [int]$After = 30)

function Shorten([string]$s, [int]$n) {
  $s = (($s -split "`n")[0]) -replace '\s+', ' '
  if ($s.Length -gt $n) { $s.Substring(0, $n) } else { $s }
}

$shutdowns = Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 1074; StartTime = (Get-Date).AddDays(-$Days) } -ErrorAction SilentlyContinue
foreach ($s in $shutdowns) {
  $t = $s.TimeCreated
  "===== {0:yyyy-MM-dd HH:mm:ss}  {1}" -f $t, (Shorten $s.Message 100)
  foreach ($log in 'Application', 'System') {
    Get-WinEvent -FilterHashtable @{ LogName = $log; StartTime = $t.AddSeconds(-$Before); EndTime = $t.AddSeconds($After) } -ErrorAction SilentlyContinue |
      Where-Object { $_.LevelDisplayName -in 'Error', 'Warning', 'Critical' -or $_.Id -in 26, 100, 1000, 1001, 1002 } |
      ForEach-Object { "{0:HH:mm:ss} {1,-11} {2,5} {3,-28} {4}" -f $_.TimeCreated, $log, $_.Id, $_.ProviderName, (Shorten $_.Message 120) }
  }
}

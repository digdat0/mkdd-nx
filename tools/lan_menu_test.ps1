# Regression check (2026-12-15: after LAN MODE was chosen, the title screen stood still and the game's "Begin setup" question never
# came up until the menu was opened and closed: the flag that holds the title behind the online screens stayed on once they closed).
# One muted copy in build-win\test1: title, its network entry, LAN MODE, no further presses. The title must run again.
#   powershell -ExecutionPolicy Bypass -File tools\lan_menu_test.ps1
param([string]$iso = "E:\MKDD\MKDD.iso", [string]$dir = "test1", [int]$secs = 50)
$b = (Resolve-Path (Join-Path $PSScriptRoot "..\build-win\$dir")).Path
$ini = "$b\config\settings.ini"; $keep = Get-Content $ini
($keep -replace '^lan=0$', 'lan=1') | Set-Content -Encoding ascii $ini
Remove-Item "$b\logs\mkdd.log" -ErrorAction SilentlyContinue
$env:MKDD_ONLINE_TITLETEST = "1"; $env:MKDD_MENU_SCRIPT = "N L A"
try {
    $p = Start-Process -FilePath "$b\MKDD-NX.exe" -ArgumentList "`"$iso`"", '--play' -WorkingDirectory $b -PassThru
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $secs -and -not $p.HasExited) {
        Start-Sleep 2
        if ((Test-Path "$b\logs\mkdd.log") -and (Select-String -Path "$b\logs\mkdd.log" -Pattern 'the title screen runs again' -Quiet)) { break }
    }
    if (-not $p.HasExited) { $p | Stop-Process; $p.WaitForExit(5000) | Out-Null }
} finally {
    Remove-Item Env:MKDD_ONLINE_TITLETEST, Env:MKDD_MENU_SCRIPT
    $keep | Set-Content -Encoding ascii $ini
}
$log = "$b\logs\mkdd.log"
if (-not (Select-String -Path $log -Pattern 'menu script #\d+: A' -Quiet)) { "CHECK LAN MODE: not reached (the script did not press it)"; exit 2 }
if (Select-String -Path $log -Pattern 'the title screen runs again' -Quiet) { "CHECK LAN MODE: ok, the title screen runs on after the chooser"; exit 0 }
"CHECK LAN MODE: WRONG, the title screen stood still after the chooser closed"; exit 1

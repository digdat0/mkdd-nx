# Regression check: every xdelta in -mods installs (the install log names the mod) and the last one boots.
# Mod files are never in the repo: point -mods at a folder with the makers' .xdelta files, -iso at the clean disc.
# 2.1.0 broke this (MODS holds the DOL hashes with the LAN selection applied; install compared the disc's own).
param([Parameter(Mandatory)][string]$mods, [Parameter(Mandatory)][string]$iso, [int]$secs = 240)
$root = Split-Path $PSScriptRoot
$dir = Join-Path $root "build-win\modtest"
Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue
New-Item -ItemType Directory "$dir\mods", "$dir\config" -Force | Out-Null
Copy-Item "$root\build-win\MKDD-NX.exe" $dir
Copy-Item "$mods\*.xdelta" "$dir\mods"
Copy-Item $iso "$dir\GM4E01.iso"
"launcher=0`nvolume=0`ndisc=GM4E01.iso" | Set-Content "$dir\config\windows.ini"
$n = (Get-ChildItem "$dir\mods\*.xdelta").Count
$p = Start-Process "$dir\MKDD-NX.exe" -WorkingDirectory $dir -PassThru
$end = (Get-Date).AddSeconds($secs); $log = "$dir\logs\mkdd.log"
while ((Get-Date) -lt $end) {
    Start-Sleep 5
    if ((Test-Path $log) -and ((Select-String $log -Pattern "install: .* installed; playing" -ErrorAction SilentlyContinue).Count -ge $n)) { break }
}
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
$ok = (Select-String $log -Pattern "install: .* installed; playing").Count
$bad = (Select-String $log -Pattern "no mod this build supports").Count
if ($ok -eq $n -and $bad -eq 0) { "CHECK mod install: PASS ($ok of $n installed)" } else { "CHECK mod install: FAIL ($ok of $n installed, $bad unsupported)" }

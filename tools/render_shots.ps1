# Renderer check: one muted PC copy races a stock course alone (online host, bot driver, 1 lap) and saves a screen every n frames.
#   powershell -File tools\render_shots.ps1 -course 2 [-secs 60] [-every 45] [-scale 2]
# Course = the slot number (customtrack.c CT_SLOTS: 2 Baby Park, 5 Mario Circuit, 6 Daisy Cruiser, 1 Peach Beach, 15 Rainbow Road).
# Runs in build-win\rendtest (own config; volume 0); closes only the game it started. Shots: build-win\rendtest\logs\dk_shot_N.ppm
param([int]$course = 2, [int]$secs = 60, [int]$every = 45, [int]$scale = 0, [string]$iso = "E:\MKDD\MKDD.iso", [string]$exe = "")
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot
$d = Join-Path $root "build-win\rendtest"
New-Item -ItemType Directory -Force "$d\config", "$d\logs" | Out-Null
Copy-Item $(if ($exe) { $exe } else { "$root\build-win\MKDD-NX.exe" }) "$d\MKDD-NX.exe" -Force
Set-Content -Encoding ascii "$d\config\windows.ini" "launcher=0`nauto_update=0`nfullscreen=0`nwindow=1280x720`nvolume=0"
Set-Content -Encoding ascii "$d\config\settings.ini" "logging=1`nmod=off"
Set-Content "$d\config\dk_capture" ""
Remove-Item -ErrorAction SilentlyContinue "$d\logs\mkdd.log", "$d\logs\dk_shot_*"
$env:MKDD_ONLINE_UITEST = "host"; $env:MKDD_ONLINE_PLAYERS = "1"; $env:MKDD_ONLINE_BOT = "1"; $env:MKDD_ONLINE_LAPS = "1"; $env:MKDD_ONLINE_COURSE = "$course"
$env:MKDD_ONLINE_CH = "0,1"; $env:MKDD_ONLINE_NAME = "SHOT"; $env:MKDD_SHOT_EVERY = "$every"; $env:MKDD_ONLINE_TITLETEST = "1"
try { $p = Start-Process -FilePath "$d\MKDD-NX.exe" -ArgumentList "`"$iso`"", "--play" -WorkingDirectory $d -PassThru }
finally { foreach ($v in "MKDD_ONLINE_UITEST", "MKDD_ONLINE_PLAYERS", "MKDD_ONLINE_BOT", "MKDD_ONLINE_LAPS", "MKDD_ONLINE_COURSE", "MKDD_ONLINE_CH", "MKDD_ONLINE_NAME", "MKDD_SHOT_EVERY", "MKDD_ONLINE_TITLETEST") { Remove-Item "Env:$v" -ErrorAction SilentlyContinue } }
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt $secs -and -not $p.HasExited) { Start-Sleep -Seconds 2 }
$crashed = $p.HasExited
if (-not $crashed) { $p | Stop-Process; $p.WaitForExit(5000) | Out-Null }
"{0}: shots {1}{2}" -f $(if ($crashed) { "EXITED" } else { "ok" }), @(Get-ChildItem "$d\logs\dk_shot_*" -ErrorAction SilentlyContinue).Count, ""
Select-String -Path "$d\logs\mkdd.log" -Pattern "online: |race " -ErrorAction SilentlyContinue | Select-Object -First 12 | ForEach-Object { $_.Line }

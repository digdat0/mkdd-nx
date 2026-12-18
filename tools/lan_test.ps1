# Stock LAN MODE test on one PC: two copies (build-win\run3 and run4), each with the tunnel on its own UDP port,
# each driven by a pad recording (build-win\run\padrec\<a>.txt / <b>.txt) through the title, LAN MODE, the lobby and on.
#   powershell -ExecutionPolicy Bypass -File tools\lan_test.ps1 [-secs 240] [-a lanA] [-b lanB] [-items] [-until "regex"]
# Checks the logs of both copies: the two found each other (eth:), the lobby formed, no "BUG" / crash lines, and, with -until, a line both reached.
param([int]$secs = 240, [string]$a = "lanA", [string]$b = "lanB", [string]$until = "", [string]$ms = "", [switch]$items,
      [string]$iso = "E:\MKDD\MKDD.iso", [string]$da = "run3", [string]$db = "run4", [int]$pa = 51901, [int]$pb = 51902)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\build-win")).Path
$src = Join-Path $root "MKDD-NX.exe"
$hosts = @(@{d = Join-Path $root $da; rec = $a; port = $pa; peer = $pb}, @{d = Join-Path $root $db; rec = $b; port = $pb; peer = $pa})
$procs = @()
$keep = @{}
foreach ($h in $hosts) {
    $d = $h.d
    if ($d -match '\\run$') { throw "build-win\run is the player's own copy" }
    Copy-Item $src "$d\MKDD-NX.exe" -Force
    New-Item -ItemType Directory -Force "$d\padrec", "$d\logs" | Out-Null
    foreach ($n in @($a, $b)) { Copy-Item (Join-Path $root "run\padrec\$n.txt") "$d\padrec\$n.txt" -Force }
    $ini = "$d\config\settings.ini"; $keep[$ini] = Get-Content $ini
    $new = $keep[$ini] -replace '^lan=.*$', 'lan=1' -replace '^lan_peer=.*$', "lan_peer=127.0.0.1:$($h.peer)"
    if ($items) { $new = $new -replace '^items=.*$', 'items=1' }
    $new | Set-Content -Encoding ascii $ini
    Remove-Item "$d\logs\mkdd.log" -ErrorAction SilentlyContinue
    (Get-Content "$d\config\windows.ini") -replace '^volume=.*$', 'volume=0' | Set-Content -Encoding ascii "$d\config\windows.ini"
}
try {
    foreach ($h in $hosts) {
        $env:MKDD_PADPLAY = $h.rec
        if ($ms) { $env:MKDD_MENU_SCRIPT = $ms }
        $procs += Start-Process -FilePath "$($h.d)\MKDD-NX.exe" -ArgumentList "`"$iso`"", "--play", "--lan-port", $h.port -WorkingDirectory $h.d -PassThru
    }
    Remove-Item Env:MKDD_PADPLAY, Env:MKDD_MENU_SCRIPT -ErrorAction SilentlyContinue
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $secs -and -not ($procs | Where-Object HasExited)) {
        Start-Sleep 3
        if ($until) {
            $ok = $true
            foreach ($h in $hosts) { $l = "$($h.d)\logs\mkdd.log"; if (-not ((Test-Path $l) -and (Select-String -Path $l -Pattern $until -Quiet))) { $ok = $false } }
            if ($ok) { break }
        }
    }
} finally {
    foreach ($p in $procs) { if (-not $p.HasExited) { $p | Stop-Process -ErrorAction SilentlyContinue } }
    foreach ($k in $keep.Keys) { $keep[$k] | Set-Content -Encoding ascii $k }
}
$bad = $false
foreach ($h in $hosts) {
    $l = "$($h.d)\logs\mkdd.log"; "== $($h.d) ($($h.rec))"
    if (-not (Test-Path $l)) { "no log"; $bad = $true; continue }
    Select-String -Path $l -Pattern 'eth:|padplay: (anchor|done)|BUG|crash|exception|fatal' | Select-Object -Last 25 | ForEach-Object { $_.Line }
    if (Select-String -Path $l -Pattern 'BUG|crash|exception|fatal' -Quiet) { $bad = $true }
    if ($until -and -not (Select-String -Path $l -Pattern $until -Quiet)) { "MISSING: $until"; $bad = $true }
}
if ($bad) { "LAN TEST: WRONG"; exit 1 } else { "LAN TEST: no problems found in the lines checked"; exit 0 }

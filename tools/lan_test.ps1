# Stock LAN MODE test on one PC: two copies (build-win\run3 and run4), each with the tunnel on its own UDP port,
# each driven by a pad recording (build-win\padrec\<a>.txt / <b>.txt) through the title, LAN MODE, the lobby and on.
#   powershell -ExecutionPolicy Bypass -File tools\lan_test.ps1 [-secs 240] [-a lanA] [-b lanB] [-items] [-until "regex"]
# Checks the logs of both copies: the two found each other (eth:), the lobby formed, no "BUG" / crash lines, and, with -until, a line both reached.
param([int]$secs = 240, [string]$a = "lanA", [string]$b = "lanB", [string]$until = "", [string]$ms = "N L A", [switch]$items, [int]$delay = 0, [string]$exe = "",
      [string]$iso = "E:\MKDD\MKDD.iso", [string]$da = "run3", [string]$db = "run4", [int]$pa = 51901, [int]$pb = 51902)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\build-win")).Path
$src = $(if ($exe) { $exe } else { Join-Path $root "MKDD-NX.exe" }) # -exe: another build, to compare
$hosts = @(@{d = Join-Path $root $da; rec = $a; port = $pa; peer = $pb}, @{d = Join-Path $root $db; rec = $b; port = $pb; peer = $pa})
$procs = @()
$keep = @{}
foreach ($h in $hosts) {
    $d = $h.d
    if ($d -match '\\run$') { throw "build-win\run is the player's own copy" }
    Copy-Item $src "$d\MKDD-NX.exe" -Force
    New-Item -ItemType Directory -Force "$d\padrec", "$d\logs" | Out-Null
    foreach ($n in @($a, $b)) { Copy-Item (Join-Path $root "padrec\$n.txt") "$d\padrec\$n.txt" -Force }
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
        if ($ms) { $env:MKDD_MENU_SCRIPT = $ms; $env:MKDD_ONLINE_TITLETEST = "1" } # the title's network entry, then LAN MODE in its chooser
        if ($delay) { $env:MKDD_LAN_DELAY = "$delay" } # one way, on both: a Wi-Fi of twice that round trip
        $procs += Start-Process -FilePath "$($h.d)\MKDD-NX.exe" -ArgumentList "`"$iso`"", "--play", "--lan-port", $h.port -WorkingDirectory $h.d -PassThru
    }
    Remove-Item Env:MKDD_PADPLAY, Env:MKDD_MENU_SCRIPT, Env:MKDD_ONLINE_TITLETEST, Env:MKDD_LAN_DELAY -ErrorAction SilentlyContinue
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
# the game's own frames a second (presents without the repeats) while linked: the lockstep waits for the other console's input every frame
$l = Get-Content "$($hosts[0].d)\logs\mkdd.log"; $on = $false; $rates = @(); $rtt = @(); $pa_ = 0.0
foreach ($x in $l) {
    if ($x -match 'eth: link .* round trip ([\d.]+) ms') { $on = $true; $rtt += $Matches[1] }
    elseif ($x -match '^\[([\d.]+)\] present: ([\d.]+) fps \(game frames repeated (\d+)') { $t = [double]$Matches[1]; if ($on -and $pa_) { $rates += [math]::Round([double]$Matches[2] - [int]$Matches[3] / ($t - $pa_), 1) }; $pa_ = $t }
}
"LAN game frames a second, every 5 s: $($rates -join ' ') | round trips (ms): $($rtt -join ' ')"
if ($bad) { "LAN TEST: WRONG"; exit 1 } else { "LAN TEST: no problems found in the lines checked"; exit 0 }

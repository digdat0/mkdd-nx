# Many-console online test on one PC: the host in build-win\test1 (never run: the player's copy), guests in run2..run8 (made here when missing), over 127.0.0.1.
#   powershell -File tools\online_multi.ps1 -layouts 1,1,1 [-secs 420] [-bot] [-testpad] [-laps 1] [-rematch 0] [-cup N] [-trick] [-tsecs 30]
#                                                       [-battle 0..2] [-bend frame] [-course N]
# -layouts: one entry per console, a digit of controllers for each of its karts: "1" one player, "11" two players in two karts (split screen),
# "2" two players in one kart, "r0" one player who rides second in console 0's kart ("r2": console 2's, by joining order). The lobby is driven by MKDD_ONLINE_UITEST (no menu presses: tools\online_test.ps1 -menu covers those).
# The consoles run muted. The exe is build-win\MKDD-NX.exe, copied to every folder.
param([string[]]$layouts = @("1", "1", "1"), [int]$secs = 420, [switch]$bot, [switch]$testpad, [string]$laps = "1", [string]$rematch = "", [string]$cup = "",
      [switch]$trick, [string]$tsecs = "30", [string]$battle = "", [string]$bend = "900", [string]$course = "", [string]$quit = "", [string]$end = "", [string]$delay = "3", [switch]$same, [string]$iso = "E:\MKDD\MKDD.iso")
$ErrorActionPreference = "Stop"
if ($layouts.Count -eq 1 -and $layouts[0].Contains(",")) { $layouts = $layouts[0].Split(",") }
$n = $layouts.Count
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\build-win")).Path
$dirs = @(1..$n | ForEach-Object { Join-Path $root $(if ($_ -eq 1) { "test1" } else { "run$_" }) })
foreach ($i in 0..($n - 1)) {
    $d = $dirs[$i]
    if (-not (Test-Path $d)) {
        New-Item -ItemType Directory $d | Out-Null
        foreach ($s in "config", "save", "mods") { if (Test-Path (Join-Path $root "run2\$s")) { Copy-Item -Recurse (Join-Path $root "run2\$s") (Join-Path $d $s) } }
    }
    Copy-Item (Join-Path $root "MKDD-NX.exe") $d
    Remove-Item -ErrorAction SilentlyContinue (Join-Path $d "logs\mkdd.log")
}
# muted while testing: each console's volume is set to 0 and put back after
$inis = @{}
foreach ($d in $dirs) {
    $ini = Join-Path $d "config\windows.ini"
    if (Test-Path $ini) { $inis[$ini] = Get-Content -Raw $ini; ($inis[$ini] -replace '(?m)^volume=\d+', 'volume=0') | Set-Content -NoNewline $ini }
    # the copies draw at the native resolution (less heat on the test PC), put back after
    $set = Join-Path (Split-Path $ini) "settings.ini"
    if ((Test-Path $set)) { $inis[$set] = Get-Content -Raw $set; ($inis[$set] -replace '(?m)^docked_res=\d+', 'docked_res=0') | Set-Content -NoNewline $set }
}
$common = @{ MKDD_ONLINE_DELAY = $delay; MKDD_ONLINE_PLAYERS = "$n"; MKDD_ONLINE_LAPS = $laps }
if ($bot) { $common.MKDD_ONLINE_BOT = "1" }
if ($testpad) { $common.MKDD_ONLINE_TESTPAD = "1" }
if ($rematch) { $common.MKDD_ONLINE_REMATCH = $rematch }
if ($cup) { $common.MKDD_ONLINE_CUP = $cup }
if ($course) { $common.MKDD_ONLINE_COURSE = $course }
if ($trick) { $common.MKDD_ONLINE_MODE = "trick"; $common.MKDD_TRICK_SECS = $tsecs; $common.MKDD_ONLINE_JUMP = "3" }
if ($battle) { $common.MKDD_ONLINE_MODE = "battle"; $common.MKDD_ONLINE_BTYPE = $battle; $common.MKDD_ONLINE_BATTLE_END = $bend }
$procs = @()
function Start-Console($i) {
    $vars = $common.Clone()
    $vars.MKDD_ONLINE_UITEST = $(if ($i -eq 0) { "host" } else { "guest" })
    $vars.MKDD_ONLINE_NAME = $(if ($i -eq 0) { "HOST" } else { "GUEST$i" })
    if ($layouts[$i] -match '^r(\d+)$') { $vars.MKDD_ONLINE_RIDE = $Matches[1]; $vars.MKDD_ONLINE_LAYOUT = "1" } else { $vars.MKDD_ONLINE_LAYOUT = $layouts[$i] }
    if ($quit -match '^(\d+):(\d+)$' -and [int]$Matches[1] -eq $i) { $vars.MKDD_ONLINE_QUIT = $Matches[2] } # -quit i:frame: console i (0 the host) leaves its first race there by the in-race question
    if ($end -match '^(\d+)(:lobby)?$' -and $i -eq 0) { $vars.MKDD_ONLINE_QUIT = $Matches[1]; $vars.MKDD_ONLINE_END = $(if ($Matches[2]) { "2" } else { "1" }) } # -end frame: the host ends the first race for everyone there (frame:lobby: it leaves there, and ends it from the lobby 5 s later)
    $vars.MKDD_ONLINE_CH = "$(($i * 4) % 20),$(($i * 4 + 1) % 20)"
    if ($same) { $vars.MKDD_ONLINE_CH = "0,1" } # -same: every console picks Mario (two of them in one kart: the passenger becomes Luigi)
    foreach ($k in $vars.Keys) { Set-Item "Env:$k" $vars[$k] }
    try { return Start-Process -FilePath (Join-Path $dirs[$i] "MKDD-NX.exe") -ArgumentList "`"$iso`"", "--play" -WorkingDirectory $dirs[$i] -PassThru }
    finally { foreach ($k in $vars.Keys) { Remove-Item "Env:$k" -ErrorAction SilentlyContinue } }
}
try {
    $started = Get-Date
    $procs += Start-Console 0
    $hlog = Join-Path $dirs[0] "logs\mkdd.log"
    for ($i = 0; $i -lt 120; $i++) { # the guests only once the host has its port
        Start-Sleep -Milliseconds 500
        if ((Test-Path $hlog) -and (Get-Item $hlog).LastWriteTime -ge $started -and (Select-String -Path $hlog -Pattern "online: UDP port" -Quiet)) { break }
    }
    for ($i = 1; $i -lt $n; $i++) { # one after the other: the joining order is the console number (-layouts r1, -quit 1:frame)
        Start-Sleep -Milliseconds 700; $procs += Start-Console $i
        $glog = Join-Path $dirs[$i] "logs\mkdd.log"
        for ($w = 0; $w -lt 60 -and $i + 1 -lt $n; $w++) { Start-Sleep -Milliseconds 500; if ((Test-Path $glog) -and (Select-String -Path $glog -Pattern "online: joined as slot" -Quiet)) { break } }
    }
    "started $n consoles, pids $(($procs | ForEach-Object { $_.Id }) -join ', ')"
    $want = 1 + $(if ($rematch) { [int]$rematch } else { 0 })
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $secs -and -not $procs[0].HasExited) { # stop early once every console has ended every race
        Start-Sleep -Seconds 3
        $done = 0
        foreach ($d in $dirs) { $l = Join-Path $d "logs\mkdd.log"; if ((Test-Path $l) -and @(Select-String -Path $l -Pattern "online: race \d+ over after").Count -ge $want) { $done++ } }
        if ($done -eq $n) { Start-Sleep -Seconds 4; break }
    }
}
finally {
    foreach ($p in $procs) { if ($p -and -not $p.HasExited) { $p | Stop-Process; $p.WaitForExit(5000) | Out-Null } }
    foreach ($ini in $inis.Keys) { $inis[$ini] | Set-Content -NoNewline $ini }
}
# ---- checks: every console must tell the same story ----
$ends = @(); $places = @(); $pos = @(); $setup = @(); $fins = @()
for ($i = 0; $i -lt $n; $i++) {
    $log = Join-Path $dirs[$i] "logs\mkdd.log"
    if (-not (Test-Path $log)) { "CHECK console $($i): NO LOG"; continue }
    $race = @(Select-String -Path $log -Pattern "online: race frame 0").Count
    # after the finish the game drives the karts itself and each console only stays close: windows past it are not compared
    $f = @(Select-String -Path $log -Pattern "online: race \d+: finished at frame (\d+)" | ForEach-Object { [int]$_.Matches[0].Groups[1].Value })
    $fins += $f -join ","
    $over = $false
    $stats = @(foreach ($m in Select-String -Path $log -Pattern "online: race frame 0|online: race \d+: finished at|online: frame \d+,") {
            if ($m.Line -match "race frame 0") { $over = $false } elseif ($m.Line -match "finished at") { $over = $true } elseif (-not $over) { $m } })
    $bad = @($stats | Where-Object { $_.Line -match "kart error avg ([1-9]|0\.[1-9])" }).Count
    $win = @($stats | Where-Object { $_.Line -match "kart error avg" }).Count
    $gave = @(Select-String -Path $log -Pattern "waits \d+ .*?, ([1-9]\d*) gave up").Count
    $e = @(Select-String -Path $log -Pattern "online: race \d+ over after (\d+) frames" | ForEach-Object { $_.Matches[0].Groups[1].Value }) -join ","
    $ends += $e
    $places += @(Select-String -Path $log -Pattern "online: race \d+ (places|trick points|battle):(.*)$" | ForEach-Object { $_.Matches[0].Groups[2].Value -replace '\(.*', '' }) -join "|"
    $setup += @(Select-String -Path $log -Pattern "online: race set up: (\d+) karts, (\d+) riders" | ForEach-Object { "$($_.Matches[0].Groups[1].Value)/$($_.Matches[0].Groups[2].Value)" }) -join ","
    $pos += , @($stats | Where-Object { $_.Line -match "kart0 at" } | ForEach-Object { ($_.Line -replace '^.*?online: (frame \d+),.*?( kart0 at)', '$1$2' -replace ' rng0.*', '') -replace ' slot \d: input.*?;', '' })
    "CHECK console $($i) [$($layouts[$i])]: " + $(if (-not $race) { "NO RACE STARTED" } elseif ($bad) { "kart error NONZERO in $bad of $win windows" } elseif ($race -lt 1 + $(if ($rematch) { [int]$rematch } else { 0 })) { "ONLY $race race(s) of $(1 + [int]$rematch)" } elseif ($win -lt 3 -and -not ($i -eq 0 -and @($layouts | Where-Object { $_ -notmatch "^r" }).Count -eq 1)) { "TOO FEW KART ERROR WINDOWS ($win)" } elseif ($gave) { "INPUT GAVE UP in $gave windows" } else { "$race race(s), kart error 0 in all $win windows, ends at $e" })
}
"CHECK setup: " + $(if (@($setup | Sort-Object -Unique).Count -eq 1 -and $setup[0]) { "every console built the same race ($($setup[0]) karts/riders)" } else { "DIFFER ($($setup -join ' ; '))" })
if ($bot) { "CHECK race finish: " + $(if (@($fins | Sort-Object -Unique).Count -eq 1 -and $fins[0]) { "the same frame on every console ($($fins[0]))" } else { "DIFFER or none ($($fins -join ' ; '))" })
    "CHECK race ends (the results screen may differ by one press): $($ends -join ' ; ')"
    "CHECK results: " + $(if (@($places | Sort-Object -Unique).Count -eq 1 -and $places[0]) { "the same on every console ($($places[0]))" } else { "DIFFER ($($places -join ' ; '))" }) }
$m = ($pos | ForEach-Object { $_.Count } | Measure-Object -Minimum).Minimum
$diff = 0
for ($i = 1; $i -lt $pos.Count; $i++) { if ($m -ge 1 -and (Compare-Object @($pos[0])[0..($m - 1)] @($pos[$i])[0..($m - 1)])) { $diff++ } }
"CHECK positions: " + $(if ($m -lt 3) { "TOO FEW WINDOWS ($m)" } elseif ($diff) { "DIFFER on $diff console(s)" } else { "identical on all $n consoles over $m windows" })
# -quit i:frame (with -bot): the console that left must not hold the others up: every one still in must reach the finish and the results, the same frame
if ($quit -match '^(\d+):' -and $bot) {
    $li = [int]$Matches[1]; $stuck = @(); $fr = @()
    for ($i = 0; $i -lt $n; $i++) { if ($i -ne $li) { if ($fins[$i]) { $fr += $fins[$i] } else { $stuck += $i } } }
    "CHECK leaver: " + $(if ($stuck.Count) { "FAIL: console(s) $($stuck -join ',') never finished the race the leaver left" } elseif (@($fr | Sort-Object -Unique).Count -ne 1) { "FAIL: finish frames differ ($($fr -join ' ; '))" } else { "the others finished at frame $($fr[0]), the same on each" })
}
# -end frame: the host ended the race for everyone: every guest leaves it by itself within 2 s of play, none finishes it, and (with -rematch) the next race starts
if ($end) {
    $bad = @(); $at = @()
    for ($i = 0; $i -lt $n; $i++) {
        $log = Join-Path $dirs[$i] "logs\mkdd.log"
        $said = @(Select-String -Path $log -Pattern "online: race \d+: the host ends it for everyone").Count
        $m1 = Select-String -Path $log -Pattern "online: race 1: leaving at frame (\d+) \((.*)\)" | Select-Object -First 1
        if (-not $m1) { $bad += "console $i never left"; continue }
        $at += $m1.Matches[0].Groups[1].Value
        if ($i -eq 0 -and $said -ne 1) { $bad += "the host did not end it" }
        if ($i -gt 0 -and $m1.Matches[0].Groups[2].Value -ne "THE HOST ENDED THE RACE") { $bad += "console $i left for another reason: $($m1.Matches[0].Groups[2].Value)" }
        if (-not (Select-String -Path $log -Pattern "online: back on the title screen after leaving" -Quiet)) { $bad += "console $i is not back" }
    }
    "CHECK host ends race: " + $(if ($bad.Count) { "FAIL: $($bad -join ', ')" } else { "everyone left (frames $($at -join ', ')) and is back at the lobby" })
}

# Two-console online test on one PC (runtime/online_game.c). Consoles: build-win\run (host) and build-win\run2 (guest).
#   powershell -File tools\online_test.ps1 [-secs 90] [-hostplay name] [-guestplay name] [-correct 0.4] [-delay 3]
# MKDD_PADPLAY scripts (runtime/padrec.c) drive each console's player 1 in the menus; the guest joins by 127.0.0.1.
# The exes are the ones in each folder (copy build-win\MKDD-NX.exe to both first). Logs: <folder>\logs\mkdd.log.
param([int]$secs = 90, [string]$hostplay = "", [string]$guestplay = "", [string]$correct = "0.4", [string]$delay = "3",
      [string]$iso = "E:\MKDD\MKDD.iso", [switch]$noguest, [switch]$lanfirst, [switch]$hostfirst, [switch]$testpad, [string]$testbreak = "", [switch]$ui, [switch]$menu, [switch]$ride, [switch]$rail, [switch]$picks, [switch]$endlobby, [switch]$couch, [switch]$bot, [string]$laps = "", [string]$tricks = "", [string]$rematch = "", [string]$seed = "", [string]$cup = "", [string]$botwait = "", [switch]$trick, [string]$tsecs = "", [string]$battle = "", [string]$bend = "", [switch]$title, [switch]$cpus, [string]$quit = "", [string]$guestlayout = "", [string]$hostdir = "run", [string]$ex = "", [switch]$menuex, [switch]$resetup, [switch]$hostleave, [string]$loss = "", [string]$abort = "", [switch]$force, [switch]$pad2, [switch]$autoready)
# -loss percent[,ms]: both consoles drop that share of what they send, and the link is dead for ms of every 700 (a bad Wi-Fi)
# -abort host|guest (with -ui): that console leaves the session while the first race's course loads; the other must get back to a lobby or the party page
if ($loss) { $env:MKDD_ONLINE_LOSS = $loss } else { Remove-Item Env:MKDD_ONLINE_LOSS -ErrorAction SilentlyContinue }
if ($abort) { $env:MKDD_ONLINE_ABORT = $abort } else { Remove-Item Env:MKDD_ONLINE_ABORT -ErrorAction SilentlyContinue }
# -ex hex (with -ui): the lobby's coins / drafting / cheats bits (online_ui.h ONL_EX_*). -menuex (with -menu): the host sets them by the buttons
# (a cup by RACE TYPE, any special and perfect starts in CHEATS, coins on, drafting medium), with pictures of those pages (logs/ui_*.ppm)
if ($menuex) { $cup = "0"; $ex = "1d" }
if ($ex -and -not $menuex) { $env:MKDD_ONLINE_EX = $ex } else { Remove-Item Env:MKDD_ONLINE_EX -ErrorAction SilentlyContinue }
# -cpus: the karts nobody has are the computer's. -quit host:900 / guest:900 (with -menu -bot): that console leaves its first race at that
# frame by the in-race question; with 2 consoles both must come back to the lobby, and with -rematch 1 race again from there
if ($cpus) { $env:MKDD_ONLINE_CPUS = "1" } else { Remove-Item Env:MKDD_ONLINE_CPUS -ErrorAction SilentlyContinue }
# -guestlayout 11: two players, two karts, on the guest (with -quit host:frame, the guest then has two people and must race on)
# -title (with -menu): both consoles open the lobby by the title screen's ONLINE PLAY, as a player does, not by the − menu
# -trick (with -ui): the lobby is set to Trick Style (with -cup: that trick cup); -tsecs shortens the 2:00 battles. -testbreak (with -trick) also adds 500
# points to each console's copy of the other kart at that battle frame: the owner's score must win back
if ($trick) { $env:MKDD_ONLINE_MODE = "trick" } else { Remove-Item Env:MKDD_ONLINE_MODE -ErrorAction SilentlyContinue }
if ($trick -and $tsecs) { $env:MKDD_TRICK_SECS = $tsecs } else { Remove-Item Env:MKDD_TRICK_SECS -ErrorAction SilentlyContinue }
if ($testbreak) { $env:MKDD_ONLINE_TESTBREAK = $testbreak } else { Remove-Item Env:MKDD_ONLINE_TESTBREAK -ErrorAction SilentlyContinue }
if ($trick) { $env:MKDD_ONLINE_JUMP = "3" } else { Remove-Item Env:MKDD_ONLINE_JUMP -ErrorAction SilentlyContinue } # the bot finds no ramps: it hop jumps to trick
# -cup 0..3 (with -ui or -menu): the lobby is set to that stock cup; a full cup is -bot -laps 1 -rematch 3 -secs 1500
if ($cup) { $env:MKDD_ONLINE_CUP = $cup } else { Remove-Item Env:MKDD_ONLINE_CUP -ErrorAction SilentlyContinue }
# -botwait frames (with -bot): the host's kart starts late in the odd races, the guest's in the even ones, so each wins in turn
if ($botwait) { $env:MKDD_ONLINE_BOTWAIT = $botwait } else { Remove-Item Env:MKDD_ONLINE_BOTWAIT -ErrorAction SilentlyContinue }
# -battle 0..2 (balloons, Shine Thief, Bob-omb; with -ui or -menu): the lobby is set to that battle; -bend frame ends each battle there (the same on
# both consoles; the bot alone seldom ends one). -testbreak also changes each console's copy of the other kart's battle count: the owner's must win back
if ($battle) { $env:MKDD_ONLINE_MODE = "battle"; $env:MKDD_ONLINE_BTYPE = $battle; if ($testbreak) { $env:MKDD_ONLINE_TESTBREAK = $testbreak } } else { Remove-Item Env:MKDD_ONLINE_BTYPE -ErrorAction SilentlyContinue }
if ($battle -and $bend) { $env:MKDD_ONLINE_BATTLE_END = $bend } else { Remove-Item Env:MKDD_ONLINE_BATTLE_END -ErrorAction SilentlyContinue }
# -menu picks the mode on the menu itself: a mode preset by the environment would be stepped on from there
if ($menu) { Remove-Item Env:MKDD_ONLINE_MODE, Env:MKDD_ONLINE_CUP -ErrorAction SilentlyContinue } # (the battle type stays: the menu script picks the arena only)
$ErrorActionPreference = "Stop"
$root = Join-Path $PSScriptRoot "..\build-win"
$h = (Resolve-Path (Join-Path $root $hostdir)).Path # (-hostdir: a folder of its own, when the player's copy in run is open)
$g = (Resolve-Path (Join-Path $root "run2")).Path
if ($menu) { $guestplay = ""; $hostplay = "" }
# Regression check (2026-12-14: with LAN mode off, the default, the title screen had no entry for the online mode): the menu test runs with it off
if ($menu) { foreach ($d in $h, $g) { $ini = Join-Path $d "config\settings.ini"; if (Test-Path $ini) { (Get-Content $ini) -replace '^lan=1$', 'lan=0' | Set-Content -Encoding ascii $ini } } }
foreach ($d in $h, $g) { Remove-Item -ErrorAction SilentlyContinue (Join-Path $d "logs\mkdd.log") }
$env:MKDD_ONLINE_PLAINRULES = "1" # every rule off unless asked for (the lobby's own defaults have them on)
function Start-Console($dir, $mode, $name, $play) {
    if ($menu) { # real menu navigation: MKDD_MENU_SCRIPT presses the online screen's buttons (switch/menu_online.inc)
        # title -> its network entry (MKDD_ONLINE_TITLETEST) -> the chooser (N) -> the party card. Host: HOST, then the rail
        # (LOBBY DRIVERS RACE READY START LEAVE). Guest: JOIN, wait for the lobby found (F), join, a driver change, X: ready.
        # b = B pressed; B = wait for the screen to come back after a race.
        $hostPick = "D D A A R A A"                       # RACE SETUP: race, the second cup's first track, OK
        $guest = "N R A D A F A P D A R A R A b b X"
        if ($cup) { $hostPick = "D D A X A " + ("R " * [int]$cup) + "A A" }   # the mode page to cups (X), on to that cup, OK
        if ($menuex) { $hostPick = "c D c D A c X c A c A c D D D D R D R R D D D A A D D D D A c b D A c" }
        if ($trick) { $hostPick = "D D A R A R A A" } # Trick Style, then its second cup's first track
        if ($battle) { $hostPick = "D D A R R A " + ("R " * [int]$battle) + "A A" } # Battle, then an arena
        if ($trick -or $battle) { $guest = "N R A D A F A P . . . . . . . . . . . . D A R A R A b b X" } # (after the host's picks)
        $h = "N c R c A A P $hostPick D A S D A"
        # -force: the guest never readies; the host presses START (which readies it), is told someone is not ready, presses again and goes without them
        # -pad2 (with -guestlayout 11): the guest's second controller picks the second kart's drivers (script letters a d e l w are its A Down Right Left Up)
        if ($pad2) { $guest = "N R A D A F A P D A e a e a b b X" }
        # -autoready: START pressed by a host that never readied, with the guest ready: START readies it and goes at once
        # -ride (with -menu -cpus): the guest sits down in the host's kart by the PLAYERS row (P1, then WITH HOST), tries to pick the driver (refused) and picks the passenger
        if ($ride) { $guest = "N R A D A F A P . . . . . . . . . . . . A A c D A . . c b D A c b L A R A R A c A X"; $h = "N c R c A A P $hostPick D A S c D A" }
        # -picks (with -menu, 2026-12-21: a new lobby still showed Mario, Luigi and the Red Fire): nothing is picked for the player. Both press READY too soon (refused),
        # the kart before the drivers is not asked for, then pick all three; the host first picked in a lobby it left: the new one is empty again. Pictures all along
        if ($picks) {
            $h = "N R A A c D A c R A c R A A c A c b b . . A . . c P X c D A R A R A A A U A A R A A D A S c D A"
            $guest = "N R A D A F A P X c . . . . . . D A R A R A A c A X"
            $env:MKDD_ONLINE_NOPICK = "1"
        }
        # -rail (with -menu): pictures of the rail's coloured buttons picked, in both halves of their pulse (READY!, START, LEAVE): each must flash
        if ($rail) { $h = "N c R c A A P $hostPick D A . . . . . . S c . c . c . c D c . c . c . c D c . c . c . c U A" }
        if ($autoready) { $h = "N c R c A A P $hostPick D D A" }
        if ($force) { $h = "N c R c A A P $hostPick D D A . . . . c A"; $guest = "N R A D A F A P D A R A R A b b" }
        # NEXT RACE (both ready by themselves). -resetup: the host walks RACE SETUP first, changing nothing: the cup must go on
        if ($cup -and -not $quit) { $h += $(if ($resetup) { " B D D A A A A S D D A" } else { " B S D D D D A" }) * $(if ($rematch) { [int]$rematch } else { 0 }) }
        # -couch (with -menu): two people on the host, one kart: the second controller presses A in the lobby (a), picks WITH PLAYER 1 (d a), and the team is confirmed; the guest has a kart of its own
        if ($couch) { $h = "N R A A P a c d c a . c A R c A c b b D A R A R A A c A . c A S D A" }
        # -endlobby (with -menu -quit host:frame -guestlayout 11: the guest's two people race on): back in the lobby the host's START reads END RACE; pressed twice, it ends the race for them
        if ($endlobby) { $h += " B . . D D D D c A c A . . . c" }
        if ($quit -and $rematch) { $h += " B X . . S D D D D A"; $guest += " B X" } # back after leaving: both ready up again, the host starts
        if ($quit -and ($quit -split ':')[0] -eq $mode.Split('=')[0].Replace("join", "guest")) { $env:MKDD_ONLINE_QUIT = ($quit -split ':')[1] }
        # -hostleave (2026-12-14, the Switch froze here): the host, a guest in its lobby, presses START too soon, then B twice, hosts again and leaves
        if ($hostleave) { $h = "N c R c A A P D D D D A b b . . c A . . . . c b b . . M . . c"; $guest = "N R A D A F A P" }
        $env:MKDD_MENU_SCRIPT = $(if ($mode -eq "host") { $h } else { $guest })
        $env:MKDD_ONLINE_TITLETEST = "1"
        $env:MKDD_ONLINE_NAME = $name; $env:MKDD_ONLINE_CORRECT = $correct; $env:MKDD_ONLINE_DELAY = $delay
        if ($testpad) { $env:MKDD_ONLINE_TESTPAD = "1" }
        if ($bot) { $env:MKDD_ONLINE_BOT = "1" }; if ($laps) { $env:MKDD_ONLINE_LAPS = $laps }; if ($tricks) { $env:MKDD_ONLINE_TRICKS = $tricks }; if ($rematch) { $env:MKDD_ONLINE_REMATCH = $rematch }; if ($seed) { $env:MKDD_ONLINE_SEED = $seed }
        $env:MKDD_ONLINE_CH = $(if ($mode -eq "host") { "0,1" } else { "8,9" })
        if ($guestlayout -and $mode -ne "host") { $env:MKDD_ONLINE_LAYOUT = $guestlayout }
        if ($mode -eq "host" -and $env:MKDD_HOSTLAYOUT) { $env:MKDD_ONLINE_LAYOUT = $env:MKDD_HOSTLAYOUT } # test: the host's karts too (both consoles with two)
        try { return Start-Process -FilePath (Join-Path $dir "MKDD-NX.exe") -ArgumentList "`"$iso`"", "--play" -WorkingDirectory $dir -PassThru }
        finally { foreach ($v in "MKDD_ONLINE_LAYOUT", "MKDD_ONLINE_TITLETEST", "MKDD_MENU_SCRIPT", "MKDD_ONLINE_NAME", "MKDD_ONLINE_CORRECT", "MKDD_ONLINE_DELAY", "MKDD_ONLINE_TESTPAD", "MKDD_ONLINE_CH", "MKDD_ONLINE_BOT", "MKDD_ONLINE_LAPS", "MKDD_ONLINE_TRICKS", "MKDD_ONLINE_REMATCH", "MKDD_ONLINE_SEED", "MKDD_ONLINE_QUIT", "MKDD_ONLINE_NOPICK") { Remove-Item "Env:$v" -ErrorAction SilentlyContinue } }
    }
    if ($ui) { # the − menu's lobby calls made by themselves (MKDD_ONLINE_UITEST): no environment session, no menu script
        $env:MKDD_ONLINE_UITEST = $(if ($mode -eq "host") { "host" } else { "guest" }); $env:MKDD_ONLINE_NAME = $name; $env:MKDD_ONLINE_CORRECT = $correct; $env:MKDD_ONLINE_DELAY = $delay
        if ($testpad) { $env:MKDD_ONLINE_TESTPAD = "1" }
        if ($bot) { $env:MKDD_ONLINE_BOT = "1" }; if ($laps) { $env:MKDD_ONLINE_LAPS = $laps }; if ($tricks) { $env:MKDD_ONLINE_TRICKS = $tricks }; if ($rematch) { $env:MKDD_ONLINE_REMATCH = $rematch }; if ($seed) { $env:MKDD_ONLINE_SEED = $seed }
        if ($guestlayout -and $mode -ne "host") { $env:MKDD_ONLINE_LAYOUT = $guestlayout }
        $env:MKDD_ONLINE_CH = $(if ($mode -eq "host") { "0,1" } else { "8,9" })
        try { return Start-Process -FilePath (Join-Path $dir "MKDD-NX.exe") -ArgumentList "`"$iso`"", "--play" -WorkingDirectory $dir -PassThru }
        finally { foreach ($v in "MKDD_ONLINE_LAYOUT", "MKDD_ONLINE_UITEST", "MKDD_ONLINE_NAME", "MKDD_ONLINE_CORRECT", "MKDD_ONLINE_DELAY", "MKDD_ONLINE_TESTPAD", "MKDD_ONLINE_CH") { Remove-Item "Env:$v" -ErrorAction SilentlyContinue } }
    }
    $env:MKDD_ONLINE = $mode; $env:MKDD_ONLINE_NAME = $name; $env:MKDD_ONLINE_CORRECT = $correct; $env:MKDD_ONLINE_DELAY = $delay; $env:MKDD_ONLINE_P2COPY = "1"; if ($testpad) { $env:MKDD_ONLINE_TESTPAD = "1" }; if ($testbreak) { $env:MKDD_ONLINE_TESTBREAK = $testbreak }
    if ($play) { $env:MKDD_PADPLAY = $play } else { Remove-Item Env:MKDD_PADPLAY -ErrorAction SilentlyContinue }
    try { return Start-Process -FilePath (Join-Path $dir "MKDD-NX.exe") -ArgumentList "`"$iso`"", "--play" -WorkingDirectory $dir -PassThru }
    finally { foreach ($v in "MKDD_ONLINE", "MKDD_ONLINE_NAME", "MKDD_ONLINE_CORRECT", "MKDD_ONLINE_DELAY", "MKDD_PADPLAY", "MKDD_ONLINE_P2COPY", "MKDD_ONLINE_TESTPAD", "MKDD_ONLINE_TESTBREAK") { Remove-Item "Env:$v" -ErrorAction SilentlyContinue } }
}
for ($i = 0; $i -lt 20 -and (Get-Process MKDD-NX -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 500 }
# the build under test (not into run: that is the player's copy). 2026-12-21: a test ran on the build before the one it was for
foreach ($d in $h, $g) { if ((Split-Path $d -Leaf) -ne "run") { Copy-Item (Join-Path $root "MKDD-NX.exe") $d -Force } }
$started = Get-Date
$ph = Start-Console $h "host" "HOST" $hostplay
# the guest only once the host has its port: a guest that boots faster takes it and joins itself (2026-12-12)
$hlog = Join-Path $h "logs\mkdd.log"
for ($i = 0; $i -lt 120; $i++) {
    Start-Sleep -Milliseconds 500
    if ((Test-Path $hlog) -and (Get-Item $hlog).LastWriteTime -ge $started -and (Select-String -Path $hlog -Pattern "online: UDP port" -Quiet)) { break }
}
Start-Sleep -Seconds 1
$pg = $null
if ($lanfirst) { $env:MKDD_TEST_LANPLAY = "1" } # the guest as after a LAN game in the same run of the app
if ($hostfirst) { $env:MKDD_TEST_LAPS = "3" } # (with -ui -bot -laps 1) the guest has two laps left when the host's race ends and the host quits from the results
if (-not $noguest) { $pg = Start-Console $g "join=127.0.0.1:51910" "GUEST" $guestplay }
Remove-Item Env:MKDD_TEST_LANPLAY, Env:MKDD_TEST_LAPS -ErrorAction SilentlyContinue
"started host pid $($ph.Id)" + $(if ($pg) { ", guest pid $($pg.Id)" } else { "" })
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt $secs -and -not $ph.HasExited) { Start-Sleep -Seconds 2 }
foreach ($p in $ph, $pg) { if ($p -and -not $p.HasExited) { $p | Stop-Process; $p.WaitForExit(5000) | Out-Null } }
foreach ($d in @(@("host", $h), @("guest", $g))) {
    "=== $($d[0]) log (online lines)"
    $log = Join-Path $d[1] "logs\mkdd.log"
    if (Test-Path $log) { Select-String -Path $log -Pattern "online|padplay:|flow:|tracks:|menu script" | ForEach-Object { $_.Line } | Select-Object -First 80 }
}
if ($hostleave) { # every press of the host's script was made: the game did not stop on the way (it logs each one)
    $want = 0; foreach ($c in "N c R c A A P D D D D A b b . . c A . . . . c b b . . M . . c".Split(' ')) { if ($c -notin "N", "P", ".") { $want++ } }
    $hl = Join-Path $h "logs\mkdd.log"
    $got = @(Select-String -Path $hl -Pattern "menu script #").Count
    "CHECK host leaves the lobby: " + $(if ($got -ge $want) { "all $got presses made" } else { "STOPPED after $got of $want presses" })
}
# Regression check (2026-12-11: the race seed differed per console, so the starting grids did): both consoles must report the same
# kart positions and no kart error, and the same jump/trick events.
# a window that ends after its race's finish covers the results screen, which each console's own buttons drive: not compared (2026-12-13)
function Get-RacingLines($log) {
    $done = $false
    foreach ($l in Get-Content $log) {
        if ($l -match 'online: race frame 0') { $done = $false } elseif ($l -match 'online: race \d+: finished at frame') { $done = $true }
        if (-not $done) { $l }
    }
}
# Regression check (2026-12-15: a console that had played LAN mode ran the course's 3 laps in a 1 lap online race): the game's own value, on both
if ($laps -and -not $trick -and -not $battle -and -not $abort) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $log = Join-Path $d[1] "logs\mkdd.log"
        $got = @(if (Test-Path $log) { Select-String -Path $log -Pattern "the game's lap override is (\d+)" | ForEach-Object { $_.Matches[0].Groups[1].Value } })
        "CHECK laps ($($d[0])): " + $(if (-not $got) { "NO RACE" } elseif (@($got | Where-Object { $_ -ne $laps }).Count) { "WRONG: the game has $($got -join ',') , the host chose $laps" } else { "ok, $laps" })
    }
}
# Regression check (2026-12-15: the host quit from its results while the guests were still racing, and they froze): the guest must leave the race by itself
if ($hostfirst) {
    $gl = Join-Path $g "logs\mkdd.log"
    $left = Select-String -Path $gl -Pattern "race 1: leaving at frame (\d+) \((.*)\)" | Select-Object -First 1
    "CHECK host quits first: " + $(if ($left) { "the guest left the race at frame $($left.Matches[0].Groups[1].Value): $($left.Matches[0].Groups[2].Value)" } else { "FAIL: the guest was never taken out of the race" })
}
$pos = @{}
foreach ($d in $(if ($abort) { @() } else { @(@("host", $h), @("guest", $g)) })) { # (-abort: no race is run)
    $log = Join-Path $d[1] "logs\mkdd.log"
    if (-not (Test-Path $log)) { continue }
    $pos[$d[0]] = (Get-RacingLines $log | Select-String -Pattern "frame \d+,.*kart0 at" | ForEach-Object { ($_.Line -replace '^\[[0-9.]*\] ', '' -replace 'rtt.*?kart0', 'kart0' -replace ' waits.*', '') -replace 'slot \d: input [0-9/]* exact(, kart error avg [0-9.]* max [0-9.]* units \([0-9]* samples, [0-9]* snapped\))?;', '' })
    $bad = Get-RacingLines $log | Select-String -Pattern "kart error avg ([1-9]|0\.[1-9])" -Quiet
    $win = @(Get-RacingLines $log | Select-String -Pattern "kart error avg").Count # windows that measured it (the host's copy of the guest's kart, the guest's of the host's)
    $race = @(Select-String -Path $log -Pattern "online: race frame 0").Count
    # the other kart's reports must be compared all race long (2026-12-12: they were dropped while its console ran ahead)
    $few = @(Get-RacingLines $log | Select-String -Pattern "frame \d+, rtt.*samples" | ForEach-Object { if ($_.Line -match "\((\d+) samples") { [int]$Matches[1] } else { 0 } })
    "CHECK $($d[0]) reports: " + $(if (-not $few.Count) { "NO WINDOWS" } elseif (($few | Measure-Object -Minimum).Minimum -lt 60) { "NOT COMPARED in $(@($few | Where-Object { $_ -lt 60 }).Count) of $($few.Count) windows" } else { "compared in all $($few.Count) windows (at least $(($few | Measure-Object -Minimum).Minimum) of 300 frames)" })
    "CHECK $($d[0]): " + $(if (-not $race) { "NO RACE STARTED" } elseif ($bad) { "kart error NONZERO" } elseif ($win -lt 3) { "TOO FEW KART ERROR WINDOWS ($win)" } else { "kart error 0 in every one of $win windows" })
}
if ($pos.host -and $pos.guest) { # the windows both consoles logged (the test stops one console a moment before the other)
    # paired by race and frame: a console that leaves can log one window more than the other (2026-12-14: paired by order,
    # the guest's last window before leaving read as a difference in every later one)
    $at = @{}
    foreach ($side in "host", "guest") {
        $at[$side] = @{}
        foreach ($l in @($pos[$side])) { if ($l -match "frame (\d+),") { $f = $Matches[1]; $r = if ($l -match " race (\d+);") { $Matches[1] } else { "0" }; $at[$side]["$r/$f"] = $l } }
    }
    $both = @($at.host.Keys | Where-Object { $at.guest.ContainsKey($_) })
    $off = @($both | Where-Object { $at.host[$_] -cne $at.guest[$_] })
    $alone = $at.host.Count + $at.guest.Count - 2 * $both.Count
    "CHECK positions: " + $(if ($both.Count -lt 3) { "TOO FEW WINDOWS ($($both.Count))" } elseif ($off.Count) { "DIFFER (race/frame $(($off | Sort-Object) -join ', '))" } elseif ($alone -gt 4) { "$alone WINDOWS ON ONE CONSOLE ONLY" } else { "identical on both consoles over $($both.Count) windows" })
}
# -testbreak: the push of each console's copy of the other kart must really move it (2026-12-12: it was written to the pose matrix, which the game
# rebuilds from mPos, so the push and the correction both did nothing) and the owner's reports must pull it back
if ($testbreak) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $line = Select-String -Path (Join-Path $d[1] "logs\mkdd.log") -Pattern "TEST: error of my copy.*frames\):(.*)" | Select-Object -First 1
        $v = if ($line) { @($line.Matches[0].Groups[1].Value.Trim() -split ' ' | ForEach-Object { [int]$_ }) } else { @() }
        $peak = ($v | Measure-Object -Maximum).Maximum
        "CHECK push ($($d[0])): " + $(if (-not $v.Count) { "NOT MEASURED" } elseif ($peak -lt 100) { "THE PUSH DID NOT MOVE THE KART (peak $peak)" } elseif ($v[-1] -gt 10) { "NOT PULLED BACK (peak $peak, after 120 frames $($v[-1]))" } else { "moved $peak units and pulled back to $($v[-1])" })
    }
}
# Regression check (2026-12-13: entered from the title screen, the drive to the race chose it again and the menu paused the game)
if ($title -or $menu) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $k = @(Select-String -Path (Join-Path $d[1] "logs\mkdd.log") -Pattern "the network entry chosen on the title screen").Count
        "CHECK $($d[0]) title: " + $(if ($k -eq 1) { "the network entry chosen once" } else { "the network entry chosen $k times" })
    }
}
# The online pages' game art and kart gauges (read from the disc and the running game: a missing one leaves a hole on the page). Every
# page's button path is walked by the scripts above, so a page that stops the walk shows as a missing race below.
if ($menu) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $log = Join-Path $d[1] "logs\mkdd.log"
        $bad = @(Select-String -Path $log -Pattern "menu: online: (art .* missing|race2d art missing|kart gauges missing|cup art .* missing)").Count
        $art = [bool](Select-String -Path $log -Pattern "menu: online: race2d art read" -Quiet)
        "CHECK $($d[0]) pages: " + $(if ($bad) { "ART OR GAUGES MISSING" } elseif ($art) { "their art and gauges read" } else { "NEVER DRAWN" })
    }
}
# Rounds (2026-12-11: a race ends in the lobby, the host picks the next course, both consoles end every race on the same frame)
if (($ui -or $menu) -and -not $abort) {
    $want = 1 + $(if ($rematch) { [int]$rematch } else { 0 })
    $ends = @{}; $fins = @{}
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $log = Join-Path $d[1] "logs\mkdd.log"
        if (-not (Test-Path $log)) { continue }
        $ends[$d[0]] = @(Select-String -Path $log -Pattern "online: race \d+ over after (\d+) frames" | ForEach-Object { $_.Matches[0].Groups[1].Value })
        # the finish is the simulation's, the same frame on both; "over" is when this console's player left the results, so it may differ (2026-12-13)
        $fins[$d[0]] = @(Select-String -Path $log -Pattern "online: race \d+: finished at frame (\d+)" | ForEach-Object { $_.Matches[0].Groups[1].Value })
        $starts = @(Select-String -Path $log -Pattern "online: race frame 0").Count
        "CHECK $($d[0]) rounds: " + $(if ($starts -ne $want) { "STARTED $starts RACES, WANTED $want" } elseif ($bot -and $ends[$d[0]].Count -ne $want) { "ENDED $($ends[$d[0]].Count) RACES, WANTED $want" } else { $(if ($bot) { "$want races started and ended" } else { "$want race started (the test pad does not finish it)" }) })
    }
    if ($fins.host -and $fins.guest) { "CHECK race finish: " + $(if (-not (Compare-Object $fins.host $fins.guest)) { "the same frames on both consoles ($($fins.host -join ', '))" } else { "DIFFER ($($fins.host -join ', ') / $($fins.guest -join ', '))" }) }
    elseif ($bot) { "CHECK race finish: NOT LOGGED ON BOTH CONSOLES" }
}
# Cups (2026-12-12): both consoles see the same places every race and the same standings; the points are the places' own, the courses the cup's four in order
if (($ui -or $menu) -and $cup -and -not $trick) {
    $races = 1 + $(if ($rematch) { [int]$rematch } else { 0 })
    $pl = @{}; $st = @{}; $crs = @{}
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $log = Join-Path $d[1] "logs\mkdd.log"
        if (-not (Test-Path $log)) { continue }
        $pl[$d[0]] = @(Select-String -Path $log -Pattern "online: race \d+ places: (.*)$" | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() })
        $st[$d[0]] = @(Select-String -Path $log -Pattern "online: race \d+: (cup standings .*)$" | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() })
    }
    $log = Join-Path $h "logs\mkdd.log"
    $crs = @(Select-String -Path $log -Pattern "online: start: course (-?\d+),.* cup (\d+) race (\d+), ok" | ForEach-Object { "$($_.Matches[0].Groups[1].Value):$($_.Matches[0].Groups[3].Value)" })
    $wantc = @(0..($races - 1) | ForEach-Object { "$(-2 - ([int]$cup * 4 + $_ % 4)):$($_ % 4 + 1)" })
    "CHECK cup courses: " + $(if (-not (Compare-Object $crs $wantc -SyncWindow 0)) { "the cup's in order ($($crs -join ', '))" } else { "WRONG ($($crs -join ', '); wanted $($wantc -join ', '))" })
    "CHECK cup places: " + $(if (@($pl.host).Count -ne $races -or @($pl.guest).Count -ne $races) { "LOGGED $(@($pl.host).Count) / $(@($pl.guest).Count), WANTED $races" } elseif (Compare-Object $pl.host $pl.guest -SyncWindow 0) { "DIFFER ($($pl.host -join ' | ') / $($pl.guest -join ' | '))" } else { "the same on both consoles ($($pl.host -join ' | '))" })
    $pts = @(0, 0, 0, 0, 0, 0, 0, 0); $table = @(10, 8, 6, 4, 3, 2, 1, 0); $want = @()
    for ($i = 0; $i -lt @($pl.host).Count; $i++) {
        $p = @($pl.host)[$i] -split ' '
        $gain = @(0..7 | ForEach-Object { $v = [int]$p[$_]; if (($_ -lt 2 -or $cpus) -and $v -ge 1) { $table[$v - 1] } else { 0 } })
        0..7 | ForEach-Object { $pts[$_] += $gain[$_] }
        $want += "cup standings after $($i % 4 + 1) of 4: points $($pts -join ' '), gained $($gain -join ' ')"
    }
    foreach ($c in "host", "guest") {
        "CHECK cup standings ($c): " + $(if (@($st[$c]).Count -ne $want.Count) { "LOGGED $(@($st[$c]).Count), WANTED $($want.Count)" } elseif (Compare-Object $st[$c] $want -SyncWindow 0) { "WRONG ($($st[$c] -join ' | '); wanted $($want -join ' | '))" } else { "as the places give ($(@($st[$c])[-1]))" })
    }
    if ($botwait -and @($pl.host).Count -ge 2) { "CHECK cup winners: " + $(if (@($pl.host)[0] -like "2 1*" -and @($pl.host)[1] -like "1 2*") { "the guest won race 1, the host race 2, as held back" } else { "UNEXPECTED ($($pl.host -join ' | '))" }) }
}
# Trick Style (2026-12-12): the trick points are the same on both consoles every battle, the sims agree (nothing had to be set from its owner,
# but for -testbreak), the tracks are the lobby's, and a cup adds the points up
if (($ui -or $menu) -and $trick) {
    $races = 1 + $(if ($rematch) { [int]$rematch } else { 0 })
    $tp = @{}; $fix = @{}; $st = @{}; $trk = @{}
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $log = Join-Path $d[1] "logs\mkdd.log"
        if (-not (Test-Path $log)) { continue }
        $m = @(Select-String -Path $log -Pattern "online: race \d+ trick points: ([0-9 ]+) \((\d+) set from their owner\)")
        $tp[$d[0]] = @($m | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() })
        $fix[$d[0]] = @($m | ForEach-Object { [int]$_.Matches[0].Groups[2].Value })
        $trk[$d[0]] = @(Select-String -Path $log -Pattern "online: race \d+: Trick Style on track (\d+)" | ForEach-Object { $_.Matches[0].Groups[1].Value })
        $st[$d[0]] = @(Select-String -Path $log -Pattern "online: race \d+: (cup standings .*)$" | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() })
    }
    "CHECK trick battles: " + $(if (Select-String -Path (Join-Path $h "logs\mkdd.log") -Pattern "trick comp: retry" -Quiet) { "ONE RESTARTED (the end menu did not quit)" } else { "each ended at its end menu" })
    "CHECK trick tracks: " + $(if (@($trk.host).Count -ne $races -or (Compare-Object $trk.host $trk.guest -SyncWindow 0)) { "WRONG ($($trk.host -join ',') / $($trk.guest -join ','))" } else { "the same on both consoles ($($trk.host -join ', '))" })
    "CHECK trick points: " + $(if (@($tp.host).Count -ne $races -or @($tp.guest).Count -ne $races) { "LOGGED $(@($tp.host).Count) / $(@($tp.guest).Count), WANTED $races" } elseif (Compare-Object $tp.host $tp.guest -SyncWindow 0) { "DIFFER ($($tp.host -join ' | ') / $($tp.guest -join ' | '))" } elseif (@($tp.host | Where-Object { $_ -match '^0 0 ' }).Count) { "NOBODY SCORED ($($tp.host -join ' | '))" } else { "the same on both consoles ($($tp.host -join ' | '))" })
    $n = ($fix.host + $fix.guest | Measure-Object -Sum).Sum
    "CHECK trick sims: " + $(if ($testbreak) { $(if ($n -ge 2) { "the pushed scores were set back by their owners ($n times)" } else { "THE PUSHED SCORE WAS NOT SET BACK ($n)" }) } elseif ($n) { "SCORES HAD TO BE SET FROM THEIR OWNER $n TIMES" } else { "both consoles scored both karts alike by themselves" })
    if ($cup) {
        $wantc = @(0..($races - 1) | ForEach-Object { "$([int]$cup * 4 + $_ % 4 + 1)" })
        "CHECK trick cup tracks: " + $(if (-not (Compare-Object $trk.host $wantc -SyncWindow 0)) { "the cup's in order" } else { "WRONG ($($trk.host -join ', '); wanted $($wantc -join ', '))" })
        $pts = @(0, 0, 0, 0, 0, 0, 0, 0); $want = @()
        for ($i = 0; $i -lt @($tp.host).Count; $i++) {
            $p = @($tp.host)[$i] -split ' '; $gain = @(0..7 | ForEach-Object { if ($_ -lt 2 -or $cpus) { [int]$p[$_] } else { 0 } })
            0..7 | ForEach-Object { $pts[$_] += $gain[$_] }
            $want += "cup standings after $($i % 4 + 1) of 4: points $($pts -join ' '), gained $($gain -join ' ')"
        }
        foreach ($c in "host", "guest") {
            "CHECK trick cup standings ($c): " + $(if (@($st[$c]).Count -ne $want.Count) { "LOGGED $(@($st[$c]).Count), WANTED $($want.Count)" } elseif (Compare-Object $st[$c] $want -SyncWindow 0) { "WRONG ($($st[$c] -join ' | '); wanted $($want -join ' | '))" } else { "as the points add up ($(@($st[$c])[-1]))" })
        }
    }
}
# Battle (2026-12-12): the lobby's arena and type on both consoles, the same counts and places at the end, the sims agreeing
if (($ui -or $menu) -and $battle) {
    $races = 1 + $(if ($rematch) { [int]$rematch } else { 0 })
    $bs = @{}; $fix = @{}; $pl = @{}; $ar = @{}
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $log = Join-Path $d[1] "logs\mkdd.log"
        if (-not (Test-Path $log)) { continue }
        $m = @(Select-String -Path $log -Pattern "online: race \d+ battle: (.*) \((\d+) set from their owner\)")
        $bs[$d[0]] = @($m | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() })
        $fix[$d[0]] = @($m | ForEach-Object { [int]$_.Matches[0].Groups[2].Value })
        $pl[$d[0]] = @(Select-String -Path $log -Pattern "online: race \d+ places: (.*)$" | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() })
        $ar[$d[0]] = @(Select-String -Path $log -Pattern "online: race \d+: ([A-Z -]+ on [A-Z' -]+)$" | ForEach-Object { $_.Matches[0].Groups[1].Value })
    }
    "CHECK battle arena: " + $(if (@($ar.host).Count -ne $races -or (Compare-Object $ar.host $ar.guest -SyncWindow 0)) { "WRONG ($($ar.host -join ',') / $($ar.guest -join ','))" } else { "the same on both consoles ($($ar.host -join ', '))" })
    "CHECK battle end: " + $(if (@($bs.host).Count -ne $races -or @($bs.guest).Count -ne $races) { "LOGGED $(@($bs.host).Count) / $(@($bs.guest).Count), WANTED $races" } elseif ((Compare-Object $bs.host $bs.guest -SyncWindow 0) -or (Compare-Object $pl.host $pl.guest -SyncWindow 0)) { "DIFFER ($($bs.host -join ' | ') places $($pl.host -join ' | ') / $($bs.guest -join ' | ') places $($pl.guest -join ' | '))" } else { "the same on both consoles ($($bs.host -join ' | '); places $($pl.host -join ' | '))" })
    $n = ($fix.host + $fix.guest | Measure-Object -Sum).Sum
    "CHECK battle sims: " + $(if ($testbreak) { $(if ($n -ge 2) { "the changed counts were set back by their owners ($n times)" } else { "THE CHANGED COUNT WAS NOT SET BACK ($n)" }) } elseif ($n) { "COUNTS HAD TO BE SET FROM THEIR OWNER $n TIMES" } else { "both consoles counted both karts alike by themselves" })
}
# The lobby's extras (2026-12-13): the same word on both consoles, and each thing it turns on really runs (positions and coins held are
# compared with the positions above)
if ($ex) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $log = Join-Path $d[1] "logs\mkdd.log"
        $bits = [Convert]::ToInt32($ex, 16)
        $got = @(Select-String -Path $log -Pattern "online: race \d+ rules: .*, extras ([0-9a-f]+)" | ForEach-Object { $_.Matches[0].Groups[1].Value })
        "CHECK extras ($($d[0])): " + $(if (-not $got.Count) { "NOT LOGGED" } elseif (@($got | Where-Object { $_ -ne $ex }).Count) { "WRONG ($($got -join ', '), wanted $ex)" } else { $ex })
        if ($bits -band 1) {
            $laid = @(Select-String -Path $log -Pattern "coins: course .*: \d+ coins").Count
            $held = @(Select-String -Path $log -Pattern " coins [0-9a-f]*[1-9a-f][0-9a-f]*;").Count
            "CHECK coins ($($d[0])): " + $(if (-not $laid) { "NONE LAID" } elseif (-not $held) { "NOBODY PICKED ONE UP" } else { "laid and picked up ($held windows)" })
        }
        if ($bits -band 16) { $n = @(Select-String -Path $log -Pattern "perfect start: kart").Count; "CHECK perfect starts ($($d[0])): " + $(if ($n -lt $(if ($cpus) { 8 } else { 2 })) { "ONLY $n KARTS" } else { "$n karts" }) }
        if ($bits -band 6) { "INFO drafting boosts ($($d[0])): $(@(Select-String -Path $log -Pattern 'draft: kart').Count)" }
    }
}
# No frame may be guessed (2026-12-13: consoles that all waited on lost packets sent nothing again, guessed after a second and parted)
if (-not $abort) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $w = @(Get-RacingLines (Join-Path $d[1] "logs\mkdd.log") | ForEach-Object { if ($_ -match "waits (\d+) .*?max ([0-9.]+) ms\), (\d+) gave up") { [pscustomobject]@{ n = [int]$Matches[1]; max = [double]$Matches[2]; gave = [int]$Matches[3] } } })
        $gave = ($w | Measure-Object gave -Sum).Sum
        "CHECK waits ($($d[0])): " + $(if (-not $w.Count) { "NOT LOGGED" } elseif ($gave) { "$gave FRAMES GUESSED" } else { "no frame guessed ($(($w | Measure-Object n -Sum).Sum) waits, longest $(($w | Measure-Object max -Maximum).Maximum) ms)" })
    }
}
# The cheats' values must hold still under the running race (2026-12-13: set off and on again every frame on another thread, one console in a
# while played a frame without coins or drafting and parted from the others)
if ($ex) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $w = @(Select-String -Path (Join-Path $d[1] "logs\mkdd.log") -Pattern "gave up; (\d+) torn" | ForEach-Object { [long]$_.Matches[0].Groups[1].Value })
        $t = ($w | Measure-Object -Maximum).Maximum
        "CHECK cheats steady ($($d[0])): " + $(if (-not $w.Count) { "NOT LOGGED" } elseif ($t) { "SEEN IN BETWEEN $t TIMES" } else { "never seen in between" })
    }
}
# A console that leaves while a course loads: the other is not left on a black screen
if ($abort) {
    $other = $(if ($abort -eq "host") { @("guest", $g) } else { @("host", $h) })
    $log = Join-Path $other[1] "logs\mkdd.log"
    $gaveup = @(Select-String -Path $log -Pattern "online: race 1: given up while it loaded|online: race 1: leaving at frame").Count
    $page = @(Select-String -Path $log -Pattern "the lobby page opened by itself|online: back on the title screen after leaving").Count
    "CHECK abort ($($other[0])): " + $(if (-not $gaveup) { "DID NOT GIVE THE RACE UP" } elseif (-not $page) { "DID NOT COME BACK TO THE TITLE" } else { "gave the race up and came back" })
}
# -cpus: the same computer drivers on both consoles; -quit: the leaver and the one left alone are both back at the lobby
if ($cpus) {
    $c = @{}
    foreach ($d in @(@("host", $h), @("guest", $g))) { $c[$d[0]] = @(Select-String -Path (Join-Path $d[1] "logs\mkdd.log") -Pattern "online: (kart \d+: computer: .*)$" | ForEach-Object { $_.Matches[0].Groups[1].Value }) }
    "CHECK computer karts: " + $(if (-not $c.host.Count) { "NONE" } elseif (Compare-Object $c.host $c.guest -SyncWindow 0) { "DIFFER ($($c.host.Count) / $($c.guest.Count))" } else { "the same on both consoles ($($c.host.Count) lines)" })
}
# Regression check (2026-12-13: a computer kart far from every human skipped its collisions, on one console and not the other, so they parted):
# every kart collides with course objects and items, in every window of a race and the first of a battle (later an eliminated kart does not)
if ($cpus -and -not $abort) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $w = @(Get-RacingLines (Join-Path $d[1] "logs\mkdd.log") | ForEach-Object { if ($_ -match " collide (\d+);") { $Matches[1] } })
        if ($battle -or $trick) { $w = @($w | Select-Object -First 1) }
        $off = @($w | Where-Object { $_ -notmatch "^1+$" })
        "CHECK computer collisions ($($d[0])): " + $(if (-not $w.Count) { "NOT LOGGED" } elseif ($off.Count) { "SOME KARTS SKIPPED in $($off.Count) of $($w.Count) windows ($($off[0]))" } else { "every kart collides ($($w.Count) windows)" })
    }
}
# -cpus in a battle (trick or not): the port's own drivers run them, so both consoles must give them the same routes and they must drive
if ($cpus -and ($battle -or $trick)) {
    $r = @{}
    foreach ($d in @(@("host", $h), @("guest", $g))) { $r[$d[0]] = @(Select-String -Path (Join-Path $d[1] "logs\mkdd.log") -Pattern "(battle cpus: kart \d+ drives network .*|route: .*, network .* of \d+)$" | ForEach-Object { $_.Matches[0].Groups[1].Value }) }
    "CHECK computer routes: " + $(if (-not @($r.host | Where-Object { $_ -like "battle cpus*" }).Count) { "NONE" } elseif (Compare-Object $r.host $r.guest -SyncWindow 0) { "DIFFER ($($r.host -join " | ") / $($r.guest -join " | "))" } else { "the same on both consoles ($($r.host.Count) lines)" })
    $seen = @{}
    Select-String -Path (Join-Path $h "logs\mkdd.log") -Pattern "kart([2-7]) at (-?\d+,-?\d+,-?\d+)" -AllMatches | ForEach-Object { foreach ($m in $_.Matches) { $seen[$m.Groups[1].Value] += @($m.Groups[2].Value) } }
    $moved = @($seen.Keys | Where-Object { @($seen[$_] | Select-Object -Unique).Count -ge 3 }).Count
    "CHECK computer drivers: " + $(if ($moved -ge 5) { "$moved of 6 computer karts drove about" } else { "ONLY $moved OF 6 COMPUTER KARTS DROVE" })
}
if ($quit) {
    foreach ($d in @(@("host", $h), @("guest", $g))) {
        $log = Join-Path $d[1] "logs\mkdd.log"
        $why = @(Select-String -Path $log -Pattern "online: race 1: leaving at frame (\d+) \((.*)\)")
        $back = @(Select-String -Path $log -Pattern "online: back on the title screen after leaving").Count
        $page = @(Select-String -Path $log -Pattern "the lobby page opened by itself").Count
        $stays = $guestlayout -and $d[0] -ne ($quit -split ":")[0]
        if ($stays) {
            $told = @(Select-String -Path $log -Pattern "online: race 1: console \d+ left").Count
            $fin = @(Select-String -Path $log -Pattern "online: race 1: finished at frame (\d+)")
            "CHECK stay ($($d[0])): " + $(if ($why.Count) { "LEFT TOO" } elseif ($told -ne 1) { "NOT TOLD" } elseif (-not $fin.Count) { "DID NOT FINISH" } else { "told, raced on and finished at frame $($fin[0].Matches[0].Groups[1].Value)" })
            continue
        }
        $covered = @(Select-String -Path $log -Pattern "the title screen covered on the way back").Count
        "CHECK cover ($($d[0])): " + $(if ($covered) { "the title screen was covered" } else { "THE TITLE SCREEN SHOWED" })
        "CHECK leave ($($d[0])): " + $(if ($why.Count -ne 1) { "LEFT $($why.Count) TIMES" } elseif ($back -ne 1 -or $page -lt 1) { "DID NOT COME BACK (title $back, lobby page $page)" } else { "frame $($why[0].Matches[0].Groups[1].Value) ($($why[0].Matches[0].Groups[2].Value)), back at the lobby" })
    }
}
foreach ($v in "MKDD_ONLINE_LOSS", "MKDD_ONLINE_ABORT", "MKDD_ONLINE_EX", "MKDD_ONLINE_CPUS", "MKDD_ONLINE_BTYPE", "MKDD_ONLINE_BATTLE_END", "MKDD_ONLINE_CUP", "MKDD_ONLINE_JUMP", "MKDD_ONLINE_MODE", "MKDD_TRICK_SECS", "MKDD_ONLINE_TESTBREAK") { Remove-Item "Env:$v" -ErrorAction SilentlyContinue }
# -force (2026-12-15, Ricky: START must ready the host and go without a console that is not ready): the host's START made one force start, the race ran on both
if ($force) {
    $fs = @(Select-String -Path (Join-Path $h "logs\mkdd.log") -Pattern "online: force start: ").Count
    $said = @(Select-String -Path (Join-Path $h "logs\mkdd.log") -Pattern "NOT EVERYONE IS READY").Count
    "CHECK force start: " + $(if (-not $said) { "THE HOST WAS NOT TOLD" } elseif ($fs -ne 1) { "FORCE STARTS: $fs" } else { "told once, then went without the unready guest" })
}
# -pad2: the guest's second controller picked drivers for the second kart (it must show in the lobby the host sees: the log of the pick)
if ($pad2) {
    $p2 = @(Select-String -Path (Join-Path $g "logs\mkdd.log") -Pattern "online: kart 1 of this console picks drivers").Count
    "CHECK second controller: " + $(if (-not $p2) { "ITS KART WAS NEVER PICKED FOR" } else { "picked for kart 1 ($p2 changes)" })
}

# -autoready: the host never pressed READY; the race still started on its START alone (no force start was needed)
if ($autoready) {
    $fs = @(Select-String -Path (Join-Path $h "logs\mkdd.log") -Pattern "online: force start: ").Count
    $st = @(Select-String -Path (Join-Path $h "logs\mkdd.log") -Pattern "online: start: course").Count
    "CHECK auto ready: " + $(if ($fs) { "NEEDED A FORCE START" } elseif ($st -ne 1) { "STARTS: $st" } else { "START readied the host and the race went" })
}
if ($couch) {
    $l = Join-Path $h "logs\mkdd.log"
    $two = Select-String -Path $l -Pattern "online: 2 players here, in 1 karts" -Quiet; $conf = Select-String -Path $l -Pattern "menu: online: team confirmed" -Quiet
    $r = Select-String -Path $l -Pattern "online: race set up: \d+ karts, (\d+) riders"
    "CHECK couch: " + $(if ($two -and $conf -and $r -and $r.Matches[0].Groups[1].Value -eq "3") { "the second controller joined player 1's kart, the team was confirmed, 3 riders in the race" } else { "FAIL (joined $two, confirmed $conf, race $($r.Line))" })
}
if ($endlobby) {
    $ended = Select-String -Path (Join-Path $h "logs\mkdd.log") -Pattern "ends? (it|the race) for everyone" -Quiet
    $l = Join-Path $g "logs\mkdd.log"
    $left = Select-String -Path $l -Pattern "online: race 1: leaving at frame (\d+) \(THE HOST ENDED THE RACE\)"; $back = Select-String -Path $l -Pattern "online: back on the title screen after leaving" -Quiet
    "CHECK end from the lobby: " + $(if ($left -and $back) { "the guest left at frame $($left.Matches[0].Groups[1].Value) and is back" } else { "FAIL (host ended $ended, guest left $([bool]$left), back $back)" })
}
if ($picks) {
    foreach ($d in @("host", $h, 2), @("guest", $g, 1)) {
        $l = Join-Path $d[1] "logs\mkdd.log"
        $new = @(Select-String -Path $l -Pattern "online: a new lobby \(\d+\): no drivers or karts picked").Count; $no = @(Select-String -Path $l -Pattern "PICK YOUR DRIVERS AND KART FIRST").Count
        $done = Select-String -Path $l -Pattern "left to pick: 0" -Quiet; $race = Select-String -Path $l -Pattern "online: race set up" -Quiet
        "CHECK picks ($($d[0])): " + $(if ($new -eq $d[2] -and $no -ge 1 -and $done -and $race) { "every lobby starts empty, READY refused until picked, then the race" } else { "FAIL (new lobbies $new of $($d[2]), refused $no, picked $done, race $race)" })
    }
}

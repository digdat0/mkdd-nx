# Custom items (runtime/items.c) in the PC build: drives into a race with every roulette giving a Black Shell and
# checks the log, again with every roulette giving a Rainbow Mushroom, then with EXTRA ITEMS off and with no mods\items folder (both must be the stock game).
#   powershell -File tools\items_test.ps1 [-items E:\MKDD\itempack\items] [-secs 170] [-only on|rainbow|cheat|off|none|boo|cloud|mega|pow|blooper|bullet|giga|mini|metal|rock|boomush|banzai|life|explosive|boonana|purple|barrel|homing|feather|pacman|solo|customonly|choose|alloff]
# Runs in build-win\itemtest (its own config and save; muted); it closes only the game it started.
param([string]$items = "E:\MKDD\itempack\items", [string]$iso = "E:\MKDD\MKDD.iso", [int]$secs = 170, [string]$only = "", [int]$shot = 150)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot
$d = Join-Path $root "build-win\itemtest"
New-Item -ItemType Directory -Force "$d\config", "$d\logs", "$d\padrec" | Out-Null
Copy-Item "$root\build-win\MKDD-NX.exe" "$d\MKDD-NX.exe" -Force
Set-Content -Encoding ascii "$d\config\windows.ini" "launcher=0`nauto_update=0`nfullscreen=0`nwindow=1280x720`nvolume=0"
# title, START, then A through every page (the defaults end in a Grand Prix race), then drive (A) and press the item button (X) now and then
$pad = @("# items test", "@ b0", "1500 0 0 0 0 0 0 0 0", "@ 0", "120 0 0 0 0 0 0 0 0", "8 1000 0 0 0 0 0 0 0", "90 0 0 0 0 0 0 0 0")
$pad += 1..30 | ForEach-Object { "8 100 0 0 0 0 0 0 0"; "80 0 0 0 0 0 0 0 0" }
$pad += 1..60 | ForEach-Object { "200 100 0 0 0 0 0 0 0"; "6 500 0 0 0 0 0 0 0" }
Set-Content -Encoding ascii "$d\padrec\items.txt" $pad

# the third set: the log line of a use by the player, and of its end
$new = @{
    giga_mushroom    = @{ name = "Giga Mushroom"; min = 1; on = "Giga Mushroom on"; over = "kart 0 Giga Mushroom (over|ended)" }
    dd_mini_mushroom = @{ name = "Mini Mushroom"; min = 1; on = "Mini Mushroom on"; over = "kart 0 Mini Mushroom (over|ended)" }
    dd_metal_box     = @{ name = "Metal Box"; min = 1; on = "Metal Box on"; over = "kart 0 Metal Box over" }
    rock_mushroom    = @{ name = "Rock Mushroom"; min = 1; on = "Rock Mushroom on"; over = "kart 0 Rock Mushroom over" }
    boo_mushroom     = @{ name = "Boo Mushroom"; min = 2; on = "Boo ghost on"; over = "kart 0 Boo ghost drawn see-through" }
    banzai_bill      = @{ name = "Banzai Bill"; min = 1; on = "Banzai Bill on"; over = "kart 0 Banzai Bill over" }
    dd_life_shroom   = @{ name = "Life Mushroom"; min = 1; on = "Life Mushroom on"; over = "kart 0 Life Mushroom star on" }
    explosive_shell  = @{ name = "Explosive Shell"; min = 0; on = "driver \d+ holds an Explosive"; over = "Explosive Shell exploded" }
    boonana          = @{ name = "Boonana"; min = 0; on = "driver \d+ holds a Boonana"; over = "Boonana took kind \d+ from kart" }
    purple_shell     = @{ name = "Purple Shell"; min = 0; on = "driver \d+ holds a Purple"; over = "Purple Shell shrank kart" }
    dd_dk_barrel     = @{ name = "DK Barrel"; min = 0; on = "driver \d+ holds a DK Barrel"; over = "DK Barrel exploded" }
    dd_bullet_bill   = @{ name = "Homing Bill"; min = 0; on = "driver \d+ holds a Homing"; over = "driver \d+ holds a Homing" }
    feather          = @{ name = "Feather"; min = 1; on = "Feather on"; over = "kart 0 Feather over, rose ([3-9]\d\d|\d{4})" }
    dd_pac_man       = @{ name = "Pac-Man"; min = 0; on = "driver \d+ holds a Pac-Man"; over = "driver \d+ holds a Pac-Man" }
    question_block   = @{ name = "\? Block"; min = 1; on = "Question Block opened"; over = "handed kind \d+: in the hand" }
    magic_wand       = @{ name = "Magic Wand"; min = 1; on = "Magic Wand turned [1-9]\d* items"; over = "handed kind 3: in the hand" }
    pull_star        = @{ name = "Pull Star"; min = 1; on = "Pull Star on"; over = "kart 0 Pull Star over" }
    penguin_suit     = @{ name = "Penguin Suit"; min = 1; on = "Penguin Suit on"; over = "kart 0 Penguin Suit over" }
    snowball         = @{ name = "Snowball"; min = 0; on = "driver \d+ holds a Snowball"; over = "Snowball hit kart \d+: frozen" }
}
function Run([string]$name, [bool]$files, [int]$option, [string]$item = "black_shell", [bool]$cheat = $false, [bool]$solo = $false, [string]$off = "") {
    # $off (hex, CHOOSE ITEMS' switched-off bits): a run with nothing forced, what the boxes give by themselves
    Set-Content -Encoding ascii "$d\config\settings.ini" "logging=1`nmod=off`nitems=$option`nitems_off=$(if ($off) { $off } else { 0 })`nlan=1"   # lan=1 on purpose: the LAN setting alone must not switch the items off (Switch 2026-12-15)
    if (Test-Path "$d\mods\items") { Remove-Item -Recurse -Force "$d\mods\items" }
    if ($files) { New-Item -ItemType Directory -Force "$d\mods\items" | Out-Null; Copy-Item -Recurse "$items\black_shell", "$items\rainbow_mushroom", "$items\boo", "$items\thunder_cloud", "$items\mega_mushroom", "$items\pow_block", "$items\blooper", "$items\bullet_bill", "$items\giga_mushroom", "$items\dd_mini_mushroom", "$items\dd_metal_box", "$items\rock_mushroom", "$items\rock_ball", "$items\boo_mushroom", "$items\banzai_bill", "$items\dd_life_shroom", "$items\explosive_shell", "$items\boonana", "$items\purple_shell", "$items\dd_dk_barrel", "$items\dd_bullet_bill", "$items\feather", "$items\dd_pac_man", "$items\question_block", "$items\pull_star", "$items\magic_wand", "$items\snowball", "$items\penguin_suit" "$d\mods\items\" }
    Remove-Item -ErrorAction SilentlyContinue "$d\logs\mkdd.log", "$d\logs\dk_shot_*"
    Set-Content "$d\config\dk_capture" ""
    # the sizes end on a timer and another use starts it again: TEST ITEM refills, so those are pressed far apart
    $sized = $item -in "mega_mushroom", "giga_mushroom", "dd_mini_mushroom"
    $p2 = if ($sized) { $pad[0..66] + (1..12 | ForEach-Object { "1500 100 0 0 0 0 0 0 0"; "6 500 0 0 0 0 0 0 0" }) } else { $pad }
    if ($solo) { $p2 = $p2[0..6] + @("200 0 0 0 0 0 0 0 0", "8 100 0 0 0 0 0 0 0", "200 0 0 0 0 0 0 0 0", "8 100 0 0 0 0 0 0 0", "220 0 0 0 0 0 0 0 0", "8 0 0 -90 0 0 0 0 0", "80 0 0 0 0 0 0 0 0") + $p2[7..($p2.Count - 1)] }   # START, START GAME, 1 PLAYER, then the stick down: a split screen race with 4 karts and no CPUs
    Set-Content -Encoding ascii "$d\padrec\items.txt" $p2
    if ($item -eq "blooper") { $env:MKDD_ITEMS_INKSELF = "1" }   # the player inks their own screen too, so the drawing runs
    if ($item -eq "dd_life_shroom") { $env:MKDD_ITEMS_LIFESPIN = "1" }   # the player is spun out a while after using it
    $env:MKDD_PADPLAY = "items"; if ($off) { } elseif ($cheat) { $env:MKDD_ITEMS_CHEAT = $item } else { $env:MKDD_ITEMS_FORCE = $item }; $env:MKDD_PADROUTE = "1"; $env:MKDD_SHOT_EVERY = "$shot"
    try { $p = Start-Process -FilePath "$d\MKDD-NX.exe" -ArgumentList "`"$iso`"", "--play" -WorkingDirectory $d -PassThru }
    finally { Remove-Item Env:MKDD_PADPLAY, Env:MKDD_ITEMS_FORCE, Env:MKDD_ITEMS_CHEAT, Env:MKDD_ITEMS_INKSELF, Env:MKDD_ITEMS_LIFESPIN -ErrorAction SilentlyContinue; Remove-Item Env:MKDD_PADROUTE, Env:MKDD_SHOT_EVERY }
    Start-Sleep -Seconds $secs
    $crashed = $p.HasExited
    if (-not $crashed) { $p | Stop-Process; $p.WaitForExit(5000) | Out-Null }
    if (Test-Path "$d\logs\mkdd.log") { Copy-Item "$d\logs\mkdd.log" "$d\logs\$name.log" -Force }
    function Count($re) { @(Select-String -Path "$d\logs\$name.log" -Pattern $re).Count }
    $in = Count "items: the .* is in this race"; $held = Count "holds a Black Shell"; $boom = Count "items: Black Shell exploded"
    $rheld = Count "holds a Rainbow Mushroom"; $star = Count "Rainbow Mushroom star on"; $nostar = Count "Rainbow Mushroom star NOT on"
    $raced = Count "race \d+: mode"; $booheld = Count "kart 0 driver \d+ holds a Boo"; $booran = Count "Boo ranks"; $boostole = Count "kart 0 Boo took kind"; $booroll = Count "rolls the Boo's loot"; $cl = Count "Thunder Cloud over"; $clhit = Count "Thunder Cloud strikes"; $clsmall = Count "Thunder Cloud: kart is small"; $clbad = Count "kart is NOT small"; $noboost = Count "no boost for the Boo"; $bolt = Count "Thunder Cloud bolt on"; $boltbad = Count "Thunder Cloud bolt NOT on"; $ghost = Count "Boo ghost on \(#"; $ghostbad = [Math]::Max(0, $ghost - (Count "Boo ghost drawn see-through")); $ghostend = Count "Boo ghost over"; $ghostpass = Count "ghost lets an item through"
    $good = -not $crashed -and $raced -ge 1
    # TEST ITEM is the players' only (CPUs still draw by the odds): the one player is kart 0, which holds only the picked item, again after use
    $mine = Count "kart 0 driver \d+ holds a Rainbow Mushroom"; $other = (Count "kart 0 driver \d+ holds a ") - $mine
    if ($off) {
        $ours = Count "driver \d+ holds an? "; $boos = Count "driver \d+ holds a Boo \("; $dry = Count "custom only: nothing free"
        $kinds = @(Select-String -Path "$d\logs\$name.log" -Pattern "driver \d+ holds an? (.+) \(#" | ForEach-Object { $_.Matches[0].Groups[1].Value } | Sort-Object -Unique).Count
        "  {0}: custom items held {1}, different ones {2}, Boos {3}, rolls with nothing free {4}" -f $name, $ours, $kinds, $boos, $dry
        $good = $good -and $in -ge 2 -and (Count "model did not load") -eq 0
        if ($name -eq "custom-only") { $good = $good -and $ours -ge 15 -and $kinds -ge 6 -and $dry -le [Math]::Max(5, $ours / 5) }
        elseif ($name -eq "choose-boo") { $good = $good -and $boos -ge 3 -and $boos -eq $ours }
        else { $good = $good -and $ours -eq 0 }
    }
    elseif ($item -eq "thunder_cloud") { $good = $good -and (Count "kart 0 driver \d+ holds a Thunder Cloud") -ge 3 -and $clhit -ge 2 -and $clsmall -ge 2 -and $clbad -eq 0 -and $noboost -ge 2 -and $bolt -ge 2 -and $boltbad -eq 0 }
    elseif ($solo) {
        $alone = Count "race \d+: mode .*, [1-7] karts"; $on = Count "kart 0 Mega Mushroom on"; $ghosts = Count "ran over kart"
        "  Solo: races with fewer than 8 karts {0}, big {1}, karts run over {2}" -f $alone, $on, $ghosts
        $good = $good -and $alone -ge 1 -and $on -ge 1
    }
    elseif ($item -eq "mega_mushroom") {
        $on = Count "Mega Mushroom on \(#"; $over = Count "Mega Mushroom over|Mega Mushroom ended by the game"; $ran = Count "Mega Mushroom ran over"
        "  Mega: held {0}, big {1}, ended {2}, karts run over {3}" -f (Count "kart 0 driver \d+ holds a Mega"), $on, $over, $ran
        $good = $good -and (Count "kart 0 driver \d+ holds a Mega") -ge 2 -and $on -ge 1 -and $over -ge 1
    }
    elseif ($item -eq "pow_block") {
        $used = Count "kart 0 POW Block used"; $done = Count "kart 0 POW Block: "; $spun = Count "kart 0 POW Block: \d+ ahead, [1-9]"
        "  POW: held {0}, used {1}, went off {2}, times it spun somebody {3}" -f (Count "kart 0 driver \d+ holds a POW"), $used, $done, $spun
        $good = $good -and $used -ge 2 -and $done -ge 2 -and $spun -ge 1 -and $noboost -ge 2
    }
    elseif ($item -eq "blooper") {
        $used = Count "kart 0 Blooper: 1 players inked"; $dazed = Count "Blooper: lost control"
        "  Blooper: held {0}, used (player inked) {1}, computer karts that lost control {2}" -f (Count "kart 0 driver \d+ holds a Blooper"), $used, $dazed
        $good = $good -and $used -ge 2 -and $dazed -ge 1 -and $noboost -ge 2
    }
    elseif ($item -eq "bullet_bill") {
        $on = Count "kart 0 Bullet Bill on"; $over = Count "kart 0 Bullet Bill over"
        "  Bullet Bill: held {0}, fired {1}, ended {2}, karts run over {3}" -f (Count "kart 0 driver \d+ holds a Bullet"), $on, $over, (Count "Bullet Bill ran over")
        $good = $good -and $on -ge 2 -and $over -ge 2
    }
    elseif ($new[$item]) {
        $n = $new[$item]; $h = Count "kart 0 driver \d+ holds an? $($n.name)"; $on = Count "kart 0 $($n.on)"; $over = Count $n.over
        "  {0}: held {1}, used {2}, finished {3}" -f $n.name, $h, $on, $over
        $good = $good -and $h -ge $(if ($sized) { 2 } else { 1 }) -and $on -ge $n.min -and $over -ge 1 -and (Count "model did not load") -eq 0   # sized: it was refilled
    }
    elseif ($item -eq "boo") { $good = $good -and $booheld -ge 3 -and $booran -ge 3 -and $noboost -ge 3 -and $ghost -ge 2 -and $ghostbad -eq 0 -and $ghostend -ge 1 }
    elseif ($cheat) { $good = $good -and $mine -ge 3 -and $other -eq 0 -and (Count "kart 0 Rainbow Mushroom star on") -ge 2 }
    if (-not $files -or -not $option) { $good = $good -and ($in + $held + $boom + $rheld + $star + $nostar -eq 0) }
    if (-not $files -or -not $option -or $off) { }   # stock game: nothing above may appear; $off: checked above
    elseif ($new[$item] -or $item -in "boo", "thunder_cloud", "mega_mushroom", "pow_block", "blooper", "bullet_bill") { $good = $good -and $in -ge 2 }
    elseif ($item -eq "black_shell") { $good = $good -and $in -ge 2 -and $held -ge 1 -and $boom -ge 1 -and $rheld -eq 0 }
    elseif ($cheat) { $good = $good -and $in -ge 2 -and $nostar -eq 0 } # the CPUs still draw by the odds
    else { $good = $good -and $in -ge 2 -and $rheld -ge 1 -and $star -ge 1 -and $nostar -eq 0 -and $held + $boom -eq 0 }
    # whatever the item does: a race that wrote over memory is a failure (the Feather did, and passed; blank pause menu and a frozen quit on the Switch 2026-12-16)
    $mem = Count "code watch:|bad call|unmapped (read|write)|is not commands"
    if ($mem) { $good = $false; "  MEMORY: {0} lines, first: {1}" -f $mem, (Select-String -Path "$d\logs\$name.log" -Pattern "code watch:|bad call|unmapped (read|write)|is not commands" | Select-Object -First 1).Line }
    # a used Bill, box or rock still in a hand, or an old item's tag on a reused object: the second of two in a row was a plain mushroom (Switch 2026-12-17)
    $plainuse = Count "items: BUG "
    if ($plainuse) { $good = $false; "  RELEASED AS A MUSHROOM: $plainuse" }
    # the ones that are drawn somewhere else than the hand (Switch 2026-12-17: the POW went behind, no cloud at all)
    if ($item -eq "pow_block" -and -not (Count "POW Block thrown ahead")) { $good = $false; "  THE POW WAS NEVER DRAWN THROWN" }
    if ($item -eq "thunder_cloud" -and -not (Count "Thunder Cloud hovering")) { $good = $false; "  THE CLOUD WAS NEVER DRAWN" }
    # TEST ITEM must not hand a player an item there is no object for: it is gone at the button press (Homing Bill, Pac-Man, 2026-12-16)
    $none = Count "got nothing to hold"
    if ($none -gt 2) { $good = $false; "  NOTHING TO HOLD: $none" }   # a CPU can take the last one while a roll runs
    "{0}: {1} (races {2}; items in race {3}; player's kart held {9}; Black Shell held {4}, exploded {5}; Rainbow Mushroom held {6}, star {7}, no star {8}{10})" -f $(if ($good) { "PASS" } else { "FAIL" }), $name, $raced, $in, $held, $boom, $rheld, $star, $nostar, $mine, $(if ($crashed) { ", THE GAME EXITED" }) + ("; Boo held {0}, used {1}, stole {2}, rolled {3}; Cloud over {4}, struck {5}, small {6}, not small {7}; no boost {8}, bolt {9}; ghost {10} (never drawn see-through {11}, over {12}, items let through {13})" -f $booheld, $booran, $boostole, $booroll, $cl, $clhit, $clsmall, $clbad, $noboost, $bolt, $ghost, $ghostbad, $ghostend, $ghostpass)
}
if (-not $only -or $only -eq "off") { Run "option-off" $true 0 }
if (-not $only -or $only -eq "none") { Run "no-files" $false 1 }
if (-not $only -or $only -eq "on") { Run "on" $true 1 }
if (-not $only -or $only -eq "rainbow") { Run "rainbow" $true 1 "rainbow_mushroom" }
if (-not $only -or $only -eq "cheat") { Run "cheat" $true 1 "rainbow_mushroom" $true }
if (-not $only -or $only -eq "boo") { Run "boo" $true 1 "boo" $true }
if (-not $only -or $only -eq "cloud") { Run "cloud" $true 1 "thunder_cloud" $true }
if (-not $only -or $only -eq "mega") { Run "mega" $true 1 "mega_mushroom" $true }
if (-not $only -or $only -eq "pow") { Run "pow" $true 1 "pow_block" $true }
if (-not $only -or $only -eq "blooper") { Run "blooper" $true 1 "blooper" $true }
if (-not $only -or $only -eq "bullet") { Run "bullet" $true 1 "bullet_bill" $true }
$third = [ordered]@{ giga = "giga_mushroom"; mini = "dd_mini_mushroom"; metal = "dd_metal_box"; rock = "rock_mushroom"; boomush = "boo_mushroom"; banzai = "banzai_bill"; life = "dd_life_shroom"; explosive = "explosive_shell" }
$third.boonana = "boonana"; $third.purple = "purple_shell"; $third.barrel = "dd_dk_barrel"; $third.homing = "dd_bullet_bill"; $third.feather = "feather"; $third.pacman = "dd_pac_man"; $third.qblock = "question_block"; $third.wand = "magic_wand"; $third.pullstar = "pull_star"; $third.penguin = "penguin_suit"; $third.snowball = "snowball"
foreach ($t in $third.Keys) { if (-not $only -or $only -eq $t) { Run $t $true 1 $third[$t] ($t -notin "boonana", "purple", "barrel", "snowball") } }   # those three need the CPUs to have them too
# fewer than 8 karts: the empty kart slots are not karts (IS_RAM(0) is true, so a null body passed for one)
if (-not $only -or $only -eq "solo") { Run "solo" $true 1 "mega_mushroom" $true $true }
# ITEMS and CHOOSE ITEMS, nothing forced: ours only; ours only with just the Boo on; both kinds with every one of ours off
if (-not $only -or $only -eq "customonly") { Run "custom-only" $true 2 "" $false $false "0" }
if (-not $only -or $only -eq "choose") { Run "choose-boo" $true 2 "" $false $false "fffffffb" }   # every kind but the Boo (bit 2), the newer items too
if (-not $only -or $only -eq "alloff") { Run "all-off" $true 1 "" $false $false "ffffffff" }   # every kind off

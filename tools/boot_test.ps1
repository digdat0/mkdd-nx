# Boots the PC build several times and fails if any run does not reach its first game frame.
# (Regression check: a retrace raised before the guest clock started hung the game at boot.)
param([string]$dir = "build-win\run2", [int]$times = 12, [string]$iso = "E:\MKDD\MKDD.iso", [int]$secs = 20)
$d = Join-Path (Split-Path $PSScriptRoot) $dir
$bad = 0
for ($i = 1; $i -le $times; $i++) {
    Remove-Item -ErrorAction SilentlyContinue "$d\logs\mkdd.log"
    $p = Start-Process -FilePath "$d\MKDD-NX.exe" -ArgumentList "`"$iso`"", "--play" -WorkingDirectory $d -PassThru
    Start-Sleep -Seconds $secs
    if (-not $p.HasExited) { $p | Stop-Process; $p.WaitForExit(5000) | Out-Null }
    if (-not (Select-String -Path "$d\logs\mkdd.log" -Pattern "first game frame" -Quiet)) { $bad++; "try $i : HUNG" }
}
if ($bad) { "FAIL: $bad of $times boots hung"; exit 1 }
"PASS: $times boots"

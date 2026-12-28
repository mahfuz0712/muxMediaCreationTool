# Real end-to-end test of the Windows write path on a file-backed VHD (the GitHub Windows runner is an administrator).
# A VHD stands in for the USB stick: the test-mode helper (--allow-virtual) accepts it, everything else is the production code path:
# probe -> gates -> token -> lock + dismount of the mounted FAT32 volume -> unbuffered write -> read-back verify.
param([Parameter(Mandatory)][string]$Helper, [Parameter(Mandatory)][string]$Python, [string]$SessionTest = "")
$ErrorActionPreference = 'Stop'
$work = Join-Path $env:RUNNER_TEMP 'muxvhd'
New-Item -ItemType Directory -Force $work | Out-Null
$vhd = Join-Path $work 'stick.vhd'
$iso = Join-Path $work 'MUXOS_TEST.iso'
$bad = Join-Path $work 'OTHER.iso'
& $Python "$PSScriptRoot/make_iso.py" $iso MUXOS_TEST 24
& $Python "$PSScriptRoot/make_iso.py" $bad UBUNTU 24

@"
create vdisk file="$vhd" maximum=128 type=fixed
select vdisk file="$vhd"
attach vdisk
create partition primary
format fs=fat32 quick label=STICK
assign letter=X
"@ | Set-Content -Encoding ascii (Join-Path $work 'attach.txt')
diskpart /s (Join-Path $work 'attach.txt') | Out-Host
Start-Sleep 3
$disk = Get-Disk | Where-Object { $_.Location -like "*stick.vhd*" -or $_.FriendlyName -like 'Msft Virtual Disk*' } | Select-Object -First 1
if (-not $disk) { throw 'VHD disk not found' }
$n = $disk.Number
$dev = "\\.\PhysicalDrive$n"
Write-Host "VHD is $dev, size $($disk.Size)"
Set-Content X:\keep.txt 'file on the stick before writing'

# We need the model and size exactly as the helper measures them; ask the helper itself (it prints them in the token_mismatch refusal path? no),
# so use the probe through a tiny dry run: wrong token -> helper refuses with token_mismatch; the real token comes from the C++ test tool.
function Run-Helper($isoPath, $token, $extra) {
    $out = & $Helper --iso $isoPath --device $dev --confirm "PhysicalDrive$n" --token $token --allow-virtual @extra 2>&1
    $out | ForEach-Object { Write-Host $_ }
    return $out
}

# 1. non-muxOS image must be refused before anything is touched
$o = Run-Helper $bad 'deadbeef' @()
if (-not ($o -match 'not_muxos')) { throw 'foreign ISO was not refused' }
if (-not (Test-Path X:\keep.txt)) { throw 'the stick was modified by a refused run' }

# 2. wrong token -> refused, stick untouched
$o = Run-Helper $iso 'deadbeef' @()
if (-not ($o -match 'token_mismatch')) { throw 'bad token was not refused' }
if (-not (Test-Path X:\keep.txt)) { throw 'the stick was modified by a refused run' }

# 3. real write with the correct token (token printed by the test-mode helper in --print-token mode)
$tok = (& $Helper --iso $iso --device $dev --confirm "PhysicalDrive$n" --token x --allow-virtual --print-token 2>&1 | Select-String -Pattern '"token":"([0-9a-f]+)"').Matches.Groups[1].Value
if (-not $tok) { throw 'could not get the expected token' }
$o = Run-Helper $iso $tok @('--sha256', (Get-Content "$iso.sha256").Split(' ')[0])
if (-not ($o -match '"status":"ok"')) { throw 'write did not report ok' }

# 4. the disk now holds the image byte for byte
$fs = [System.IO.File]::Open($dev, 'Open', 'Read', 'ReadWrite')
$img = [System.IO.File]::ReadAllBytes($iso)
$buf = New-Object byte[] $img.Length
$read = 0
while ($read -lt $buf.Length) { $r = $fs.Read($buf, $read, [Math]::Min(1048576, $buf.Length - $read)); if ($r -le 0) { break }; $read += $r }
$fs.Close()
if ($read -ne $img.Length) { throw "short read-back $read" }
$sha = [System.BitConverter]::ToString([System.Security.Cryptography.SHA256]::Create().ComputeHash($buf)).Replace('-', '').ToLower()
$want = (Get-Content "$iso.sha256").Split(' ')[0]
if ($sha -ne $want) { throw "device content differs from the image ($sha vs $want)" }
if ($SessionTest) {
    # 5. same again through the GUI-side WriteSession: ShellExecuteEx runas + named pipe + JSON events. Wipe the start of the disk first.
    $fs = [System.IO.File]::Open($dev, 'Open', 'Write', 'ReadWrite')
    $zero = New-Object byte[] 1048576
    $fs.Write($zero, 0, $zero.Length); $fs.Close()
    $env:MUX_HELPER_OVERRIDE = $Helper
    $env:MUX_HELPER_ALLOW_VIRTUAL = '1'
    & $SessionTest $iso $n $want | ForEach-Object { Write-Host $_ }
    if ($LASTEXITCODE -ne 0) { throw "WriteSession test failed (exit $LASTEXITCODE)" }
    $fs = [System.IO.File]::Open($dev, 'Open', 'Read', 'ReadWrite')
    $buf2 = New-Object byte[] $img.Length
    $read = 0
    while ($read -lt $buf2.Length) { $r = $fs.Read($buf2, $read, [Math]::Min(1048576, $buf2.Length - $read)); if ($r -le 0) { break }; $read += $r }
    $fs.Close()
    $sha2 = [System.BitConverter]::ToString([System.Security.Cryptography.SHA256]::Create().ComputeHash($buf2)).Replace('-', '').ToLower()
    if ($sha2 -ne $want) { throw "session write: device content differs ($sha2)" }
    Write-Host "SESSION WRITE TEST PASSED (UAC-style launch + named pipe)"
}
Write-Host "VHD WRITE TEST PASSED: $dev holds the image ($want)"
"select vdisk file=`"$vhd`"`ndetach vdisk" | Set-Content -Encoding ascii (Join-Path $work 'detach.txt')
diskpart /s (Join-Path $work 'detach.txt') | Out-Host

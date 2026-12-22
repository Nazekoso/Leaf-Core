# The tools that write and erase, for real, on a virtual disk made for the occasion: creates a VHD in
# %TEMP%, mounts it, runs selftest with WT_SELFTEST_VHD=<its number> and removes it. Needs elevation.
# The other disks are compared before and after. The selftest refuses any disk that is not a VHD.
param([string]$Selftest = "$PSScriptRoot\..\..\build\selftest.exe", [int]$MB = 1024, [switch]$Keep)
$ErrorActionPreference = 'Stop'
$Selftest = (Resolve-Path $Selftest).Path
$vhd = Join-Path $env:TEMP "leafcore-prueba-$PID.vhdx"
if (Test-Path $vhd) { throw "$vhd already exists" }
function Others($n) { (Get-Partition | ? DiskNumber -ne $n | % { "$($_.DiskNumber)/$($_.PartitionNumber)/$($_.Offset)/$($_.Size)/$($_.DriveLetter)" } | Sort-Object) -join "`n" }
try {
  $s = Join-Path $env:TEMP "leafcore-$PID.txt"; "create vdisk file=`"$vhd`" maximum=$MB type=expandable" | Set-Content $s -Encoding ascii
  diskpart /s $s | Out-Null; Remove-Item $s
  if (-not (Test-Path $vhd)) { throw 'diskpart could not create the VHD' }
  $d = Mount-DiskImage -ImagePath $vhd -PassThru | Get-Disk
  if (-not $d -or $d.BusType -ne 'File Backed Virtual' -or $d.Location -ne $vhd) { throw "disk $($d.Number) is not the VHD" }
  "VHD mounted as disk $($d.Number)"
  $before = Others $d.Number
  if ($Keep) { return }
  $env:WT_SELFTEST_VHD = "$($d.Number)"
  & $Selftest | Select-String '\[vhd' -Context 0, 80
  "selftest exit code: $LASTEXITCODE"
  if ($before -ne (Others $d.Number)) { throw 'ANOTHER DISK CHANGED' }
  'the other disks are unchanged'
  if ($LASTEXITCODE) { exit 1 }
} finally {
  Remove-Item env:WT_SELFTEST_VHD -ErrorAction SilentlyContinue
  if (-not $Keep) { Dismount-DiskImage -ImagePath $vhd -ErrorAction SilentlyContinue | Out-Null; Remove-Item $vhd -ErrorAction SilentlyContinue }
}

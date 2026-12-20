# Drives Unidades through UI Automation with the hooks build's dry run: the scans, repairs,
# boot-time check and TRIM/defrag are simulated (WT_TEST_DRIVES_DRYRUN), the inventory and
# health reads are real and read-only. The dirty bits and the optimisation times Windows keeps
# are compared before and after to prove nothing touched the disks.
param([string]$Exe, [string]$Out, [int]$W = 1280, [int]$Hgt = 860)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Mo { [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
 public struct RECT { public int L, T, R, B; } }
"@
if ((Resolve-Path $Exe).Path -notmatch '\\build\\hooks\\') { throw 'Use build\hooks\LeafCore.exe (dry run)' }
$Out = (New-Item -ItemType Directory -Force $Out).FullName
$A = [Windows.Automation.AutomationElement]; $TS = [Windows.Automation.TreeScope]::Descendants
function All { $script:e.FindAll($TS, [Windows.Automation.Condition]::TrueCondition) }
function Names { All | % { $_.Current.Name } }
function Press($x) { $p = $null
  if ($x.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p)) { $p.Select() }
  else { $x.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke() }
  Start-Sleep -Milliseconds 700 }
function ByName($n) { foreach ($x in (All)) { if ($x.Current.Name -ceq $n) { $p = $null
  if ($x.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { return $x } } }; throw "not found: $n" }
function Shot($f) { $r = New-Object Mo+RECT; [Mo]::GetWindowRect($script:h, [ref]$r) | Out-Null
  $b = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T); $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($r.L, $r.T, 0, 0, $b.Size); $b.Save("$Out\$f"); $g.Dispose(); $b.Dispose() }
function Tog($x) { $x.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Toggle(); Start-Sleep -Milliseconds 700 }
function IsOn($x) { $x.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Current.ToggleState -eq 'On' }
function Switch($t) { All | ? { $_.Current.Name -ceq "Iniciar $t con Windows" } | Select-Object -First 1 }
function Front { if ([Mo]::GetForegroundWindow() -ne $h) { [Mo]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Mo]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero); [Mo]::SetForegroundWindow($h) | Out-Null; Start-Sleep 0.5
  [Mo]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Mo]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero); Start-Sleep 0.3 }; [Mo]::GetForegroundWindow() -eq $h }
function State {
  $s = foreach ($l in (Get-Volume | ? DriveLetter | % DriveLetter)) { "$l=" + (fsutil dirty query "$($l):" | Out-String).Trim() }
  $s += Get-ChildItem 'HKLM:\SOFTWARE\Microsoft\Dfrg\Statistics' -ErrorAction SilentlyContinue | % { "$($_.PSChildName)=" + (($_.GetValue('LastRunTime') | % { $_.ToString('X2') }) -join '') }
  ($s | Sort-Object) -join "`n" }
function Wait-Name($n, $sec = 60) { for ($i = 0; $i -lt $sec * 2; $i++) { if ((Names) -ccontains $n) { return $true }; Start-Sleep -Milliseconds 500 }; throw "timeout waiting for: $n" }
function Like($pat) { Names | ? { $_ -like $pat } }
$before = State
try {
  $env:WT_TEST_DRIVES_DRYRUN = 'D=7,E=13'
  $p = Start-Process $Exe -PassThru; Start-Sleep 2; $p.Refresh(); $script:h = $p.MainWindowHandle
  [Mo]::SetWindowPos($h, [IntPtr]::Zero, 80, 40, $W, $Hgt, 0x44) | Out-Null
  $script:e = $A::FromHandle($h)
  Press (ByName 'Unidades'); Start-Sleep 3
  $disks = @(Like '*: salud *'); "disks: $($disks.Count)"; $disks | % { "  $_" }
  if ($disks.Count -lt 1) { throw 'no disk cards' }
  Like '?: *libres de*' | % { "  vol $_" }
  Shot 'd1_unidades.png'
  Press (ByName 'SANAR UNIDADES')
  Wait-Name '¿Reparar las unidades con errores?' 240 | Out-Null
  Start-Sleep 1; Shot 'd2_confirmar.png'
  Press (ByName 'Reparar')
  Start-Sleep 2; Shot 'd3_progreso.png'
  for ($i = 0; $i -lt 240; $i++) { if (Like 'Sanado terminado*') { break }; Start-Sleep 1 }
  $sum = Like 'Sanado terminado*' | Select-Object -First 1; "summary: $sum"
  if (-not $sum) { throw 'no summary' }
  Like '?: *' | ? { $_ -notlike '*libres de*' } | % { "  res $_" }
  Start-Sleep 1; Shot 'd4_resumen.png'
  # Second run: the user skips the repairs (Omitir); nothing is repaired or scheduled.
  Press (ByName 'SANAR UNIDADES')
  Wait-Name '¿Reparar las unidades con errores?' 240 | Out-Null
  Press (ByName 'Omitir')
  for ($i = 0; $i -lt 240; $i++) { if (Like 'Sanado terminado*') { break }; Start-Sleep 1 }
  "summary 2: " + (Like 'Sanado terminado*' | Select-Object -First 1)
  Like '*reparación omitida*' | % { "  res $_" }
  Stop-Process -Id $p.Id
} finally {
  Remove-Item env:WT_TEST_DRIVES_DRYRUN -ErrorAction SilentlyContinue
  Get-Process | ? { $_.Path -eq (Resolve-Path $Exe).Path } | Stop-Process -ErrorAction SilentlyContinue
}
$after = State
if ($before -ne $after) { Compare-Object ($before -split "`n") ($after -split "`n") | Out-String | Write-Host; throw 'DISK STATE CHANGED' }
'disk state unchanged (dirty bits, optimisation times)'

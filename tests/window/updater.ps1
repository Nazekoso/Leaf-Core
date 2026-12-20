# Drives the Updater through UI Automation: both views, the three row actions, the uninstall
# confirmation (Cancelar, Esc) and, with the hooks build's dry run, the whole uninstall flow
# WITHOUT running any uninstaller. Restores settings.ini and exclusions.txt at the end.
param([string]$Exe, [string]$Out, [int]$W = 1100, [int]$Hgt = 700, [string]$Extra = '')
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Up { [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 public struct RECT { public int L, T, R, B; } }
"@
# The dry run only exists in the hooks build: anything else could run a real uninstaller.
if ((Resolve-Path $Exe).Path -notmatch '\\build\\hooks\\') { throw 'Use build\hooks\LeafCore.exe (dry-run uninstall)' }
$Out = (New-Item -ItemType Directory -Force $Out).FullName
$A = [Windows.Automation.AutomationElement]; $TS = [Windows.Automation.TreeScope]::Descendants
$dir = "$env:LOCALAPPDATA\LeafCore"; $ini = "$dir\settings.ini"; $exf = "$dir\exclusions.txt"
$savedIni = if (Test-Path $ini) { [IO.File]::ReadAllBytes($ini) } else { $null }
$savedEx = if (Test-Path $exf) { [IO.File]::ReadAllBytes($exf) } else { $null }
function All($e) { $e.FindAll($TS, [Windows.Automation.Condition]::TrueCondition) }
function Press($x) { $p = $null
  if ($x.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p)) { $p.Select() }
  else { $x.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke() }
  Start-Sleep -Milliseconds 800 }
function ByName($e, $n) { foreach ($x in $e.FindAll($TS, (New-Object Windows.Automation.PropertyCondition($A::NameProperty, $n)))) {
  $p = $null; if ($x.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$p) -or $x.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p)) { return $x } }; throw "not found: $n" }
function Shot($f) { $r = New-Object Up+RECT; [Up]::GetWindowRect($script:h, [ref]$r) | Out-Null
  $b = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T); $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($r.L, $r.T, 0, 0, $b.Size); $b.Save("$Out\$f"); $g.Dispose(); $b.Dispose() }
function Names { (All $script:e) | % { $_.Current.Name } }

try {
  $env:WT_TEST_UNINSTALL_DRYRUN = '1'   # hooks build: the uninstall flow runs, no uninstaller does
  $p = if ($Extra) { Start-Process $Exe -ArgumentList $Extra.Split(' ') -PassThru } else { Start-Process $Exe -PassThru }
  Start-Sleep 2; $p.Refresh(); $script:h = $p.MainWindowHandle
  [Up]::SetWindowPos($h, [IntPtr]::Zero, 80, 60, $W, $Hgt, 0x44) | Out-Null
  $script:e = $A::FromHandle($h)
  Press (ByName $e 'Updater')
  for ($i = 0; $i -lt 120 -and (Names) -contains 'Buscando actualizaciones...'; $i++) { Start-Sleep 1 }
  Start-Sleep 1; Shot 'u1_con_actualizacion.png'
  $n = Names
  "WinGet shown in the UI: $([bool]($n | ? { $_ -match 'winget' -and $_ -notmatch '^Comando' }))"
  "row actions present: Actualizar=$([bool]($n | ? { $_ -like 'Actualizar *' -and $_ -notlike 'Actualizar todo' -and $_ -notlike 'Actualizar seleccionadas*' })) Bloquear=$([bool]($n | ? { $_ -like 'Bloquear *' -or $_ -like 'Desbloquear *' })) Desinstalar=$([bool]($n | ? { $_ -like 'Desinstalar *' }))"
  Press (ByName $e 'Todas las apps'); Start-Sleep 0.6; Shot 'u2_todas.png'
  $n = Names
  "subtitle: $($n | ? { $_ -match 'aplicaciones instaladas' } | Select-Object -First 1)"
  # Block and unblock the first app that allows it (only exclusions.txt changes; restored below).
  $lock = (All $e) | ? { $_.Current.Name -like 'Bloquear *' -and $_.Current.IsEnabled } | Select-Object -First 1
  $app = $lock.Current.Name.Substring(9)
  Press $lock; "blocked '$app': exclusions.txt has it = $([bool](Select-String -Path $exf -SimpleMatch -Quiet -Pattern ((Get-Content $exf | Select-Object -Last 1))))"
  Shot 'u3_bloqueada.png'
  "names for '$app' after blocking: $(((Names) | ? { $_ -like "*$app*" }) -join ' / ')"
  Press (ByName $e "Desbloquear $app"); "unblocked again: $(-not ((Names) -contains "Desbloquear $app"))"
  # Uninstall: confirmation, Cancelar, Esc, then the dry run.
  $del = (All $e) | ? { $_.Current.Name -like 'Desinstalar *' -and $_.Current.IsEnabled } | Select-Object -First 1
  $target = $del.Current.Name.Substring(12)
  Press $del; Shot 'u4_confirmacion.png'
  "while open: $(((All $e) | ? { $_.Current.Name -match 'Desinstalar|Cancelar' } | % { "$($_.Current.Name)[$($_.Current.IsEnabled)]" } | Select-Object -Last 4) -join ' / ')"
  "confirmation for '$target' shown: $((Names) -contains "¿Desinstalar $($target)?")"
  Press (ByName $e 'Cancelar'); "Cancelar closes it: $(-not ((Names) -contains "¿Desinstalar $($target)?"))"
  Press (ByName $e "Desinstalar $target")
  Add-Type -AssemblyName System.Windows.Forms; Add-Type 'using System; using System.Runtime.InteropServices; public static class Fg2 { [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h); [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e); [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow(); }'
  # Alt alone would open the window menu and swallow Esc: only nudge focus when needed, then clear the menu mode.
  if ([Fg2]::GetForegroundWindow() -ne $h) { [Fg2]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Fg2]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero); [Fg2]::SetForegroundWindow($h) | Out-Null; Start-Sleep 0.5; [Fg2]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Fg2]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero); Start-Sleep 0.3 }
  if ([Fg2]::GetForegroundWindow() -eq $h) { [Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep 0.7; "Esc closes it: $(-not ((Names) -contains "¿Desinstalar $($target)?"))" } else { 'Esc not tested: Leaf Core not in front' }
  Press (ByName $e "Desinstalar $target"); Press (ByName $e 'Desinstalar'); Start-Sleep 0.3; Shot 'u5_desinstalando.png'
  Start-Sleep 3; Shot 'u6_resultado.png'
  "dry-run result: $((Names) | ? { $_ -match 'cancelada' } | Select-Object -First 1)"
  Stop-Process -Id $p.Id
} finally {
  Remove-Item Env:WT_TEST_UNINSTALL_DRYRUN -ErrorAction SilentlyContinue
  Get-Process | ? { $_.Path -eq (Resolve-Path $Exe).Path } | Stop-Process -ErrorAction SilentlyContinue
  if ($savedIni) { [IO.File]::WriteAllBytes($ini, $savedIni) } elseif (Test-Path $ini) { Remove-Item $ini }
  if ($savedEx) { [IO.File]::WriteAllBytes($exf, $savedEx) } elseif (Test-Path $exf) { Remove-Item $exf }
  "restored: settings.ini=$((Get-Content $ini -ErrorAction SilentlyContinue) -join ' | ')  exclusions.txt=$(if ($savedEx) { 'as before' } else { 'absent as before' })"
}

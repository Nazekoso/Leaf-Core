# Drives the Ajustes page through UI Automation: picks each season in light and dark mode, captures
# pages, then checks the choice survives a restart. Restores the user's settings.ini at the end.
# Opens the app only; performs no system operation.
param([string]$Exe, [string]$Out)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Th { [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h); }
"@
New-Item -ItemType Directory -Force $Out | Out-Null
$A = [Windows.Automation.AutomationElement]; $TS = [Windows.Automation.TreeScope]::Descendants
$ini = "$env:LOCALAPPDATA\LeafCore\settings.ini"; $saved = if (Test-Path $ini) { [IO.File]::ReadAllBytes($ini) } else { $null }
function Find($e, $name) { $e.FindFirst($TS, (New-Object Windows.Automation.PropertyCondition($A::NameProperty, $name))) }
function Pick($e, $name) { (Find $e $name).GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Select(); Start-Sleep -Milliseconds 900 }
function Go($e, $name) { $c = New-Object Windows.Automation.AndCondition((New-Object Windows.Automation.PropertyCondition($A::NameProperty, $name)), (New-Object Windows.Automation.PropertyCondition($A::ControlTypeProperty, [Windows.Automation.ControlType]::TabItem))); $e.FindFirst($TS, $c).GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke(); Start-Sleep -Milliseconds 700 }
function Launch { $p = Start-Process $Exe -PassThru; Start-Sleep 2; $p.Refresh()
  [Th]::SetWindowPos($p.MainWindowHandle, [IntPtr]::Zero, 100, 100, 1100, 700, 0x44) | Out-Null; [Th]::SetForegroundWindow($p.MainWindowHandle) | Out-Null; Start-Sleep 0.8
  @{ p = $p; e = $A::FromHandle($p.MainWindowHandle) } }
function Shot($f) { $b = New-Object Drawing.Bitmap 1100, 700; $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen(100, 100, 0, 0, $b.Size); $b.Save("$Out\$f"); $g.Dispose(); $b.Dispose() }

try {
  $w = Launch
  $seasons = 'Primavera', 'Verano', 'Otoño', 'Invierno'
  foreach ($mode in 'Claro', 'Oscuro') {
    Go $w.e 'Ajustes'; Pick $w.e "Modo $mode"
    foreach ($s in $seasons) {
      Go $w.e 'Ajustes'; Pick $w.e "Tema $s"; Start-Sleep 0.4
      Shot "ajustes_${s}_$mode.png"
      Go $w.e 'Limpieza'; Shot "limpieza_${s}_$mode.png"
      Go $w.e 'Updater'; Shot "updater_${s}_$mode.png"
      Go $w.e 'Reparar'; Shot "reparar_${s}_$mode.png"
    }
  }
  # Persistence: choose Otoño + Claro, restart, read the selection back.
  Go $w.e 'Ajustes'; Pick $w.e 'Tema Otoño'; Pick $w.e 'Modo Claro'
  Stop-Process -Id $w.p.Id; Start-Sleep 1
  "settings.ini after choice: $((Get-Content $ini) -join ' | ')"
  $w = Launch; Go $w.e 'Ajustes'
  foreach ($n in 'Tema Primavera', 'Tema Verano', 'Tema Otoño', 'Tema Invierno', 'Modo Como Windows', 'Modo Claro', 'Modo Oscuro') {
    $sel = (Find $w.e $n).GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Current.IsSelected
    "after restart: $n selected=$sel"
  }
  Shot "reinicio_otono_claro.png"
  Stop-Process -Id $w.p.Id
} finally {
  Get-Process | Where-Object { $_.Path -eq $Exe } | Stop-Process -ErrorAction SilentlyContinue
  if ($saved) { [IO.File]::WriteAllBytes($ini, $saved) } elseif (Test-Path $ini) { Remove-Item $ini }
  "settings.ini restored: $((Get-Content $ini -ErrorAction SilentlyContinue) -join ' | ')"
}

# Drives Aplicaciones through UI Automation: list, search (ValuePattern), filters, sorting, the
# uninstall confirmation (Cancelar, Esc) and, with the hooks build's dry run, the uninstall flow
# WITHOUT running any uninstaller. Store apps: only the confirmation is opened and cancelled.
param([string]$Exe, [string]$Out, [int]$W = 1100, [int]$Hgt = 700)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Ap { [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
 public struct RECT { public int L, T, R, B; } }
"@
if ((Resolve-Path $Exe).Path -notmatch '\\build\\hooks\\') { throw 'Use build\hooks\LeafCore.exe (dry-run uninstall)' }
$Out = (New-Item -ItemType Directory -Force $Out).FullName
$A = [Windows.Automation.AutomationElement]; $TS = [Windows.Automation.TreeScope]::Descendants
$ini = "$env:LOCALAPPDATA\LeafCore\settings.ini"; $savedIni = if (Test-Path $ini) { [IO.File]::ReadAllBytes($ini) } else { $null }
function All { $script:e.FindAll($TS, [Windows.Automation.Condition]::TrueCondition) }
function Names { All | % { $_.Current.Name } }
function Press($x) { $p = $null
  if ($x.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p)) { $p.Select() }
  else { $x.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke() }
  Start-Sleep -Milliseconds 700 }
function ByName($n) { foreach ($x in (All)) { if ($x.Current.Name -ceq $n) { $p = $null
  if ($x.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { return $x } } }; throw "not found: $n" }
function Shot($f) { $r = New-Object Ap+RECT; [Ap]::GetWindowRect($script:h, [ref]$r) | Out-Null
  $b = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T); $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($r.L, $r.T, 0, 0, $b.Size); $b.Save("$Out\$f"); $g.Dispose(); $b.Dispose() }
function Sub { Names | ? { $_ -match 'aplicaci(o|ó)n(es)? instalada' } | Select-Object -First 1 }
function Rows { All | ? { $_.Current.Name -like 'Abrir la ubicación de *' } | % { $_.Current.Name.Substring(22) } }
function Front { if ([Ap]::GetForegroundWindow() -ne $h) { [Ap]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Ap]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero); [Ap]::SetForegroundWindow($h) | Out-Null; Start-Sleep 0.5
  [Ap]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Ap]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero); Start-Sleep 0.3 }; [Ap]::GetForegroundWindow() -eq $h }
try {
  $env:WT_TEST_UNINSTALL_DRYRUN = '1'
  $p = Start-Process $Exe -PassThru; Start-Sleep 2; $p.Refresh(); $script:h = $p.MainWindowHandle
  [Ap]::SetWindowPos($h, [IntPtr]::Zero, 80, 60, $W, $Hgt, 0x44) | Out-Null
  $script:e = $A::FromHandle($h)
  "rail: $(((All) | ? { $_.Current.ControlType.ProgrammaticName -eq 'ControlType.TabItem' } | % { $_.Current.Name } | Select-Object -First 6) -join ', ')"
  Press (ByName 'Aplicaciones')
  for ($i = 0; $i -lt 60 -and -not (Sub); $i++) { Start-Sleep 0.5 }
  Start-Sleep 1; Shot 'a1_lista.png'
  "subtitle: $(Sub)"
  $rows = @(Rows); "rows registered: $($rows.Count); first: $($rows[0..2] -join ' | ')"
  $box = (All) | ? { $_.Current.ControlType.ProgrammaticName -eq 'ControlType.Edit' } | Select-Object -First 1
  "search box: name='$($box.Current.Name)'"
  $q = ($rows | ? { $_.Length -gt 4 } | Select-Object -First 1).Substring(0, 4)
  $box.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($q); Start-Sleep 0.8; Shot 'a2_busqueda.png'
  $hit = @(Rows); "search '$q': $($hit.Count) rows, all match = $(-not ($hit | ? { $_ -notmatch [regex]::Escape($q) } | ? { $true }))  value read back='$($box.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).Current.Value)'"
  $box.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue(''); Start-Sleep 0.6; "cleared: $(@(Rows).Count) rows"
  "filters present: Todas=$([bool](ByName 'Todas')) ParaRevisar=$([bool](ByName 'Para revisar')) (all filter tabs: $((All | ? { $_.Current.ControlType.ProgrammaticName -eq 'ControlType.TabItem' } | % { $_.Current.Name }) -join ', '))"
  # One column grid for every row: same x and width for each kind of action button.
  $vis = All | ? { -not $_.Current.IsOffscreen -and $_.Current.Name -match '^(Abrir la ubicación de |Desinstalar |Abrir Configuración para desinstalar )' -and $_.Current.BoundingRectangle.Y -gt $e.Current.BoundingRectangle.Y + 150 -and $_.Current.BoundingRectangle.Bottom -lt $e.Current.BoundingRectangle.Bottom }
  $loc = @($vis | ? { $_.Current.Name -like 'Abrir la ubicación de *' } | % { "$([int]$_.Current.BoundingRectangle.X)/$([int]$_.Current.BoundingRectangle.Width)" } | Sort-Object -Unique)
  $act = @($vis | ? { $_.Current.Name -notlike 'Abrir la ubicación de *' } | % { "$([int]$_.Current.BoundingRectangle.X)/$([int]$_.Current.BoundingRectangle.Width)" } | Sort-Object -Unique)
  "grid: location buttons x/w = $($loc -join ', ')  action buttons x/w = $($act -join ', ')  aligned = $($loc.Count -eq 1 -and $act.Count -eq 1)"
  foreach ($f in 'Para revisar', 'Todas') { Press (ByName $f); "filter $($f): $(@(Rows).Count) rows" ; if ($f -ne 'Todas') { Shot "a3_$($f -replace ' ','_').png" } }
  Press (ByName 'Tamaño'); Start-Sleep 0.5; "sort size desc: $(@(Rows)[0..2] -join ' | ')"; Shot 'a4_tamano.png'
  Press (ByName 'Fecha'); "sort date desc: $(@(Rows)[0..2] -join ' | ')"
  Press (ByName 'Nombre')
  # Store app: confirmation only, then Cancelar (Settings is never opened by the test).
  $st = (All) | ? { $_.Current.Name -like 'Abrir Configuración para desinstalar *' -and $_.Current.IsEnabled } | Select-Object -First 1
  if ($st) { Press $st; Shot 'a5_store_confirmacion.png'; "store confirm shows 'Abrir Configuración': $((Names) -contains 'Abrir Configuración')"; Press (ByName 'Cancelar') } else { 'no uninstallable Store app listed' }
  $del = (All) | ? { $_.Current.Name -like 'Desinstalar *' -and $_.Current.IsEnabled } | Select-Object -First 1
  $target = $del.Current.Name.Substring(12)
  Press $del; Shot 'a6_confirmacion.png'
  "confirmation for '$target': $((Names) -contains "¿Desinstalar $($target)?")"
  Press (ByName 'Cancelar'); "Cancelar closes it: $(-not ((Names) -contains "¿Desinstalar $($target)?"))"
  Press (ByName "Desinstalar $target")
  if (Front) { [Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep 0.7; "Esc closes it: $(-not ((Names) -contains "¿Desinstalar $($target)?"))" } else { 'Esc not tested: Leaf Core not in front' }
  Press (ByName "Desinstalar $target"); Press (ByName 'Desinstalar'); Start-Sleep 0.3; Shot 'a7_desinstalando.png'
  $snap = All | % { "$($_.Current.Name)|$($_.Current.IsEnabled)" }
  "during (still uninstalling=$([bool]($snap -contains 'Actualizar lista|False'))): uninstall buttons enabled = $(@($snap | ? { $_ -like 'Desinstalar *|True' }).Count)"
  Start-Sleep 3; Shot 'a8_resultado.png'
  "dry-run result: $((Names) | ? { $_ -match 'cancelada' } | Select-Object -First 1)"
  "still listed: $((@(Rows)) -contains $target)"
  [Ap]::SetWindowPos($h, [IntPtr]::Zero, 80, 60, 820, 560, 0x44) | Out-Null; Start-Sleep 1; Shot 'a9_estrecha.png'
  Stop-Process -Id $p.Id
} finally {
  Remove-Item Env:WT_TEST_UNINSTALL_DRYRUN -ErrorAction SilentlyContinue
  Get-Process | ? { $_.Path -eq (Resolve-Path $Exe).Path } | Stop-Process -ErrorAction SilentlyContinue
  if ($savedIni) { [IO.File]::WriteAllBytes($ini, $savedIni) }
  "restored settings.ini: $((Get-Content $ini -ErrorAction SilentlyContinue) -join ' | ')"
}

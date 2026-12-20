# Drives Monitor > Inicio de Windows through UI Automation. The hooks build's dry run walks the
# disable/enable flow WITHOUT writing anything; the StartupApproved keys and the logon tasks'
# states are compared before and after to prove it.
param([string]$Exe, [string]$Out, [int]$W = 1100, [int]$Hgt = 700)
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
function Snapshot {
  $s = foreach ($k in 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved', 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved') {
    Get-ChildItem $k -ErrorAction SilentlyContinue | % { $key = $_; $key.GetValueNames() | % { "$($key.Name)\$_=" + (($key.GetValue($_) | % { $_.ToString('X2') }) -join '') } } }
  $s += Get-ScheduledTask -ErrorAction SilentlyContinue | % { "$($_.TaskPath)$($_.TaskName)=$($_.State)" }
  ($s | Sort-Object) -join "`n" }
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
function Sub { Names | ? { $_ -match 'programas de inicio  ' } | Select-Object -First 1 }
function Rows { All | ? { $_.Current.Name -like 'Abrir la ubicación de *' } | % { $_.Current.Name.Substring(22) } }
function Tog($x) { $x.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Toggle(); Start-Sleep -Milliseconds 700 }
function IsOn($x) { $x.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Current.ToggleState -eq 'On' }
function Switch($t) { All | ? { $_.Current.Name -ceq "Iniciar $t con Windows" } | Select-Object -First 1 }
function Front { if ([Mo]::GetForegroundWindow() -ne $h) { [Mo]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Mo]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero); [Mo]::SetForegroundWindow($h) | Out-Null; Start-Sleep 0.5
  [Mo]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [Mo]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero); Start-Sleep 0.3 }; [Mo]::GetForegroundWindow() -eq $h }
$before = Snapshot
try {
  $env:WT_TEST_STARTUP_DRYRUN = '1'
  $p = Start-Process $Exe -PassThru; Start-Sleep 2; $p.Refresh(); $script:h = $p.MainWindowHandle
  [Mo]::SetWindowPos($h, [IntPtr]::Zero, 80, 60, $W, $Hgt, 0x44) | Out-Null
  $script:e = $A::FromHandle($h)
  Press (ByName 'Monitor'); Start-Sleep 3; Shot 'm0_sistema.png'
  $n = Names
  "system view: $(($n | ? { $_ -match '^(CPU|Memoria|GPU|Disco): ' }) -join ' / ')"
  "busiest processes read by Narrator: $(@($n | ? { $_ -match ': CPU .*, memoria ' }).Count)"
  $p.Refresh(); $c0 = $p.TotalProcessorTime; Start-Sleep 5; $p.Refresh(); "system view CPU ms over 5 s: $([int]($p.TotalProcessorTime - $c0).TotalMilliseconds)"
  Press (ByName 'Ordenar procesos por Memoria'); Start-Sleep 1.2; "sorted by memory, first: $(($n = Names) | ? { $_ -match ': CPU .*, memoria ' } | Select-Object -First 1)"
  # End task, on a process this test starts itself (nothing else is ever ended).
  function Row($n) { All | ? { $_.Current.Name -clike "$($n): CPU *" } | Select-Object -First 1 }
  "no selection: end button '$((ByName 'Finalizar tarea').Current.Name)' enabled=$((ByName 'Finalizar tarea').Current.IsEnabled)"
  $prot = foreach ($pn in 'svchost.exe', 'csrss.exe', 'lsass.exe', 'LeafCore.exe') { $r = Row $pn; if ($r) { Press $r; $b = $null; for ($k = 0; $k -lt 5 -and -not $b; $k++) { try { $b = ByName "Finalizar $pn" } catch { Start-Sleep 0.5 } }; "$pn=$($b.Current.IsEnabled)" } }
  "protected end buttons enabled: $($prot -join ' ')"
  $victim = Start-Process ping.exe -ArgumentList '-n 300 127.0.0.1' -WindowStyle Hidden -PassThru; Start-Sleep 2.5
  $sb = All | ? { $_.Current.Name -eq 'Buscar procesos' } | Select-Object -First 1
  if ($sb -and (Front)) { $sb.SetFocus(); [Windows.Forms.SendKeys]::SendWait('ping'); Start-Sleep 1.2; "search 'ping' rows: $(@(All | ? { $_.Current.Name -match ': CPU .*, memoria ' } | % { $_.Current.Name.Split(':')[0] }) -join ', ')"; Shot 'm0a_busqueda.png' } else { 'search not tested: Leaf Core not in front' }
  Press (Row 'PING.EXE'); Shot 'm0a_seleccion.png'
  "selected: $((All | ? { $_.Current.Name -match '^PING\.EXE  ' }).Current.Name)"
  $eb = ByName 'Finalizar PING.EXE'
  Press $eb; Shot 'm0b_finalizar_confirmacion.png'
  $ask = (Names) -contains '¿Finalizar PING.EXE?'
  "end confirmation shown: $ask  pid shown: $([bool]((Names) | ? { $_ -match "PID $($victim.Id)" }) -or [bool]((All) | ? { $_.Current.HelpText -match "PID $($victim.Id)" }))"
  Press (ByName 'Cancelar'); "Cancelar keeps it running: $(-not $victim.HasExited) closed: $(-not ((Names) -contains '¿Finalizar PING.EXE?'))"
  Press (ByName 'Finalizar PING.EXE')
  if (Front) { [Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep 0.7; "Esc closes it: $(-not ((Names) -contains '¿Finalizar PING.EXE?')) still running: $(-not $victim.HasExited)" } else { 'Esc not tested: Leaf Core not in front' }
  Press (ByName 'Finalizar PING.EXE'); Press (ByName 'Finalizar'); Start-Sleep 1.5; Shot 'm0c_finalizado.png'
  $victim.Refresh(); "after Finalizar: ping exited = $($victim.HasExited)  info='$((Names) | ? { $_ -match 'se ha finalizado' } | Select-Object -First 1)'"
  Start-Sleep 1.5; "PING.EXE still listed: $([bool](Row 'PING.EXE'))"
  if (-not $victim.HasExited) { Stop-Process -Id $victim.Id }
  if (Front) { $sb.SetFocus(); [Windows.Forms.SendKeys]::SendWait('{BACKSPACE 4}'); Start-Sleep 0.5 }
  Press (ByName 'Inicio de Windows')
  for ($i = 0; $i -lt 60 -and -not (Sub); $i++) { Start-Sleep 0.5 }
  Start-Sleep 1; Shot 'm1_inicio.png'
  "subtitle: $(Sub)"
  $rows = @(Rows); "rows: $($rows.Count): $($rows -join ' | ')"
  foreach ($f in 'Activados', 'Desactivados', 'Para revisar', 'Todos') { Press (ByName $f); "filter $($f): $(@(Rows).Count)" }
  $box = (All) | ? { $_.Current.ControlType.ProgrammaticName -eq 'ControlType.Edit' } | Select-Object -First 1
  $q = $rows[0].Substring(0, [Math]::Min(4, $rows[0].Length))
  $box.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($q); Start-Sleep 0.6
  "search '$q': $(@(Rows) -join ' | ')"; $box.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue(''); Start-Sleep 0.5
  $sws = @(All | ? { $_.Current.Name -match '^Iniciar .+ con Windows$' })
  "switches: $($sws.Count) (on: $(@($sws | ? { IsOn $_ }).Count)); old Activar/Desactivar buttons: $(@(Names | ? { $_ -match '^(Activar|Desactivar) ' }).Count)"
  $sw = $sws | ? { $_.Current.IsEnabled -and (IsOn $_) } | Select-Object -First 1
  $target = $sw.Current.Name.Substring(8, $sw.Current.Name.Length - 20)
  Tog $sw; Shot 'm2_confirmacion.png'
  $title = "¿Desactivar $($target) al iniciar Windows?"
  "confirmation for '$target': $((Names) -contains $title)  switch still on while asking: $(IsOn (Switch $target))"
  Press (ByName 'Cancelar'); "Cancelar closes it: $(-not ((Names) -contains $title))  still on: $(IsOn (Switch $target))"
  Tog (Switch $target)
  if (Front) { [Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep 0.7; "Esc closes it: $(-not ((Names) -contains $title))" } else { 'Esc not tested: Leaf Core not in front' }
  Tog (Switch $target); Press (ByName 'Desactivar'); Start-Sleep 1; Shot 'm3_desactivado.png'
  "after dry-run disable: info='$((Names) | ? { $_ -match 'ya no se abrirá' } | Select-Object -First 1)'  switch now off: $(-not (IsOn (Switch $target)))"
  Tog (Switch $target); Start-Sleep 1
  "after dry-run enable (no confirmation): info='$((Names) | ? { $_ -match 'se abrirá al iniciar' } | Select-Object -First 1)'  switch on: $(IsOn (Switch $target))"
  # Impact bubble: hover the Impact cell of a row Windows measured (mouse only, nothing clicked).
  foreach ($cand in 'Discord', $rows[0]) {
    $loc = All | ? { $_.Current.Name -like "Abrir la ubicación de $cand*" -and -not $_.Current.IsOffscreen } | Select-Object -First 1
    if ($loc) { $br = $loc.Current.BoundingRectangle
      [Mo]::SetCursorPos([int]($br.X - 10 - 112 - 10 - 92 + 20), [int]($br.Y + $br.Height / 2)) | Out-Null; Start-Sleep 0.8; Shot "m3b_impacto_$($cand -replace '\W','').png"; break } }
  [Mo]::SetCursorPos(5, 5) | Out-Null
  [Mo]::SetWindowPos($h, [IntPtr]::Zero, 80, 60, 820, 560, 0x44) | Out-Null; Start-Sleep 1; Shot 'm4_estrecha.png'
  Press (ByName 'Monitor del sistema'); Start-Sleep 2; Shot 'm5_sistema_estrecha.png'
  Press (ByName 'Limpieza'); Start-Sleep 2
  $p.Refresh(); $c0 = $p.TotalProcessorTime; Start-Sleep 5; $p.Refresh(); "after leaving Monitor, CPU ms over 5 s: $([int]($p.TotalProcessorTime - $c0).TotalMilliseconds)"
  Stop-Process -Id $p.Id
} finally {
  Remove-Item Env:WT_TEST_STARTUP_DRYRUN -ErrorAction SilentlyContinue
  Get-Process | ? { $_.Path -eq (Resolve-Path $Exe).Path } | Stop-Process -ErrorAction SilentlyContinue
  "startup keys and logon tasks unchanged: $((Snapshot) -eq $before)"
}

# Drives Unidades through UI Automation with the hooks build's dry run (WT_TEST_DRIVES_DRYRUN): the
# checks, repairs and everything that writes or erases are simulated; the inventory, health, activity
# and sector reads are real and read-only. The partition tables, dirty bits and optimisation times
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
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref POINT p);
 public struct POINT { public int X, Y; }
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
  $t = Get-Partition | % { "$($_.DiskNumber)/$($_.PartitionNumber)/$($_.Offset)/$($_.Size)/$($_.DriveLetter)" }
  $s = foreach ($l in (Get-Volume | ? DriveLetter | % DriveLetter)) { "$l=" + (fsutil dirty query "$($l):" | Out-String).Trim() }
  $s += Get-ChildItem 'HKLM:\SOFTWARE\Microsoft\Dfrg\Statistics' -ErrorAction SilentlyContinue | % { "$($_.PSChildName)=" + (($_.GetValue('LastRunTime') | % { $_.ToString('X2') }) -join '') }
  (@($s) + @($t) | Sort-Object) -join "`n" }
function Wait-Name($n, $sec = 60) { for ($i = 0; $i -lt $sec * 2; $i++) { if ((Names) -ccontains $n) { return $true }; Start-Sleep -Milliseconds 500 }; throw "timeout waiting for: $n" }
function Like($pat) { Names | ? { $_ -like $pat } }
function Has($n) { @(Names) -ccontains $n }
function Off($n) { foreach ($x in (All)) { if ($x.Current.Name -ceq $n -and -not $x.Current.IsEnabled) { return $true } }; $false }
function Type-In($n, $text) { foreach ($x in (All)) { if ($x.Current.Name -ceq $n) { $p = $null
  if ($x.TryGetCurrentPattern([Windows.Automation.ValuePattern]::Pattern, [ref]$p)) { $p.SetValue($text); Start-Sleep -Milliseconds 500; return } } }; throw "no text box: $n" }
function Idle($sec = 240) { for ($i = 0; $i -lt $sec * 2; $i++) { if (-not (Has 'Detener')) { Start-Sleep 1; if (-not (Has 'Detener')) { return } }; Start-Sleep -Milliseconds 500 }; throw 'the operation did not end' }
# Mouse and keys go to the window as messages (--test-input): the user's cursor does not move.
function Mouse($x, $y, [switch]$Click) { $c = New-Object Mo+POINT; $c.X = $x; $c.Y = $y; [Mo]::ScreenToClient($h, [ref]$c) | Out-Null; $l = [IntPtr](($c.Y -shl 16) -bor ($c.X -band 0xFFFF))
  [Mo]::PostMessage($h, 0x200, [IntPtr]0, $l) | Out-Null; Start-Sleep -Milliseconds 500
  if ($Click) { [Mo]::PostMessage($h, 0x201, [IntPtr]1, $l) | Out-Null; Start-Sleep -Milliseconds 120; [Mo]::PostMessage($h, 0x202, [IntPtr]0, $l) | Out-Null; Start-Sleep -Milliseconds 700 } }
function Key($k) { [Mo]::PostMessage($h, 0x100, [IntPtr]$k, [IntPtr]0) | Out-Null; [Mo]::PostMessage($h, 0x101, [IntPtr]$k, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 300 }
function Edge($r) { $b = New-Object Drawing.Bitmap 5, 1; $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen([int]$r.X - 2, [int]($r.Y + 60), 0, 0, $b.Size); $o = (0..4 | % { $b.GetPixel($_, 0).ToArgb() }) -join ','; $g.Dispose(); $b.Dispose(); $o }
$before = State
try {
  $env:WT_TEST_DRIVES_DRYRUN = 'D=7,E=13'
  $p = Start-Process $Exe -ArgumentList '--test-input' -PassThru; Start-Sleep 2; $p.Refresh(); $script:h = $p.MainWindowHandle
  [Mo]::SetWindowPos($h, [IntPtr]::Zero, 80, 40, $W, $Hgt, 0x44) | Out-Null
  $script:e = $A::FromHandle($h)
  Press (ByName 'Unidades'); Start-Sleep 4
  $disks = @(Like '*: salud *'); "disks: $($disks.Count)"; $disks | % { "  $_" }
  if ($disks.Count -lt 1) { throw 'no disk cards' }
  if (Like 'Sanar: *') { throw 'Sanar is offered before the analysis' }
  Shot 'u1_lista.png'
  # The card: lights up under the pointer, says what it does, and opens with a click or with the keyboard.
  $card = ByName $disks[0]; $r = $card.Current.BoundingRectangle
  if ($card.Current.HelpText -cne 'Abre los datos y las herramientas de este disco.') { throw 'the card does not say that it opens' }
  if (-not (Front)) { throw 'the window is not in front' }
  Mouse 90 ([int]$r.Y); $rest = Edge $r; Mouse ([int]($r.X + 300)) ([int]($r.Y + 20)); $over = Edge $r; Shot 'k1_cursor.png'
  if ($rest -eq $over) { throw 'the border does not light up' }
  Mouse 90 ([int]$r.Y); if ((Edge $r) -ne $rest) { throw 'the border stays lit' }
  Mouse ([int]($r.X + 300)) ([int]($r.Y + 20)) -Click; if (-not (Has 'Volver a la lista')) { throw 'a click does not open the panel' }
  Key 0x1B; if (Has 'Volver a la lista') { throw 'Esc does not go back' }
  Mouse 90 ([int]$r.Y)
  for ($i = 0; $i -lt 30 -and -not (ByName $disks[0]).Current.HasKeyboardFocus; $i++) { Key 0x09 }
  if ($i -eq 30) { throw 'Tab does not reach the card' }
  Shot 'k2_teclado.png'; if ((Edge $r) -eq $rest) { throw 'keyboard focus does not light the border' }
  Key 0x0D; if (-not (Has 'Volver a la lista')) { throw 'Enter does not open the panel' }
  Key 0x1B; 'card: border, click, Tab + Enter and Esc ok'
  Press (ByName 'ANALIZAR'); Start-Sleep 1; Shot 'u2_analizando.png'; Idle
  $heal = @(Like 'Sanar: *'); "heal buttons: $($heal.Count)"
  if ($heal.Count -ne $disks.Count) { throw 'one Sanar button per disk expected' }
  Shot 'u3_analizado.png'
  $b = (ByName $heal[0]).Current.BoundingRectangle
  Mouse ([int]($b.X + $b.Width / 2)) ([int]($b.Y + $b.Height / 2)) -Click; Shot 'k3_sanar.png'
  if (-not (Has '¿Sanar este disco?') -or (Has 'Volver a la lista')) { throw 'a click on Sanar must ask, not open the panel' }
  Press (ByName 'Cancelar'); Mouse 90 ([int]$r.Y); 'Sanar: a click asks and does not open the panel'
  # The panel, tab by tab, for each disk.
  $n = 0
  foreach ($d in $disks) { $n++
    Press (ByName $d); Start-Sleep 1
    foreach ($t in 'Resumen', 'Salud', 'Velocidad', 'Sectores', 'Herramientas') { Press (ByName $t); Start-Sleep -Milliseconds 600; if ($n -le 2) { Shot "p$($n)_$t.png" } }
    if (@(Like '*Windows arranca o funciona*').Count -eq 0) { "  $d : erase tools " + $(if (Off 'Borrar...: Completo') { 'off' } else { 'on' }) } else { "  $d : protected" }
    Press (ByName 'Volver a la lista') }
  # Sanar on a disk that needs it (D: and E: in the dry run).
  Press (ByName $heal[0]); if (-not (Has '¿Sanar este disco?')) { throw 'no confirmation' }; Shot 'c1_sanar.png'
  Press (ByName 'Sanar'); Idle
  # A disk that is not protected: quick read, speed, and the two erasing tools up to the last step.
  $free = $null
  foreach ($d in $disks) { Press (ByName $d); Press (ByName 'Herramientas'); if (-not (Off 'Borrar...: Completo')) { $free = $d; break }; Press (ByName 'Volver a la lista') }
  if ($free) { "free disk (dry run): $free"
    Press (ByName 'Sectores'); Press (ByName 'Lectura rápida'); Idle; Shot 's1_sectores.png'
    Press (ByName 'Velocidad'); Press (ByName 'Medir velocidad'); Idle; Shot 's2_velocidad.png'
    Press (ByName 'Herramientas')
    if (-not (Off 'Ajustar: Ajustar a su capacidad real')) { throw 'the fake capacity fix is offered before the test' }
    Press (ByName 'Comprobar: Comprobar la capacidad real'); Press (ByName 'Continuar')
    if (-not (Off 'Comprobar')) { throw 'the second step does not wait for the box' }; Shot 'c2_casilla.png'
    Tog (All | ? { $_.Current.Name -ceq 'Tengo una copia de mis archivos o no los necesito' } | Select-Object -First 1)
    Press (ByName 'Comprobar'); Idle; Shot 's3_falso.png'
    Press (ByName 'Ajustar: Ajustar a su capacidad real'); Shot 'c3_ajustar.png'; Press (ByName 'Continuar')
    if (-not (Off 'Borrar y ajustar')) { throw 'erasing does not wait for the word' }
    Type-In 'Escribe BORRAR para confirmar.' 'borra'; if (-not (Off 'Borrar y ajustar')) { throw 'half a word is enough' }
    Type-In 'Escribe BORRAR para confirmar.' 'BORRAR'; Shot 'c4_palabra.png'
    if (Off 'Borrar y ajustar') { throw 'the word does not enable the button' }
    Press (ByName 'Borrar y ajustar'); Idle; Shot 's4_ajustado.png'
    Press (ByName 'Borrar...: Completo'); Press (ByName 'Continuar'); Press (ByName 'Cancelar')
    if (Has 'Última confirmación') { throw 'Cancelar does not close' } }
  Stop-Process -Id $p.Id
} finally {
  Remove-Item env:WT_TEST_DRIVES_DRYRUN -ErrorAction SilentlyContinue
  Get-Process | ? { $_.Path -eq (Resolve-Path $Exe).Path } | Stop-Process -ErrorAction SilentlyContinue
}
$after = State
if ($before -ne $after) { Compare-Object ($before -split "`n") ($after -split "`n") | Out-String | Write-Host; throw 'DISK STATE CHANGED' }
'disk state unchanged (partitions, dirty bits, optimisation times)'

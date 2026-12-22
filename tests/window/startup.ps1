# Monitor > Inicio de Windows > "Para revisar": every reason and what can be done about it, removing,
# undoing and restoring. Runs on HKCU\Software\LeafCoreTest-<pid> and a folder under %TEMP%, never on
# the real startup entries, and deletes both at the end.
param([string]$Exe, [string]$Out, [string]$Lang = 'es', [string]$Theme = 'light', [int]$W = 1100, [int]$Hgt = 700, [switch]$AsUser)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Mo { [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref POINT p);
 public struct POINT { public int X, Y; } public struct RECT { public int L, T, R, B; } }
"@
if ((Resolve-Path $Exe).Path -notmatch '\\build\\hooks\\') { throw 'Use build\hooks\LeafCore.exe' }
$Out = (New-Item -ItemType Directory -Force $Out).FullName; $pre = "inicio_${Lang}_${Theme}_${W}x${Hgt}"
$A = [Windows.Automation.AutomationElement]; $TS = [Windows.Automation.TreeScope]::Descendants
$tr = @{}; Get-Content "$PSScriptRoot\..\..\tools\lang_table.py" -Encoding UTF8 | ? { $_ -match '\|.*\|.*\|' } | % { $c = $_.Split('|'); $tr[$c[0]] = $c[@{ es = 0; en = 1; fr = 2; de = 3 }[$Lang]] }
function L($t) { if ($tr[$t]) { $tr[$t] } else { $t } }
function F($t) { $s = L $t; for ($i = 0; $i -lt $args.Count; $i++) { $s = $s.Replace("{$i}", $args[$i]) }; $s }
function All { $script:e.FindAll($TS, [Windows.Automation.Condition]::TrueCondition) }
function Names { All | % { $_.Current.Name } }
function Has($n) { @(Names) -ccontains $n }
function Find($n) { foreach ($x in (All)) { $p = $null; if ($x.Current.Name -ceq $n -and ($x.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$p) -or $x.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p))) { return $x } }; throw "not found: $n" }
function Press($n) { $x = Find $n; $p = $null
  if ($x.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p)) { $p.Select() } else { $x.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke() }
  Start-Sleep -Milliseconds 800 }
function Shot($f) { Start-Sleep -Milliseconds 300; $r = New-Object Mo+RECT; [Mo]::GetWindowRect($h, [ref]$r) | Out-Null
  $b = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T); $g = [Drawing.Graphics]::FromImage($b); $dc = $g.GetHdc(); [Mo]::PrintWindow($h, $dc, 2) | Out-Null; $g.ReleaseHdc($dc); $b.Save("$Out\${pre}_$f.png"); $g.Dispose(); $b.Dispose() }
function Mouse($x, $y) { $c = New-Object Mo+POINT; $c.X = $x; $c.Y = $y; [Mo]::ScreenToClient($h, [ref]$c) | Out-Null; [Mo]::PostMessage($h, 0x200, [IntPtr]0, [IntPtr](($c.Y -shl 16) -bor ($c.X -band 0xFFFF))) | Out-Null; Start-Sleep -Milliseconds 300 }
function Wheel([int]$n) { [Mo]::PostMessage($h, 0x20A, [IntPtr]([int64]$n * 120 * 65536), [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 900 }
function Key($k) { [Mo]::PostMessage($h, 0x100, [IntPtr]$k, [IntPtr]0) | Out-Null; [Mo]::PostMessage($h, 0x101, [IntPtr]$k, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 500 }
function Dump { (cmd /c "reg query HKCU\$root /s 2>nul" | Sort-Object) -join "`n" }
function Val($k, $n) { (Get-ItemProperty "HKCU:\$root\$k" -ErrorAction SilentlyContinue).$n }
$script:bad = 0
function Check($what, $ok) { if ($ok) { "  ok   $what" } else { $script:bad++; "  FAIL $what" } }
function Dialog($name, $f, $reason) { Press (F 'Opciones para {0}' $name); Shot $f
  $help = (All | ? { $_.Current.Name -ceq $name -and $_.Current.HelpText -match [regex]::Escape((L $reason)) } | Select-Object -First 1).Current.HelpText
  Check "$name : its dialog says '$reason' and shows the command" ([bool]$help -and $help -match [regex]::Escape((L 'Comando') + ': ')) }

$root = "Software\LeafCoreTest-$PID"; $box = "$env:TEMP\LeafCoreTest-$PID"; $local = "$env:LOCALAPPDATA\LeafCoreTest-$PID"
try {
  New-Item -ItemType Directory -Force $box, "$box\startup\user", "$box\startup\common", $local | Out-Null
  'x' > "$local\Propio.exe"; 'x' > "$box\EnTemp.exe"
  [IO.File]::WriteAllText("$box\settings.ini", "lang=$Lang`nseason=winter`ntheme=$Theme`n")
  $run = "HKCU:\$root\Entries\0"; $runAll = "HKCU:\$root\Entries\1"; $ap = "HKCU:\$root\HKCU\Run"
  New-Item -Force $run, $runAll, $ap | Out-Null
  $set = @{ 'Programa viejo' = '"C:\LeafCoreNope\Viejo\viejo.exe" --minimized'; 'Kaspersky de antes' = 'C:\LeafCoreNope\Kaspersky Lab\avp.exe'; 'En la red' = '\\localhost\leafcore-no-such-share\app.exe'
    'Programa propio' = "$local\Propio.exe"; 'En carpeta temporal' = "$box\EnTemp.exe"; 'Bloc de notas' = "$env:windir\System32\notepad.exe"; 'AF_contador' = '1'; 'AF_uuid' = '01234567-89ab-4cde-8f01-23456789abcd' }
  $set.Keys | % { New-ItemProperty $run -Name $_ -Value $set[$_] | Out-Null }
  New-ItemProperty $runAll -Name 'Bloc de notas (equipo)' -Value "$env:windir\System32\notepad.exe /p" | Out-Null
  New-ItemProperty $runAll -Name 'Todos los usuarios' -Value '%SystemDrive%\LeafCoreNope\todos.exe' -PropertyType ExpandString | Out-Null
  'cmd', 'calc', 'charmap', 'winver', 'mmc', 'taskmgr' | % { New-ItemProperty $runAll -Name "Normal $_" -Value "$env:windir\System32\$_.exe" | Out-Null }
  New-ItemProperty $ap -Name 'Programa viejo' -PropertyType Binary -Value ([byte[]](2,0,0,0,1,2,3,4,5,6,7,8)) | Out-Null
  $ws = New-Object -ComObject WScript.Shell; $lk = $ws.CreateShortcut("$box\startup\user\Acceso roto.lnk"); $lk.TargetPath = 'C:\LeafCoreNope\acceso.exe'; $lk.Save()
  $env:LC_TEST_DIR = $box; $env:LC_TEST_STARTUP = "$PID"; $env:WT_TEST_DRIVES_DRYRUN = 'D=7,E=13'
  $p = Start-Process $Exe -ArgumentList ('--test-input --page=3' + $(if ($AsUser) { ' --test-as-user' })) -PassThru; Start-Sleep 3; $p.Refresh(); $h = $p.MainWindowHandle
  [Mo]::SetWindowPos($h, [IntPtr]::Zero, 80, 40, $W, $Hgt, 0x54) | Out-Null; $script:e = $A::FromHandle($h); Start-Sleep 1
  Press (L 'Inicio de Windows'); for ($i = 0; $i -lt 60 -and -not (Has (F 'Opciones para {0}' 'Programa viejo')); $i++) { Start-Sleep -Milliseconds 500 }; Start-Sleep 1
  $start = Dump
  if ($AsUser) {   # without administrator rights: entries of the whole computer say so and offer to restart
    Press (F 'Opciones para {0}' 'Todos los usuarios'); Shot '60_sin_administrador'
    Check 'whole computer, not administrator: offers to restart, not to remove' ((Has (L 'Reiniciar como administrador')) -and -not (Has (L 'Eliminar entrada'))); Press (L 'Cancelar')
    Press (F 'Opciones para {0}' 'Programa viejo'); Check 'own entry: can be removed' (Has (L 'Eliminar entrada')); Press (L 'Cancelar')
    Press (L 'Eliminar todas'); $c = (All | ? { $_.Current.Name -ceq (F '¿Eliminar {0} entradas del inicio de Windows?' '5') } | Select-Object -First 1).Current.HelpText
    Check '"Eliminar todas" leaves it out' ($c -and $c -notmatch 'Todos los usuarios'); "failures: $script:bad"; return }
  $r = New-Object Mo+RECT; [Mo]::GetWindowRect($h, [ref]$r) | Out-Null
  Check 'only the test entries are listed' (-not @(Names | ? { $_ -match 'Discord|Steam|OneDrive' }).Count -and (Val 'Entries\0' 'Programa viejo'))
  Mouse ($r.L + 400) ($r.B - 120); Shot '01_lista_arriba'; Wheel (-3); Shot '02_lista_medio'; Wheel (-40); Shot '03_lista_final'; Wheel 60
  $n = @(Names | ? { $_ -like (F 'Opciones para {0}' '*') }).Count
  Check "marked entries: $n" ($n -eq 11)
  Press (L 'Actualizar lista'); Press (F 'Opciones para {0}' 'Programa viejo'); Start-Sleep 6; Check 'a dialog opened while the list is read stays open' (Has (L 'Eliminar entrada')); Press (L 'Cancelar')
  Dialog 'Programa viejo' '10_no_existe' 'El programa que ejecuta ya no existe.'
  Check 'no "mark as reviewed" for a dead entry' (-not (Has (L 'Marcar como revisado')))
  Check 'Cancelar has the focus' ((Find (L 'Cancelar')).Current.HasKeyboardFocus)
  Press (L 'Cancelar')
  foreach ($o in 'AF_contador', 'AF_uuid') { Dialog $o "16_sin_programa_$o" 'No apunta a ningún programa.'; Check "$o : can be removed" (Has (L 'Eliminar entrada')); Press (L 'Cancelar') }
  Dialog 'Kaspersky de antes' '11_no_existe_seguridad' 'Atención: parece de un programa de seguridad. Comprueba que ya no lo usas antes de cambiar nada.'; Key 27
  Check 'Esc closes the dialog' (-not (Has (L 'Eliminar entrada')))
  $other = @(@('En la red', '12_no_se_puede_comprobar', 'No se puede comprobar si el programa existe.'), @('Programa propio', '13_sin_firma', 'Programa sin firma digital en una carpeta de datos de usuario.'),
    @('En carpeta temporal', '14_temporal', 'Se ejecuta desde una carpeta temporal.'), @('Bloc de notas', '15_duplicado', 'El mismo programa se inicia desde más de una entrada.'))
  foreach ($o in $other) { Dialog $o[0] $o[1] $o[2]; Check "$($o[0]) : cannot be removed, can be marked and disabled" (-not (Has (L 'Eliminar entrada')) -and (Has (L 'Marcar como revisado')) -and (Has (L 'Desactivar'))); Press (L 'Cerrar') }
  # One entry: cancel, remove, undo.
  Press (F 'Opciones para {0}' 'Programa viejo'); Press (L 'Eliminar entrada'); Shot '20_confirmacion'
  Check 'confirmation, with Cancelar focused' ((Has (F '¿Eliminar {0} del inicio de Windows?' 'Programa viejo')) -and (Find (L 'Cancelar')).Current.HasKeyboardFocus)
  Key 13; Check 'Enter cancels: nothing changed' ((Dump) -ceq $start -and -not (Has (L 'Eliminar')))
  Press (F 'Opciones para {0}' 'Programa viejo'); Press (L 'Eliminar entrada'); Press (L 'Eliminar'); Start-Sleep 1; Shot '21_eliminada'
  Check 'removed: value and mark gone, copy saved' (-not (Val 'Entries\0' 'Programa viejo') -and -not (Val 'HKCU\Run' 'Programa viejo') -and @(Get-ChildItem "$box\inicio").Count -eq 1)
  Check 'the notice says so' (Has (F '{0} ya no está en el inicio de Windows.' 'Programa viejo'))
  Press (L 'Deshacer eliminación'); Start-Sleep 2; Shot '22_deshecho'
  Check 'undone: everything as at the start' ((Dump) -ceq $start -and @(Get-ChildItem "$box\inicio").Count -eq 0)
  # All of them, then one by one from the permanent list.
  Press (L 'Eliminar todas'); Shot '30_confirmacion_varias'
  $c = (All | ? { $_.Current.Name -ceq (F '¿Eliminar {0} entradas del inicio de Windows?' '6') } | Select-Object -First 1).Current.HelpText
  Check 'the confirmation lists each one' (($c -match 'Programa viejo') -and ($c -match 'Kaspersky de antes') -and ($c -match 'Todos los usuarios') -and ($c -match 'Acceso roto') -and ($c -match 'AF_contador') -and ($c -match 'AF_uuid'))
  Press (L 'Eliminar'); Start-Sleep 2; Shot '31_eliminadas'
  Check 'the six are gone and nothing else' (-not (Val 'Entries\0' 'Programa viejo') -and -not (Val 'Entries\0' 'Kaspersky de antes') -and -not (Val 'Entries\1' 'Todos los usuarios') -and -not (Test-Path "$box\startup\user\Acceso roto.lnk") -and
    @((Get-Item $run).GetValueNames()).Count -eq 4 -and @((Get-Item $runAll).GetValueNames()).Count -eq 7)
  Press (F 'Entradas eliminadas ({0})' '6'); Shot '32_entradas_eliminadas'
  foreach ($x in 'Programa viejo', 'Kaspersky de antes', 'Todos los usuarios', 'Acceso roto', 'AF_contador', 'AF_uuid') { if (-not (Has (F 'Restaurar {0}' $x))) { Press (@(Names | ? { $_ -like (F 'Entradas eliminadas ({0})' '*') })[0]) }; Press (F 'Restaurar {0}' $x); Start-Sleep 2 }
  Check 'restored one by one: everything as at the start' ((Dump) -ceq $start -and (Test-Path "$box\startup\user\Acceso roto.lnk") -and @(Get-ChildItem "$box\inicio").Count -eq 0)
  Press (F 'Entradas eliminadas ({0})' '0'); Shot '33_sin_eliminadas'; Press (L 'Cerrar')
  # Reviewed, and back.
  Press (F 'Opciones para {0}' 'Programa propio'); Press (L 'Marcar como revisado'); Shot '40_revisado'
  Press (L 'Para revisar'); Check 'reviewed: out of "Para revisar"' (-not (Has (F 'Opciones para {0}' 'Programa propio')) -and (Has (F 'Opciones para {0}' 'En la red'))); Shot '41_filtro'; Press (L 'Todos')
  Press (F 'Opciones para {0}' 'Programa propio'); Press (L 'Quitar la marca'); Press (L 'Para revisar'); Check 'mark taken back: listed again' (Has (F 'Opciones para {0}' 'Programa propio')); Press (L 'Todos')
  # Disabling settles a warning that is not a dead program.
  Press (F 'Opciones para {0}' 'En carpeta temporal'); Press (L 'Desactivar'); Start-Sleep 1; Shot '50_desactivado'
  Check 'disabled: only its mark was written, and the warning is gone' ((Val 'HKCU\Run' 'En carpeta temporal')[0] -band 1 -and (Val 'Entries\0' 'En carpeta temporal') -and -not (Has (F 'Opciones para {0}' 'En carpeta temporal')))
  "failures: $script:bad"
} finally {
  if ($p) { Stop-Process -Id $p.Id -ErrorAction SilentlyContinue; Start-Sleep 1 }
  Remove-Item Env:LC_TEST_DIR, Env:LC_TEST_STARTUP, Env:WT_TEST_DRIVES_DRYRUN -ErrorAction SilentlyContinue
  Remove-Item "HKCU:\$root" -Recurse -ErrorAction SilentlyContinue; Remove-Item $box, $local -Recurse -Force -ErrorAction SilentlyContinue
  "left behind: key=$(Test-Path "HKCU:\$root") folders=$((Test-Path $box) -or (Test-Path $local))"
}

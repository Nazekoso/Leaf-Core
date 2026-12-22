# Aplicaciones > "Para revisar": every reason and its solution, taking entries out of the list, the
# folder to the Recycle Bin, undoing and restoring. Runs on HKCU\Software\LeafCoreTest-<pid> and a
# folder under %TEMP%, never on the real applications, and deletes both at the end; what it sends to
# the Recycle Bin is taken out of it item by item.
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
$Out = (New-Item -ItemType Directory -Force $Out).FullName; $pre = "apps_${Lang}_${Theme}_${W}x${Hgt}"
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
function Tip($name, $match) { @(All | ? { $_.Current.Name -ceq $name -and $_.Current.HelpText -match [regex]::Escape($match) }).Count -gt 0 }
function Val($k, $n) { (Get-ItemProperty "HKCU:\$root\$k" -ErrorAction SilentlyContinue).$n }
$script:bad = 0
function Check($what, $ok) { if ($ok) { "  ok   $what" } else { $script:bad++; "  FAIL $what" } }
function Key2($k) { "HKCU:\$root\$k" }
function App($k, $name, $un, $loc, $ver = '1.0', $extra = @{}) { New-Item -Force (Key2 $k) | Out-Null; $v = @{ DisplayName = $name; DisplayVersion = $ver; Publisher = 'Leaf' } + $extra
  if ($un) { $v.UninstallString = $un }; if ($loc) { $v.InstallLocation = $loc }; $v.Keys | % { New-ItemProperty (Key2 $k) -Name $_ -Value $v[$_] | Out-Null } }
function Open($name) { Press (F 'Opciones para {0}' $name) }
function InBin { $b = (New-Object -ComObject Shell.Application).NameSpace(10); @($b.Items() | ? { $b.GetDetailsOf($_, 1) -like "$box*" }) }   # only what this test sent there

$root = "Software\LeafCoreTest-$PID"; $box = "$env:TEMP\LeafCoreTest-$PID"
try {
  New-Item -ItemType Directory -Force $box, "$box\Con carpeta\datos", "$box\Viva", "$box\Reloj 2", "$box\Inno" | Out-Null
  'partida' > "$box\Con carpeta\datos\partida.sav"; 'x' > "$box\Viva\uninst.exe"; 'x' > "$box\Viva\luego.exe"; 'x' > "$box\Reloj 2\uninst.exe"; 'x' > "$box\Inno\unins000.exe"; 'x' > "$box\Inno\unins000.dat"
  $box = (Get-Item $box).FullName
  [IO.File]::WriteAllText("$box\settings.ini", "lang=$Lang`nseason=winter`ntheme=$Theme`n")
  App 'HKLM32\Mew_is1' 'Mew de prueba' '"D:\LeafCoreNope\Mew\unins000.exe"' 'D:\LeafCoreNope\Mew\' '20622' @{ 'Inno Setup: App Path' = 'D:\LeafCoreNope\Mew' }
  New-ItemProperty (Key2 'HKLM32\Mew_is1') -Name EstimatedSize -PropertyType DWord -Value 4886718 | Out-Null
  New-ItemProperty (Key2 'HKLM32\Mew_is1') -Name Datos -PropertyType Binary -Value ([byte[]](1,2,3)) | Out-Null
  App 'HKCU\conc' 'Con carpeta' "`"$box\Con carpeta\unins.exe`"" "$box\Con carpeta"
  App 'HKLM64\segu' 'Avast de antes' 'C:\LeafCoreNope\Avast\u.exe' ''
  App 'HKLM64\red' 'En la red' '\\localhost\leafcore-no-such-share\u.exe' ''
  App 'HKLM64\promo' 'Booking.com' "`"$box\Viva\uninst.exe`"" ''
  App 'HKLM64\nofo' 'Carpeta movida' "`"$box\Viva\uninst.exe`"" 'C:\LeafCoreNope\movida'
  App 'HKLM64\inno' 'Con otro desinstalador' 'C:\LeafCoreNope\u.exe' "$box\Inno"
  App 'HKLM64\r1' 'Reloj 1.0' "`"$box\Viva\uninst.exe`"" "$box\Viva" '1.0' @{ InstallDate = '20240105' }
  App 'HKLM64\r2' 'Reloj 2.0' "`"$box\Reloj 2\uninst.exe`"" "$box\Reloj 2" '2.0' @{ InstallDate = '20260210' }
  App 'HKLM64\luego' 'Falla luego' "`"$box\Viva\luego.exe`"" ''
  'Alfa', 'Beta', 'Gamma', 'Delta', 'Zeta' | % { App "HKLM64\$_" "Normal $_" "`"$box\Viva\uninst.exe`"" '' }
  $env:LC_TEST_DIR = $box; $env:LC_TEST_STARTUP = "$PID"; $env:LC_TEST_APPS = "$PID"; $env:WT_TEST_DRIVES_DRYRUN = 'D=7,E=13'
  $p = Start-Process $Exe -ArgumentList ('--test-input --page=5' + $(if ($AsUser) { ' --test-as-user' })) -PassThru; Start-Sleep 3; $p.Refresh(); $h = $p.MainWindowHandle
  [Mo]::SetWindowPos($h, [IntPtr]::Zero, 80, 40, $W, $Hgt, 0x54) | Out-Null; $script:e = $A::FromHandle($h)
  for ($i = 0; $i -lt 60 -and -not (Has (F 'Opciones para {0}' 'Mew de prueba')); $i++) { Start-Sleep -Milliseconds 500 }; Start-Sleep 1
  $start = Dump
  if ($AsUser) {
    Open 'Mew de prueba'; Shot '60_sin_administrador'
    Check 'whole computer, not administrator: offers to restart, not to remove' ((Has (L 'Reiniciar como administrador')) -and -not (Has (L 'Quitar de la lista'))); Press (L 'Cancelar')
    Open 'Con carpeta'; Check 'own entry: can be taken out' (Has (L 'Quitar de la lista')); Press (L 'Cancelar')
    Check 'nothing changed' ((Dump) -ceq $start); "failures: $script:bad"; return }
  Check 'only the test entries among the desktop apps' (-not @(Names | ? { $_ -match '^(Desinstalar|Solucionar) .*(Steam|Discord|WinRAR)' }).Count)
  Press (L 'Para revisar'); Start-Sleep 1; Shot '01_para_revisar'
  $n = @(Names | ? { $_ -like (F 'Opciones para {0}' '*') }).Count
  Check "marked apps: $n" ($n -eq 9)
  foreach ($x in 'Mew de prueba', 'Con carpeta', 'Avast de antes', 'Con otro desinstalador') { Check "$x : Solucionar, no Desinstalar" ((Has (F 'Solucionar {0}' $x)) -and -not (Has (F 'Desinstalar {0}' $x))) }
  Press (L 'Actualizar lista'); Press (F 'Solucionar {0}' 'Mew de prueba'); Start-Sleep 5; Check 'a dialog opened while the list is read stays open' (Has (L 'Quitar de la lista'))
  Press (L 'Quitar de la lista'); Press (L 'Cancelar')
  # Each reason and what it offers.
  Press (F 'Solucionar {0}' 'Mew de prueba'); Shot '10_desinstalador_no_existe'
  Check 'gone: reason, command, folder and "Quitar de la lista"' ((Tip 'Mew de prueba' 'D:\LeafCoreNope\Mew\unins000.exe') -and (Tip 'Mew de prueba' (L 'ya no existe')) -and (Has (L 'Quitar de la lista')))
  Check 'Cancelar has the focus' ((Find (L 'Cancelar')).Current.HasKeyboardFocus); Press (L 'Cancelar')
  Open 'Con carpeta'; Start-Sleep 1; Shot '11_su_carpeta_sigue'
  Check 'its folder is still there: said, with its size and a way to open it' ((Tip 'Con carpeta' (L 'Su carpeta sigue en el disco')) -and @(Names | ? { $_ -like ((L 'Abrir carpeta') + '*') }).Count); Key 27
  Check 'Esc closes it' (-not (Has (L 'Quitar de la lista')))
  Open 'Avast de antes'; Check 'security program: warned' (Tip 'Avast de antes' (L 'Atención: parece de un programa de seguridad. Comprueba que ya no lo usas antes de cambiar nada.')); Shot '12_seguridad'; Press (L 'Cancelar')
  Open 'En la red'; Shot '13_no_se_puede_comprobar'; Check 'cannot be checked: never taken out' (-not (Has (L 'Quitar de la lista')) -and (Has (L 'Comprobar de nuevo')) -and (Has (L 'Marcar como revisada')))
  Press (L 'Comprobar de nuevo'); Start-Sleep 3; Check 'checked again: its dialog comes back' (Has (L 'Comprobar de nuevo')); Press (L 'Cerrar')
  Open 'Booking.com'; Shot '14_promocional'; Check 'promotional: uninstall or mark' (-not (Has (L 'Quitar de la lista')) -and (Has (L 'Desinstalar')) -and (Has (L 'Marcar como revisada'))); Press (L 'Cerrar')
  Open 'Carpeta movida'; Shot '15_carpeta_no_existe'; Check 'folder gone, uninstaller there: uninstall or mark' (-not (Has (L 'Quitar de la lista')) -and (Has (L 'Desinstalar'))); Press (L 'Cerrar')
  Open 'Con otro desinstalador'; Shot '16_otro_desinstalador'; Check 'another uninstaller, certain: offered first' ((Has (L 'Desinstalar con el otro')) -and (Tip 'Con otro desinstalador' "$box\Inno\unins000.exe"))
  Press (L 'Desinstalar con el otro'); Check 'and it asks before opening it' (Has (F '¿Desinstalar {0}?' 'Con otro desinstalador')); Press (L 'Cancelar')
  $o = @('Reloj 1.0', 'Reloj 2.0' | ? { Has (F 'Opciones para {0}' $_) })[0]; Open $o; Shot '17_otra_version'
  Check 'two versions: both shown with folder, each with its own Desinstalar' ((Tip $o "$box\Viva") -and (Tip $o "$box\Reloj 2") -and @(Names | ? { $_ -like ((L 'Desinstalar') + ': *Reloj*') }).Count -eq 2)
  Press (L 'Marcar como revisada'); Shot '18_revisada'; Check 'reviewed: out of the list to review' (-not (Has (F 'Opciones para {0}' $o)))
  Press (L 'Todas'); Open $o; Press (L 'Quitar la marca'); Press (L 'Para revisar'); Check 'mark taken back' (Has (F 'Opciones para {0}' $o)); Check 'nothing of Windows changed so far' ((Dump) -ceq $start)
  # One: cancel, remove, undo.
  Press (F 'Solucionar {0}' 'Mew de prueba'); Press (L 'Quitar de la lista'); Start-Sleep 1; Shot '20_confirmacion'
  Check 'confirmation, with Cancelar focused' ((Has (F '¿Quitar {0} de la lista?' 'Mew de prueba')) -and (Find (L 'Cancelar')).Current.HasKeyboardFocus)
  Key 13; Check 'Enter cancels: nothing changed' ((Dump) -ceq $start)
  Press (F 'Solucionar {0}' 'Mew de prueba'); Press (L 'Quitar de la lista'); Press (L 'Quitar'); Start-Sleep 2; Shot '21_quitada'
  Check 'gone from the list, only that key' (-not (Test-Path (Key2 'HKLM32\Mew_is1')) -and (Test-Path (Key2 'HKLM64\segu')) -and (Has (F '{0} ya no está en la lista de aplicaciones.' 'Mew de prueba')))
  Press (L 'Deshacer eliminación'); Start-Sleep 2; Check 'undone: everything as at the start' ((Dump) -ceq $start)
  # With its folder: the box starts empty, and it goes to the Recycle Bin.
  Press (F 'Solucionar {0}' 'Con carpeta'); Start-Sleep 1; Press (L 'Quitar de la lista'); Start-Sleep 1; Shot '30_con_carpeta'
  $c = All | ? { $_.Current.Name -ceq (L 'Enviar también su carpeta a la Papelera') } | Select-Object -First 1; $tp = $c.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern)
  Check 'the box of the folder starts unchecked' ($tp.Current.ToggleState -eq 'Off')
  Press (L 'Quitar'); Start-Sleep 2; Check 'unchecked: the folder stays' ((Test-Path "$box\Con carpeta\datos\partida.sav") -and -not (Test-Path (Key2 'HKCU\conc')) -and (InBin).Count -eq 0)
  Press (L 'Deshacer eliminación'); Start-Sleep 2; Check 'undone' ((Dump) -ceq $start)
  Press (F 'Solucionar {0}' 'Con carpeta'); Start-Sleep 1; Press (L 'Quitar de la lista'); Start-Sleep 1
  (All | ? { $_.Current.Name -ceq (L 'Enviar también su carpeta a la Papelera') } | Select-Object -First 1).GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern).Toggle(); Start-Sleep 1; Shot '31_casilla_marcada'
  Press (L 'Quitar'); Start-Sleep 3; Shot '32_carpeta_en_papelera'; $b = @(InBin)
  Check 'checked: the folder is in the Recycle Bin, whole' (-not (Test-Path "$box\Con carpeta") -and $b.Count -eq 1 -and (Test-Path (Join-Path $b[0].Path 'datos\partida.sav')))
  Press (L 'Deshacer eliminación'); Start-Sleep 2; Check 'its entry comes back' ((Dump) -ceq $start)
  # Several at once: names each one and touches no folder.
  Press (L 'Quitar todas de la lista'); Start-Sleep 1; Shot '40_quitar_todas'
  $c = (All | ? { $_.Current.Name -clike (F '¿Quitar {0} aplicaciones de la lista?' '*') } | Select-Object -First 1).Current.HelpText
  Check 'the confirmation names each one, and no other' ($c -match 'Mew de prueba' -and $c -match 'Con carpeta' -and $c -match 'Avast de antes' -and $c -notmatch 'Con otro|Reloj|Booking|En la red')
  Check 'and offers no folder' (-not (Has (L 'Enviar también su carpeta a la Papelera')))
  Press (L 'Quitar'); Start-Sleep 2; Shot '41_quitadas'; Check 'the three are gone and nothing else' (@(Get-ChildItem "HKCU:\$root" -Recurse | ? { $_.PSChildName -notmatch '^(HKLM64|HKLM32|HKCU)$' }).Count -eq 12)
  Press (F 'Entradas eliminadas ({0})' '3'); Shot '42_entradas_eliminadas'
  foreach ($x in 'Mew de prueba', 'Con carpeta', 'Avast de antes') { $b1 = @(Names | ? { $_ -like (F 'Restaurar {0}' "$x*") }); if (-not $b1) { Press (@(Names | ? { $_ -like (F 'Entradas eliminadas ({0})' '*') })[0]); $b1 = @(Names | ? { $_ -like (F 'Restaurar {0}' "$x*") }) }; Press $b1[0]; Start-Sleep 2 }
  Check 'restored one by one: everything as at the start' ((Dump) -ceq $start)
  # A normal Desinstalar that finds nothing leads to the same solution.
  Press (L 'Todas'); Start-Sleep 1; Remove-Item "$box\Viva\luego.exe"
  Press (F 'Desinstalar {0}' 'Falla luego'); Press (L 'Desinstalar'); Start-Sleep 3; Shot '50_desinstalador_falla'
  Check 'the notice offers the solution' (Has (L 'Ver soluciones')); Press (L 'Ver soluciones'); Start-Sleep 3; Shot '51_solucion'
  Check 'and it opens it' (Has (L 'Quitar de la lista')); Press (L 'Quitar de la lista'); Press (L 'Quitar'); Start-Sleep 2
  Check 'taken out' (-not (Test-Path (Key2 'HKLM64\luego')))
  "failures: $script:bad"
} catch { "  FAIL $_ (line $($_.InvocationInfo.ScriptLineNumber))"; Shot '99_error' } finally {
  if ($p) { Stop-Process -Id $p.Id -ErrorAction SilentlyContinue; Start-Sleep 1 }
  foreach ($x in (InBin)) { $f = $x.Path; if ($f -match '\\\$Recycle\.Bin\\[^\\]+\\\$R[^\\]+$') { Remove-Item -LiteralPath $f -Recurse -Force; Remove-Item -LiteralPath ($f -replace '\\\$R([^\\]+)$', '\$I$1') -Force } }
  Remove-Item Env:LC_TEST_DIR, Env:LC_TEST_STARTUP, Env:LC_TEST_APPS, Env:WT_TEST_DRIVES_DRYRUN -ErrorAction SilentlyContinue
  Remove-Item "HKCU:\$root" -Recurse -ErrorAction SilentlyContinue; Remove-Item $box -Recurse -Force -ErrorAction SilentlyContinue
  "left behind: key=$(Test-Path "HKCU:\$root") folder=$(Test-Path $box) bin=$((InBin).Count)"
}

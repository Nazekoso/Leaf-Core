# The solutions behind the warnings of Limpieza, Reparar, Arreglos and Updater: each tag opens, says
# what to do and offers it. Limpieza works on a folder under %TEMP%; Reparar and Arreglos only pretend.
param([string]$Exe, [string]$Out, [string]$Lang = 'es', [string]$Theme = 'light', [int]$W = 1100, [int]$Hgt = 700)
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
$Out = (New-Item -ItemType Directory -Force $Out).FullName; $pre = "apps_avisos_${Lang}_${Theme}_${W}x${Hgt}"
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
$script:bad = 0
function Check($what, $ok) { if ($ok) { "  ok   $what" } else { $script:bad++; "  FAIL $what" } }
function Tip($name, $match) { @(All | ? { $_.Current.Name -ceq $name -and $_.Current.HelpText -match [regex]::Escape($match) }).Count -gt 0 }
function Told { @(All | ? { $_.Current.HelpText -match [regex]::Escape((L 'Qué puedes hacer') + ': ') }).Count -gt 0 }
function Wait-Name($n, $sec = 40) { for ($i = 0; $i -lt $sec * 2 -and -not (Has $n); $i++) { Start-Sleep -Milliseconds 500 }; Has $n }
function Start-App($page) { $script:p = Start-Process $Exe -ArgumentList "--test-input --page=$page" -PassThru; Start-Sleep 3; $script:p.Refresh(); $script:h = $script:p.MainWindowHandle
  [Mo]::SetWindowPos($h, [IntPtr]::Zero, 80, 40, $W, $Hgt, 0x54) | Out-Null; $script:e = $A::FromHandle($h); Start-Sleep 1 }
function Stop-App { Stop-Process -Id $script:p.Id -ErrorAction SilentlyContinue; Start-Sleep 1; $script:p = $null }

$box = "$env:TEMP\LeafCoreTest-$PID"; $path = $env:PATH; $held = $null
try {
  New-Item -ItemType Directory -Force "$box\u\Temp", "$box\w\Temp" | Out-Null
  'x' > "$box\u\Temp\libre.tmp"; 'x' > "$box\u\Temp\en uso.tmp"; 'x' > "$box\w\Temp\libre.tmp"
  [IO.File]::WriteAllText("$box\settings.ini", "lang=$Lang`nseason=winter`ntheme=$Theme`n")
  $env:LC_TEST_DIR = $box; $env:WT_TEST_TEMP_ROOT = $box
  # Limpieza: a file in use, then free.
  $held = [IO.File]::Open("$box\u\Temp\en uso.tmp", 'Open', 'Read', 'None')
  Start-App 0; Press (L 'Iniciar limpieza'); $tag = "$(L 'Con omisiones'): $(L 'Temporales del usuario')"
  Check 'Limpieza: a file in use leaves a tag that opens' (Wait-Name $tag); Start-Sleep 2; Press $tag; Shot '01_limpieza_en_uso'
  Check 'Limpieza: says what to do and offers to retry' ((Has (L 'Reintentar')) -and (Told))
  $held.Close(); $held = $null; Press (L 'Reintentar'); Start-Sleep 6; Shot '02_limpieza_reintentada'
  Check 'Limpieza: retried, clean and no tag left' (-not (Test-Path "$box\u\Temp\en uso.tmp") -and -not (Has $tag)); Stop-App
  # Reparar: every step with its own ending, nothing of Windows runs.
  $env:WT_TEST_REPAIR_DRYRUN = '1,3010,0x800f081f,-2'
  Start-App 1; Press (L 'REPARAR WINDOWS'); if (Has (L 'Reparar')) { Press (L 'Reparar') }
  for ($i = 0; $i -lt 60 -and @(Names | ? { $_ -clike "$(L 'Con errores'): *" }).Count -lt 1; $i++) { Start-Sleep -Milliseconds 500 }; Start-Sleep 4; Shot '10_reparar'
  $tags = @(Names | ? { $_ -clike "$(L 'Con errores'): *" } | Select-Object -Unique); Check "Reparar: failed steps with a tag that opens: $($tags.Count)" ($tags.Count -ge 2)
  $k = 11; foreach ($t in $tags) { Press $t; Shot "${k}_reparar_paso"; $k++; Check "Reparar: '$t' says what to do" (Told); Press (L 'Cerrar') }
  Press $tags[0]; if (Has (L 'Reintentar')) { Press (L 'Reintentar'); Start-Sleep 5; Check 'Reparar: only that step was repeated, and it is fine now' (-not (Has $tags[0]) -and (Has $tags[-1])) }; Shot '19_reparar_reintentado'; Stop-App
  # Arreglos: a disabled service.
  [IO.File]::AppendAllText("$box\settings.ini", "repairView=fixes`n"); $env:WT_TEST_FIXES_DRYRUN = 'tools,-search'
  Start-App 1; $t = "$(L 'No disponible'): $(L 'La búsqueda no encuentra tus archivos')"; Start-Sleep 2; Press $t; Shot '20_arreglo_no_disponible'
  Check 'Arreglos: not available, says what to do' (Told); Stop-App
  # Updater: without WinGet in the path.
  $env:PATH = ($path.Split(';') | ? { $_ -notmatch 'WindowsApps' }) -join ';'
  Start-App 2; Check 'Updater: cannot search, and says so' (Wait-Name (L 'No se pueden buscar actualizaciones')); Shot '30_updater_no_puede_buscar'
  Check 'Updater: offers to search again' (@(All | ? { $_.Current.Name -ceq (L 'Buscar de nuevo') }).Count -gt 0); Stop-App; $env:PATH = $path
  "failures: $script:bad"
} catch { "  FAIL $_ (line $($_.InvocationInfo.ScriptLineNumber))"; $script:bad++; Shot '99_error' } finally {
  $env:PATH = $path; if ($held) { $held.Close() }; if ($script:p) { Stop-App }
  Remove-Item Env:LC_TEST_DIR, Env:WT_TEST_TEMP_ROOT, Env:WT_TEST_REPAIR_DRYRUN, Env:WT_TEST_FIXES_DRYRUN -ErrorAction SilentlyContinue
  Remove-Item $box -Recurse -Force -ErrorAction SilentlyContinue; "left behind: folder=$(Test-Path $box)"
}

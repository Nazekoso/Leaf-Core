# Drives Leaf Core through UI Automation to check Ajustes: sections, every season in light and
# dark, the four languages on every section, and that choices survive a restart. Opens the app
# only; performs no system operation. The user's settings.ini is restored at the end.
#   -Steps  comma list of: themes, langs, persist, quick
param([string]$Exe, [string]$Out, [string]$Steps = 'quick', [int]$W = 1100, [int]$H = 700, [string]$Extra = '')
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Aj { [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 public struct RECT { public int L, T, R, B; } }
"@
$Out = (New-Item -ItemType Directory -Force $Out).FullName   # .NET saves need an absolute path
$A = [Windows.Automation.AutomationElement]; $TS = [Windows.Automation.TreeScope]::Descendants
$ini = "$env:LOCALAPPDATA\LeafCore\settings.ini"; $saved = if (Test-Path $ini) { [IO.File]::ReadAllBytes($ini) } else { $null }
# Names of the controls in each language (the script reads the UI as Narrator does).
$N = @{
  es = @{ settings = 'Ajustes'; clean = 'Limpieza'; repair = 'Reparar'; upd = 'Updater'; apps = 'Aplicaciones'; mon = 'Monitor'; app = 'Apariencia'; lang = 'Idioma'; light = 'Modo Claro'; dark = 'Modo Oscuro'; sys = 'Modo Como Windows'; theme = 'Tema {0}'; seasons = 'Primavera', 'Verano', 'Otoño', 'Invierno'; back = 'Volver'; start = 'Iniciar limpieza' }
  en = @{ settings = 'Settings'; clean = 'Cleanup'; repair = 'Repair'; upd = 'Updater'; app = 'Appearance'; apps = 'Apps'; mon = 'Monitor'; lang = 'Language'; light = 'Light mode'; dark = 'Dark mode'; sys = 'Same as Windows mode'; theme = '{0} theme'; seasons = 'Spring', 'Summer', 'Autumn', 'Winter'; back = 'Back'; start = 'Start cleanup' }
  fr = @{ settings = 'Paramètres'; clean = 'Nettoyage'; repair = 'Réparer'; upd = 'Mises à jour'; apps = 'Applications'; mon = 'Moniteur'; app = 'Apparence'; lang = 'Langue'; light = 'Mode Clair'; dark = 'Mode Sombre'; sys = 'Mode Comme Windows'; theme = 'Thème {0}'; seasons = 'Printemps', 'Été', 'Automne', 'Hiver'; back = 'Retour'; start = 'Lancer le nettoyage' }
  de = @{ settings = 'Einstellungen'; clean = 'Bereinigung'; repair = 'Reparatur'; upd = 'Updates'; apps = 'Apps'; mon = 'Monitor'; app = 'Darstellung'; lang = 'Sprache'; light = 'Modus Hell'; dark = 'Modus Dunkel'; sys = 'Modus Wie Windows'; theme = 'Design {0}'; seasons = 'Frühling', 'Sommer', 'Herbst', 'Winter'; back = 'Zurück'; start = 'Bereinigung starten' }
}
$Native = @{ es = 'Español'; en = 'English'; fr = 'Français'; de = 'Deutsch' }
function Find($e, $name) { $e.FindFirst($TS, (New-Object Windows.Automation.PropertyCondition($A::NameProperty, $name))) }
function Act($e, $name) {
  # The first element with this name that can be pressed or selected (titles share names with buttons).
  $all = $e.FindAll($TS, (New-Object Windows.Automation.PropertyCondition($A::NameProperty, $name)))
  $done = $false
  foreach ($x in $all) {
    $sp = $null
    if ($x.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sp)) { $sp.Select(); $done = $true; break }
    if ($x.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$sp)) { $sp.Invoke(); $done = $true; break }
  }
  if (-not $done) { throw "no control to press: $name" }
  Start-Sleep -Milliseconds 750 }
function Launch { $xa = @(); if ($Extra) { $xa = $Extra.Split(' ') }
  $p = if ($xa.Count) { Start-Process $Exe -ArgumentList $xa -PassThru } else { Start-Process $Exe -PassThru }; Start-Sleep 2; $p.Refresh()
  [Aj]::SetWindowPos($p.MainWindowHandle, [IntPtr]::Zero, 100, 100, $W, $H, 0x44) | Out-Null; [Aj]::SetForegroundWindow($p.MainWindowHandle) | Out-Null; Start-Sleep 0.8
  @{ p = $p; e = $A::FromHandle($p.MainWindowHandle) } }
function Shot($app, $f) { $r = New-Object Aj+RECT; [Aj]::GetWindowRect($app.p.MainWindowHandle, [ref]$r) | Out-Null
  $b = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T); $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($r.L, $r.T, 0, 0, $b.Size); $b.Save("$Out\$f"); $g.Dispose(); $b.Dispose() }
function Selected($e, $name) { (Find $e $name).GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Current.IsSelected }
function SetLang($app, $from, $to) { Act $app.e $N[$from].settings; Act $app.e $N[$from].lang; Act $app.e $Native[$to] }

try {
  [IO.File]::WriteAllText($ini, "")   # first start: everything follows Windows
  $app = Launch
  $L = 'es'; if (-not (Find $app.e 'Limpieza')) { $L = 'en' }
  "first start: language follows Windows -> $L"
  if ($Steps -match 'quick') {
    Shot $app 'q1_limpieza.png'; Act $app.e $N[$L].settings; Shot $app 'q2_apariencia.png'
    Act $app.e $N[$L].lang; Shot $app 'q3_idioma.png'
  }
  if ($Steps -match 'themes') {
    foreach ($m in 'light', 'dark') {
      Act $app.e $N[$L].settings; Act $app.e $N[$L].app; Act $app.e $N[$L][$m]
      foreach ($s in $N[$L].seasons) {
        Act $app.e $N[$L].settings; Act $app.e ($N[$L].theme -f $s); Start-Sleep 0.4; Shot $app "t_${s}_$m.png"
        Act $app.e $N[$L].clean; Shot $app "t_${s}_${m}_limpieza.png"
      }
    }
  }
  if ($Steps -match 'langs') {
    foreach ($to in 'en', 'fr', 'de', 'es') {
      SetLang $app $L $to; $L = $to
      Shot $app "l_${L}_idioma.png"; Act $app.e $N[$L].app; Shot $app "l_${L}_apariencia.png"
      Act $app.e $N[$L].clean; Shot $app "l_${L}_limpieza.png"
      Act $app.e $N[$L].repair; Shot $app "l_${L}_reparar.png"
      Act $app.e $N[$L].upd; Start-Sleep 1.5; Shot $app "l_${L}_updater.png"
      Act $app.e $N[$L].mon; Start-Sleep 2.5; Shot $app "l_${L}_monitor.png"
      Act $app.e $N[$L].apps; Start-Sleep 1.5; Shot $app "l_${L}_aplicaciones.png"
      "language $L ok"
    }
  }
  if ($Steps -match 'persist') {
    Act $app.e $N[$L].settings; Act $app.e $N[$L].app; Act $app.e ($N[$L].theme -f $N[$L].seasons[2]); Act $app.e $N[$L].dark
    SetLang $app $L 'fr'; $L = 'fr'
    Stop-Process -Id $app.p.Id; Start-Sleep 1
    "settings.ini after choices: $((Get-Content $ini) -join ' | ')"
    $app = Launch
    "after restart: Limpieza in French = $([bool](Find $app.e $N.fr.clean))"
    Act $app.e $N.fr.settings
    "after restart: autumn selected = $(Selected $app.e ($N.fr.theme -f $N.fr.seasons[2])); dark selected = $(Selected $app.e $N.fr.dark)"
    Act $app.e $N.fr.lang
    "after restart: Français selected = $(Selected $app.e 'Français')"
    Shot $app 'p_reinicio.png'
    Act $app.e 'Comme Windows'
    "back to Windows language: $((Get-Content $ini) -join ' | ')"
  }
  Stop-Process -Id $app.p.Id -ErrorAction SilentlyContinue
} finally {
  Get-Process | Where-Object { $_.Path -eq (Resolve-Path $Exe).Path } | Stop-Process -ErrorAction SilentlyContinue
  if ($saved) { [IO.File]::WriteAllBytes($ini, $saved) } elseif (Test-Path $ini) { Remove-Item $ini }
  "settings.ini restored: $((Get-Content $ini -ErrorAction SilentlyContinue) -join ' | ')"
}

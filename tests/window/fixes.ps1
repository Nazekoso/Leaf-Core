# Drives Reparar > Arreglos through UI Automation with the hooks build's dry run
# (WT_TEST_FIXES_DRYRUN): the fixes only pretend. The settings and services they would change are
# compared before and after to prove it. Your own settings.ini is put back at the end.
param([string]$Exe, [string]$Out, [int]$W = 1280, [int]$Hgt = 860, [string]$Lang = 'es', [ValidateSet('', 'light', 'dark')][string]$Theme = '', [switch]$ShotsOnly)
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
function Has($n) { (Names) -ccontains $n }
function Like($pat) { Names | ? { $_ -clike $pat } }
function Wait-Help($n, $pat, $sec = 20) { for ($i = 0; $i -lt $sec * 4; $i++) { foreach ($x in (All)) { if ($x.Current.Name -ceq $n -and $x.Current.HelpText -like $pat) { return $x.Current.HelpText } }; Start-Sleep -Milliseconds 250 }; throw "timeout: $n -> $pat" }
function Expect($c, $m) { if ($c) { "ok   $m" } else { throw "FAIL $m" } }
function State {
  $s = @()
  foreach ($k in 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Policies', 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Policies', 'HKCU:\Software\Policies', 'HKLM:\Software\Policies\Microsoft', 'HKLM:\Software\Microsoft\Windows NT\CurrentVersion\Winlogon', 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Memory Management', 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Internet Settings\Connections') {
    foreach ($i in @(Get-Item $k -ErrorAction SilentlyContinue) + @(Get-ChildItem $k -Recurse -ErrorAction SilentlyContinue)) { if ($i) { foreach ($v in $i.GetValueNames()) { $s += "$($i.Name)|$v=" + (@($i.GetValue($v)) -join ',') } } } }
  foreach ($f in 'SoftwareDistribution', 'System32\catroot2') { $s += "$f=" + (Get-Item "$env:windir\$f").CreationTimeUtc.Ticks + (Test-Path "$env:windir\$f.leafcore") }
  $s += 'explorer=' + ((Get-Process explorer | % Id | Sort-Object) -join ',')
  $s += 'firewall=' + @(Get-ChildItem "$env:LOCALAPPDATA\LeafCore\arreglos" -ErrorAction SilentlyContinue).Count
  ($s | Sort-Object) -join "`n" }
$ini = "$env:LOCALAPPDATA\LeafCore\settings.ini"
$saved = if (Test-Path $ini) { [IO.File]::ReadAllBytes($ini) } else { $null }
$before = State
try {
  $keep = if ($saved) { @([IO.File]::ReadAllLines($ini) | ? { $_ -notmatch "^\uFEFF?(lang|repairView$(if ($Theme) { '|theme' }))=" }) } else { @() }
  [IO.File]::WriteAllLines($ini, [string[]](@($keep) + "lang=$Lang" + 'repairView=fixes' + @(if ($Theme) { "theme=$Theme" })))
  $env:WT_TEST_FIXES_DRYRUN = 'tools,memory,netstuck,!defender,-search'
  $p = Start-Process $Exe -ArgumentList '--page=1' -PassThru; Start-Sleep 3; $p.Refresh(); $script:h = $p.MainWindowHandle
  [Mo]::SetWindowPos($h, [IntPtr]::Zero, 80, 40, $W, $Hgt, 0x44) | Out-Null
  $script:e = $A::FromHandle($h); Start-Sleep 1
  Shot "f1_$Lang$(if ($Theme) { "_$Theme" }).png"
  if (-not $ShotsOnly) {
    $rows = @(Like 'Arreglar: *'); Expect ($rows.Count -eq 21) "21 of 22 fixes listed, the missing component is not ($($rows.Count))"
    Expect ((Has 'Detectado en este equipo') -and (Wait-Help 'Herramientas de Windows bloqueadas' '*Detectado*Editor del Registro*')) 'detected fixes come first and name what is blocked'
    Expect (-not (Has 'Microsoft Defender está desactivado')) 'a component this Windows does not have is not shown'
    Expect ((Wait-Help 'La búsqueda no encuentra tus archivos' '*No disponible*desactivado*') -and
      -not (All | ? { $_.Current.Name -ceq 'Arreglar: La búsqueda no encuentra tus archivos' } | Select-Object -First 1).Current.IsEnabled) 'disabled service: explained, button disabled'
    Expect ((Wait-Help 'Windows no usa toda la RAM' '*Detectado*truncatememory*') -and (Wait-Help 'Internet se ha quedado pillado' '*Detectado*Ethernet*')) 'memory and network say what they found'
    # Cancel and Esc change nothing.
    Press (ByName 'Arreglar: Herramientas de Windows bloqueadas')
    Expect (Has '¿Aplicar este arreglo?') 'asks first'; Shot 'f2_confirmar.png'
    Press (ByName 'Cancelar'); Expect (-not (Has '¿Aplicar este arreglo?') -and -not (Has 'Deshacer')) 'cancel closes it'
    # Apply, then undo.
    Press (ByName 'Arreglar: Herramientas de Windows bloqueadas'); Press (ByName 'Arreglar'); Shot 'f3_progreso.png'
    "     " + (Wait-Help 'Herramientas de Windows bloqueadas' '*Hecho*'); Start-Sleep -Milliseconds 400; Shot 'f4_hecho.png'
    Press (ByName 'Deshacer'); Expect (Has '¿Deshacer este arreglo?') 'undo asks too'
    $yes = @(All | ? { $_.Current.Name -ceq 'Deshacer' })[-1]; Press $yes
    "     " + (Wait-Help 'Herramientas de Windows bloqueadas' '*Deshecho*')
    # A failure is shown as such (the dry run makes this one fail).
    Press (ByName 'Arreglar: La red sigue fallando'); Press (ByName 'Arreglar')
    "     " + (Wait-Help 'La red sigue fallando' '*Con errores*denegado*')
    # Search ignores accents.
    $box = All | ? { $_.Current.Name -ceq 'Buscar un arreglo' } | Select-Object -First 1
    $box.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue('busqueda'); Start-Sleep 1
    $n = @(Like 'Arreglar: *').Count; Expect ($n -ge 2 -and $n -lt 6) "search filters ($n)"; Shot 'f5_buscar.png'
    # The full repair is still there, and was not started.
    Press (All | ? { $_.Current.Name -ceq 'Reparación completa' } | Select-Object -First 1)
    Expect ((Has 'REPARAR WINDOWS') -and @(Like 'Paso *').Count -eq 4) 'full repair view intact'; Shot 'f6_completa.png'
  }
  Stop-Process -Id $p.Id
} finally {
  Remove-Item env:WT_TEST_FIXES_DRYRUN -ErrorAction SilentlyContinue
  Get-Process | ? { $_.Path -eq (Resolve-Path $Exe).Path } | Stop-Process -ErrorAction SilentlyContinue
  Start-Sleep -Milliseconds 500
  if ($saved) { [IO.File]::WriteAllBytes($ini, $saved) } else { Remove-Item $ini -ErrorAction SilentlyContinue }
}
$after = State
if ($before -ne $after) { Compare-Object ($before -split "`n") ($after -split "`n") | Out-String | Write-Host; throw 'SYSTEM STATE CHANGED' }
'system state unchanged (policies, Winlogon, page file, proxy, Windows Update folders, Explorer)'

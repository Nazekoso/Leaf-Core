# Updates Leaf Core for real between two test builds, against a local server that answers like the
# GitHub Releases API. Everything lives in a sandbox (LC_TEST_DIR): the installed app and the real
# preferences are not touched. Build first:
#   .\build.ps1 -TestHooks -TestVersion 0.9.0-beta.1 ; .\build.ps1 -TestHooks -TestVersion 0.9.0-beta.2
# -Case: ok (update, then go back), badhash, cut, broken (new version cannot start), later, offline, busy,
# denied (Windows refuses to write in the app folder).
# Cases do not share anything, so several can run at the same time.
param([Parameter(Mandatory)][ValidateSet('ok', 'badhash', 'cut', 'broken', 'later', 'offline', 'busy', 'denied')][string]$Case,
      [string]$Out = "$PSScriptRoot\..\..\build\selfupdate")
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Su { [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 public struct RECT { public int L, T, R, B; } }
"@
$build = (Resolve-Path "$PSScriptRoot\..\..\build").Path
$box = "$Out\$Case"
if (Test-Path $box) { Remove-Item $box -Recurse -Force }   # only ever written by this script
New-Item -ItemType Directory -Force "$box\app", "$box\www", "$box\data" | Out-Null
$box = (Resolve-Path $box).Path; $exe = "$box\app\LeafCore.exe"; $ini = "$box\data\settings.ini"
Copy-Item "$build\hooks-0.9.0-beta.1\LeafCore.exe" $exe
Copy-Item "$build\hooks-0.9.0-beta.2\LeafCore.exe" "$box\www\LeafCore.exe"
[IO.File]::WriteAllText($ini, "lang=es`ntheme=dark`nseason=autumn`n")
[IO.File]::WriteAllText("$box\data\exclusions.txt", "Some.App`n")
$hash = (Get-FileHash "$box\www\LeafCore.exe").Hash.ToLower(); $size = (Get-Item "$box\www\LeafCore.exe").Length
$oldHash = (Get-FileHash $exe).Hash.ToLower()
if ($Case -eq 'badhash') { $hash = '0' * 64 }
if ($Case -eq 'cut') { $size += 1000 }
$l = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback), 0; $l.Start(); $port = $l.LocalEndpoint.Port; $l.Stop()
[IO.File]::WriteAllText("$box\www\releases.json", (ConvertTo-Json -Depth 6 @(@{ tag_name = 'v0.9.0-beta.2'; draft = $false; prerelease = $true
  body = "## Novedades`n- **Actualizaciones** integradas`n- Mejoras en ``Monitor`` y correcciones de textos largos para comprobar el salto de renglon`n"
  assets = @(@{ name = 'LeafCore.exe'; state = 'uploaded'; size = $size; digest = "sha256:$hash"; browser_download_url = "http://127.0.0.1:$port/LeafCore.exe" }) })))
$A = [Windows.Automation.AutomationElement]; $TS = [Windows.Automation.TreeScope]::Descendants
$fails = 0
function Check($ok, $what) { if ($ok) { "  ok   [$Case] $what" } else { "  FAIL [$Case] $what"; $script:fails++ } }
function App { Get-Process LeafCore -ErrorAction SilentlyContinue | ? { $_.Path -eq $exe -and $_.MainWindowHandle -ne 0 } | Select-Object -First 1 }
function Names { $p = App; if (-not $p) { return @() }
  try { $A::FromHandle($p.MainWindowHandle).FindAll($TS, [Windows.Automation.Condition]::TrueCondition) | % { $_.Current.Name; $_.Current.HelpText } } catch { @() } }
function Wait-Text($pat, $sec = 40) { $t = [DateTime]::Now.AddSeconds($sec); while ([DateTime]::Now -lt $t) { if (Names | ? { $_ -like $pat }) { return $true }; Start-Sleep -Milliseconds 300 }; $false }
function Press($n) { $e = $A::FromHandle((App).MainWindowHandle)
  foreach ($x in $e.FindAll($TS, (New-Object Windows.Automation.PropertyCondition($A::NameProperty, $n)))) { $p = $null
    if ($x.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke(); Start-Sleep -Milliseconds 600; return }
    if ($x.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$p)) { $p.Select(); Start-Sleep -Milliseconds 600; return } }
  throw "no control to press: $n" }
function Shot($f) { Start-Sleep -Milliseconds 500; $h = (App).MainWindowHandle; $r = New-Object Su+RECT; [Su]::GetWindowRect($h, [ref]$r) | Out-Null
  $b = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T); $g = [Drawing.Graphics]::FromImage($b); $dc = $g.GetHdc(); [Su]::PrintWindow($h, $dc, 2) | Out-Null; $g.ReleaseHdc($dc); $b.Save("$box\$f"); $g.Dispose(); $b.Dispose() }
function Ver { (Get-Item $exe).VersionInfo.ProductVersion }
function Hash { (Get-FileHash $exe).Hash.ToLower() }
$env:LC_TEST_DIR = "$box\data"; $env:LC_TEST_UPDATE_API = "http://127.0.0.1:$port/releases.json"
if ($Case -eq 'broken') { $env:LC_TEST_BROKEN = '1' }
$web = if ($Case -ne 'offline') { Start-Process python -ArgumentList '-m', 'http.server', $port, '--bind', '127.0.0.1', '--directory', "`"$box\www`"" -WindowStyle Hidden -PassThru }
$lock = $null
try {
  Start-Sleep 1; Start-Process $exe
  if ($Case -eq 'offline') {
    Check (Wait-Text 'Limpieza' 15) 'opens without a connection'
    Start-Sleep 4; Check (-not (Names | ? { $_ -like '*GitHub*' })) 'no error at startup'
    Press 'Ajustes'; Press 'Actualizaciones'; Press 'Buscar actualizaciones'
    Check (Wait-Text 'No se pudo conectar con GitHub*') 'a manual check explains the problem'; Shot 'ajustes.png'
    return
  }
  Check (Wait-Text 'Nueva versi?n de Leaf Core') 'notice shown'
  Check (Wait-Text 'Instalada: 0.9.0-beta.1*0.9.0-beta.2*' 3) 'both versions shown'; Shot 'aviso.png'
  if ($Case -eq 'later') {
    Press 'Recordar m?s tarde'.Replace('?', [string][char]0xE1)
    Check (-not (Names | ? { $_ -like 'Nueva versi?n de*' })) 'notice hidden'
    Stop-Process -Id (App).Id; Start-Sleep 1; Start-Process $exe; Check (Wait-Text 'Limpieza' 15) 'opens again'
    Start-Sleep 4; Check (-not (Names | ? { $_ -like 'Nueva versi?n de*' })) 'stays quiet after a restart'
    Press 'Ajustes'; Press 'Actualizaciones'; Shot 'ajustes.png'
    Check (Names | ? { $_ -like 'Versi?n disponible: 0.9.0-beta.2*' }) 'still offered in Ajustes'
    return
  }
  if ($Case -eq 'busy') { New-Item -ItemType Directory -Force "$box\data\update" | Out-Null; $lock = [IO.File]::Open("$box\data\update\lock", 'Create', 'Write', 'None') }
  if ($Case -eq 'denied') { icacls "$box\app" /deny '*S-1-1-0:(WD,AD)' | Out-Null }
  Press 'Actualizar ahora'
  switch ($Case) {
    'ok' {
      Check (Wait-Text 'Actualizaci?n completada') 'completed notice'; Shot 'completada.png'
      Check ((Ver) -eq '0.9.0-beta.2' -and (Hash) -eq $hash) 'new exe in place, hash matches'
      Check ((Get-FileHash "$box\data\previous\LeafCore.exe").Hash.ToLower() -eq $oldHash) 'previous version kept'
      Check ([IO.File]::ReadAllText($ini) -eq "lang=es`ntheme=dark`nseason=autumn`n" -and [IO.File]::ReadAllText("$box\data\exclusions.txt") -eq "Some.App`n") 'preferences intact'
      Start-Sleep 4; Check (-not (Get-ChildItem "$box\data\update" -Filter 'LeafCore*')) 'leftovers removed'
      Press 'Entendido'; Press 'Ajustes'; Press 'Actualizaciones'; Shot 'ajustes.png'
      Press ('Volver a la versi{0}n 0.9.0-beta.1' -f [char]0xF3)
      Check (Wait-Text 'Leaf Core ha pasado de 0.9.0-beta.2 a 0.9.0-beta.1') 'went back to the previous version'
      Check ((Hash) -eq $oldHash) 'previous exe in place'
    }
    'broken' {
      Check (Wait-Text 'La versi?n nueva no pudo iniciarse*' 70) 'explains that the previous version returned'; Shot 'error.png'
      Check ((Hash) -eq $oldHash) 'previous exe back in place'
    }
    default {
      $msg = @{ badhash = 'La descarga no coincide*'; cut = 'No se pudo conectar*'; busy = 'Ya hay otra*'; denied = 'Windows no dio permiso*' }[$Case]
      Check (Wait-Text $msg) 'error explained'; Shot 'error.png'
      Check ((Hash) -eq $oldHash -and (App)) 'installed exe untouched, app still open'
      if ($Case -eq 'denied') { Start-Sleep 4 }   # here the app was restarted: it cleans up a moment later
      Check (-not (Get-ChildItem "$box\data\update" -Filter 'LeafCore*' -ErrorAction SilentlyContinue)) 'nothing left behind'
    }
  }
  Check (-not (Get-ChildItem "$box\app" | ? Name -ne 'LeafCore.exe')) 'no extra files next to the app'
} finally {
  if ($Case -eq 'denied') { icacls "$box\app" /remove:d '*S-1-1-0' | Out-Null }
  if ($lock) { $lock.Dispose() }
  Get-Process | ? { $_.Path -and $_.Path.StartsWith("$box\") } | Stop-Process -ErrorAction SilentlyContinue
  if ($web) { Stop-Process -Id $web.Id -ErrorAction SilentlyContinue }
  if ($fails) { "[$Case] FAILED ($fails)" } else { "[$Case] PASSED" }
}
if ($fails) { exit 1 }

# Runs the Cleaner of a test-hooks build against a sandbox (WT_TEST_TEMP_ROOT) and films the leaf.
# Never touches the real Temp folders or the recycle bin: the hooks build points both Temp
# operations at the sandbox and leaves the recycle bin unselected.
#   -Case ok      sandbox user and Windows Temp with files          -> success
#   -Case error   Windows Temp sandbox folder missing                -> error (no success effect)
#   -Case cancel  many files, "Detener limpieza" pressed mid-run     -> cancelled
#   -Case empty   both sandbox folders empty: instant work, minimum run -> success
#   -Case locked  one sandbox file held open (skipped, not an error)    -> success "con omisiones"
param([string]$Exe, [string]$Sandbox, [string]$Out, [string]$Case = 'ok', [string]$Season = 'summer', [string]$Mode = 'dark',
      [string]$Extra = '', [int]$W = 1100, [int]$H = 700, [int]$Frames = 70, [int]$CancelAt = 1600, [int]$Files = 0, [string]$Video = '', [int]$Seconds = 8)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Ld { [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h); }
"@
$A = [Windows.Automation.AutomationElement]; $TS = [Windows.Automation.TreeScope]::Descendants
New-Item -ItemType Directory -Force $Out | Out-Null
if (-not $Sandbox.StartsWith((Resolve-Path "$PSScriptRoot\..\..").Path)) { throw "sandbox must be inside the project" }

# Sandbox.
if (Test-Path $Sandbox) { Remove-Item $Sandbox -Recurse -Force }
$u = "$Sandbox\u\Temp"; $wt = "$Sandbox\w\Temp"; New-Item -ItemType Directory -Force $u | Out-Null
$n = if ($Files) { $Files } elseif ($Case -eq 'cancel') { 60000 } elseif ($Case -eq 'empty') { 0 } else { 400 }
$blob = New-Object byte[] 2048
for ($i = 0; $i -lt $n; $i++) { $d = "$u\d$($i % 40)"; if ($i -lt 40) { New-Item -ItemType Directory -Force $d | Out-Null }; [IO.File]::WriteAllBytes("$d\f$i.tmp", $blob) }
if ($Case -ne 'error') { New-Item -ItemType Directory -Force $wt | Out-Null; if ($Case -ne 'empty') { for ($i = 0; $i -lt 100; $i++) { [IO.File]::WriteAllBytes("$wt\w$i.tmp", $blob) } } }
$lock = if ($Case -eq 'locked') { [IO.File]::Open("$u\d0\f0.tmp", 'Open', 'Read', 'None') } else { $null }

# Appearance for this run (the user's settings.ini is restored at the end).
$ini = "$env:LOCALAPPDATA\LeafCore\settings.ini"; $saved = if (Test-Path $ini) { [IO.File]::ReadAllBytes($ini) } else { $null }
[IO.File]::WriteAllText($ini, "theme=$Mode`nseason=$Season`n")
try {
  $env:WT_TEST_TEMP_ROOT = $Sandbox
  $argList = @(); if ($Extra) { $argList = $Extra.Split(' ') }
  $p = if ($argList.Count) { Start-Process $Exe -ArgumentList $argList -PassThru } else { Start-Process $Exe -PassThru }
  Start-Sleep 2; $p.Refresh(); $hw = $p.MainWindowHandle
  [Ld]::SetWindowPos($hw, [IntPtr](-1), 80, 60, $W, $H, 0x40) | Out-Null; [Ld]::SetForegroundWindow($hw) | Out-Null; Start-Sleep 1.2
  $e = $A::FromHandle($hw)
  function Find($name) { $e.FindFirst($TS, (New-Object Windows.Automation.PropertyCondition($A::NameProperty, $name))) }
  $hero = Find 'Iniciar limpieza'; $br = $hero.Current.BoundingRectangle
  $m = [int]($br.Width * 0.32); $rx = [int]$br.X - $m; $ry = [int]$br.Y - $m; $rw = [int]$br.Width + 2 * $m; $rh = [int]$br.Height + 2 * $m
  $shot = { param($f) $b = New-Object Drawing.Bitmap $rw, $rh; $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($rx, $ry, 0, 0, $b.Size); $b.Save($f); $g.Dispose(); $b.Dispose() }
  & $shot "$Out\f000.png"
  $b = New-Object Drawing.Bitmap $W, $H; $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen(80, 60, 0, 0, $b.Size); $b.Save("$Out\window_before.png")
  $ff = $null
  if ($Video) {   # 60 fps screen recording of the button area instead of still frames
    $vw = $rw - $rw % 2; $vh = $rh - $rh % 2
    $ff = Start-Process ffmpeg -ArgumentList "-y -loglevel error -f gdigrab -framerate 60 -offset_x $rx -offset_y $ry -video_size ${vw}x${vh} -t $Seconds -i desktop -c:v libx264 -crf 18 -pix_fmt yuv420p `"$Video`"" -PassThru -WindowStyle Hidden
    Start-Sleep -Milliseconds 700
  }
  $hero.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
  $sw = [Diagnostics.Stopwatch]::StartNew(); $k = 1; $cancelled = $false; $log = @(); $doneAt = 0
  while (($Video -and -not $ff.HasExited) -or (-not $Video -and $k -le $Frames)) {
    if (-not $Video) { & $shot ("$Out\f{0:D3}.png" -f $k) }; $k++
    if (-not $doneAt -and $sw.ElapsedMilliseconds -gt 400 -and (Find 'Iniciar limpieza')) { $doneAt = $sw.ElapsedMilliseconds }
    if ($Case -eq 'cancel' -and -not $cancelled -and $sw.ElapsedMilliseconds -gt $CancelAt) {
      $stop = Find 'Detener limpieza'
      if ($stop) { $stop.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke(); $cancelled = $true; $log += "stop pressed at $($sw.ElapsedMilliseconds) ms" }
    }
    Start-Sleep -Milliseconds 40
  }
  $log += "frames=$($k - 1) in $($sw.ElapsedMilliseconds) ms; result shown after $doneAt ms"
  Start-Sleep 1.5
  $g.CopyFromScreen(80, 60, 0, 0, $b.Size); $b.Save("$Out\window_after.png")
  $status = $e.FindAll($TS, [Windows.Automation.Condition]::TrueCondition) | Where-Object { $_.Current.Name -match 'liberaron|detenida|nada que eliminar|revisa|eliminados|completar' } | ForEach-Object { $_.Current.Name } | Select-Object -First 1
  $log += "summary: $status"
  $cards = 'Temporales del usuario', 'Temporales de Windows' | ForEach-Object { $c = Find $_; "$_ -> $($c.Current.HelpText)" }
  $log += $cards
  $log += "sandbox files left: user=$((Get-ChildItem $u -Recurse -File -ErrorAction SilentlyContinue).Count) windows=$((Get-ChildItem $wt -Recurse -File -ErrorAction SilentlyContinue).Count)"
  Stop-Process -Id $p.Id
  $log
} finally {
  if ($lock) { $lock.Dispose() }
  Remove-Item Env:WT_TEST_TEMP_ROOT -ErrorAction SilentlyContinue
  Get-Process | Where-Object { $_.Path -eq $Exe } | Stop-Process -ErrorAction SilentlyContinue
  if ($saved) { [IO.File]::WriteAllBytes($ini, $saved) } else { Remove-Item $ini -ErrorAction SilentlyContinue }
  Remove-Item $Sandbox -Recurse -Force -ErrorAction SilentlyContinue
}

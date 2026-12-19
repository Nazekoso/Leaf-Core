# Automated native-window checks for a WindowsToolkit build. Opens the app, drives it with real
# mouse input and system commands, samples the screen. Performs no system operation.
param([string]$Exe, [string]$Name, [string]$Out)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing, System.Windows.Forms
Add-Type -ReferencedAssemblies System.Drawing @"
using System; using System.Drawing; using System.Runtime.InteropServices; using System.Collections.Generic; using System.Diagnostics;
public static class T {
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte sc, uint f, UIntPtr e);
  [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out RECT r, int s);
  public struct RECT { public int L, T, R, B; } public struct POINT { public int X, Y; }
  public static RECT Frame(IntPtr h) { RECT r; DwmGetWindowAttribute(h, 9, out r, 16); return r; }   // visible bounds
  // Distinct frames seen in a screen region while something changes: 1-3 = instant, more = animated.
  public static int Distinct(Rectangle r, int ms) {
    var seen = new HashSet<long>(); var sw = Stopwatch.StartNew();
    using (var b = new Bitmap(r.Width, r.Height)) using (var g = Graphics.FromImage(b))
      while (sw.ElapsedMilliseconds < ms) {
        g.CopyFromScreen(r.X, r.Y, 0, 0, b.Size); long h = 17;
        for (int y = 0; y < r.Height; y += r.Height / 12) for (int x = 0; x < r.Width; x += r.Width / 12) h = h * 31 + b.GetPixel(x, y).ToArgb();
        seen.Add(h);
      }
    return seen.Count;
  }
  public static void Drag(int x0, int y0, int x1, int y1, int steps, int ms) {
    SetCursorPos(x0, y0); System.Threading.Thread.Sleep(80); mouse_event(2, 0, 0, 0, UIntPtr.Zero);
    for (int i = 1; i <= steps; i++) { SetCursorPos(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps); System.Threading.Thread.Sleep(ms); }
    System.Threading.Thread.Sleep(250); mouse_event(4, 0, 0, 0, UIntPtr.Zero);
  }
  public static void Click(int x, int y) { SetCursorPos(x, y); System.Threading.Thread.Sleep(60); mouse_event(2, 0, 0, 0, UIntPtr.Zero); mouse_event(4, 0, 0, 0, UIntPtr.Zero); }
}
"@
New-Item -ItemType Directory -Force $Out | Out-Null
function Shot($x, $y, $w, $h, $file) { $b = New-Object Drawing.Bitmap $w, $h; $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($x, $y, 0, 0, $b.Size); $b.Save("$Out\$file"); $g.Dispose(); $b.Dispose() }
function WinRect($hw) { $r = [T]::Frame($hw); New-Object Drawing.Rectangle $r.L, $r.T, ($r.R - $r.L), ($r.B - $r.T) }
$res = [ordered]@{}
$cur0 = New-Object T+POINT; [T]::GetCursorPos([ref]$cur0) | Out-Null
$wa = [Windows.Forms.Screen]::PrimaryScreen.WorkingArea
$p = Start-Process $Exe -PassThru; Start-Sleep 2; $p.Refresh(); $hw = $p.MainWindowHandle
function Place { [T]::PostMessage($hw, 0x112, [IntPtr]0xF120, [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 600
  [T]::SetWindowPos($hw, [IntPtr]::Zero, $wa.X + 200, $wa.Y + 150, 1000, 640, 0x44) | Out-Null; [T]::SetForegroundWindow($hw) | Out-Null; Start-Sleep -Milliseconds 900 }
Place

# 1. Animations (system commands, as the caption buttons and the taskbar send them).
$area = WinRect $hw
foreach ($c in @(@{n='maximize';v=0xF030}, @{n='restore_from_max';v=0xF120}, @{n='minimize';v=0xF020}, @{n='restore_from_min';v=0xF120})) {
  [T]::PostMessage($hw, 0x112, [IntPtr]$c.v, [IntPtr]0) | Out-Null
  $res["anim_$($c.n)"] = [T]::Distinct($wa, 700)
  Start-Sleep -Milliseconds 400
}
Place

# 2. Taskbar button: click while active (minimize), click again (restore).
$A = [Windows.Automation.AutomationElement]
$tray = $A::RootElement.FindFirst([Windows.Automation.TreeScope]::Children, (New-Object Windows.Automation.PropertyCondition($A::ClassNameProperty, "Shell_TrayWnd")))
$btn = $tray.FindAll([Windows.Automation.TreeScope]::Descendants, [Windows.Automation.Condition]::TrueCondition) | Where-Object { $_.Current.Name -match "Toolkit|Leaf ?Core" } | Select-Object -First 1
if ($btn) {
  $b = $btn.Current.BoundingRectangle; $bx = [int]($b.X + $b.Width / 2); $by = [int]($b.Y + $b.Height / 2)
  [T]::Click($bx, $by); $res["taskbar_minimize_anim"] = [T]::Distinct($wa, 700); $res["taskbar_minimized"] = [T]::IsIconic($hw)
  Start-Sleep -Milliseconds 300
  [T]::Click($bx, $by); $res["taskbar_restore_anim"] = [T]::Distinct($wa, 700); $res["taskbar_restored"] = -not [T]::IsIconic($hw)
} else { $res["taskbar"] = "button not found" }
Place

# 3. Snap by dragging the caption to the left edge, then to the top edge.
$r = WinRect $hw
[T]::Drag($r.X + 400, $r.Y + 20, $wa.X + 2, $wa.Y + 400, 25, 15); Start-Sleep -Milliseconds 900
[T]::keybd_event(0x1B, 0, 0, [UIntPtr]::Zero); [T]::keybd_event(0x1B, 0, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds 400   # close Snap Assist
$r = WinRect $hw; $res["snap_left_rect"] = "$($r.X),$($r.Y) $($r.Width)x$($r.Height) (work area $($wa.Width)x$($wa.Height))"
$res["snap_left_ok"] = [math]::Abs($r.Width - $wa.Width / 2) -lt 20 -and [math]::Abs($r.Height - $wa.Height) -lt 20 -and [math]::Abs($r.X - $wa.X) -lt 12
Shot $wa.X $wa.Y ($wa.Width / 2) 60 "snap_left_caption.png"
Place; $r = WinRect $hw
[T]::Drag($r.X + 400, $r.Y + 20, $wa.X + 600, $wa.Y + 0, 25, 15); Start-Sleep -Milliseconds 900
$res["snap_top_maximized"] = [T]::IsZoomed($hw)
Place

# 4. Snap layouts flyout: hover the maximize button.
$r = WinRect $hw; $mx = $r.Right - 46 - 23; $my = $r.Y + 16
[T]::SetCursorPos($r.X + 500, $r.Y + 300); Start-Sleep -Milliseconds 500
Shot ($r.Right - 360) $r.Y 360 260 "flyout_before.png"
[T]::SetCursorPos($mx, $my); Start-Sleep -Milliseconds 1800
Shot ($r.Right - 360) $r.Y 360 260 "flyout_hover.png"
$fly = $A::RootElement.FindAll([Windows.Automation.TreeScope]::Children, [Windows.Automation.Condition]::TrueCondition) | Where-Object { $_.Current.ClassName -match 'Snap|Flyout|Xaml' -or $_.Current.Name -match 'ajuste|Snap' } | ForEach-Object { "$($_.Current.ClassName)/$($_.Current.Name)" }
$res["flyout_uia"] = ($fly -join '; ')
[T]::SetCursorPos($r.X + 500, $r.Y + 300); Start-Sleep -Milliseconds 600

# 5. Repeated live resize with the mouse (bottom-right corner), checking each frame.
$r = WinRect $hw; $bad = 0; $frames = 0; $seam = @()
for ($k = 0; $k -lt 6; $k++) {
  $dx = if ($k % 2) { -220 } else { 220 }; $dy = if ($k % 2) { -120 } else { 120 }
  $r = WinRect $hw
  [T]::SetCursorPos($r.Right - 3, $r.Bottom - 3); Start-Sleep -Milliseconds 100; [T]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero)
  for ($i = 1; $i -le 15; $i++) {
    [T]::SetCursorPos($r.Right - 3 + $dx * $i / 15, $r.Bottom - 3 + $dy * $i / 15); Start-Sleep -Milliseconds 16
    $q = WinRect $hw; $bm = New-Object Drawing.Bitmap $q.Width, $q.Height; $g = [Drawing.Graphics]::FromImage($bm); $g.CopyFromScreen($q.X, $q.Y, 0, 0, $bm.Size)
    $n = 0; $nb = 0
    for ($y = 50; $y -lt $q.Height - 4; $y += 23) { for ($x = 4; $x -lt $q.Width - 4; $x += 23) { $c = $bm.GetPixel($x, $y); $n++; if (($c.R -lt 3 -and $c.G -lt 3 -and $c.B -lt 3) -or ($c.R -gt 252 -and $c.G -gt 252 -and $c.B -gt 252)) { $nb++ } } }
    if ($nb / $n -gt 0.02) { $bad++; if ($bad -le 2) { $bm.Save("$Out\resize_bad_$bad.png") } }
    $frames++; $g.Dispose(); $bm.Dispose()
  }
  [T]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 200
}
$res["resize_frames"] = $frames; $res["resize_frames_with_blank_areas"] = $bad

# 6. Caption strip / body seam, dark and light, active and inactive.
Place; $r = WinRect $hw
Shot $r.X $r.Y $r.Width 120 "strip_dark_active.png"
$A::FromHandle($hw).FindFirst([Windows.Automation.TreeScope]::Descendants, (New-Object Windows.Automation.PropertyCondition($A::NameProperty, "Cambiar a tema claro"))).GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
Start-Sleep 1.2; Shot $r.X $r.Y $r.Width 120 "strip_light_active.png"
$A::FromHandle($hw).FindFirst([Windows.Automation.TreeScope]::Descendants, (New-Object Windows.Automation.PropertyCondition($A::NameProperty, "Cambiar a tema oscuro"))).GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
Start-Sleep 1.2
# Deactivate by showing a small window of our own elsewhere (never click other apps).
$f = New-Object Windows.Forms.Form; $f.StartPosition = 'Manual'; $f.Location = New-Object Drawing.Point(($wa.Right - 220), ($wa.Bottom - 160)); $f.Size = New-Object Drawing.Size(200, 140); $f.TopMost = $true
$f.Show(); $f.Activate(); [Windows.Forms.Application]::DoEvents(); Start-Sleep 1
Shot $r.X $r.Y $r.Width 120 "strip_dark_inactive.png"

$f.Close()
Stop-Process -Id $p.Id
[T]::SetCursorPos($cur0.X, $cur0.Y) | Out-Null
$res.GetEnumerator() | ForEach-Object { "{0,-30} {1}" -f $_.Key, $_.Value }

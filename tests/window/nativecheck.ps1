# Alt+Space system menu, Acrylic see-through and caption screenshots for a Leaf Core build.
# Opens the app only; performs no system operation.
param([string]$Exe, [string]$Out)
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class N { [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h); [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern IntPtr FindWindow(string c, string t); [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h); }
"@
New-Item -ItemType Directory -Force $Out | Out-Null
function Shot($x, $y, $w, $h, $f) { $b = New-Object Drawing.Bitmap $w, $h; $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen($x, $y, 0, 0, $b.Size); $b.Save("$Out\$f"); $b }
$red = New-Object Windows.Forms.Form; $red.FormBorderStyle = 'None'; $red.BackColor = [Drawing.Color]::Red; $red.StartPosition = 'Manual'
$red.Location = New-Object Drawing.Point(0, 0); $red.Size = New-Object Drawing.Size(1200, 800); $red.Show(); [Windows.Forms.Application]::DoEvents()
$p = Start-Process $Exe -PassThru; Start-Sleep 2; $p.Refresh(); $hw = $p.MainWindowHandle
[N]::SetWindowPos($hw, [IntPtr](-1), 100, 100, 1000, 640, 0x40) | Out-Null; [N]::SetForegroundWindow($hw) | Out-Null; Start-Sleep 1.5
$b = Shot 100 100 1000 640 "window_over_red.png"
$r = 0; $n = 0; for ($x = 300; $x -lt 980; $x += 11) { for ($y = 600; $y -lt 630; $y += 5) { $c = $b.GetPixel($x, $y); $r += $c.R - $c.G; $n++ } }
"acrylic_red_bias=$([int]($r / $n)) (above ~20 means the window behind shows through)"
$red.Close(); [Windows.Forms.Application]::DoEvents()
[N]::SetWindowPos($hw, [IntPtr](-2), 100, 100, 1000, 640, 0x40) | Out-Null; [N]::SetForegroundWindow($hw) | Out-Null; Start-Sleep 0.8
Shot 100 100 1000 60 "caption_normal.png" | Out-Null
[N]::PostMessage($hw, 0x112, [IntPtr]0xF100, [IntPtr]0x20) | Out-Null; Start-Sleep 0.8   # SC_KEYMENU ' ' = Alt+Space
$menu = [N]::FindWindow("#32768", $null); "altSpaceMenu=$($menu -ne [IntPtr]::Zero -and [N]::IsWindowVisible($menu))"
Shot 100 100 400 300 "alt_space_menu.png" | Out-Null
[System.Windows.Forms.SendKeys]::SendWait("{ESC}"); Start-Sleep 0.4
[N]::PostMessage($hw, 0x112, [IntPtr]0xF030, [IntPtr]0) | Out-Null; Start-Sleep 1.2; "maximized=$([N]::IsZoomed($hw))"
$wa = [Windows.Forms.Screen]::FromHandle($hw).WorkingArea; Shot ($wa.Right - 400) $wa.Y 400 60 "caption_max.png" | Out-Null
Stop-Process -Id $p.Id

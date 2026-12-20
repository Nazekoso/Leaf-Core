# Renders res\app.ico (16..256 px, PNG frames): rounded square in the four season colours with a white leaf (Leaf Core).
param([string]$Out = "$PSScriptRoot\app.ico")
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System; using System.Drawing;
public static class SeasonIcon {
    // Angular gradient: colour k is centred on corner k (clockwise from top-left), 4x4 supersampled.
    public static Bitmap Conic(int size, int[] cols) {
        var b = new Bitmap(size, size); double c = size / 2.0, blend = 14 * Math.PI / 180;
        for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
            double r = 0, g = 0, bl = 0;
            for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
                double a = Math.Atan2(y + (sy + 0.5) / 4 - c, x + (sx + 0.5) / 4 - c);   // 0 = right, clockwise (y down)
                double t = (a + Math.PI) / (Math.PI / 2);                               // 0 at left edge; 0.5 = top-left corner
                int k = (int)Math.Floor(t) % 4; double f = t - Math.Floor(t);             // quadrant k spans corners k
                double w = Math.PI / 2, edge = Math.Min(f, 1 - f) * w;                   // angular distance to nearest axis
                int other = f < 0.5 ? (k + 3) % 4 : (k + 1) % 4;
                double mix = edge >= blend / 2 ? 0 : 0.5 - edge / blend;
                int c0 = cols[k], c1 = cols[other];
                r += ((c0 >> 16) & 255) * (1 - mix) + ((c1 >> 16) & 255) * mix;
                g += ((c0 >> 8) & 255) * (1 - mix) + ((c1 >> 8) & 255) * mix;
                bl += (c0 & 255) * (1 - mix) + (c1 & 255) * mix;
            }
            b.SetPixel(x, y, Color.FromArgb(255, (int)(r / 16), (int)(g / 16), (int)(bl / 16)));
        }
        return b;
    }
}
"@
$sizes = 16, 24, 32, 48, 64, 128, 256
$frames = foreach ($s in $sizes) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $rad = [single]($s * 0.24); $d = $rad * 2; $m = [single]([Math]::Max(0.5, $s * 0.03)); $w = $s - 2 * $m
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $path.AddArc($m, $m, $d, $d, 180, 90); $path.AddArc($m + $w - $d, $m, $d, $d, 270, 90)
    $path.AddArc($m + $w - $d, $m + $w - $d, $d, $d, 0, 90); $path.AddArc($m, $m + $w - $d, $d, $d, 90, 90); $path.CloseFigure()
    # The four season accents (Theme.h, dark set: more vivid when small), one per corner around
    # the centre: spring pink top-left, summer green top-right, autumn copper bottom-right,
    # winter blue bottom-left, with a short blend between neighbours.
    $br = New-Object System.Drawing.TextureBrush ([SeasonIcon]::Conic($s, @(0xE0609A, 0x1F9E62, 0xC26A3A, 0x3D7BF0)))
    $g.FillPath($br, $path)
    # White leaf (same outline as Gfx::Leaf), tilted 35 degrees.
    $L = $s * 0.66; $c = $s / 2
    function P([double]$x, [double]$y) { $a = 35 * [Math]::PI / 180; New-Object System.Drawing.PointF ([single]($c + $L * ($x * [Math]::Cos($a) - $y * [Math]::Sin($a)))), ([single]($c + $L * ($x * [Math]::Sin($a) + $y * [Math]::Cos($a)))) }
    $leaf = New-Object System.Drawing.Drawing2D.GraphicsPath
    $leaf.AddBezier((P 0 -0.5), (P 0.30 -0.34), (P 0.36 0.12), (P 0 0.42)); $leaf.AddBezier((P 0 0.42), (P -0.34 0.14), (P -0.27 -0.30), (P 0 -0.5)); $leaf.CloseFigure()
    $g.FillPath([System.Drawing.Brushes]::White, $leaf)
    if ($s -ge 32) { $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(90, 0, 0, 0)), ([single][Math]::Max(1, $s / 48)); $g.DrawLine($pen, (P 0 -0.36), (P 0 0.42)) }
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream; $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    , @($s, $ms.ToArray())
}
$fs = [System.IO.File]::Create($Out); $bw = New-Object System.IO.BinaryWriter $fs
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$frames.Count)
$off = 6 + 16 * $frames.Count
foreach ($f in $frames) { $s = $f[0]; $b = $f[1]; $bw.Write([byte]($s % 256)); $bw.Write([byte]($s % 256)); $bw.Write([byte]0); $bw.Write([byte]0); $bw.Write([uint16]1); $bw.Write([uint16]32); $bw.Write([uint32]$b.Length); $bw.Write([uint32]$off); $off += $b.Length }
foreach ($f in $frames) { $bw.Write($f[1]) }
$bw.Close()

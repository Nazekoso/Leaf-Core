# Renders res\app.ico (16..256 px, PNG frames): green rounded square with a white leaf (Leaf Core).
param([string]$Out = "$PSScriptRoot\app.ico")
Add-Type -AssemblyName System.Drawing
$sizes = 16, 24, 32, 48, 64, 128, 256
$frames = foreach ($s in $sizes) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $rad = [single]($s * 0.24); $d = $rad * 2; $m = [single]([Math]::Max(0.5, $s * 0.03)); $w = $s - 2 * $m
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $path.AddArc($m, $m, $d, $d, 180, 90); $path.AddArc($m + $w - $d, $m, $d, $d, 270, 90)
    $path.AddArc($m + $w - $d, $m + $w - $d, $d, $d, 0, 90); $path.AddArc($m, $m + $w - $d, $d, $d, 90, 90); $path.CloseFigure()
    $br = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF 0, 0), (New-Object System.Drawing.PointF $s, $s), ([System.Drawing.Color]::FromArgb(255, 94, 196, 120)), ([System.Drawing.Color]::FromArgb(255, 22, 128, 96))
    $g.FillPath($br, $path)
    # White leaf (same outline as Gfx::Leaf), tilted 35 degrees.
    $L = $s * 0.66; $c = $s / 2
    function P([double]$x, [double]$y) { $a = 35 * [Math]::PI / 180; New-Object System.Drawing.PointF ([single]($c + $L * ($x * [Math]::Cos($a) - $y * [Math]::Sin($a)))), ([single]($c + $L * ($x * [Math]::Sin($a) + $y * [Math]::Cos($a)))) }
    $leaf = New-Object System.Drawing.Drawing2D.GraphicsPath
    $leaf.AddBezier((P 0 -0.5), (P 0.30 -0.34), (P 0.36 0.12), (P 0 0.42)); $leaf.AddBezier((P 0 0.42), (P -0.34 0.14), (P -0.27 -0.30), (P 0 -0.5)); $leaf.CloseFigure()
    $g.FillPath([System.Drawing.Brushes]::White, $leaf)
    if ($s -ge 32) { $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 40, 150, 100)), ([single][Math]::Max(1, $s / 48)); $g.DrawLine($pen, (P 0 -0.36), (P 0 0.42)) }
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

# Renders res\app.ico (16..256 px, PNG frames): gradient rounded square with a four-point spark.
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
    $br = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF 0, 0), (New-Object System.Drawing.PointF $s, $s), ([System.Drawing.Color]::FromArgb(255, 124, 108, 255)), ([System.Drawing.Color]::FromArgb(255, 55, 200, 240))
    $g.FillPath($br, $path)
    $c = $s / 2; $R = $s * 0.30; $r = $s * 0.075
    $pts = @(
        (New-Object System.Drawing.PointF $c, ($c - $R)), (New-Object System.Drawing.PointF ($c + $r), ($c - $r)),
        (New-Object System.Drawing.PointF ($c + $R), $c), (New-Object System.Drawing.PointF ($c + $r), ($c + $r)),
        (New-Object System.Drawing.PointF $c, ($c + $R)), (New-Object System.Drawing.PointF ($c - $r), ($c + $r)),
        (New-Object System.Drawing.PointF ($c - $R), $c), (New-Object System.Drawing.PointF ($c - $r), ($c - $r)))
    $g.FillPolygon([System.Drawing.Brushes]::White, $pts)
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

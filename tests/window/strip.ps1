# Contact sheet of selected frames from a leafdemo.ps1 run (and an MP4 if ffmpeg is installed).
param([string]$Dir, [string]$Out, [int[]]$Pick = @(0, 2, 4, 6, 8, 10, 13, 16, 20, 24, 28, 32, 38, 44, 52, 60, 70, 80), [int]$Cols = 6, [string]$Mp4 = '')
Add-Type -AssemblyName System.Drawing
$fs = Get-ChildItem "$Dir\f*.png" | Sort-Object Name
$Pick = $Pick | Where-Object { $_ -lt $fs.Count }
$i0 = [Drawing.Image]::FromFile($fs[0].FullName); $tw = [int]($i0.Width * 0.5); $th = [int]($i0.Height * 0.5); $i0.Dispose()
$rows = [math]::Ceiling($Pick.Count / $Cols)
$o = New-Object Drawing.Bitmap ($tw * $Cols), ($th * $rows); $g = [Drawing.Graphics]::FromImage($o); $g.InterpolationMode = 'HighQualityBicubic'; $k = 0
foreach ($p in $Pick) { $im = [Drawing.Image]::FromFile($fs[$p].FullName); $g.DrawImage($im, ($k % $Cols) * $tw, [math]::Floor($k / $Cols) * $th, $tw, $th); $im.Dispose(); $k++ }
$o.Save($Out)
if ($Mp4 -and (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
  # Frames were captured about every 58 ms: play them back at that rate.
  & ffmpeg -y -loglevel error -framerate 17 -i "$Dir\f%03d.png" -vf "pad=ceil(iw/2)*2:ceil(ih/2)*2" -c:v libx264 -pix_fmt yuv420p $Mp4
}

# Draws FPVCam's icon (a camera lens with radio waves) and writes app\res\fpvcam.ico.
# The .ico is checked in; run this only to change the drawing.
# SPDX-License-Identifier: GPL-2.0-only
param([string]$Out = (Join-Path $PSScriptRoot '..\app\res\fpvcam.ico'), [string]$Preview = '')

Add-Type -AssemblyName System.Drawing

function New-IconBitmap([int]$s) {
  $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = 'AntiAlias'
  $g.PixelOffsetMode = 'HighQuality'
  $g.Clear([System.Drawing.Color]::Transparent)

  # the tile: a rounded square, dark
  $r = [float]($s * 0.22)
  $d = 2 * $r
  $e = [float]($s - 0.5)
  $o = [float]0.5
  $path = New-Object System.Drawing.Drawing2D.GraphicsPath
  $path.AddArc($o, $o, $d, $d, 180, 90)
  $path.AddArc($e - $d, $o, $d, $d, 270, 90)
  $path.AddArc($e - $d, $e - $d, $d, $d, 0, 90)
  $path.AddArc($o, $e - $d, $d, $d, 90, 90)
  $path.CloseFigure()
  $rect = New-Object System.Drawing.RectangleF 0, 0, $s, $s
  $top = [System.Drawing.Color]::FromArgb(255, 46, 54, 72)
  $bottom = [System.Drawing.Color]::FromArgb(255, 18, 21, 29)
  $fill = New-Object System.Drawing.Drawing2D.LinearGradientBrush $rect, $top, $bottom, 90
  $g.FillPath($fill, $path)

  $white = [System.Drawing.Color]::FromArgb(255, 245, 247, 250)
  $teal = [System.Drawing.Color]::FromArgb(255, 64, 214, 196)
  $cx = [float]($s * 0.40); $cy = [float]($s * 0.60)

  # the lens: a white ring with a teal centre
  $ringR = [float]($s * 0.215)
  $ringW = [float]([Math]::Max(1.6, $s * 0.095))
  $pen = New-Object System.Drawing.Pen $white, $ringW
  $g.DrawEllipse($pen, $cx - $ringR, $cy - $ringR, 2 * $ringR, 2 * $ringR)
  $dotR = [float]($s * 0.085)
  if ($s -ge 24) {
    $b = New-Object System.Drawing.SolidBrush $teal
    $g.FillEllipse($b, $cx - $dotR, $cy - $dotR, 2 * $dotR, 2 * $dotR)
    $b.Dispose()
  }

  # the radio waves, up and to the right of the lens
  $waveW = [float]([Math]::Max(1.5, $s * 0.085))
  $wave = New-Object System.Drawing.Pen $teal, $waveW
  $wave.StartCap = 'Round'; $wave.EndCap = 'Round'
  $radii = if ($s -ge 24) { @(0.40, 0.57) } else { @(0.46) }
  foreach ($k in $radii) {
    $rr = [float]($s * $k)
    $g.DrawArc($wave, $cx - $rr, $cy - $rr, 2 * $rr, 2 * $rr, -72, 54)
  }

  $pen.Dispose(); $wave.Dispose(); $fill.Dispose(); $path.Dispose(); $g.Dispose()
  return $bmp
}

function Get-PngBytes($bmp) {
  $ms = New-Object System.IO.MemoryStream
  $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
  return ,$ms.ToArray()
}

# A classic icon image: BITMAPINFOHEADER, 32-bit BGRA rows bottom-up, then an (empty) 1-bit mask.
function Get-DibBytes($bmp) {
  $s = $bmp.Width
  $ms = New-Object System.IO.MemoryStream
  $w = New-Object System.IO.BinaryWriter $ms
  $w.Write([int]40); $w.Write([int]$s); $w.Write([int](2 * $s)); $w.Write([int16]1); $w.Write([int16]32)
  $w.Write([int]0); $w.Write([int]0); $w.Write([int]0); $w.Write([int]0); $w.Write([int]0); $w.Write([int]0)
  $area = New-Object System.Drawing.Rectangle 0, 0, $s, $s
  $data = $bmp.LockBits($area, 'ReadOnly', [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $row = New-Object byte[] ($s * 4)
  for ($y = $s - 1; $y -ge 0; $y--) {
    [System.Runtime.InteropServices.Marshal]::Copy([IntPtr]::Add($data.Scan0, $y * $data.Stride), $row, 0, $row.Length)
    $w.Write($row)
  }
  $bmp.UnlockBits($data)
  $maskRow = New-Object byte[] ([int]([Math]::Ceiling($s / 32.0)) * 4)
  for ($y = 0; $y -lt $s; $y++) { $w.Write($maskRow) }
  $w.Flush()
  return ,$ms.ToArray()
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$images = @()
foreach ($s in $sizes) {
  $bmp = New-IconBitmap $s
  if ($s -eq 256) {
    $images += ,(Get-PngBytes $bmp)
    if ($Preview) { $bmp.Save($Preview, [System.Drawing.Imaging.ImageFormat]::Png) }
  } else {
    $images += ,(Get-DibBytes $bmp)
  }
  $bmp.Dispose()
}

New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
$fs = [System.IO.File]::Create($Out)
$w = New-Object System.IO.BinaryWriter $fs
$w.Write([int16]0); $w.Write([int16]1); $w.Write([int16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
  $s = $sizes[$i]
  $w.Write([byte]($s % 256)); $w.Write([byte]($s % 256)); $w.Write([byte]0); $w.Write([byte]0)
  $w.Write([int16]1); $w.Write([int16]32); $w.Write([int]$images[$i].Length); $w.Write([int]$offset)
  $offset += $images[$i].Length
}
foreach ($img in $images) { $w.Write($img) }
$w.Flush(); $fs.Close()
"wrote $Out ($offset bytes, $($sizes.Count) sizes)"

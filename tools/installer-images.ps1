# makes the Setup wizard pictures from the logo (transparent PNG), keeping its proportions:
#   big.bmp   164x314 (left side of the first and last pages), dark background, logo centred
#   small.bmp  55x55  (top right of the other pages)
param([string]$Logo, [string]$OutDir)
Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Force $OutDir | Out-Null
$src = [System.Drawing.Image]::FromFile((Resolve-Path $Logo))

function Make([int]$w, [int]$h, [int]$box, [string]$name, [System.Drawing.Color]$top, [System.Drawing.Color]$bottom) {
    $bmp = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'HighQuality'; $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'
    $rect = New-Object System.Drawing.Rectangle 0, 0, $w, $h
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush $rect, $top, $bottom, 90
    $g.FillRectangle($brush, $rect)
    $scale = [Math]::Min($box / $src.Width, $box / $src.Height)   # keep the logo's proportions
    $dw = [int]($src.Width * $scale); $dh = [int]($src.Height * $scale)
    $g.DrawImage($src, [int](($w - $dw) / 2), [int](($h - $dh) / 2), $dw, $dh)
    $bmp.Save((Join-Path $OutDir $name), [System.Drawing.Imaging.ImageFormat]::Bmp)
    $g.Dispose(); $bmp.Dispose()
}

Make 164 314 140 "big.bmp"   ([System.Drawing.Color]::FromArgb(255, 44, 48, 55)) ([System.Drawing.Color]::FromArgb(255, 22, 24, 28))
Make 55  55  52  "small.bmp" ([System.Drawing.Color]::FromArgb(255, 255, 255, 255)) ([System.Drawing.Color]::FromArgb(255, 255, 255, 255))
$src.Dispose()

<#
  Заменяет иконки (.ico) и логотипы (product_logo_*.png, win/tiles/*.png)
  Chromium в <Src>\chrome\app\theme на иконку Avero (resources\icon.ico / icon.png),
  сохраняя точные размеры каждого PNG-файла.
#>
param(
  [Parameter(Mandatory=$true)][string]$Src,
  [Parameter(Mandatory=$true)][string]$Repo
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

$icoSrc = Join-Path $Repo "resources\icon.ico"
$pngSrc = Join-Path $Repo "resources\icon.png"
$themeDir = Join-Path $Src "chrome\app\theme"

# 1. Иконки .ico
foreach ($rel in @("chromium\win\chromium.ico", "chromium\win\app_list.ico")) {
  $dst = Join-Path $themeDir $rel
  if (Test-Path $dst) { Copy-Item -Force $icoSrc $dst }
}

# 2. Логотипы .png (ресайзим resources\icon.png точно в исходные размеры каждого файла)
$pngTargets = @(
  "chromium\product_logo_16.png",
  "chromium\product_logo_24.png",
  "chromium\product_logo_48.png",
  "chromium\product_logo_64.png",
  "chromium\product_logo_128.png",
  "chromium\product_logo_256.png",
  "default_100_percent\chromium\product_logo_16.png",
  "default_100_percent\chromium\product_logo_32.png",
  "default_200_percent\chromium\product_logo_16.png",
  "default_200_percent\chromium\product_logo_32.png",
  "chromium\win\tiles\Logo.png",
  "chromium\win\tiles\SmallLogo.png"
)

$srcImg = [System.Drawing.Image]::FromFile($pngSrc)
try {
  $count = 0
  foreach ($rel in $pngTargets) {
    $dst = Join-Path $themeDir $rel
    if (-not (Test-Path $dst)) { continue }
    $orig = [System.Drawing.Image]::FromFile($dst)
    $w = $orig.Width; $h = $orig.Height
    $orig.Dispose()

    $bmp = New-Object System.Drawing.Bitmap($w, $h, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)
    $g.DrawImage($srcImg, 0, 0, $w, $h)
    $g.Dispose()
    $bmp.Save($dst, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    $count++
  }
  Write-Host "Avero: заменено логотипов PNG: $count (+ .ico)"
} finally {
  $srcImg.Dispose()
}

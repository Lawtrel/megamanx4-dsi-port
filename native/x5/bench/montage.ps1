param(
    [Parameter(Mandatory=$true)][string]$Pattern,
    [Parameter(Mandatory=$true)][string]$Out,
    [int]$Cols = 4,
    [int]$ThumbW = 272,
    [int]$ThumbH = 448,
    [int]$CropTop = 0,
    [int]$CropBottom = 0
)
Add-Type -AssemblyName System.Drawing
$files = Get-ChildItem $Pattern | Sort-Object Name
if ($CropTop -gt 0 -and $CropBottom -gt 0) {
    $srcH = $CropBottom - $CropTop
    $dstH = [int]($ThumbH * $srcH / 448)
} else {
    $CropTop = 0; $srcH = 448; $dstH = $ThumbH
}
$rows = [math]::Ceiling($files.Count / $Cols)
$labelH = 16
$W = $Cols * $ThumbW
$H = $rows * ($dstH + $labelH)
$bmp = New-Object System.Drawing.Bitmap $W, $H
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.Clear([System.Drawing.Color]::Black)
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::NearestNeighbor
$font = New-Object System.Drawing.Font("Consolas", 10)
$i = 0
foreach ($f in $files) {
    $img = [System.Drawing.Image]::FromFile($f.FullName)
    $cx = [int](($i % $Cols) * $ThumbW)
    $cy = [int]([math]::Floor($i / $Cols) * ($dstH + $labelH))
    $g.DrawImage($img, (New-Object System.Drawing.Rectangle $cx, ($cy + $labelH), $ThumbW, $dstH), (New-Object System.Drawing.Rectangle 0, $CropTop, 272, $srcH), [System.Drawing.GraphicsUnit]::Pixel)
    $g.DrawString($f.BaseName, $font, [System.Drawing.Brushes]::White, $cx + 2, $cy)
    $img.Dispose()
    $i++
}
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output "montage $Out ($($files.Count) imgs)"

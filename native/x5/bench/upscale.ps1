param(
    [Parameter(Mandatory=$true)][string]$In,
    [Parameter(Mandatory=$true)][string]$Out,
    [int]$Scale = 3,
    [int]$CropX = -1, [int]$CropY = -1, [int]$CropW = -1, [int]$CropH = -1
)
Add-Type -AssemblyName System.Drawing
$src = [System.Drawing.Image]::FromFile($In)
if ($CropX -lt 0) { $CropX = 0; $CropY = 0; $CropW = $src.Width; $CropH = $src.Height }
$dst = New-Object System.Drawing.Bitmap ($CropW * $Scale), ($CropH * $Scale)
$g = [System.Drawing.Graphics]::FromImage($dst)
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::NearestNeighbor
$g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::Half
$g.DrawImage($src, (New-Object System.Drawing.Rectangle 0, 0, ($CropW*$Scale), ($CropH*$Scale)), (New-Object System.Drawing.Rectangle $CropX, $CropY, $CropW, $CropH), [System.Drawing.GraphicsUnit]::Pixel)
$g.Dispose(); $src.Dispose()
$dst.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $dst.Dispose()
Write-Output "saved $Out"

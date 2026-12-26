param(
    [Parameter(Mandatory=$true)][string]$Rom,
    [Parameter(Mandatory=$true)][string]$OutDir,
    [string]$TimesCsv = "8,20,35,50",
    [switch]$KeepOpen
)
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class WinCapBench {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBlt, uint nFlags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
}
'@
$Times = @($TimesCsv.Split(',') | ForEach-Object { [double]$_.Trim() })
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Get-Process -Name melonDS -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath "C:\Users\Administrator\Documents\Dump\melonDS.exe" -ArgumentList ('"' + $Rom + '"') -WorkingDirectory "C:\Users\Administrator\Documents\Dump" -PassThru
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$p.Refresh()
while (-not $p.HasExited -and $p.MainWindowHandle -eq 0 -and $sw.Elapsed.TotalSeconds -lt 20) {
    Start-Sleep -Milliseconds 200
    $p.Refresh()
}
Write-Output ("PID={0} HWND={1} Title=[{2}] Times=[{3}]" -f $p.Id, $p.MainWindowHandle, $p.MainWindowTitle, ($Times -join ';'))
if ($p.HasExited) { Write-Output "EXITED code=$($p.ExitCode)"; exit 1 }
foreach ($t in $Times) {
    while ($sw.Elapsed.TotalSeconds -lt $t -and -not $p.HasExited) { Start-Sleep -Milliseconds 100 }
    if ($p.HasExited) { Write-Output "EXITED at $t code=$($p.ExitCode)"; break }
    $p.Refresh()
    $h = $p.MainWindowHandle
    $r = New-Object WinCapBench+RECT
    [WinCapBench]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.Right - $r.Left; $hgt = $r.Bottom - $r.Top
    Write-Output "CAPTURE t=$([math]::Round($sw.Elapsed.TotalSeconds,2)) size=${w}x${hgt} title=[$($p.MainWindowTitle)]"
    $bmp = New-Object System.Drawing.Bitmap $w, $hgt
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc(); $ok = [WinCapBench]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
    $shot = Join-Path $OutDir ("shot_{0:000}_{1:0.0}s.png" -f [int]$t, $sw.Elapsed.TotalSeconds)
    $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    Write-Output "SHOT t=$([math]::Round($sw.Elapsed.TotalSeconds,2)) ok=$ok file=$shot"
}
if (-not $KeepOpen) { if (-not $p.HasExited) { $p | Stop-Process -Force } }

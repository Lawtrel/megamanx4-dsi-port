param(
    [Parameter(Mandatory=$true)][string]$Rom,
    [Parameter(Mandatory=$true)][string]$OutDir,
    [string]$TimesCsv = "5,15,30,60",
    [string]$LimitFPS = "true",
    [string]$Prefix = "shot",
    [switch]$RestoreOrig,
    [switch]$NoKill
)
# Validação melonDS DSi HLE (X5). Usa o backup validado dsi_working_hle como
# template, alterna LimitFPS (string "true"/"false"), captura via PrintWindow
# e restaura o config original do usuário quando -RestoreOrig é passado.
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class WinCapVal {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBlt, uint nFlags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
}
'@
$Dump = "C:\Users\Administrator\Documents\Dump"
$Toml = Join-Path $Dump "melonDS.toml"
$Tpl  = Join-Path $Dump "melonDS.toml.dsi_working_hle"
$Orig = "C:\Users\Administrator\AppData\Local\Temp\opencode\x5emu\melonDS.toml.orig_val"
if (-not (Test-Path $Orig)) { Copy-Item $Toml $Orig }
$lfb = ($LimitFPS -match '^(true|1)$')
$txt = Get-Content $Tpl -Raw
$txt = [regex]::Replace($txt, 'LimitFPS\s*=\s*(true|false)', ('LimitFPS = ' + $lfb.ToString().ToLower()))
Set-Content -Path $Toml -Value $txt -NoNewline
$Times = @($TimesCsv.Split(',') | ForEach-Object { [double]$_.Trim() })
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Get-Process -Name melonDS -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath (Join-Path $Dump "melonDS.exe") -ArgumentList ('"' + $Rom + '"') -WorkingDirectory $Dump -PassThru
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$p.Refresh()
while (-not $p.HasExited -and $p.MainWindowHandle -eq 0 -and $sw.Elapsed.TotalSeconds -lt 20) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
}
Write-Output ("PID={0} HWND={1} Title=[{2}] LimitFPS={3} Times=[{4}]" -f $p.Id, $p.MainWindowHandle, $p.MainWindowTitle, $lfb, ($Times -join ';'))
if ($p.HasExited) { Write-Output "EXITED code=$($p.ExitCode)"; if ($RestoreOrig) { Copy-Item $Orig $Toml -Force }; exit 1 }
foreach ($t in $Times) {
    while ($sw.Elapsed.TotalSeconds -lt $t -and -not $p.HasExited) { Start-Sleep -Milliseconds 30 }
    if ($p.HasExited) { Write-Output ("EXITED at {0:0.0}s code={1}" -f $sw.Elapsed.TotalSeconds, $p.ExitCode); break }
    $p.Refresh()
    $h = $p.MainWindowHandle
    $r = New-Object WinCapVal+RECT
    [WinCapVal]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.Right - $r.Left; $hgt = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $hgt
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc(); $ok = [WinCapVal]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
    $shot = Join-Path $OutDir ("{0}_{1:000}_{2:0.0}s.png" -f $Prefix, [int]$t, $sw.Elapsed.TotalSeconds)
    $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    Write-Output ("SHOT t={0:0.00} ok={1} title=[{2}] file={3}" -f $sw.Elapsed.TotalSeconds, $ok, $p.MainWindowTitle, $shot)
}
if (-not $NoKill) { if (-not $p.HasExited) { $p | Stop-Process -Force } }
if ($RestoreOrig) { Copy-Item $Orig $Toml -Force; Write-Output "RESTORED $Toml from $Orig" }

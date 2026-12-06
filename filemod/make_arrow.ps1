<#
.SYNOPSIS
  Draws the ground "facing" arrow for the Defend position marker: a 256x256 32-bit TGA, transparent except
  for a chevron-headed arrow that starts near the middle and points to the right edge (texture +X).
  Original artwork; used by src/defend_arrow.ebm.
#>
param([Parameter(Mandatory)][string]$OutFile)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$n = 256
$bmp = New-Object Drawing.Bitmap($n, $n, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [Drawing.Graphics]::FromImage($bmp); $g.SmoothingMode = 'AntiAlias'; $g.Clear([Drawing.Color]::Transparent)
$ink = [Drawing.Color]::FromArgb(235, 240, 232, 205)
$pen = New-Object Drawing.Pen($ink, 12); $pen.StartCap = 'Round'; $pen.EndCap = 'Round'; $pen.LineJoin = 'Round'
$g.DrawLine($pen, 150, 128, 232, 128)                                                        # shaft
$g.DrawLines($pen, [Drawing.Point[]]@((New-Object Drawing.Point(204, 96)), (New-Object Drawing.Point(238, 128)), (New-Object Drawing.Point(204, 160))))   # head
$g.Dispose()
$out = New-Object 'byte[]' (18 + $n * $n * 4)
$out[2] = 2; $out[12] = $n -band 255; $out[13] = $n -shr 8; $out[14] = $n -band 255; $out[15] = $n -shr 8; $out[16] = 32; $out[17] = 8
$data = $bmp.LockBits((New-Object Drawing.Rectangle(0, 0, $n, $n)), 'ReadOnly', 'Format32bppArgb')
for ($y = 0; $y -lt $n; $y++) {   # TGA rows run bottom-up; GDI+ ARGB is already B, G, R, A in memory
    [Runtime.InteropServices.Marshal]::Copy([IntPtr]($data.Scan0.ToInt64() + $y * $data.Stride), $out, 18 + ($n - 1 - $y) * $n * 4, $n * 4)
}
$bmp.UnlockBits($data); $bmp.Dispose()
New-Item -ItemType Directory -Force (Split-Path -Parent $OutFile) | Out-Null
[IO.File]::WriteAllBytes($OutFile, $out)

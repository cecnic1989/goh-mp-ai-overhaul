<#
.SYNOPSIS
  Draws the ground marker for Defend position: a faint disc with a bright ring, as a 512x512 32-bit TGA.
  Original artwork; used by src/defend_ring.ebm.
  It carries no facing arrow on purpose: a ground decal does not turn with the entity (checked in game),
  so a drawn arrow would always point the same way. While dragging, the game shows its own small arrow.
#>
param([Parameter(Mandatory)][string]$OutFile)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$n = 512; $c = 256; $r = 240
$bmp = New-Object Drawing.Bitmap($n, $n, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [Drawing.Graphics]::FromImage($bmp); $g.SmoothingMode = 'AntiAlias'; $g.Clear([Drawing.Color]::Transparent)
function New-Ink([int]$alpha) { [Drawing.Color]::FromArgb($alpha, 240, 232, 205) }
$g.FillEllipse((New-Object Drawing.SolidBrush (New-Ink 34)), $c - $r, $c - $r, 2 * $r, 2 * $r)        # disc
$g.DrawEllipse((New-Object Drawing.Pen((New-Ink 225), 6)), $c - $r, $c - $r, 2 * $r, 2 * $r)          # ring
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

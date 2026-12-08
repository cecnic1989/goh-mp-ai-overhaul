<#
.SYNOPSIS
  Draws the Defend command-panel icon (4 button states) in the game's own style.
.DESCRIPTION
  A stock panel icon is a 64x64 32-bit TGA with the button plate baked in, one file per state:
  _00 normal, _01 hover, _02 pressed, _03 disabled (alpha 150).
  Nothing game-owned is stored in the repo, so at build time this script:
    1. recovers the empty button plate of each state as the per-pixel median of all stock panel icons
       (every icon has a different glyph, so the median is the plate without any glyph);
    2. measures the glyph colour of each state from a stock icon;
    3. draws our own glyph on the plate: a shield with chevrons, standing in a ground ring (a position to defend).
  The glyphs are original artwork defined by the coordinates below.
.PARAMETER Name
  The button's name: files are <Name>_00..03.tga.
.PARAMETER Icons
  Hashtable: stock icon name -> array of 4 byte arrays (states 00..03), as read from scene.pak.
.PARAMETER OutDir
  Folder to write <Name>_00..03.tga into.
#>
param(
    [Parameter(Mandatory)][hashtable]$Icons,
    [Parameter(Mandatory)][string]$OutDir,
    [Parameter(Mandatory)][string]$Name,
    [string]$PreviewPng
)
$ErrorActionPreference = 'Stop'
$ColourFrom = 'foxhole'      # stock icon whose glyph colour we match
Add-Type -AssemblyName System.Drawing
if (-not ('GohIcon' -as [type])) {
    Add-Type @'
using System; using System.Collections.Generic;
public static class GohIcon {
    public const int N = 64 * 64 * 4, Head = 18;
    public static bool Plain(byte[] t) { return t.Length >= Head + N && t[0] == 0 && t[2] == 2 && t[12] == 64 && t[13] == 0 && t[14] == 64 && t[15] == 0 && t[16] == 32 && (t[17] & 0x20) == 0; }
    // Per-byte median over many icons of one state: the plate without any glyph.
    public static byte[] Median(List<byte[]> icons) {
        var o = new byte[N]; var col = new byte[icons.Count];
        for (int i = 0; i < N; i++) { for (int k = 0; k < icons.Count; k++) col[k] = icons[k][Head + i]; Array.Sort(col); o[i] = col[col.Length / 2]; }
        return o;
    }
    static double Lum(byte[] p, int i) { return 0.114 * p[i] + 0.587 * p[i + 1] + 0.299 * p[i + 2]; }
    // Mean colour (B, G, R) of the pixels of a stock icon that stand out from the plate: its glyph colour.
    public static double[] GlyphColour(byte[] icon, byte[] plate) {
        var d = new List<KeyValuePair<double, int>>();
        for (int i = 0; i < N; i += 4) d.Add(new KeyValuePair<double, int>(Lum(icon, Head + i) - Lum(plate, i), i));
        d.Sort((a, b) => b.Key.CompareTo(a.Key));
        var s = new double[3]; int n = 150;                        // the 150 most glyph-like pixels
        for (int k = 0; k < n; k++) for (int c = 0; c < 3; c++) s[c] += icon[Head + d[k].Value + c];
        for (int c = 0; c < 3; c++) s[c] /= n;
        return s;
    }
    // mask: 64x64 coverage 0..1, row 0 = top of the picture. TGA rows run bottom-up.
    public static byte[] Compose(byte[] plate, double[] colour, float[] mask, int seed) {
        var o = new byte[Head + N]; o[2] = 2; o[12] = 64; o[14] = 64; o[16] = 32; o[17] = 8;
        var rnd = new Random(seed);
        for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
            int i = ((63 - y) * 64 + x) * 4;
            double a = mask[y * 64 + x];
            double sh = (x > 0 && y > 0) ? mask[(y - 1) * 64 + x - 1] : 0;   // soft drop shadow, down-right
            double grain = 0.84 + 0.16 * rnd.NextDouble(); if (rnd.Next(11) == 0) grain -= 0.22;  // worn-paint speckle
            for (int c = 0; c < 3; c++) {
                double bg = plate[i + c] * (1 - 0.35 * sh);
                o[Head + i + c] = (byte)Math.Max(0, Math.Min(255, Math.Round(bg * (1 - a) + colour[c] * grain * a)));
            }
            o[Head + i + 3] = plate[i + 3];
        }
        return o;
    }
}
'@ -ReferencedAssemblies System.Core
}

# ---- 1. our glyph, drawn at 4x and reduced for clean edges (coordinates on a 256x256 canvas)
$big = New-Object Drawing.Bitmap(256, 256)
$g = [Drawing.Graphics]::FromImage($big); $g.SmoothingMode = 'AntiAlias'; $g.Clear([Drawing.Color]::Black)
$shield = New-Object Drawing.Drawing2D.GraphicsPath
$shield.AddLine(62, 52, 128, 40); $shield.AddLine(128, 40, 194, 52)                   # top edge with a slight peak
$shield.AddLine(194, 52, 194, 128)                                                    # right side
$shield.AddBezier(194, 128, 194, 172, 160, 204, 128, 222)                             # right curve to the point
$shield.AddBezier(128, 222, 96, 204, 62, 172, 62, 128)                                # left curve back up
$shield.CloseFigure()
# Ground ring seen at an angle (thicker towards the viewer), as on the stock medic-zone icon: an area order.
$g.FillEllipse([Drawing.Brushes]::White, 20, 90, 216, 124)
$g.FillEllipse([Drawing.Brushes]::Black, 36, 98, 184, 98)
if ($Name -eq 'recon_area') {
    # Recon: an eye above the ground ring (an area watched), in place of the shield.
    $eye = New-Object Drawing.Drawing2D.GraphicsPath
    $eye.AddBezier(40, 96, 84, 34, 172, 34, 216, 96); $eye.AddBezier(216, 96, 172, 158, 84, 158, 40, 96); $eye.CloseFigure()
    $rim = New-Object Drawing.Pen([Drawing.Color]::Black, 24); $rim.LineJoin = 'Round'
    $g.DrawPath($rim, $eye); $g.FillPath([Drawing.Brushes]::White, $eye)
    $g.FillEllipse([Drawing.Brushes]::Black, 96, 64, 64, 64)
    $g.FillEllipse([Drawing.Brushes]::White, 116, 84, 24, 24)
} else {
# The shield stands above the ground mark, reduced, with a dark gap where the two meet.
$g.TranslateTransform(128, 40); $g.ScaleTransform(0.68, 0.68); $g.TranslateTransform(-128, -40)
$gap = New-Object Drawing.Pen([Drawing.Color]::Black, 22); $gap.LineJoin = 'Round'
$g.DrawPath($gap, $shield)
$g.FillPath([Drawing.Brushes]::White, $shield)
$cut = New-Object Drawing.Pen([Drawing.Color]::Black, 22); $cut.LineJoin = 'Miter'    # chevrons cut out of the shield
foreach ($y in 108, 156) { $g.DrawLines($cut, [Drawing.Point[]]@((New-Object Drawing.Point(92, ($y + 20))), (New-Object Drawing.Point(128, ($y - 16))), (New-Object Drawing.Point(164, ($y + 20))))) }
}
$g.Dispose()
$small = New-Object Drawing.Bitmap(64, 64)
$g = [Drawing.Graphics]::FromImage($small); $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'
$g.DrawImage($big, 0, 0, 64, 64); $g.Dispose(); $big.Dispose()
$mask = New-Object 'single[]' 4096
for ($y = 0; $y -lt 64; $y++) { for ($x = 0; $x -lt 64; $x++) { $mask[$y * 64 + $x] = $small.GetPixel($x, $y).R / 255.0 } }
$small.Dispose()

# ---- 2. plates and colours from the stock icons, 3. compose
foreach ($s in 0..3) {
    if (-not $Icons.ContainsKey($ColourFrom) -or -not $Icons[$ColourFrom][$s] -or -not [GohIcon]::Plain($Icons[$ColourFrom][$s])) {
        throw "stock icon '${ColourFrom}_0$s' is missing or is not a plain 64x64 32-bit TGA; pick another icon for `$ColourFrom"
    }
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$made = @()
for ($s = 0; $s -lt 4; $s++) {
    $set = New-Object 'System.Collections.Generic.List[byte[]]'
    foreach ($k in $Icons.Keys) { $t = $Icons[$k][$s]; if ($t -and [GohIcon]::Plain($t)) { $set.Add($t) } }
    if ($set.Count -lt 15) { throw "only $($set.Count) usable stock icons for state $s; cannot recover the button plate" }
    $plate = [GohIcon]::Median($set)
    $colour = [GohIcon]::GlyphColour($Icons[$ColourFrom][$s], $plate)
    $tga = [GohIcon]::Compose($plate, $colour, $mask, 1941 + $s)
    $path = Join-Path $OutDir ("{0}_0{1}.tga" -f $Name, $s)
    [IO.File]::WriteAllBytes($path, $tga); $made += , $tga
}

if ($PreviewPng) {   # states side by side at 4x on a neutral ground, for a human to look at
    $sheet = New-Object Drawing.Bitmap(1064, 276); $g = [Drawing.Graphics]::FromImage($sheet)
    $g.Clear([Drawing.Color]::FromArgb(60, 60, 60)); $g.InterpolationMode = 'NearestNeighbor'; $g.PixelOffsetMode = 'Half'
    for ($s = 0; $s -lt 4; $s++) {
        $bmp = New-Object Drawing.Bitmap(64, 64)
        for ($y = 0; $y -lt 64; $y++) { for ($x = 0; $x -lt 64; $x++) { $i = [GohIcon]::Head + ((63 - $y) * 64 + $x) * 4; $t = $made[$s]; $bmp.SetPixel($x, $y, [Drawing.Color]::FromArgb($t[$i + 3], $t[$i + 2], $t[$i + 1], $t[$i])) } }
        $g.DrawImage($bmp, 10 + $s * 264, 10, 256, 256); $bmp.Dispose()
    }
    $g.Dispose(); $sheet.Save($PreviewPng); $sheet.Dispose()
}
"icon '$Name': 4 states from $($set.Count) stock icons"

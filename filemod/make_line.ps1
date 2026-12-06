<#
.SYNOPSIS
  Writes the line marker's own mesh and texture: a flat white line with a short cross-tick at each end,
  the same shape as the Defend line button's glyph.
.DESCRIPTION
  defend_line.ply  a flat, two-sided rectangle lying on the ground: X 0..Length (along the drag),
                   Y -HalfWidth..HalfWidth, facing up. Material name "defend_line.mtl".
                   Layout of the game's mesh format (read from its smallest stock meshes): "EPLY", "BNDS"
                   min max, "MESH" 0x112 first-face face-count 0x404 name, "VERT" count stride 32 flags 7
                   then position normal uv per vertex, "INDX" count then 16-bit indices.
  defend_line.dds  512 x 64, uncompressed 32-bit with alpha. U runs along the line.
.PARAMETER Length
  Length in game units of the line at marker scale 1: the action scales the marker by one for every
  10 m of drag (ScaleFromSize 10), and 1 m is 20 units.
#>
param(
    [Parameter(Mandatory)][string]$OutDir,
    [single]$Length = 200,
    [single]$HalfWidth = 14
)
$ErrorActionPreference = 'Stop'
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
$ascii = [Text.Encoding]::ASCII

# ---- mesh
$ms = New-Object IO.MemoryStream
$w = New-Object IO.BinaryWriter($ms)
function Put-Floats { foreach ($f in $args) { $w.Write([single]$f) } }
$material = 'defend_line.mtl'
$w.Write($ascii.GetBytes('EPLYBNDS'))
Put-Floats 0 (-$HalfWidth) 0 $Length $HalfWidth 0
$w.Write($ascii.GetBytes('MESH'))
$w.Write([uint32]0x112); $w.Write([uint32]0); $w.Write([uint32]4); $w.Write([uint32]0x404)
$w.Write([byte]$material.Length); $w.Write($ascii.GetBytes($material))
$w.Write($ascii.GetBytes('VERT')); $w.Write([uint32]4); $w.Write([uint16]32); $w.Write([uint16]7)
#          position                 normal   uv
Put-Floats 0       (-$HalfWidth) 0  0 0 1    0 1
Put-Floats $Length (-$HalfWidth) 0  0 0 1    1 1
Put-Floats $Length $HalfWidth    0  0 0 1    1 0
Put-Floats 0       $HalfWidth    0  0 0 1    0 0
$w.Write($ascii.GetBytes('INDX')); $w.Write([uint32]12)
foreach ($i in 2, 1, 0, 0, 3, 2, 0, 1, 2, 2, 3, 0) { $w.Write([uint16]$i) }   # both windings: visible from either side
$w.Flush()
[IO.File]::WriteAllBytes((Join-Path $OutDir 'defend_line.ply'), $ms.ToArray())

# ---- texture
$tw = 512; $th = 64
$ms = New-Object IO.MemoryStream
$w = New-Object IO.BinaryWriter($ms)
$w.Write($ascii.GetBytes('DDS '))
foreach ($v in 124, 0x100F, $th, $tw, ($tw * 4), 0, 0) { $w.Write([uint32]$v) }
1..11 | ForEach-Object { $w.Write([uint32]0) }
foreach ($v in 32, 0x41, 0, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000L) { $w.Write([uint32]$v) }
foreach ($v in 0x1000, 0, 0, 0, 0) { $w.Write([uint32]$v) }
# Coverage of a band of half-thickness $half around $centre, with a one-pixel soft edge.
function Get-Cover([double]$pos, [double]$centre, [double]$half) { [Math]::Max(0.0, [Math]::Min(1.0, $half + 0.5 - [Math]::Abs($pos - $centre))) }
$barX = New-Object 'double[]' $tw; $endX = New-Object 'double[]' $tw   # the columns' share, same for every row
for ($x = 0; $x -lt $tw; $x++) {
    $barX[$x] = Get-Cover $x 255.5 254.5
    $endX[$x] = [Math]::Max((Get-Cover $x 5 4.5), (Get-Cover $x 506 4.5))
}
$pixels = New-Object 'byte[]' ($tw * $th * 4)
$i = 0
for ($y = 0; $y -lt $th; $y++) {
    $bar  = Get-Cover $y 31.5 4.5
    $tick = Get-Cover $y 31.5 29
    for ($x = 0; $x -lt $tw; $x++) {
        $pixels[$i] = 228; $pixels[$i + 1] = 240; $pixels[$i + 2] = 244   # B G R
        $pixels[$i + 3] = [int](235 * [Math]::Max($bar * $barX[$x], $tick * $endX[$x]))
        $i += 4
    }
}
$w.Write($pixels)
$w.Flush()
[IO.File]::WriteAllBytes((Join-Path $OutDir 'defend_line.dds'), $ms.ToArray())

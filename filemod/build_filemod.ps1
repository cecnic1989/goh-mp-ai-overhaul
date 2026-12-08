<#
.SYNOPSIS
  Builds the optional companion file mod "goh_ai_defend_ui": the Fortify position button.
.DESCRIPTION
  The DLL cannot add a button to the game's command panel; that takes game resource files. This script
  generates a small, separate file mod from the installed game's own files plus the sources in filemod/src,
  so nothing game-owned is committed and a game patch is absorbed by re-running it.

  The DLL itself still ships no resource edits (see AGENTS.md). This mod is opt-in, single-player only: in
  multiplayer every player would need it.

  Output (a complete mod folder):
    mod.info
    localizations/default/interface/text/goh_ai_defend.pot   button texts, from src
    resource/
      interface/action/defend_position.set       the action, from src (a plain button: nothing is placed)
      set/panel_control/right_special.set        vanilla + the button in a slot that infantry leave empty
      interface/scene/panel_control/defend_position_NN.tga   our icon, drawn by make_icon.ps1
#>
param(
    [Parameter(Mandatory = $true)][string]$Out,
    # The game's install folder. Default: GOH_GAME_DIR, else the Steam library next to the Steam client.
    [string]$GameDir = $env:GOH_GAME_DIR
)
$ErrorActionPreference = 'Stop'
if (-not $GameDir) {
    $steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
    if ($steam) { $GameDir = Join-Path $steam 'steamapps\common\Call to Arms - Gates of Hell' }
}
if (-not $GameDir -or -not (Test-Path (Join-Path $GameDir 'resource\gamelogic.pak'))) {
    throw "Game not found at '$GameDir'. Pass -GameDir or set GOH_GAME_DIR to the game's install folder."
}
# .NET file calls resolve relative paths against the process folder, not the PowerShell location.
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)

$src   = Join-Path $PSScriptRoot 'src'
$game   = Join-Path $GameDir 'resource'
$res    = Join-Path $Out 'resource'
$latin1 = [Text.Encoding]::GetEncoding(28591)
$marker = '; [GOH-AI]'

# $res is deleted and rebuilt, so make sure -Out is not the game folder or another folder holding paks.
if ((Test-Path $res) -and (Get-ChildItem $res -Recurse -File -Filter *.pak | Select-Object -First 1)) {
    throw "Refusing to rebuild '$res': it contains .pak files, so -Out does not look like this mod's own folder."
}
if (Test-Path $res) { Remove-Item $res -Recurse -Force }
New-Item -ItemType Directory -Force $res | Out-Null

Add-Type -AssemblyName System.IO.Compression.FileSystem
function Read-EntryBytes($e) {
    $ms = New-Object IO.MemoryStream
    $s = $e.Open(); try { $s.CopyTo($ms) } finally { $s.Dispose() }
    return , $ms.ToArray()
}
function Read-PakBytes([string]$pak, [string]$entry) {
    $zip = [IO.Compression.ZipFile]::OpenRead((Join-Path $game $pak))
    try {
        $e = $zip.GetEntry($entry)
        if (-not $e) { throw "Entry $entry not found in $pak" }
        return , (Read-EntryBytes $e)
    } finally { $zip.Dispose() }
}
function Write-Out([string]$rel, [byte[]]$bytes) {
    $p = Join-Path $res $rel
    New-Item -ItemType Directory -Force (Split-Path -Parent $p) | Out-Null
    [IO.File]::WriteAllBytes($p, $bytes)
}
# Inserts $insert as new lines after the line holding $anchor, or before it with -Before.
function Add-AtLine([string]$text, [string]$anchor, [string]$insert, [string]$what, [switch]$Before) {
    $i = $text.IndexOf($anchor)
    if ($i -lt 0) { throw "Anchor not found for ${what}: the vanilla file changed. Anchor: $anchor" }
    if ($Before) { $at = $text.LastIndexOf("`n", $i) + 1 }
    else {
        $eol = $text.IndexOf("`n", $i)
        if ($eol -lt 0) { $text += "`r`n"; $eol = $text.Length - 1 }
        $at = $eol + 1
    }
    return $text.Substring(0, $at) + $insert + $text.Substring($at)
}
function Get-Crlf([string]$path) { ($latin1.GetString([IO.File]::ReadAllBytes($path))) -replace "`r?`n", "`r`n" }
function Assert-Balanced([string]$name, [string]$text) {
    $clean = [regex]::Replace($text, ';[^\r\n]*', '')
    $open = ([regex]::Matches($clean, '\{')).Count; $close = ([regex]::Matches($clean, '\}')).Count
    $po = ([regex]::Matches($clean, '\(')).Count; $pc = ([regex]::Matches($clean, '\)')).Count
    if ($open -ne $close -or $po -ne $pc) { throw "$name is unbalanced: braces $open/$close, parentheses $po/$pc" }
}

# The button. Name = action (the name of its file in src), button and icon name.
# Slot: a slot of the "special" panel that is empty for infantry (column 2, row 2 holds nothing).
# Anchor: the vanilla line the button is inserted next to.
$buttons = @(
    @{ Name = 'defend_position'; Slot = '2 2'; Note = 'Fortify position'; Anchor = '; // empty {position 2 2}'; Before = $false }
    # Column 1, row 1 holds only "leave the vehicle" (condition "vehicle single"): free for infantry.
    @{ Name = 'recon_area'; Slot = '1 1'; Note = 'Recon area'; Anchor = '{gc_cp_leave_unit'; Before = $true }
)

# mod.info
$info = "{mod`r`n`t{name `"AI Overhaul: Fortify button`"}`r`n`t{desc `"Adds the Fortify position button used by the AI Overhaul DLL. Single-player only.`"}`r`n`t{minGameVersion `"any`"}`r`n`t{maxGameVersion `"any`"}`r`n}`r`n"
[IO.File]::WriteAllBytes((Join-Path $Out 'mod.info'), $latin1.GetBytes($info))

# 1. The action: a file of its own, named after the action. No vanilla file is replaced for it.
foreach ($b in $buttons) {
    $text = Get-Crlf (Join-Path $src "$($b.Name).set")
    Assert-Balanced "$($b.Name).set" $text
    Write-Out "interface\action\$($b.Name).set" $latin1.GetBytes($text)
}

# 2. The button in the "special" panel
$panel = $latin1.GetString((Read-PakBytes 'gamelogic.pak' 'set/panel_control/right_special.set'))
foreach ($b in $buttons) {
    $block = "`t{$($b.Name)`t$marker $($b.Note)`r`n`t`t{position $($b.Slot)}`r`n`t`t{condition `"human disabled`"}`r`n`t}`r`n"
    $panel = Add-AtLine $panel $b.Anchor $block "the panel slot $($b.Slot)" -Before:$b.Before
}
Assert-Balanced 'right_special.set' $panel
Write-Out 'set\panel_control\right_special.set' $latin1.GetBytes($panel)

# 3. Button texts (tooltip, key-binding name). The game's texts are gettext files under localizations/.
$potDir = Join-Path $Out 'localizations\default\interface\text'
New-Item -ItemType Directory -Force $potDir | Out-Null
[IO.File]::WriteAllText((Join-Path $potDir 'goh_ai_defend.pot'), ([IO.File]::ReadAllText((Join-Path $src 'goh_ai_defend.pot'), [Text.Encoding]::UTF8) -replace "`r?`n", "`n"), (New-Object Text.UTF8Encoding($false)))

# 4. Our own icons, drawn by make_icon.ps1 on the button plate recovered from the stock panel icons.
#    Set GOH_ICON_PREVIEW to a .png path to also get enlarged pictures of the four states
$preview = $env:GOH_ICON_PREVIEW
if ($preview) { $preview = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($preview) }
$stock = @{}
$zip = [IO.Compression.ZipFile]::OpenRead((Join-Path $game 'interface\scene.pak'))
try {
    foreach ($e in $zip.Entries) {
        if ($e.FullName -match '^scene/panel_control/([^/]+)_0([0-3])\.tga$') {
            $name = $Matches[1]; $state = [int]$Matches[2]
            if (-not $stock.ContainsKey($name)) { $stock[$name] = New-Object 'byte[][]' 4 }
            $stock[$name][$state] = Read-EntryBytes $e
        }
    }
} finally { $zip.Dispose() }
foreach ($b in $buttons) {
    $sheet = $null
    if ($preview) {
        $sheet = [IO.Path]::GetFileName($preview)
        $sheet = Join-Path (Split-Path -Parent $preview) $sheet
    }
    & (Join-Path $PSScriptRoot 'make_icon.ps1') -Icons $stock -Name $b.Name -OutDir (Join-Path $res 'interface\scene\panel_control') -PreviewPng $sheet | Out-Null
}

$count = @(Get-ChildItem $res -Recurse -File).Count
Write-Host "File mod built: $count files in $Out"

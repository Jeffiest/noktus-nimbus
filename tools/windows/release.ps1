#requires -Version 7.0
# Brings a Windows release folder up to date with a build: release.ps1 -Build <dir> -Folder <dir> [-Version <tag>]. The folder can be copied to
# another PC as it is. The version is the one a release is tagged with: with one, the folder gets the list of the release's files
# (release.json) that the launcher's updates go by; without one it has none, and the launcher never updates it.
# The data and save folders a player's runs leave in it are kept, and no game data comes from here, so a fresh folder holds nothing from a disc.
param(
    [Parameter(Mandatory)][string]$Build,
    [Parameter(Mandatory)][string]$Folder,
    [string]$Version = ''
)
$ErrorActionPreference = 'Stop'

# Named one by one, so that a build missing any of them fails here and not on the other PC.
$libraries = @('libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll', 'SDL3.dll')
$needed = @('darkcloud.exe', 'noktus-launcher.exe', 'CREDITS.md', 'lang', 'glyphs', 'assets/datapacks', 'assets/gameplay') + $libraries
$missing = @($needed | Where-Object { -not (Test-Path -LiteralPath (Join-Path $Build $_)) })
if ($missing.Count -gt 0) {
    throw "release: the build has no $($missing -join ', ')"
}

New-Item -ItemType Directory -Force $Folder | Out-Null
# The executables first: a game left running from this folder locks them, and the build should stop before anything has changed.
foreach ($name in 'darkcloud.exe', 'noktus-launcher.exe') {
    Copy-Item -LiteralPath (Join-Path $Build $name) -Destination $Folder -Force
}
# By name: a build folder made before the launcher's setup still holds FFmpeg's libraries, which dcdata needed.
foreach ($name in $libraries) {
    Copy-Item -LiteralPath (Join-Path $Build $name) -Destination $Folder -Force
}
# The Vulkan loader, when the build has one (acquire -VulkanLoader): a GPU driver installs its own, but a PC without one still starts.
$loader = Join-Path $Build 'vulkan-1.dll'
if (Test-Path -LiteralPath $loader) {
    Copy-Item -LiteralPath $loader -Destination $Folder -Force
}
# Folders made by older builds hold dcdata.exe and those libraries, which nothing uses now.
Remove-Item -LiteralPath (Join-Path $Folder 'dcdata.exe') -ErrorAction SilentlyContinue
Get-ChildItem -LiteralPath $Folder -Filter '*.dll' -File | Where-Object Name -Match '^(avcodec|avformat|avutil|swresample|swscale)-' |
    Remove-Item -Force
Copy-Item -LiteralPath (Join-Path $Build 'CREDITS.md') -Destination $Folder -Force
foreach ($name in 'lang', 'glyphs', 'assets') {
    $old = Join-Path $Folder $name
    if (Test-Path -LiteralPath $old) {
        Remove-Item -LiteralPath $old -Recurse -Force
    }
    Copy-Item -LiteralPath (Join-Path $Build $name) -Destination $Folder -Recurse
}
# Older build trees hold the gameplay seed dcdata read.
Remove-Item -LiteralPath (Join-Path $Folder 'assets/data.zip') -ErrorAction SilentlyContinue
# An empty data folder is where the launcher, started on its own, sets the data up, and where Play.bat points the game.
if (-not (Test-Path -LiteralPath (Join-Path $Folder 'data')) -and -not (Test-Path -LiteralPath (Join-Path $Folder 'data.zip'))) {
    New-Item -ItemType Directory (Join-Path $Folder 'data') | Out-Null
}

function Write-Launcher([string]$Name, [string[]]$Settings) {
    $lines = @('@echo off', 'pushd "%~dp0"') + $Settings + @('darkcloud.exe --data data --save save > chronicle.log 2>&1')
    Set-Content -LiteralPath (Join-Path $Folder $Name) -Value $lines -Encoding ascii
}
Write-Launcher 'Play.bat' @()
Remove-Item -LiteralPath (Join-Path $Folder 'Play HDR.bat') -ErrorAction SilentlyContinue # HDR is in Options now
# Last, once the folder is whole: the list of the release's own files, the only ones the launcher's updates will ever replace or remove. It
# names what came from the build, never what a player's runs left in the folder (the log, the game's icon and shortcut, the data, the
# saves). The pipe makes PowerShell wait for the launcher, a windowed program, and keep its status.
if ($Version) {
    $tops = @('darkcloud.exe', 'noktus-launcher.exe', 'CREDITS.md', 'lang', 'glyphs', 'assets', 'Play.bat') + $libraries
    if (Test-Path -LiteralPath (Join-Path $Folder 'vulkan-1.dll')) {
        $tops += 'vulkan-1.dll'
    }
    & (Join-Path $Folder 'noktus-launcher.exe') --write-release-manifest $Folder $Version @tops | Out-Host
    if ($LASTEXITCODE -ne 0) {
        throw "release: the launcher couldn't list the release's files ($LASTEXITCODE)"
    }
} else {
    Remove-Item -LiteralPath (Join-Path $Folder 'release.json') -ErrorAction SilentlyContinue
}
Write-Host "kazarov: release folder $Folder"

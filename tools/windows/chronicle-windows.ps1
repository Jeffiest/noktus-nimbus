# Installs what the Windows build needs and builds the checkout this script sits in.
#
#   powershell -ExecutionPolicy Bypass -File .\tools\windows\chronicle-windows.ps1
#   powershell -ExecutionPolicy Bypass -File .\tools\windows\chronicle-windows.ps1 -Clean
#
# Only the base tools come from winget. The repository's own acquire.ps1 fetches the compiler, SDL3, Vulkan headers, glslang,
# Rust and FFmpeg on the first build, at pinned versions with checked hashes, into <checkout>\.kazarov.
# Written for Windows PowerShell 5.1 as well as 7, since 7 may be one of the things missing.

param(
    [string]$Checkout = '',
    [string]$Config = 'windows-x64-release',
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

function Update-SessionPath {
    $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
}

# The output of a tool, or nothing if it isn't there. Python's Store stub is found on PATH but prints no version.
function Get-ToolOutput([string]$Tool, [string[]]$Arguments) {
    $found = Get-Command $Tool -ErrorAction SilentlyContinue
    if (-not $found) {
        return $null
    }
    $ErrorActionPreference = 'Continue'
    $output = & $found.Source @Arguments 2>$null | Out-String
    if ($LASTEXITCODE -ne 0) {
        return $null
    }
    return $output
}

function Test-Git { return [bool](Get-ToolOutput 'git' @('--version')) }
function Test-PowerShell7 { return [bool](Get-ToolOutput 'pwsh' @('-NoProfile', '-Command', '$PSVersionTable.PSVersion.Major')) }
function Test-Python {
    foreach ($tool in @('python', 'py')) {
        if ((Get-ToolOutput $tool @('--version')) -match 'Python 3') {
            return $true
        }
    }
    return $false
}
function Test-SevenZip {
    return [bool](Get-Command '7z' -ErrorAction SilentlyContinue) -or (Test-Path "$env:ProgramFiles\7-Zip\7z.exe")
}
function Test-CMake {
    $tool = 'cmake'
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue) -and (Test-Path "$env:ProgramFiles\CMake\bin\cmake.exe")) {
        $tool = "$env:ProgramFiles\CMake\bin\cmake.exe"
    }
    $output = Get-ToolOutput $tool @('--version')
    if ($output -match 'cmake version (\d+)\.(\d+)') {
        return ([int]$Matches[1] -gt 3) -or ([int]$Matches[1] -eq 3 -and [int]$Matches[2] -ge 28)
    }
    return $false
}

function Install-IfMissing([string]$Name, [string]$Id, [scriptblock]$Test) {
    if (& $Test) {
        Write-Host "ok       $Name"
        return
    }
    Write-Host "getting  $Name ($Id)"
    $ErrorActionPreference = 'Continue'
    & winget install --id $Id --exact --silent --accept-source-agreements --accept-package-agreements
    if (-not (& $Test)) {
        # Already installed but too old comes back as nothing to install.
        & winget upgrade --id $Id --exact --silent --accept-source-agreements --accept-package-agreements
    }
    $ErrorActionPreference = 'Stop'
    Update-SessionPath
    if (-not (& $Test)) {
        throw "$Name still isn't usable after winget. Open a new terminal and run this again; if it persists, install $Id by hand."
    }
}

if (-not (Get-Command 'winget' -ErrorAction SilentlyContinue)) {
    throw "winget isn't available. Install 'App Installer' from the Microsoft Store, then run this again."
}

Install-IfMissing 'Git' 'Git.Git' ${function:Test-Git}
Install-IfMissing 'PowerShell 7' 'Microsoft.PowerShell' ${function:Test-PowerShell7}
Install-IfMissing 'Python 3' 'Python.Python.3.13' ${function:Test-Python}
Install-IfMissing '7-Zip' '7zip.7zip' ${function:Test-SevenZip}
Install-IfMissing 'CMake 3.28 or later' 'Kitware.CMake' ${function:Test-CMake}

if (-not (Test-Path "$env:SystemRoot\System32\vulkan-1.dll")) {
    Write-Warning 'No Vulkan loader in System32. It comes with your GPU driver, so the build will fail until that is installed.'
}

# Native tools write progress to stderr, which must not count as a failure here.
$ErrorActionPreference = 'Continue'

if (-not $Checkout) {
    $Checkout = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
}

& git -C $Checkout submodule update --init --recursive tools/kazarov
if ($LASTEXITCODE -ne 0) {
    throw 'Fetching tools/kazarov failed.'
}

$log = Join-Path $Checkout 'build-windows.log'
if ($Clean) {
    $env:CLEAN = '1'
}
Write-Host "building ${Config}: the first build also downloads the toolchain, so it takes a while. Log: $log"
# Redirected inside cmd, so PowerShell only ever sees one plain stream. Run from the checkout, with no quotes inside: cmd takes
# quotes apart differently once a command has a redirect in it.
Push-Location $Checkout
& cmd /c "build.bat $Config 2>&1" | Tee-Object -FilePath $log
$status = $LASTEXITCODE
Pop-Location

if ($status -ne 0) {
    Write-Host ''
    Write-Host "The build failed with status $status. Send $log, or its last 60 lines:"
    Write-Host "  Get-Content '$log' -Tail 60"
    exit $status
}

Write-Host ''
Write-Host "Built. Copy release\$Config from '$Checkout' wherever it's wanted, and start Play.bat in it. HDR is on the Display page of Options, with HDR on in Windows."
Write-Host 'The first start asks for your disc.'

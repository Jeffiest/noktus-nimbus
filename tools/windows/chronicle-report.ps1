# Runs the tests that say why the game isn't showing on this machine, and writes one report to paste back.
#
#   powershell -ExecutionPolicy Bypass -File .\tools\windows\chronicle-report.ps1
#   powershell -ExecutionPolicy Bypass -File .\tools\windows\chronicle-report.ps1 -Checkout D:\src\noktus-nimbus
#
# Each test opens the game on the title screen for a few seconds. Watch the window, then answer one question. The report holds text only: the
# picture Noktus draws stays on this machine, and only how bright it is goes in.

param(
    [string]$Checkout = '',
    [string]$Config = 'windows-x64-release',
    [int]$Frames = 400,
    [int]$Seconds = 120
)

$ErrorActionPreference = 'Continue'

if (-not $Checkout) {
    $Checkout = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
}
if (-not (Test-Path "$Checkout\run.bat")) {
    Write-Host "No checkout at $Checkout. Pass -Checkout, or run chronicle-windows.ps1 first."
    exit 1
}

$Checkout = (Resolve-Path $Checkout).Path
# Under port\run, which git ignores: the picture is made from the disc.
$folder = Join-Path $Checkout 'port\run'
New-Item -ItemType Directory -Force -Path $folder | Out-Null
$report = Join-Path $folder 'windows-report.txt'
$picture = Join-Path $folder 'windows-report-noktus.png'
$lines = New-Object System.Collections.Generic.List[string]

function Add-Line([string]$Text) {
    $lines.Add($Text)
    Set-Content -Path $report -Value $lines -Encoding UTF8
}

# How bright a picture is, from a grid of samples, so that it needn't leave this machine.
function Get-PictureSummary([string]$Path) {
    if (-not (Test-Path $Path)) {
        return 'no picture was written'
    }
    try {
        Add-Type -AssemblyName System.Drawing
        $image = [System.Drawing.Bitmap]::FromFile($Path)
        $samples = 0
        $lit = 0
        $sum = 0.0
        for ($y = 0; $y -lt 48; $y++) {
            for ($x = 0; $x -lt 48; $x++) {
                $pixel = $image.GetPixel([int](($x + 0.5) * $image.Width / 48), [int](($y + 0.5) * $image.Height / 48))
                $level = ($pixel.R + $pixel.G + $pixel.B) / 3.0
                $sum += $level
                $samples++
                if ($level -gt 8) {
                    $lit++
                }
            }
        }
        $size = "$($image.Width)x$($image.Height)"
        $image.Dispose()
        return ('{0}, mean level {1:N1} of 255, {2:N0}% of samples not black' -f $size, ($sum / $samples), (100.0 * $lit / $samples))
    } catch {
        return "couldn't read it: $_"
    }
}

function Clear-Settings {
    foreach ($name in 'DC_NOKTUS_MIRROR', 'DC_NOKTUS_TARGET_TIMES', 'DC_NOKTUS_PAINT_WINDOW', 'DC_NOKTUS_HDR', 'DC_NOKTUS_HDR_FORCE') {
        Remove-Item "Env:$name" -ErrorAction SilentlyContinue
    }
}

function Invoke-Test([string]$Name, [string]$Why, [hashtable]$Settings, [string]$Question) {
    Clear-Settings
    $env:DC_NOKTUS_HDR = 'off' # HDR saved in Options mustn't change tests 1 to 3
    foreach ($key in $Settings.Keys) {
        Set-Item "Env:$key" $Settings[$key]
    }
    Write-Host ''
    Write-Host "=== $Name ==="
    Write-Host $Why
    Read-Host 'Press Enter to start it, and watch the window' | Out-Null
    $log = Join-Path $folder 'windows-report-test.log'
    Remove-Item $log -ErrorAction SilentlyContinue
    # Through cmd, with no quotes inside, and from the checkout: the log is redirected there, so PowerShell sees no stream it could take for an error.
    Push-Location $Checkout
    $process = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c', "run.bat $Config --jump title --frames $Frames > port\run\windows-report-test.log 2>&1" -PassThru -WindowStyle Hidden
    $null = $process.Handle # asked for now, so that the exit code can be read afterwards
    Pop-Location
    $finished = $process.WaitForExit($Seconds * 1000)
    if (-not $finished) {
        & taskkill /PID $process.Id /T /F 2>$null | Out-Null
    }
    $answer = Read-Host $Question
    Add-Line ''
    Add-Line "=== $Name ==="
    Add-Line ("settings: " + (($Settings.Keys | ForEach-Object { "$_=$($Settings[$_])" }) -join ' '))
    Add-Line "finished by itself: $finished, exit code: $($process.ExitCode)"
    Add-Line "seen: $answer"
    if (Test-Path $log) {
        $text = Get-Content $log
        $useful = $text | Where-Object { $_ -match 'Vulkan|noktus|error|Error|fail|Fail|exception|mismatch|SDL' }
        foreach ($line in ($useful | Select-Object -Last 30)) {
            Add-Line $line
        }
        Add-Line '--- last lines ---'
        foreach ($line in ($text | Select-Object -Last 12)) {
            Add-Line $line
        }
    } else {
        Add-Line 'no log was written'
    }
}

Add-Line "Chronicle Windows report, $(Get-Date -Format 'yyyy-MM-dd HH:mm')"
Add-Line "Chronicle: $(& git -C $Checkout log -1 --format='%h %s')"
Add-Line "Windows: $((Get-CimInstance Win32_OperatingSystem).Caption) $((Get-CimInstance Win32_OperatingSystem).Version)"
foreach ($gpu in Get-CimInstance Win32_VideoController) {
    Add-Line "GPU: $($gpu.Name), driver $($gpu.DriverVersion), $($gpu.CurrentHorizontalResolution)x$($gpu.CurrentVerticalResolution) at $($gpu.CurrentRefreshRate) Hz"
}
$vulkaninfo = Get-Command 'vulkaninfo' -ErrorAction SilentlyContinue
if ($vulkaninfo) {
    foreach ($line in (& $vulkaninfo.Source --summary 2>$null | Where-Object { $_ -match 'deviceName|driverInfo|deviceType|apiVersion' })) {
        Add-Line $line.Trim()
    }
}

# run.bat builds what's out of date and extracts the disc first, which mustn't count against a test's time.
Clear-Settings
Write-Host 'Getting ready: this builds and unpacks anything that needs it, and may take a while the first time.'
Push-Location $Checkout
& cmd /c "run.bat $Config --jump title --frames 30 > port\run\windows-report-test.log 2>&1"
Add-Line "getting ready: exit code $LASTEXITCODE"
Pop-Location

Remove-Item $picture -ErrorAction SilentlyContinue
Invoke-Test '1. The game' 'Does it show on this machine? It also saves what Noktus drew.' @{ DC_NOKTUS_MIRROR = $picture } 'Did you see the title screen? (yes / black / other)'
Add-Line "what Noktus drew: $(Get-PictureSummary $picture)"

Invoke-Test '2. Painting the window' 'The window should go solid magenta. That says whether anything Noktus sends reaches the screen.' @{ DC_NOKTUS_PAINT_WINDOW = '1' } 'What colour was the window? (magenta / black / other)'

Invoke-Test '3. Without target times' 'The same as 1, on the older pacing.' @{ DC_NOKTUS_TARGET_TIMES = '0' } 'Did you see the title screen? (yes / black / other)'

Invoke-Test '4. HDR10' 'Turn on HDR in Windows display settings first, and leave Paper White and Peak Brightness on Auto in Options. The picture should look the same as in test 1, with black as black.' @{ DC_NOKTUS_HDR = 'hdr10' } 'Against test 1, how did it look? (same / too bright / too dark / washed out / other)'

Invoke-Test '5. scRGB' 'HDR on in Windows again. This should look the same as test 4.' @{ DC_NOKTUS_HDR = 'scrgb' } 'Against test 4, how did it look? (same / too bright / too dark / washed out / other)'

Clear-Settings
Write-Host ''
Write-Host "Done. Paste back what's in $report"
Write-Host "  Get-Content '$report' | Set-Clipboard"

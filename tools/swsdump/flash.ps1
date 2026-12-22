# Puts RetroWatch back on a KW18 over SWS, through an M5StickS3: downloads the
# newest tools, flashes the StickS3 if it needs it, then runs swsflash.py,
# which saves the watch's flash, asks once, and writes.
#
# Nothing already present is installed again: pyserial and esptool only if
# missing (esptool only when the StickS3 needs flashing), the StickS3 only if
# it doesn't run the right firmware. The RetroWatch image is always the
# newest one in the repository's catalog.
#
# Run from PowerShell (this always gets the newest version):
#   irm https://raw.githubusercontent.com/pegacha/kw18-retrowatch/main/tools/swsdump/flash.ps1 | iex
#
# A saved copy updates itself too: run as a file, it fetches the newest
# version first and runs that instead if it changed.
#
# Before running: wire the StickS3 to the watch (G1 to SWS, GND to GND), plug
# the StickS3 into this PC. Needs Python 3 on the PATH. The watch's original
# flash comes from the repository (firmware/stock), without its Bluetooth address:
# swsflash.py keeps the one on the watch.

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"  # makes Invoke-WebRequest much faster
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$repositoryUrl = "https://raw.githubusercontent.com/pegacha/kw18-retrowatch/main"
$sourceUrl = "$repositoryUrl/tools/swsdump"
$workFolder = Join-Path $HOME "kw18-flash"
$espressifUsbId = "VID_303A"
$originalSha256 = "1F1EA55AAB628477E535CEAE109563C18BFE2D733F6F52129CDCCF70CBFA4F19"
$flashSize = 524288
# The query string skips GitHub's few-minute cache, so a fix pushed just now is picked up.
$cacheBuster = [DateTime]::UtcNow.Ticks

function Update-Self {
    # Run from a saved file: swap in the newest version if it changed, and run that.
    if (-not $PSCommandPath) {
        return
    }
    $newest = (Invoke-WebRequest "$sourceUrl/flash.ps1?$cacheBuster" -UseBasicParsing).Content
    $current = Get-Content -Raw $PSCommandPath
    if ($newest.Trim() -ne $current.Trim()) {
        Write-Host "A newer version of this script is out: updating it and starting again."
        Set-Content -Path $PSCommandPath -Value $newest -Encoding UTF8
        & powershell -NoProfile -ExecutionPolicy Bypass -File $PSCommandPath
        exit $LASTEXITCODE
    }
}

function Find-Python {
    # "python" may be the Microsoft Store placeholder, which fails when run.
    foreach ($candidate in @("py", "python", "python3")) {
        if ($null -eq (Get-Command $candidate -ErrorAction SilentlyContinue)) {
            continue
        }
        try {
            $version = & $candidate --version 2>&1 | Out-String
            if ($LASTEXITCODE -eq 0 -and $version -like "Python 3*") {
                return $candidate
            }
        } catch {
            # Not a working Python; try the next one.
        }
    }
    throw "Python 3 isn't installed. Get it from https://www.python.org/downloads/ (tick 'Add to PATH'), then run this again."
}

function Find-StickPort {
    $device = Get-CimInstance Win32_PnPEntity |
        Where-Object { $_.PNPDeviceID -like "USB\$espressifUsbId*" -and $_.Name -match "\((COM\d+)\)" } |
        Select-Object -First 1
    if ($null -eq $device) {
        return $null
    }
    $null = $device.Name -match "\((COM\d+)\)"
    return $Matches[1]
}

function Wait-StickPort {
    $port = Find-StickPort
    while ($null -eq $port) {
        Write-Host "No StickS3 found. Plug it in (if it is plugged in, hold its side button 2 s until the green LED blinks)..."
        Start-Sleep -Seconds 3
        $port = Find-StickPort
    }
    return $port
}

function Invoke-Checked {
    param([string]$Python, [string[]]$Arguments, [string]$What)
    & $Python @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$What failed."
    }
}

function Get-Source {
    param([string]$Url, [string]$File)
    Invoke-WebRequest "${Url}?$cacheBuster" -OutFile $File -UseBasicParsing
}

# Installs a Python package only if it isn't there already.
function Install-PythonPackage {
    param([string]$Python, [string]$Package, [string]$Module)
    & $Python -c "import $Module" 2>$null
    if ($LASTEXITCODE -eq 0) {
        Write-Host "$Package is already installed."
        return
    }
    Write-Host "Installing $Package..."
    Invoke-Checked $Python @("-m", "pip", "install", "--quiet", "--user", $Package) "Installing $Package"
}

# Flashes the StickS3. If its current firmware won't let esptool reset it into
# download mode, asks for the button and tries again.
function Install-StickFirmware {
    param([string]$Python)
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        $port = Wait-StickPort
        Write-Host "StickS3 on $port"
        & $Python -m esptool --chip esp32s3 --port $port write-flash 0x0 swsdump_sticks3.merged.bin
        if ($LASTEXITCODE -eq 0) {
            Write-Host ""
            Write-Host "Flashed. Press the StickS3's side button once to restart it: its screen should say Ready." -ForegroundColor Yellow
            Read-Host "Then press Enter"
            Start-Sleep -Seconds 2
            return
        }
        Write-Host ""
        Write-Host "Put the StickS3 in download mode: hold its side button about 2 s, until the green LED blinks." -ForegroundColor Yellow
        Read-Host "Then press Enter to try again"
    }
    throw "Flashing the StickS3 failed three times."
}

Update-Self
$python = Find-Python

Write-Host "`n== Getting the newest files into $workFolder"
New-Item -ItemType Directory -Force $workFolder | Out-Null
Push-Location $workFolder
try {
    foreach ($file in @("swsdump.py", "swsflash.py", "swsdump_sticks3.merged.bin")) {
        Get-Source "$sourceUrl/$file" $file
    }
    Get-Source "$repositoryUrl/firmware/images/catalog.txt" "catalog.txt"
    $imagePath = (Get-Content catalog.txt | Where-Object { $_ -match "^retrowatch " } | Select-Object -First 1).Split(" ")[4]
    $image = Split-Path $imagePath -Leaf
    Get-Source "$repositoryUrl/$imagePath" $image
    Write-Host "RetroWatch image: $image"

    Write-Host "`n== Checking pyserial"
    Install-PythonPackage $python "pyserial" "serial"

    Write-Host "`n== Getting the watch's original flash"
    $original = "kw18-stock-2806.bin"
    if (-not ((Test-Path $original) -and (Get-FileHash $original -Algorithm SHA256).Hash -eq $originalSha256)) {
        Get-Source "$repositoryUrl/firmware/stock/$original" $original
    }
    if ((Get-FileHash $original -Algorithm SHA256).Hash -ne $originalSha256) {
        throw "The downloaded original's SHA-256 doesn't match. Run this again."
    }
    Write-Host "Original flash: $original (SHA-256 checked)"

    Write-Host "`n== Checking the StickS3"
    $port = Wait-StickPort
    & $python swsflash.py $port --check-stick
    if ($LASTEXITCODE -ne 0) {
        Write-Host "`n== Flashing the StickS3"
        Install-PythonPackage $python "esptool" "esptool"
        Install-StickFirmware $python
        $port = Wait-StickPort
        Invoke-Checked $python @("swsflash.py", $port, "--check-stick") "Checking the StickS3 after flashing it"
    }

    Write-Host "`n== Putting $image on the watch (don't touch the watch's button)"
    # A run that stopped saved the flash first; starting from that copy skips the
    # full read. swsflash.py checks it still fits the watch before trusting it.
    $flashArgs = @("swsflash.py", $port, $original, "--image", $image, "--catalog", "catalog.txt")
    $backup = Get-ChildItem -Path . -Filter "kw18-flash-before-sws-*.bin" -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -gt (Get-Date).AddHours(-12) } |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($backup) {
        $flashArgs += @("--resume", $backup.Name)
    }
    & $python @flashArgs
    if ($LASTEXITCODE -ne 0) {
        Write-Host "`n== Probing the SWS line, for diagnosis"
        & $python swsdump.py $port --probe
        throw "It stopped. Send everything from 'Putting $image on the watch' on. Run this again to carry on: it picks up where it stopped."
    }
    Write-Host ""
    Write-Host "Done. The flash before writing is saved in $workFolder (kw18-flash-before-sws-*.bin)." -ForegroundColor Green
} finally {
    Pop-Location
}

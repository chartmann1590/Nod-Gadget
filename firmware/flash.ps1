# Flash the Nod Gadget firmware to the Waveshare ESP32-S3-Touch-AMOLED-1.75C.
# Usage:
#   .\flash.ps1              -> auto-detect the serial port, then flash
#   .\flash.ps1 -Port COM7   -> flash on a specific port
#   .\flash.ps1 -Monitor     -> open the serial monitor after flashing
#
# This is the ONLY step that writes to the device. It is never run
# automatically; the owner runs it (or says go) himself.
param(
    [string]$Port,
    [switch]$Monitor
)

$ErrorActionPreference = 'Stop'
$fwDir = Split-Path -Parent $MyInvocation.MyCommand.Path

# --- Activate ESP-IDF v5.5.7 ---
$exportBat = 'H:\esp\esp-idf\export.bat'
if (-not (Test-Path $exportBat)) { throw "ESP-IDF export.bat not found at $exportBat" }

# --- Pick the port ---
if (-not $Port) {
    $candidates = [System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object
    # Prefer the port whose friendly name mentions USB / JTAG / Espressif.
    $friendly = Get-CimInstance Win32_PnPEntity |
        Where-Object { $_.Name -match 'COM\d+' -and $_.Name -match 'USB|JTAG|Espressif|Serial' } |
        ForEach-Object { if ($_.Name -match '(COM\d+)') { $Matches[1] } }
    $pick = $friendly | Where-Object { $candidates -contains $_ } | Select-Object -First 1
    if (-not $pick) { $pick = $candidates | Select-Object -First 1 }
    if (-not $pick) { throw 'No serial port found. Plug the gadget in with a USB-C data cable and try again.' }
    $Port = $pick
    Write-Host "Auto-detected port: $Port"
}

# --- Flash (bootloader + partition table + app, correct offsets via idf.py) ---
$cmd = "cd /d `"$fwDir`" && call `"$exportBat`" && idf.py -p $Port flash"
if ($Monitor) { $cmd += ' monitor' }
Write-Host "Running: $cmd"
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw "idf.py flash failed with exit code $LASTEXITCODE" }
Write-Host 'Done. First boot should show the Nod pairing screen (see FLASHING.md).'

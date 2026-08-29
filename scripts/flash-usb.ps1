<#
  Прошивка по USB через HID-загрузчик (программатор не нужен).
  Требует, чтобы загрузчик был один раз залит ST-Link'ом:
      scripts\flash-bootloader.ps1

  Использование:
      scripts\flash-usb.ps1            # COM-порт ищется автоматически
      scripts\flash-usb.ps1 -Port COM7
#>
param([string]$Port = "")

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$bin  = Join-Path $root 'build\cmake\Teplitsa_v2.0.bin'
$tool = Join-Path $root 'tools\bootloader\hid_flash\windows\hid-flash.exe'

if (-not (Test-Path $bin))  { Write-Host "Нет $bin - сначала соберите проект." -ForegroundColor Red; exit 1 }
if (-not (Test-Path $tool)) { Write-Host "Нет $tool" -ForegroundColor Red; exit 1 }

# Ищем виртуальный COM-порт нашей платы (VID 0483 / PID 5740).
if (-not $Port) {
    $dev = Get-CimInstance Win32_PnPEntity |
           Where-Object { $_.PNPDeviceID -like '*VID_0483&PID_5740*' -and $_.Name -match '\(COM(\d+)\)' } |
           Select-Object -First 1
    if ($dev -and $dev.Name -match '\((COM\d+)\)') { $Port = $Matches[1] }
}
if (-not $Port) {
    # Порта нет, когда плата уже сидит в HID-загрузчике (первая заливка
    # приложения или спасение после неудачной прошивки). hid-flash в этом
    # случае просто не откроет порт и пойдёт искать HID-устройство.
    Write-Host "COM-порт платы не найден - работаю напрямую с HID-загрузчиком." -ForegroundColor Yellow
    Write-Host "Если заливка не начнётся: BOOT1 = 1, нажать RESET, повторить." -ForegroundColor Yellow
    $Port = "COM1"
}

Write-Host "Прошиваю $Port ..." -ForegroundColor Cyan
& $tool $bin $Port
exit $LASTEXITCODE

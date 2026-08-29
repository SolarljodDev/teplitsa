<#
  Разовая заливка HID-загрузчика программатором.
  После этого прошивку можно обновлять по USB: scripts\flash-usb.ps1

  Использование:
      scripts\flash-bootloader.ps1                   # CMSIS-DAP
      scripts\flash-bootloader.ps1 -Interface stlink
#>
param([string]$Interface = "cmsis-dap")

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$bl   = Join-Path $root 'tools\bootloader\stm32_binaries\F103\low_and_medium_density\hid_generic_pc13.bin'

function Get-OpenOcd {
    param([string]$Root)
    $exe = $null
    foreach ($ln in Get-Content (Join-Path $Root 'cmake\tool_paths.cmake') -EA SilentlyContinue) {
        if ($ln -match 'OPENOCD_EXE\s+"([^"]+)"') { $exe = $Matches[1] }
    }
    if (-not $exe -or -not (Test-Path $exe)) {
        Write-Host "OpenOCD не найден (см. cmake\tool_paths.cmake)" -ForegroundColor Red
        exit 1
    }
    # Папка со скриптами лежит по-разному в разных сборках OpenOCD.
    $base = Split-Path (Split-Path $exe -Parent) -Parent
    foreach ($cand in @("$base\openocd\scripts", "$base\share\openocd\scripts", "$base\scripts")) {
        if (Test-Path $cand) { return @{ Exe = $exe; Scripts = $cand } }
    }
    Write-Host "Не нашёл папку scripts рядом с $exe" -ForegroundColor Red
    exit 1
}

if (-not (Test-Path $bl)) { Write-Host "Нет $bl" -ForegroundColor Red; exit 1 }
$ocd = Get-OpenOcd -Root $root

Write-Host "Заливаю HID-загрузчик через $Interface ..." -ForegroundColor Cyan
& $ocd.Exe -s $ocd.Scripts `
    -f "interface/$Interface.cfg" -f 'target/stm32f1x.cfg' `
    -c "program `"$($bl.Replace('\','/'))`" 0x08000000 verify reset exit"
exit $LASTEXITCODE

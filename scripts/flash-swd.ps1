<#
  Прошивка приложения программатором (без USB-загрузчика).
  Адрес берётся из .elf и зависит от USE_HID_BOOTLOADER в
  cmake\build_config.cmake: 1 -> 0x08000800, 0 -> 0x08000000.

  Использование:
      scripts\flash-swd.ps1                   # CMSIS-DAP
      scripts\flash-swd.ps1 -Interface stlink
#>
param([string]$Interface = "cmsis-dap")

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$elf  = Join-Path $root 'build\cmake\Teplitsa_v2.0.elf'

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

if (-not (Test-Path $elf)) { Write-Host "Нет $elf - сначала соберите проект." -ForegroundColor Red; exit 1 }
$ocd = Get-OpenOcd -Root $root

Write-Host "Прошиваю через $Interface ..." -ForegroundColor Cyan
& $ocd.Exe -s $ocd.Scripts `
    -f "interface/$Interface.cfg" -f 'target/stm32f1x.cfg' `
    -c "program `"$($elf.Replace('\','/'))`" verify reset exit"
exit $LASTEXITCODE

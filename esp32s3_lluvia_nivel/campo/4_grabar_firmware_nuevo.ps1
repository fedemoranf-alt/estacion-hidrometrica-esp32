# PASO 5: grabar la versión nueva (perfil ESTACIÓN, ESP32-S3) y mirar el
# arranque. El log queda en la carpeta del día.
#
#   .\4_grabar_firmware_nuevo.ps1 COM10            WiFi + DTU de respaldo (versión del proyecto)
#   .\4_grabar_firmware_nuevo.ps1 COM10 -SoloDTU   plan B: versión 1.2.1 que envía solo por DTU
#
# Se niega a grabar si hoy no hay un respaldo de flash verificado.
param(
    [Parameter(Mandatory = $true)][string]$Puerto,
    [switch]$SoloDTU
)

. (Join-Path $PSScriptRoot 'comun.ps1')
Initialize-Idf
$destino = Get-CarpetaDelDia
$planB   = Join-Path $script:Raiz 'binarios\v1.2.1-estacion'

Write-Paso 'Controles previos'
$respaldo = Get-ChildItem -Path $destino -Filter 'flash_estacion_*.bin.sha256' -ErrorAction SilentlyContinue
if (-not $respaldo) {
    Write-Falla "no hay un respaldo verificado de hoy en $destino. Correr antes .\2_respaldar_flash.ps1 $Puerto"
    exit 1
}
Write-Ok "respaldo de hoy: $($respaldo[-1].Name)"

if ($SoloDTU) {
    # Binarios ya compilados: se comprueba que no hayan cambiado
    $sumas = Join-Path $planB 'SHA256SUMS.txt'
    if (-not (Test-Path $sumas)) {
        Write-Falla "no encuentro los binarios del plan B en $planB"
        exit 1
    }
    foreach ($linea in Get-Content $sumas) {
        $esperado, $nombre = $linea -split '\s+', 2
        $real = (Get-FileHash -Algorithm SHA256 (Join-Path $planB $nombre.TrimStart('*'))).Hash
        if ($real -ne $esperado.ToUpper()) {
            Write-Falla "el archivo $nombre del plan B cambió. No grabar."
            exit 1
        }
    }
    Write-Ok 'binarios del plan B (1.2.1, solo DTU) íntegros'

    Write-Paso "Grabar en $Puerto la versión que envía solo por DTU"
    Push-Location $planB
    & python -m esptool --chip esp32s3 -p $Puerto -b 460800 write-flash --flash-mode dio --flash-freq 80m --flash-size 8MB `
        0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 esp32s3_lluvia.bin
    $rc = $LASTEXITCODE
    Pop-Location
    $elf = Join-Path $planB 'esp32s3_lluvia.elf'
} else {
    $sdk = Get-Content (Join-Path $script:Proyecto 'sdkconfig')
    if (-not ($sdk -contains 'CONFIG_IDF_TARGET="esp32s3"') -or ($sdk -contains 'CONFIG_ESTACION_MODO_LAB=y')) {
        Write-Falla 'el sdkconfig no es el perfil de la estación (ESP32-S3, sin modo laboratorio). No grabar.'
        exit 1
    }
    Write-Ok 'perfil de la estación (ESP32-S3)'

    Write-Paso "Compilar (si hace falta) y grabar en $Puerto"
    Push-Location $script:Proyecto
    idf.py -p $Puerto flash
    $rc = $LASTEXITCODE
    Pop-Location
    $elf = Join-Path $script:Proyecto 'build\esp32s3_lluvia.elf'
}

if ($rc -ne 0) {
    Write-Falla "la grabación falló. Para volver al estado de esta mañana: .\5_restaurar_respaldo.ps1 $Puerto"
    exit 1
}
Write-Ok 'grabado'
Restart-Esp $Puerto | Out-Null

# Sin reiniciar desde el monitor: su reinicio por RTS dejaría el ESP en modo
# descarga. Las primeras líneas del arranque pueden no verse.
Write-Paso 'Monitor con log. Salir con Ctrl+]'
Write-Host 'Si aparece "waiting for download", el ESP no arrancó: salir y correr .\reiniciar_esp.ps1' -ForegroundColor Yellow
Push-Location $destino
try {
    python -m esp_idf_monitor -p $Puerto --no-reset --timestamps --save-log --target esp32s3 $elf
} finally {
    Pop-Location
}

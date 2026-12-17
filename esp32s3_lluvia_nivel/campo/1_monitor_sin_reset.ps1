# PASO 1: mirar qué está haciendo el ESP de la estación SIN reiniciarlo.
# El log se guarda solo en la carpeta del día (log..<fecha>.txt).
#
#   .\1_monitor_sin_reset.ps1 COM10
#
# Salir con Ctrl+]. Dejarlo al menos 12 minutos (dos mediciones de 5 min).
param([Parameter(Mandatory = $true)][string]$Puerto)

. (Join-Path $PSScriptRoot 'comun.ps1')
Initialize-Idf
$destino = Get-CarpetaDelDia

Write-Paso "Monitor en $Puerto sin reiniciar el ESP. Log en: $destino"
Write-Host 'Si apenas conecta aparece un arranque (ESP-ROM, "Estacion lluvia + nivel"), el ESP se reinicio al abrir el puerto: anotarlo.'
Write-Host 'Salir con Ctrl+]' -ForegroundColor Yellow

# Sin ELF a propósito: el ELF del firmware que corre en la estación no lo
# tenemos, y uno distinto decodificaría mal cualquier error.
Push-Location $destino
try {
    python -m esp_idf_monitor -p $Puerto --no-reset --timestamps --save-log --target esp32s3
} finally {
    Pop-Location
}

$logs = Get-ChildItem -Path $destino -Filter 'log.*.txt' | Sort-Object LastWriteTime
if ($logs -and $logs[-1].Length -gt 0) {
    Write-Ok "log guardado: $($logs[-1].FullName)"
} else {
    Write-Falla "no se recibió nada por $Puerto. Revisar el puerto y el cable (que sea de datos)."
}

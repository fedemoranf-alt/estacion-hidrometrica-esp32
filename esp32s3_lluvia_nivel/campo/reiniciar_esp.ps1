# Reinicia el ESP de la estación para que ejecute el programa grabado, sin
# grabar nada. Sirve después del respaldo (paso 2, el ESP queda detenido) o si
# el monitor muestra "waiting for download".
#
#   .\reiniciar_esp.ps1 COM10
param([Parameter(Mandatory = $true)][string]$Puerto)

. (Join-Path $PSScriptRoot 'comun.ps1')
Initialize-Idf

if (Restart-Esp $Puerto) {
    Write-Ok "reiniciado. Para mirarlo sin volver a reiniciarlo: .\1_monitor_sin_reset.ps1 $Puerto"
} else {
    exit 1
}

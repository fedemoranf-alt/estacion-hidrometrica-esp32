# SOLO SI HACE FALTA: volver el ESP de la estación exactamente al estado del
# respaldo (firmware del alumno, configuración y todo lo demás de la flash).
#
#   .\5_restaurar_respaldo.ps1 COM10                    # usa el respaldo más reciente
#   .\5_restaurar_respaldo.ps1 COM10 -Archivo <ruta.bin>
param(
    [Parameter(Mandatory = $true)][string]$Puerto,
    [string]$Archivo = '',
    [int]$Baudios = 460800
)

. (Join-Path $PSScriptRoot 'comun.ps1')
Initialize-Idf

if (-not $Archivo) {
    $ultimo = Get-ChildItem -Path $script:CampoRaiz -Recurse -Filter 'flash_estacion_*.bin' -ErrorAction SilentlyContinue |
              Sort-Object LastWriteTime | Select-Object -Last 1
    if ($ultimo) { $Archivo = $ultimo.FullName }
}
if (-not $Archivo -or -not (Test-Path $Archivo)) {
    Write-Falla 'no encontré el archivo de respaldo.'
    exit 1
}

Write-Paso 'Comprobar que el respaldo no cambió desde que se hizo'
$huella = "$Archivo.sha256"
if (-not (Test-Path $huella)) {
    Write-Falla "falta $huella (el respaldo no se verificó al hacerlo)."
    exit 1
}
$esperado = ((Get-Content $huella -TotalCount 1) -split '\s+')[0]
$real     = (Get-FileHash -Algorithm SHA256 $Archivo).Hash
if ($esperado -ne $real) {
    Write-Falla 'la huella no coincide: el archivo está alterado. No usarlo.'
    exit 1
}
Write-Ok "respaldo íntegro: $Archivo"

Write-Host ''
Write-Host "Se va a grabar la flash COMPLETA del ESP en $Puerto con ese respaldo." -ForegroundColor Yellow
$r = Read-Host 'Escribir SI para continuar'
if ($r -ne 'SI') {
    Write-Host 'Cancelado.'
    exit 1
}

& python -m esptool --chip esp32s3 -p $Puerto -b $Baudios write-flash 0 $Archivo
if ($LASTEXITCODE -ne 0) {
    Write-Falla "la grabación falló. Reintentar con: .\5_restaurar_respaldo.ps1 $Puerto -Baudios 115200"
    exit 1
}
Write-Ok 'restaurado: el ESP volvió al estado del respaldo.'
if (Restart-Esp $Puerto) {
    Write-Ok 'reiniciado: ya arrancó con el firmware del respaldo.'
}

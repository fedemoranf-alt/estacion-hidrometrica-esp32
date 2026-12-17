# PASO 2: copiar la flash completa del ESP de la estación a la notebook y
# verificar que la copia es idéntica. Al terminar, el ESP queda DETENIDO
# (modo descarga): ya se puede sacar la SD sin riesgo.
#
#   .\2_respaldar_flash.ps1 COM10
#   .\2_respaldar_flash.ps1 COM10 -Baudios 115200   # si falla a 460800
param(
    [Parameter(Mandatory = $true)][string]$Puerto,
    [int]$Baudios = 460800
)

. (Join-Path $PSScriptRoot 'comun.ps1')
Initialize-Idf
$destino = Get-CarpetaDelDia
$hora    = Get-Date -Format 'HHmm'
$archivo = Join-Path $destino "flash_estacion_$hora.bin"
$comun   = @('--chip', 'esp32s3', '-p', $Puerto, '-b', $Baudios, '--after', 'no-reset')

Write-Paso '1/4 Identificar el chip y la flash'
$info = & python -m esptool @comun flash-id
$info | Set-Content -Encoding utf8 (Join-Path $destino "info_chip_$hora.txt")
$info | ForEach-Object { Write-Host $_ }
if ($LASTEXITCODE -ne 0) {
    Write-Falla 'no se pudo conectar. Revisar cable y puerto; si queda en "Connecting...", mantener BOOT apretado y reintentar.'
    exit 1
}

$tam = 0x800000  # 8 MB según el sdkconfig de la estación
$m = ($info | Out-String) | Select-String -Pattern 'Detected flash size:\s*(\d+)MB'
if ($m) { $tam = [int]$m.Matches[0].Groups[1].Value * 1MB }
Write-Host ("Tamaño a leer: {0} MB" -f ($tam / 1MB))

Write-Paso "2/4 Leer la flash completa (unos minutos) -> $archivo"
& python -m esptool @comun read-flash 0 $tam $archivo
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $archivo)) {
    Write-Falla "la lectura no terminó. Reintentar con: .\2_respaldar_flash.ps1 $Puerto -Baudios 115200"
    exit 1
}

Write-Paso '3/4 Verificar la copia contra el chip'
& python -m esptool @comun verify-flash 0 $archivo
if ($LASTEXITCODE -ne 0) {
    Write-Falla 'la copia NO coincide con la flash. Repetir este paso antes de grabar nada.'
    exit 1
}

Write-Paso '4/4 Huella SHA-256 de la copia'
$hash = Get-FileHash -Algorithm SHA256 $archivo
"$($hash.Hash)  $(Split-Path $archivo -Leaf)" | Set-Content -Encoding utf8 "$archivo.sha256"
Write-Host $hash.Hash

Write-Ok "respaldo verificado: $archivo"
Write-Host 'El ESP quedó DETENIDO (no mide ni escribe la SD). Ya se puede sacar la SD.' -ForegroundColor Yellow
Write-Host "Para que vuelva a funcionar sin grabar nada: .\reiniciar_esp.ps1 $Puerto" -ForegroundColor Yellow
Write-Host 'La copia contiene las claves de WiFi y de la cámara: no compartirla.' -ForegroundColor Yellow

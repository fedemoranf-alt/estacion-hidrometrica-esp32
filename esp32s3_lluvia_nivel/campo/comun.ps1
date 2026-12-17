# Funciones compartidas por los scripts de campo. No se ejecuta solo.

$script:Proyecto  = Split-Path $PSScriptRoot -Parent

# Carpeta que contiene al repo (por ejemplo C:\dev\mburicao). A su lado, fuera
# del repo, están visitas\ y binarios\.
$script:Raiz      = Split-Path (Split-Path $script:Proyecto -Parent) -Parent

# Carpeta del día donde queda todo lo de la visita (fuera del repo: tiene
# copias de la flash y de la SD, que incluyen claves de WiFi y de la cámara)
$script:CampoRaiz = if ($env:MBURICAO_CAMPO) { $env:MBURICAO_CAMPO } else { Join-Path $script:Raiz 'visitas' }

function Get-CarpetaDelDia {
    $d = Join-Path $script:CampoRaiz (Get-Date -Format 'yyyy-MM-dd')
    New-Item -ItemType Directory -Force -Path $d | Out-Null
    return $d
}

function Initialize-Idf {
    if (-not (Get-Command idf.py -ErrorAction SilentlyContinue)) {
        . 'C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1' | Out-Null
    }
}

# Reinicia el ESP32-S3 para que ejecute el programa grabado.
# Por el USB nativo (USB-Serial/JTAG, COM10 en la notebook) el reinicio por
# RTS que hacen esptool e idf.py lo deja en modo descarga ("waiting for
# download") y no arranca: pasó en la visita del 13/11. El reinicio por
# watchdog no tiene ese problema y también sirve por el USB-UART.
function Restart-Esp([string]$Puerto) {
    Write-Host 'Reiniciando el ESP con el watchdog (para que no quede en modo descarga)...'
    & python -m esptool --chip esp32s3 -p $Puerto --after watchdog-reset flash-id | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Falla "no se pudo reiniciar por $Puerto. Apagar y prender el ESP también sirve."
        return $false
    }
    return $true
}

function Write-Paso([string]$texto) {
    Write-Host ''
    Write-Host "==> $texto" -ForegroundColor Cyan
}

function Write-Ok([string]$texto)    { Write-Host "OK: $texto" -ForegroundColor Green }
function Write-Falla([string]$texto) { Write-Host "FALLA: $texto" -ForegroundColor Red }

# Compila / graba / monitorea el perfil de LABORATORIO (ESP32 clásico).
# No toca la configuración de la estación (sdkconfig, build/).
#
#   .\lab.ps1                      compila
#   .\lab.ps1 flash COM5           compila, graba y abre el monitor
#   .\lab.ps1 monitor COM5         solo monitor
#   .\lab.ps1 menuconfig           opciones del perfil de laboratorio
#   .\lab.ps1 reconfigure          regenerar sdkconfig.lab tras editar sdkconfig.defaults.lab
param(
    [ValidateSet('build', 'flash', 'monitor', 'menuconfig', 'reconfigure', 'clean')]
    [string]$accion = 'build',
    [string]$puerto = ''
)

# Sin $ErrorActionPreference = 'Stop': en PowerShell 5.1 las notas que ESP-IDF
# escribe por stderr cuentan como errores y cortarían la compilación.
Set-Location $PSScriptRoot

if (-not (Get-Command idf.py -ErrorAction SilentlyContinue)) {
    . 'C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1' | Out-Null
}

if (-not (Test-Path 'main\config_lab.h')) {
    Write-Host 'Falta main\config_lab.h: copiar main\config_lab.h.example y completarlo.' -ForegroundColor Red
    exit 1
}

$comun = @('-B', 'build-lab', '-DSDKCONFIG=sdkconfig.lab',
           '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.lab',
           '-DIDF_TARGET=esp32')
$puertoArgs = @()
if ($puerto) { $puertoArgs = @('-p', $puerto) }

switch ($accion) {
    'build'      { idf.py @comun build }
    'flash'      { idf.py @comun @puertoArgs flash monitor }
    'monitor'    { idf.py @comun @puertoArgs monitor }
    'menuconfig' { idf.py @comun menuconfig }
    'reconfigure' { idf.py @comun reconfigure }
    'clean'      { idf.py @comun fullclean }
}
exit $LASTEXITCODE

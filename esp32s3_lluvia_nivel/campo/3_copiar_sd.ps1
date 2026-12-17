# PASO 3: copiar la microSD de la estación a la notebook (sin modificarla),
# guardar huellas SHA-256 y mostrar un resumen para el diagnóstico.
#
#   .\3_copiar_sd.ps1 E:
#
# Antes: el ESP tiene que estar detenido (paso 2) o apagado.
param([Parameter(Mandatory = $true)][string]$Unidad)

. (Join-Path $PSScriptRoot 'comun.ps1')
$destino = Get-CarpetaDelDia

$letra  = $Unidad.Trim().TrimEnd('\').TrimEnd(':')
$origen = "${letra}:\"
if ($letra -notmatch '^[A-Za-z]$' -or $letra -match '^[Cc]$') {
    Write-Falla "'$Unidad' no parece la unidad de la SD (usar la letra que muestra el Explorador, p. ej. E:)"
    exit 1
}
if (-not (Test-Path $origen)) {
    Write-Falla "no existe la unidad $origen"
    exit 1
}

$sd = Join-Path $destino ('sd_' + (Get-Date -Format 'HHmm'))
Write-Paso "Copiar $origen -> $sd (la SD solo se lee)"
robocopy $origen $sd /E /COPY:DAT /DCOPY:T /R:1 /W:1 /NP /NFL /NDL /XD 'System Volume Information' '$RECYCLE.BIN'
if ($LASTEXITCODE -ge 8) {
    Write-Falla "robocopy no pudo copiar todo (código $LASTEXITCODE). La tarjeta puede estar dañada: no formatearla, guardarla."
    exit 1
}

$excluir = 'System Volume Information|\$RECYCLE\.BIN'
$enSd    = @(Get-ChildItem -Path $origen -Recurse -File -Force -ErrorAction SilentlyContinue |
             Where-Object { $_.FullName -notmatch $excluir })
$copiados = @(Get-ChildItem -Path $sd -Recurse -File -Force)
Write-Host ("Archivos en la SD: {0}   copiados: {1}" -f $enSd.Count, $copiados.Count)
if ($enSd.Count -ne $copiados.Count) {
    Write-Falla 'la cantidad no coincide: revisar la salida de robocopy.'
}

Write-Paso 'Huellas SHA-256 de lo copiado'
$lista = Join-Path $destino ("hashes_" + (Split-Path $sd -Leaf) + '.txt')
$copiados | Get-FileHash -Algorithm SHA256 |
    ForEach-Object { '{0}  {1}' -f $_.Hash, $_.Path.Substring($sd.Length + 1) } |
    Set-Content -Encoding utf8 $lista
Write-Ok "copia en $sd (huellas en $lista)"

& (Join-Path $PSScriptRoot 'revisar_sd.ps1') -Carpeta $sd
exit 0

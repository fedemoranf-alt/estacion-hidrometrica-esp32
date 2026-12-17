# Resumen de una copia de la SD de la estación (solo lee la copia).
#
#   .\revisar_sd.ps1 C:\dev\mburicao\visitas\2026-11-13\sd_0915
param([Parameter(Mandatory = $true)][string]$Carpeta)

$inv = [Globalization.CultureInfo]::InvariantCulture

function Read-Lineas([string]$nombre) {
    $ruta = Join-Path $Carpeta $nombre
    if (-not (Test-Path $ruta)) { return $null }
    # Sin cabecera ni líneas vacías. La coma evita que PowerShell convierta
    # una lista vacía en $null (un temp.csv con solo la cabecera salía "No existe").
    return ,@([IO.File]::ReadAllLines($ruta) | Select-Object -Skip 1 | Where-Object { $_.Trim() -ne '' })
}

function Get-Fecha([string]$linea) {
    $t = $linea.Split(',')[0].Replace('T', ' ')
    $f = [datetime]::MinValue
    if ([datetime]::TryParseExact($t, 'yyyy-MM-dd HH:mm:ss', $inv, 'None', [ref]$f)) { return $f }
    return $null
}

function Write-Titulo([string]$t) {
    Write-Host ''
    Write-Host "---- $t ----" -ForegroundColor Cyan
}

$pistas = New-Object System.Collections.Generic.List[string]

Write-Titulo "Archivos en la raíz de la SD ($Carpeta)"
Get-ChildItem -Path $Carpeta -Force | Sort-Object Name |
    Format-Table Name, @{ n = 'Bytes'; e = { if ($_.PSIsContainer) { '<carpeta>' } else { $_.Length } } }, LastWriteTime -AutoSize |
    Out-String | Write-Host

# ── datalog.csv: todas las mediciones ─────────────────────────
Write-Titulo 'datalog.csv (todas las mediciones)'
$datalog = Read-Lineas 'datalog.csv'
if ($null -eq $datalog) {
    Write-Host 'NO EXISTE.' -ForegroundColor Red
    $pistas.Add('No hay datalog.csv: el firmware original nunca montó la SD (pin DET sin cablear) o la tarjeta está vacía/dañada. La hipótesis de la cola trabada queda descartada (sin SD no hay temp.csv); la evidencia principal es el log del monitor.')
} elseif ($datalog.Count -eq 0) {
    Write-Host 'Existe pero no tiene mediciones.' -ForegroundColor Yellow
} else {
    Write-Host ("Mediciones: {0}" -f $datalog.Count)
    Write-Host ("Primera:    {0}" -f $datalog[0])
    Write-Host ("Última:     {0}" -f $datalog[-1])
    $sinNivel  = @($datalog | Where-Object { $_.Split(',')[2] -eq '-1.0' }).Count
    $sinLluvia = @($datalog | Where-Object { $_.Split(',')[1] -eq '-1.0' }).Count
    Write-Host ("Sin lectura de nivel: {0}   sin lectura de lluvia: {1}" -f $sinNivel, $sinLluvia)

    # Huecos: más de 7,5 min entre mediciones seguidas (el período es 5 min)
    $huecos = New-Object System.Collections.Generic.List[object]
    $prev = $null
    foreach ($l in $datalog) {
        $f = Get-Fecha $l
        if ($null -eq $f) { continue }
        if ($null -ne $prev -and ($f - $prev).TotalMinutes -gt 7.5) {
            $huecos.Add([pscustomobject]@{ Desde = $prev; Hasta = $f; Horas = [math]::Round(($f - $prev).TotalHours, 1) })
        }
        $prev = $f
    }
    Write-Host ("Huecos de más de 7,5 min: {0}. Los 5 más largos:" -f $huecos.Count)
    $huecos | Sort-Object Horas -Descending | Select-Object -First 5 | Format-Table -AutoSize | Out-String | Write-Host

    $ultima = Get-Fecha $datalog[-1]
    if ($null -ne $ultima -and ((Get-Date) - $ultima).TotalHours -gt 1) {
        $pistas.Add("Dejó de registrar mediciones el $($ultima.ToString('yyyy-MM-dd HH:mm')). Si errors.csv no tiene nada después de esa hora, el loop quedó mudo (RTC/I2C) o colgado.")
    } elseif ($null -ne $ultima) {
        $pistas.Add('Siguió registrando mediciones hasta hoy: el ESP medía; el problema estaba en el envío (DTU/cola/servidor).')
    }
}

# ── temp.csv: pendientes de envío ─────────────────────────────
Write-Titulo 'temp.csv (pendientes de envío)'
$temp = Read-Lineas 'temp.csv'
if ($null -eq $temp) {
    Write-Host 'No existe.'
} else {
    Write-Host ("Pendientes: {0}" -f $temp.Count)
    if ($temp.Count -gt 0) {
        Write-Host ("Primero: {0}" -f $temp[0])
        Write-Host ("Último:  {0}" -f $temp[-1])
        $pistas.Add("Hay $($temp.Count) pendientes en temp.csv desde $($temp[0].Split(',')[0]). En el firmware original, mientras hubiera pendientes no se enviaba nada nuevo: si ese primero es viejo, la cola se trabó ahí.")
    }
}

$desc = Read-Lineas 'descarte.csv'
if ($null -ne $desc) {
    Write-Titulo 'descarte.csv (rechazados, firmware nuevo)'
    Write-Host ("Registros: {0}" -f $desc.Count)
}

# ── errors.csv: eventos ───────────────────────────────────────
Write-Titulo 'errors.csv (eventos)'
$errores = Read-Lineas 'errors.csv'
if ($null -eq $errores) {
    Write-Host 'No existe.'
} else {
    Write-Host ("Eventos: {0}. Cantidad por tipo:" -f $errores.Count)
    $errores | Group-Object { $_.Split(',')[1] } | Sort-Object Count -Descending |
        Format-Table @{ n = 'Evento'; e = { $_.Name } }, Count -AutoSize | Out-String | Write-Host

    $resets = @($errores | Where-Object { $_.Split(',')[1] -eq 'RESET' })
    if ($resets.Count -gt 0) {
        Write-Host 'Reinicios por motivo:'
        $resets | Group-Object { ($_.Split(',')[2] -split ' ')[0] } | Sort-Object Count -Descending |
            Format-Table @{ n = 'Motivo'; e = { $_.Name } }, Count -AutoSize | Out-String | Write-Host
        $raros = @($resets | Where-Object { $_ -match 'PANIC|WDT|BROWNOUT' }).Count
        if ($raros -gt 0) {
            $pistas.Add("Hubo $raros reinicios por PANIC/WDT/BROWNOUT: el ESP se reiniciaba solo (ver fechas en errors.csv).")
        }
    }

    Write-Host 'Últimos 15 eventos:'
    $errores | Select-Object -Last 15 | ForEach-Object { Write-Host "  $_" }
}

# ── fotos ─────────────────────────────────────────────────────
Write-Titulo 'fotos'
$dirFotos = Join-Path $Carpeta 'fotos'
if (Test-Path $dirFotos) {
    $fotos = @(Get-ChildItem -Path $dirFotos -Recurse -File -Filter '*.jpg')
    Write-Host ("Fotos: {0}" -f $fotos.Count)
    if ($fotos.Count -gt 0) {
        $ult = $fotos | Sort-Object LastWriteTime | Select-Object -Last 1
        Write-Host ("Más reciente: {0}  ({1})" -f $ult.Name, $ult.LastWriteTime)
    }
} else {
    Write-Host 'No hay carpeta fotos.'
}

Write-Titulo 'PISTAS (orientativas, confirmar con el log del monitor)'
if ($pistas.Count -eq 0) { Write-Host 'Sin pistas automáticas.' }
foreach ($p in $pistas) { Write-Host "* $p" -ForegroundColor Yellow }
Write-Host ''

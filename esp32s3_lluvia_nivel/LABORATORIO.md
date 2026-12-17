# Prueba en el laboratorio con un ESP32 clásico

El perfil de laboratorio compila **el mismo código que la estación** para un ESP32 clásico (WROOM-32 o WROVER-IE), con estas diferencias:

- usa pines seguros para ese chip;
- envía solo por WiFi;
- mide cada 60 s;
- no saca fotos;
- **simula los sensores** con valores fijos (lluvia = 0.0, nivel = 1.234);
- usa `main\config_lab.h` en lugar de `camera_config.h`.

No hace falta ningún sensor, DTU, RTC ni SD: el firmware tiene que funcionar igual sin ellos.

Cada envío lleva además tres datos de diagnóstico:

| Campo | Qué es | Qué muestra |
|---|---|---|
| `uptime_s` | segundos encendido | si vuelve a un valor bajo, hubo un reinicio |
| `heap_libre` | memoria libre en bytes | si baja de a poco, hay una fuga |
| `reinicio` | motivo del último arranque | p. ej. `POWERON` o `PANIC` |

Con eso, a la mañana se ve en phpMyAdmin si anduvo toda la noche, sin tener la PC prendida.

> **Placa:** la WROVER-**IE** no tiene antena en la placa: necesita una antena externa en su conector U.FL, y sin ella el WiFi no funciona o anda muy mal.

> **Alimentación:** si al encender el WiFi aparece `Brownout detector was triggered` y se reinicia sin parar, la placa no recibe suficiente corriente (cable, puerto USB o regulador de la placa).
> - El perfil de laboratorio ya baja la potencia del WiFi a 11 dBm y apaga el detector (`sdkconfig.defaults.lab`).
> - Si igual se reinicia, o si el puerto COM aparece y desaparece, cambiar de cable, de puerto o de placa.
> - Así pasó con una WROOM-32 el 12/11: ni un cargador la sostuvo, y otra placa funcionó sin problemas desde el puerto USB de la PC.
>
> Después de editar `sdkconfig.defaults.lab`, correr `.\lab.ps1 reconfigure`; si no, los cambios no se aplican.

## 1. Grabar el ESP32 (con VS Code)

1. En VS Code: *File → Open Folder* → `C:\dev\mburicao\firmware\esp32s3_lluvia_nivel`.
2. Abrir una terminal: *Terminal → New Terminal*.
3. Conectar el ESP32 por USB y buscar su puerto COM. Comparar la lista antes y después de enchufar:

   ```powershell
   [System.IO.Ports.SerialPort]::GetPortNames()
   ```

   Si no aparece ningún puerto nuevo, falta el driver del chip USB de la placa. Suele ser **CP210x** (Silicon Labs) o **CH340** (WCH); se ve en el Administrador de dispositivos.
4. Compilar, grabar y abrir el monitor (cambiar `COM5` por el puerto):

   ```powershell
   .\lab.ps1 flash COM5
   ```

   Si se queda en `Connecting....`, mantener apretado el botón **BOOT** de la placa hasta que empiece a grabar. Para salir del monitor: `Ctrl+]`.

**No usar los botones de la barra de la extensión ESP-IDF** (Build, Flash, *Set Espressif Device Target*) para la placa del laboratorio. Esos botones usan el perfil de la estación (ESP32-S3), y cambiar el target ahí reescribe el `sdkconfig` de la estación. `lab.ps1` usa su propia configuración (`sdkconfig.lab`, `build-lab`) y no toca la de la estación.

## 2. Prueba contra el servidor real (lo que va a quedar corriendo toda la noche)

1. **Crear la tabla.** En phpMyAdmin, elegir la base → pestaña **SQL** → pegar el contenido de `servidor\tabla_prueba.sql` → *Continuar*.
2. **Generar un token** (una clave larga para que nadie más pueda escribir en la tabla). En PowerShell:

   ```powershell
   $b = New-Object byte[] 24; [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($b); -join ($b | ForEach-Object { $_.ToString('x2') })
   ```

3. **Preparar `insertarDato.php`.**
   - Copiar `servidor\insertarDato.php` y completar `DB_HOST`, `DB_NAME`, `DB_USER`, `DB_PASS` (los mismos datos de conexión que usa `insertarImagen.php`) y `TOKEN`.
   - Subirlo a la misma carpeta que `insertarImagen.php`.
   - **No** guardar en git la copia con las credenciales.
4. **Probarlo desde la PC** antes de usar el ESP (reemplazar `<host>/<carpeta>` y `<token>`):

   ```powershell
   curl.exe -d "estacion=prueba-pc&ts=1794500000&lluvia=0.0&nivel=1.234&token=<token>" http://<host>/<carpeta>/insertarDato.php
   ```

   Tiene que responder `OK:1`. Si se repite el mismo comando, responde `OK:dup`. Esa fila de prueba se puede borrar después desde phpMyAdmin.
5. **Configurar el ESP.** En `main\config_lab.h`:
   - WiFi del laboratorio: red de **2,4 GHz** sin portal de login; un hotspot del celular sirve.
   - `DATA_UPLOAD_URL` con la URL real de `insertarDato.php`.
   - `DATA_UPLOAD_TOKEN` con el token.
6. **Grabar** con `.\lab.ps1 flash COM5`. En el monitor se tiene que ver:
   - `Estacion lluvia + nivel — v1.2.1-wifi`
   - `Configuracion: envio=WIFI periodo=60s camara=no`
   - Errores de RTC y de SD: **son esperables**, porque no hay módulos.
   - `Hora actual: ... (fuente: NTP)`
   - Cada minuto: `Sensores SIMULADOS: lluvia=0.0 nivel=1.234` y `Enviado ts=... → OK:<id>`
7. **Dejarlo toda la noche.** Puede quedar alimentado con un cargador USB común; la PC no hace falta. Si la PC queda prendida con el monitor abierto, `Ctrl+T` y después `Ctrl+L` guardan también el log en un archivo.
8. **A la mañana**, en phpMyAdmin → SQL, correr las consultas de `servidor\consultas_prueba.sql`:
   - **resumen:** cantidad de mediciones y memoria mínima;
   - **por hora:** tienen que ser 60;
   - **reinicios:** debería aparecer solo el arranque inicial;
   - **huecos:** debería estar vacío.

La URL usa `http`, igual que la subida de fotos, así que el token viaja sin cifrar. Para esta prueba alcanza. Si el servidor acepta `https`, basta con cambiar la URL: el firmware ya lo soporta.

## 3. Alternativa sin servidor: receptor en la PC

Si todavía no se puede subir el PHP, la misma prueba se hace con el receptor local:

```powershell
python C:\dev\mburicao\firmware\servidor\receptor_prueba.py
```

El receptor muestra la URL que hay que poner en `config_lab.h`. Si Windows pregunta por el firewall, permitir el acceso en **red privada**. En `http://localhost:8080/` se ven el total, los huecos, los reinicios y las últimas filas.

También permite pruebas de fallas:

| # | Cómo | Resultado esperado |
|---|---|---|
| a | Cortar el receptor (`Ctrl+C`) 5 min y volver a lanzarlo | En el ESP: `WIFI_FALLO` y `Pendiente guardado en RAM (n/96)`. Al volver, la cola se vacía a ~1 por segundo. Al final, 0 huecos. |
| b | `receptor_prueba.py --error-prob 0.3` | Algunos `ERROR simulado` y reintentos con espera creciente. Al final no falta nada. |
| c | `receptor_prueba.py --demora 12` y después relanzarlo normal | El ESP corta a los 10 s y encola. El reenvío da `DUPLICADO` y no aparecen filas repetidas. |
| d | Apagar el WiFi o hotspot unos minutos | `sin WiFi` y la cola en RAM. Al volver la red, reconecta (como mucho 30 s) y se vacía. |

## Perfil de la estación

`idf.py build` sin argumentos sigue compilando para el **ESP32-S3** de la estación, con `camera_config.h`, sensores reales y medición cada 5 min. La simulación de sensores **no existe** en ese perfil.

Desde la 1.3, la estación envía por WiFi el mismo POST que el DTU (`d=<unix>,<lluvia>,<nivel>`) a la URL `URL_DATOS_DTU` de `camera_config.h`. Lo activa la opción `ESTACION_WIFI_COMO_DTU`, que viene de `sdkconfig.defaults.esp32s3`, y el DTU queda de respaldo.

`camera_config.h` no necesita `DATA_UPLOAD_URL`. Si se define, reemplaza a esa opción y usa el formato de `insertarDato.php`. Ver [README.md](README.md#camera_configh-obligatorio).

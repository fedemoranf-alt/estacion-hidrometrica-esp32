# Firmware ESP32-S3 — Estación de Lluvia + Nivel + Cámara

> **Versión 1.4.** Desarrollado para la estación del arroyo Mburicao y pensado para reutilizarse en otras estaciones: todo lo propio de cada estación (WiFi, servidor, cámara) va en `main/camera_config.h`, que no se sube a git.

Firmware desarrollado en **ESP-IDF v6.1** para el ESP32-S3-WROOM-1.

Mide lluvia acumulada y nivel de agua vía Modbus RTU y guarda las mediciones en la MicroSD.

- **Envío de datos:** por **WiFi**, a la red de la estación, con el **DTU celular por RS485** de respaldo. Ver [Flujo de operación](#flujo-de-operación).
- **Fotos:** por la misma red WiFi toma fotos de una cámara IP genérica (tipo iCSee/XMEye, firmware estilo Hi3520) y las sube a un servidor propio.

---

## Hardware

| Componente | Interfaz | GPIOs |
|------------|----------|-------|
| Sensor de lluvia (Slave ID 2) | RS485 / Modbus RTU | TX:IO1, RX:IO2, DE/RE:IO4 |
| Sensor de nivel (Slave ID 1) | RS485 / Modbus RTU (mismo bus) | TX:IO1, RX:IO2, DE/RE:IO4 |
| DTU / Modem | RS485 | TX:IO5, RX:IO6, DE/RE:IO7 |
| RTC DS3231M | I2C | SDA:IO8, SCL:IO9, SQW:IO16 |
| MicroSD | SPI | CS:IO10, MOSI:IO11, CLK:IO12, MISO:IO13, DET:IO15 |
| LED debug | GPIO | IO21 |
| Cámara IP (DVRIP) | WiFi (red local) | — |

El sensor de lluvia y el de nivel comparten el mismo bus RS485
(UART1), diferenciados por Slave ID Modbus. La cámara no está cableada a la
placa: es una cámara IP en la misma red WiFi, accedida por TCP.

---

## Estructura del proyecto

```
esp32s3_lluvia_nivel/
├── main/
│   ├── main.c                    # Pipeline principal
│   ├── camera_capture.c/h        # Orquesta captura DVRIP + subida
│   ├── foto_upload_php.c/h       # Subida multipart/form-data a insertarImagen.php
│   ├── wifi_init.c/h             # Conexión WiFi en modo estación
│   ├── envio_wifi.c/h            # Envío de mediciones por HTTP POST
│   ├── config_secretos.h         # Elige camera_config.h o config_lab.h y define los canales activos
│   ├── Kconfig.projbuild         # Menú "Estacion Mburicao" (idf.py menuconfig)
│   ├── camera_config.h.example   # Plantilla de credenciales (copiar a camera_config.h)
│   ├── camera_config.h           # Credenciales reales — NO versionado (.gitignore)
│   ├── config_lab.h.example      # Plantilla del perfil de laboratorio
│   └── CMakeLists.txt
├── components/
│   ├── config/          # Pines y parámetros centralizados (rs485_config.h)
│   ├── rtc/              # Driver DS3231 por I2C
│   ├── sdcard/            # MicroSD vía SPI + FATFS
│   ├── modbus_rtu/        # Modbus RTU manual (CRC16, FC03, FC06) — lluvia y nivel
│   ├── dtu/               # Comunicación con DTU por RS485
│   └── dvrip_client/     # Cliente del protocolo DVRIP (login + snapshot JPEG)
├── CMakeLists.txt
└── sdkconfig
```

---

## Configuración rápida

| Parámetro | Valor | Archivo |
|-----------|-------|---------|
| Período de medición | 300 segundos | `idf.py menuconfig` → *Estacion Mburicao* → `ESTACION_PERIODO_SEG` |
| Canales de envío | WiFi (mismo POST que el DTU) + DTU de respaldo | `idf.py menuconfig` → *Estacion Mburicao* |
| URL de los datos por WiFi | servidor propio | `main/camera_config.h` → `URL_DATOS_DTU` |
| Offset horario | UTC-3 (Paraguay) | `main.c` → `SERVER_TIME_OFFSET_SEC` |
| Slave ID sensor lluvia | 2 | `rs485_config.h` → `RAIN_SLAVE_ID` |
| Registro lluvia | 0x006F | `rs485_config.h` → `RAIN_REGISTER_ACCUMULATED` |
| Slave ID sensor nivel | 1 | `rs485_config.h` → `LEVEL_SLAVE_ID` |
| Registro nivel | 0x0000 | `rs485_config.h` → `LEVEL_REGISTER_ADDRESS` |
| Baudrate sensores | 9600 | `rs485_config.h` → `SENSOR_BAUD_RATE` |
| Baudrate DTU | 115200 | `rs485_config.h` → `DTU_BAUD_RATE` |
| Frecuencia de foto "programada" (sin subida de nivel) | 4 horas | `main.c` → `FOTO_PROGRAMADA_INTERVALO_HORAS` |
| Umbral de subida de nivel para foto rápida | 0.05 m entre mediciones (5 min) | `main.c` → `UMBRAL_SUBIDA_NIVEL_M` |
| WiFi / cámara / endpoint de fotos | — | `main/camera_config.h` (copiar desde `camera_config.h.example`) |

### `camera_config.h` (obligatorio)

**Sin este archivo el firmware de la estación no compila.** El error es `camera_config.h: No such file or directory`.

- No está en el repositorio porque tiene credenciales reales. Figura en [`.gitignore`](../.gitignore).
- Cada estación tiene el suyo. Los valores reales los guarda el responsable de la estación.
- No subirlo nunca a git ni pegarlo en chats o issues.

Para crearlo, copiar la plantilla y completar los valores:

```powershell
copy main\camera_config.h.example main\camera_config.h
```

Contenido esperado (los valores son de ejemplo):

```c
#pragma once

// WiFi de la estación (obligatorio): la red a la que se conecta el ESP
#define WIFI_SSID       "nombre-de-la-red"
#define WIFI_PASSWORD   "clave-de-la-red"

// Dónde se envían las mediciones por WiFi (mismo POST que el DTU)
#define URL_DATOS_DTU   "http://servidor.ejemplo/insertar_medicion.php"

// Cámara IP de la estación (opcional: sin CAMERA_IP no se sacan fotos)
#define CAMERA_IP       "192.168.1.64"   // IP de la cámara en la red de la estación
#define CAMERA_PORT     34567             // puerto DVRIP
#define CAMERA_USER     "usuario-camara"
#define CAMERA_PASSWORD "clave-camara"

// Dónde se suben las fotos (endpoint PHP del servidor)
#define PHP_UPLOAD_URL  "http://servidor.ejemplo/insertarImagen.php"

// Nombre de la estación, enviado junto con cada foto
#define NOMBRE_ESTACION "MiEstacion"
```

| Constante | Obligatoria | Si falta o está mal |
|---|---|---|
| `WIFI_SSID`, `WIFI_PASSWORD` | sí | Si falta, no compila. Si la clave está mal, no conecta: los datos salen solo por el DTU y no hay fotos |
| `URL_DATOS_DTU` | si está activado `ESTACION_WIFI_COMO_DTU` | Si falta, se usa la URL de `menuconfig`, que por defecto es solo un ejemplo: los envíos por WiFi fallan y todo sale por el DTU |
| `CAMERA_IP` | no | Si falta, la cámara queda desactivada (`camara=no` en la línea `CONFIG`) |
| `CAMERA_PORT`, `CAMERA_USER`, `CAMERA_PASSWORD` | si hay `CAMERA_IP` | Si fallan, aparece `CAMARA_ERROR` en `errors.csv` (no afecta a los datos) |
| `PHP_UPLOAD_URL` | si hay `CAMERA_IP` | Si falta, la foto solo se guarda en la SD y se anota `CAMARA_ERROR` |
| `NOMBRE_ESTACION` | no | Si falta, se usa `"estacion"` |

**Opcional, normalmente no se usa:** `DATA_UPLOAD_URL` y `DATA_UPLOAD_TOKEN` envían los datos a otro endpoint por WiFi, con el formato `estacion=…&ts=…&lluvia=…&nivel=…&token=…`.

- Si están definidas, reemplazan a `URL_DATOS_DTU`.
- El token permite que el servidor rechace envíos ajenos. Hay un ejemplo de PHP que lo verifica en [`servidor/insertarDato.php`](../servidor/insertarDato.php).

El perfil de laboratorio usa **`config_lab.h`** en lugar de este archivo. Ver [LABORATORIO.md](LABORATORIO.md).

**Si cambia la clave del WiFi de la estación:** actualizar este archivo y volver a grabar el ESP con `campo/4_grabar_firmware_nuevo.ps1`. Hasta entonces la estación envía solo por DTU, si lo tiene.

---

## Flujo de operación

Versión 1.4.

```
Arranque
├── Watchdogs: de tareas (60 s) y del RTC (3 min), activos desde el comienzo
├── RTC DS3231 (I2C): si falla, se reintenta y se sigue (no aborta)
├── MicroSD (SPI): se intenta montar siempre; DET (IO15) solo informa
├── errors.csv: RESET <motivo> fw=<versión> [etapa=...], antes de tocar la red
├── WiFi: 5 reintentos rápidos, después uno cada 30 s en segundo plano
├── Hora: NTP (se resincroniza cada hora y se copia al RTC); si no hay red, RTC;
│         si tampoco hay RTC, hora de compilación
├── Modbus RTU (UART1, 9600) — nivel + lluvia
├── DTU (UART2, 115200), si está habilitado
├── errors.csv: CONFIG <canales>, ESTADO
└── Tarea de la cámara (aparte, stack de 8 KB)

Loop principal (reloj del sistema, no el RTC)
├── ¿Empezó un slot nuevo de 5 min? (tolerancia de hasta 120 s de atraso)
│     ├── Leer nivel (Modbus FC03, esclavo 1, reg 0x0000) y lluvia (esclavo 2, reg 0x006F)
│     ├── Resetear el registro de lluvia (FC06) inmediatamente después de leerlo
│     ├── Guardar en /datalog.csv
│     ├── Enviar el dato nuevo:
│     │     1. WiFi: POST d=<unix>,<lluvia>,<nivel> a URL_DATOS_DTU
│     │        (con 3 fallos seguidos, 10 min directo al DTU)
│     │     2. si falla → DTU (mismo POST por el celular)
│     │     3. si falla → cola (/temp.csv, o RAM si no hay SD)
│     └── Avisar a la tarea de la cámara si toca foto
├── Vaciar la cola en segundo plano (reintentos de 10 s a 5 min;
│     un pendiente rechazado 3 veces va a /descarte.csv)
└── Cada hora: línea ESTADO, comparar reloj con RTC; reinicio si 6 h sin
      envíos exitosos o si queda poca memoria
```

### Captura y subida de fotos

En cada medición se evalúa si corresponde tomar una foto, con dos
frecuencias distintas según si el nivel de agua está subiendo:

- **Cada 5 minutos** (es decir, en cada medición) si el nivel subió **≥
  0.05 m** respecto a la medición anterior — ver más abajo por qué "subir"
  significa que el número *baja*.
- **Cada `FOTO_PROGRAMADA_INTERVALO_HORAS` horas** (4 por defecto), en el
  minuto en punto (00:00, 04:00, 08:00...) si el nivel no está subiendo —
  para no saturar de fotos idénticas cuando no hay evento.
- Además, siempre se toma una foto en la primera medición tras el arranque,
  para tener una referencia inmediata.

#### Por qué el disparador es el nivel y no la lluvia directamente

El campo `nivel` que reporta el sensor es la **distancia** del sensor
(montado arriba) a la superficie del agua — no la profundidad del agua.
Cuando el arroyo sube, esa distancia se achica, así que **el número de
`nivel` baja cuando el agua sube**. Es contraintuitivo si uno espera que
"más agua" signifique "número más alto".

Por eso el delta se calcula al revés de lo que parecería natural:

```c
delta_nivel = last_level_m - level_m;  // positivo = el agua esta subiendo
nivel_subiendo = (delta_nivel >= UMBRAL_SUBIDA_NIVEL_M);
```

`UMBRAL_SUBIDA_NIVEL_M` (0.05 m) se calibró con datos reales: el ruido
normal entre mediciones consecutivas (5 min) fue menor a 0.03 m, mientras
que una subida real registrada durante un evento de lluvia fue de 0.04 a
0.31 m en el mismo intervalo. `last_level_m` es una variable estática
dentro de `tomar_medicion()` que se actualiza al final de cada medición
**solo si la lectura de nivel fue válida** — si el sensor falló o dio un
valor fuera de rango ese ciclo, se conserva la última referencia válida en
vez de comparar contra un dato perdido.

Cuando toca foto, el flujo (`camera_capture.c`) es:

1. **Login DVRIP** contra la cámara (`dvrip_client`, TCP, `CAMERA_IP:CAMERA_PORT`,
   credenciales de `camera_config.h`).
2. **Snapshot** del canal principal (canal 0), recibido directo en un
   buffer en RAM (`malloc`, 128 KB) — la captura en sí no pasa por la SD.
3. **Respaldo en SD**: el buffer ya capturado se guarda siempre en
   `/sdcard/fotos/<timestamp_unix>_<tipo>.jpg`, **antes** de intentar
   subirlo — haya o no conectividad. Ver el detalle de esta política en
   [Respaldo de fotos en SD](#respaldo-de-fotos-en-sd-sin-reintento) más
   abajo.
4. **Subida** del JPEG por `POST multipart/form-data` a `PHP_UPLOAD_URL`
   (`insertarImagen.php`), con los campos:
   - `timestamp`: epoch Unix (segundos), no el string legible
   - `tipo`: `"lluvia"` o `"programada"` según el motivo de la captura
     (el nombre del campo no cambió; una subida real de nivel se sigue
     categorizando como `"lluvia"`, que es la señal más directa de un
     evento)
   - `imagen`: el archivo JPEG

   La subida escribe el body parte por parte directo al socket HTTP con
   `esp_http_client_write()` (streaming, sin armar un buffer contiguo con
   la imagen duplicada). Esto es deliberado: **el ESP32-S3 de esta placa no
   tiene PSRAM habilitada**, así que solo cuenta con la SRAM interna del
   chip — duplicar un JPEG de 40-100 KB para armar el multipart en un solo
   buffer contiguo no entra cómodamente en ese presupuesto de memoria junto
   con el resto de la pila de red y FreeRTOS. El servidor debe responder
   `200 OK` con cuerpo `OK:<id>`.

Si la captura o la subida fallan, se registra `CAMARA_ERROR` en
`/errors.csv`. La cámara funciona en su propia tarea desde la versión 1.1,
así que una cámara que no responde no frena las mediciones ni los envíos.
En la versión original sí los frenaba: provocó cientos de reinicios por
watchdog.

### Respaldo de fotos en SD (sin reintento)

Cada foto capturada se guarda **siempre** en `/sdcard/fotos/`, haya
podido subirse al servidor o no. A diferencia de `/temp.csv` (que sí
reintenta indefinidamente los datos de sensores hasta poder mandarlos),
**las fotos no tienen ningún mecanismo de reintento ni sincronización
posterior**: si la subida de una foto falla, esa foto en particular queda
guardada en la SD para siempre y el firmware se olvida de ella por
completo — no hay ningún código que vuelva a intentar subirla, ni ahora
ni cuando vuelva la conectividad. La única forma de recuperarla es
sacando la SD manualmente.

La carpeta `/sdcard/fotos/` se crea una sola vez al arrancar (`init_all()`
en `main.c`) si todavía no existe.

> ⚠️ **Nota de mantenimiento**: `/sdcard/fotos/` no tiene ninguna
> limpieza automática — va a acumular tamaño indefinidamente mientras la
> estación esté en operación (cada foto son ~40-100 KB). Revisar el
> espacio libre de la SD periódicamente, y tener presente que cualquier
> foto que haya fallado en subirse solo existe ahí — recuperarla requiere
> sacar la SD físicamente y copiarla a mano.

### El protocolo DVRIP y por qué se eligió

La cámara es una IP genérica de las que se venden bajo marcas como
iCSee/XMEye, con firmware derivado de plataformas Hisilicon estilo Hi3520.
No expone un stack de video estándar utilizable desde un microcontrolador;
antes de llegar a DVRIP se probaron y descartaron:

- **RTSP + H.264**: es el camino "correcto" para video, pero implica
  decodificar (o al menos parsear/reempaquetar) un stream H.264 para
  extraer un frame — inviable en un microcontrolador sin un decodificador
  de hardware dedicado.
- **HTTP CGI simple** (del estilo `/cgi-bin/snapshot.cgi`): esta cámara en
  particular no lo soporta; responde literalmente `"Not support GET/POST
  method"` ante esas rutas.
- **ONVIF**: no queda expuesto en el puerto estándar de este firmware, no
  es una opción utilizable tal como está configurada la cámara.

Lo que sí funciona es **DVRIP**: un protocolo binario propietario (usado
también por NVRs/DVRs de la misma familia de fabricantes), sobre TCP,
puerto **34567**. No hay una librería oficial ni SDK público — la
implementación en `components/dvrip_client/` se hizo por ingeniería
inversa, tomando como referencia el comportamiento de la librería Python
`python-dvr` (`dvrip.py`), reimplementada desde cero en C puro para
ESP-IDF. Solo cubre lo que este proyecto necesita:

- **Login** (`dvrip_login()`): arma un JSON de login (`EncryptType: MD5`,
  `LoginType: DVRIP-Web`) con el password hasheado con el esquema propio de
  XMEye (no es MD5 estándar del password: se calcula el MD5 del password y
  después se recombinan pares de bytes del digest en un alfabeto reducido,
  replicando exactamente lo que hace `dvrip.py`). La cámara responde con un
  `SessionID` que se reutiliza en los comandos siguientes.
- **Snapshot** (`dvrip_snapshot()`): arma a mano el comando `OPSNAP`
  (`msg_id` 1560, `{"Name":"OPSNAP","SessionID":"0x...","OPSNAP":{"Channel":0}}`)
  y lee la respuesta binaria del socket hasta reconstruir un JPEG completo
  (valida que arranque con la firma `FF D8 FF`).

Como header aparte, el cliente trae **su propia implementación de MD5**
(dominio público, basada en RFC 1321) en vez de usar `mbedtls/md5.h`: en
la versión de ESP-IDF/mbedtls usada en este proyecto ese header cambió de
ubicación/quedó deprecado, y en vez de acoplar `dvrip_client` a ese detalle
cambiante se optó por dejarlo autocontenido.

---

## Archivos en MicroSD

| Archivo | Contenido |
|---------|-----------|
| `/datalog.csv` | Registro histórico completo de mediciones (`Timestamp,Lluvia_mm,Nivel_m`) |
| `/temp.csv` | Cola de mediciones pendientes de envío (WiFi o DTU) |
| `/descarte.csv` | Pendientes que el servidor rechazó 3 veces (siguen también en `datalog.csv`) |
| `/errors.csv` | Eventos: arranques, estado de cada hora, fallos de canales, RTC, SD, Modbus, cámara. Ver [Eventos de `errors.csv`](#eventos-de-errorscsv) |
| `/fotos/AAAAMM/<timestamp>_<tipo>.jpg` | Respaldo de cada foto capturada, suba o no al servidor — [sin reintento](#respaldo-de-fotos-en-sd-sin-reintento), crece sin límite |

Formato de `/datalog.csv`:
```
Timestamp,Lluvia_mm,Nivel_m
2026-05-22 17:41:00,1.5,0.842
```

`-1.0` es el valor centinela para un sensor no disponible en esa medición
(internamente sigue siendo `NaN`, pero se guarda como `-1.0` en el CSV y en
el envío al servidor).

---

## Compilar y flashear

En Windows, con **ESP-IDF v6.1** instalado con el instalador oficial de Espressif (EIM).

```powershell
# Activar el entorno de ESP-IDF (en cada terminal nueva)
. C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1

# Entrar al proyecto (la ruta no puede tener espacios: ESP-IDF no las admite)
cd C:\dev\<carpeta-del-repo>\esp32s3_lluvia_nivel

# Crear y completar camera_config.h (una sola vez, ver más arriba)
copy main\camera_config.h.example main\camera_config.h

# Solo la primera vez, en una copia sin sdkconfig: elegir el chip
idf.py set-target esp32s3

# Compilar
idf.py build
```

**Para grabar una estación, usar los scripts de `campo/`** y no `idf.py flash monitor`. Ver [Scripts de campo](#scripts-de-campo).

---

## Scripts de campo

En `campo/`, para PowerShell en Windows. Guardan todo en `visitas\<fecha>\`, una carpeta al lado del repo y fuera de él, porque los respaldos tienen claves. Por ejemplo, con el repo en `C:\dev\mburicao\firmware`, queda en `C:\dev\mburicao\visitas`. Con la variable de entorno `MBURICAO_CAMPO` se puede elegir otra carpeta.

| Script | Qué hace |
|---|---|
| `1_monitor_sin_reset.ps1 COMx` | Muestra la consola del ESP **sin reiniciarlo**. Es lo primero que hay que hacer en una estación que dejó de enviar: es la única forma de ver en qué estado quedó |
| `2_respaldar_flash.ps1 COMx` | Lee la flash completa, la verifica y guarda su huella SHA-256. Detiene el ESP |
| `3_copiar_sd.ps1 E:` | Copia la microSD sin modificarla, guarda huellas y muestra un resumen (`revisar_sd.ps1`) |
| `4_grabar_firmware_nuevo.ps1 COMx` | Compila y graba el perfil de la estación. Se niega a grabar si ese día no hay un respaldo de la flash verificado |
| `5_restaurar_respaldo.ps1 COMx` | Vuelve a grabar el respaldo del día |
| `reiniciar_esp.ps1 COMx` | Reinicia el ESP por watchdog |

**ESP32-S3 por el USB nativo (USB-Serial/JTAG):** el reinicio que hacen `idf.py flash` o el monitor, por la línea RTS, deja el chip en **modo descarga** (`waiting for download`) y el firmware no arranca. Los scripts reinician con `esptool --after watchdog-reset`, que sí arranca el firmware. A mano:

```powershell
python -m esptool --chip esp32s3 -p COMx --after watchdog-reset flash-id
```

---

## Eventos de `errors.csv`

| Evento | Significado |
|---|---|
| `RESET,<motivo> fw=<versión> [etapa=<etapa>]` | Arranque. Se escribe apenas se monta la SD. Motivos: `POWERON` (encendido), `TASK_WDT`, `INT_WDT`, `PANIC`, `BROWNOUT` (falla), `OTHER_WDT` (el watchdog del RTC sacó al ESP de un cuelgue). Si fue por falla, `etapa` dice dónde estaba |
| `ESTADO,up=… heap=… cola=… wifi=ok/fallos dtu=ok/fallos reloj=… sd=…` | Resumen de cada hora. **Si deja de aparecer, el ESP no está corriendo** |
| `CONFIG` | Canales activos al arrancar |
| `WIFI_FALLO` / `WIFI_RECUPERADO`, `DTU_FALLO` / `DTU_RECUPERADO` | Comienzo y fin de las rachas de fallos de cada canal |
| `WIFI_PRIMERA_RESPUESTA`, `DTU_PRIMERA_RESPUESTA` | Primera respuesta del servidor después de arrancar |
| `RTC_ERROR`, `RTC_SOSPECHOSO`, `RELOJ_AJUSTE_RTC`, `RTC_SET_NTP` | Reloj: fallas del RTC y ajustes por NTP |
| `REINICIO`, `REINICIO_HEAP` | Reinicio por autoprotección: 6 h sin envíos exitosos, o poca memoria |
| `COLA_DESCARTE`, `COLA_RAM_LLENA`, `SD_ERROR`, `SD_RECUPERADA` | Cola de pendientes y SD |
| `MODBUS_ERROR`, `RAW_FUERA_RANGO` | Sensores |
| `CAMARA_ERROR` | Foto fallida. No afecta a los datos |

---

## Lecciones de campo

Aprendidas en la estación del arroyo Mburicao, en 2026:

- **Antes de tocar una estación que dejó de enviar, mirar la consola sin reiniciar** (`campo/1_monitor_sin_reset.ps1`). Cualquier reinicio borra el estado en que quedó el ESP.
- **Un ESP alimentado por una UPS puede quedar trabado por días.** Sin UPS, el próximo corte de luz lo reiniciaría. Con UPS nada lo reinicia, salvo un watchdog de hardware. Por eso los watchdogs están activos desde el arranque, y el del RTC cubre cuelgues que el de tareas no ve.
- **La línea `ESTADO` de cada hora** distingue un ESP que corre y no puede enviar (hay `ESTADO`) de uno detenido (no hay nada).
- **No leer el RTC en cada vuelta del lazo:** si el I2C falla, el lazo queda mudo. El firmware programa las mediciones con el reloj del sistema y usa NTP; el RTC sirve al arrancar sin red.
- **La cámara en su propia tarea:** una cámara que no responde no debe frenar las mediciones.
- **Servidor:** proteger el PHP que recibe los datos con un token (`DATA_UPLOAD_TOKEN`), usar un usuario de MySQL que solo pueda insertar en la tabla, y no exponer el puerto de MySQL (3306) a internet.

---

## Dependencias IDF

- `driver`, `esp_driver_uart`, `esp_driver_gpio`, `esp_driver_i2c`
- `fatfs`, `sdmmc`, `esp_driver_sdspi`
- `esp_wifi`, `esp_event`, `esp_netif`, `nvs_flash` (conexión WiFi)
- `esp_http_client` (subida de fotos por HTTP; trae `mbedtls`/`esp-tls` de forma transitiva)
- `lwip` (socket TCP crudo del cliente DVRIP — no depende de `mbedtls`, ver nota sobre el MD5 propio más arriba)
- `freertos`, `log`, `esp_common`

---

*PCB fabricado en JLCPCB — ESP32-S3-WROOM-1*

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "rtc.h"
#include "sdcard.h"
#include "modbus_rtu.h"
#include "dtu.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>
#include "esp_task_wdt.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "hal/wdt_hal.h"
#include "soc/rtc.h"
#include "esp_netif_sntp.h"
#include "camera_capture.h"
#include "wifi_init.h"
#include "envio_wifi.h"
#include "config_secretos.h"

static const char *TAG = "MAIN";

#define FW_VERSION "1.4-wifi"

// ── Configuración ─────────────────────────────────────────────
#define MEASUREMENT_PERIOD_SEC      CONFIG_ESTACION_PERIODO_SEG
// Un slot se mide aunque el loop llegue tarde; antes eran 2 s y cualquier
// envío lento justo en el borde del slot hacía perder la medición entera
#define MAX_EXECUTION_LAG_SEC       (MEASUREMENT_PERIOD_SEC / 2 < 120 ? MEASUREMENT_PERIOD_SEC / 2 : 120)
#define LOOP_IDLE_MS                100
#define SERVER_TIME_OFFSET_SEC      10800   // UTC-3 Paraguay (hora local = UTC - 3 h)
#define RTC_SET_FROM_COMPILE_AT_STARTUP true
#define INTER_REQUEST_GAP_MS        50

// Valores fijos para CONFIG_ESTACION_SENSORES_SIMULADOS (solo laboratorio)
#define SIM_LLUVIA_MM               0.0f
#define SIM_NIVEL_M                 1.234f
#define FOTO_PROGRAMADA_INTERVALO_HORAS 4

// Subida minima de nivel entre mediciones (5 min) que dispara la foto rapida
#define UMBRAL_SUBIDA_NIVEL_M 0.05f

// Sin NTP, fuerza el ajuste del RTC a la hora de compilacion aunque parezca
// valido. Usar una sola vez y volver a false.
#define FORZAR_RESYNC_RTC_UNA_VEZ false

#define MAIN_LOG_FILE    "/datalog.csv"
#define TEMP_QUEUE_FILE  "/temp.csv"
#define DEAD_QUEUE_FILE  "/descarte.csv"
#define CSV_HEADER       "Timestamp,Lluvia_mm,Nivel_m"
#define ERROR_LOG_FILE   "/errors.csv"
#define ERROR_CSV_HEADER "Timestamp,Event,Detail"

// Cola de pendientes (temp.csv)
#define COLA_REINTENTO_MIN_MS       10000           // primer reintento tras un fallo
#define COLA_REINTENTO_MAX_MS       (5 * 60 * 1000) // tope del backoff
#define COLA_DRENAJE_MS             1000            // pausa entre envíos exitosos
#define COLA_FALLOS_PARA_DESCARTE   3               // fallos del primer pendiente con el enlace OK

// Reloj
#define RELOJ_CHEQUEO_MS            (60 * 60 * 1000) // comparar sistema vs RTC cada hora
#define RELOJ_TOLERANCIA_SEC        2
#define RELOJ_MAX_CORRECCION_SEC    300              // saltos mayores desde el RTC son sospechosos
#define NTP_ESPERA_INICIAL_MS       10000
#define NTP_VIGENCIA_MS             (2 * 60 * 60 * 1000)

// Autoprotección
#define SIN_ENVIO_REINICIO_MS       (6LL * 60 * 60 * 1000) // reiniciar si no hubo envíos OK en 6 h
#define HEAP_MINIMO_REINICIO        (16 * 1024)
#define ESTADO_INTERVALO_MS         (60 * 60 * 1000)       // línea ESTADO en errors.csv
#define CANAL_LOG_CADA_N_FALLOS     50

// Si el WiFi falla varias veces seguidas y hay DTU, se va directo al DTU un rato
#define WIFI_FALLOS_PARA_PAUSA      3
#define WIFI_PAUSA_MS               (10 * 60 * 1000)

// Remontaje de la SD: como mucho un intento por minuto
#define SD_REMONTAJE_INTERVALO_MS   60000

// Cámara
#define CAMARA_STACK                8192
#define FOTO_INICIAL_REINTENTO_MS   (30 * 60 * 1000)

// ── Estado global ─────────────────────────────────────────────
static time_t last_slot_epoch = 0;

// Cola en RAM para /datalog.csv mientras la SD no esta disponible
#define RAM_QUEUE_MAX   60
#define CSV_LINE_MAX    80

static bool sd_available  = false;
static char ram_queue[RAM_QUEUE_MAX][CSV_LINE_MAX];
static int  ram_queue_len = 0;
static int64_t ultimo_remontaje_ms = -SD_REMONTAJE_INTERVALO_MS;

// Pendientes de envío en RAM cuando no hay SD (buffer circular; si se llena
// se pierde el más viejo, que igual queda en datalog si la SD vuelve)
#define RAM_PEND_MAX    96
static char     ram_pend[RAM_PEND_MAX][CSV_LINE_MAX];
static int      ram_pend_ini = 0;
static int      ram_pend_len = 0;
static uint32_t ram_pend_perdidos = 0;

typedef enum { RELOJ_NINGUNO, RELOJ_COMPILACION, RELOJ_RTC, RELOJ_NTP } fuente_reloj_t;
static fuente_reloj_t fuente_reloj = RELOJ_NINGUNO;
static volatile bool  ntp_pendiente = false;   // lo levanta el callback de SNTP
static int64_t        ultimo_ntp_ms = -1;
static int64_t        ultimo_chequeo_reloj_ms = 0;

// Estadísticas por canal de envío
typedef struct {
    const char *nombre;
    uint32_t ok;
    uint32_t fallos;
    uint32_t seguidos;
    bool     primera_respuesta;
} canal_t;

static canal_t canal_wifi = { .nombre = "WIFI" };
static canal_t canal_dtu  = { .nombre = "DTU"  };

static int64_t  ultimo_envio_ok_ms = 0;   // cualquier canal
static uint32_t envios_ok = 0;            // cualquier canal
#if ENVIO_WIFI_ACTIVO
static int64_t  wifi_pausa_hasta_ms = 0;
#endif

static int64_t proximo_intento_cola_ms = 0;
static int64_t espera_cola_ms = COLA_REINTENTO_MIN_MS;
static int     fallos_cabeza = 0;
static int64_t primer_fallo_cabeza_ms = 0;

static int64_t ultimo_estado_ms = 0;

typedef struct {
    time_t ts;
    bool   lluvia;
} pedido_foto_t;

static QueueHandle_t  cola_fotos = NULL;
static volatile bool  camara_ocupada = false;
static volatile bool  primera_foto_hecha = false;

static const char *fuente_reloj_str(fuente_reloj_t f)
{
    switch (f) {
        case RELOJ_COMPILACION: return "COMPILACION";
        case RELOJ_RTC:         return "RTC";
        case RELOJ_NTP:         return "NTP";
        default:                return "NINGUNO";
    }
}

static int64_t millis(void)
{
    return esp_timer_get_time() / 1000;
}

// ── Vigilancia: watchdog de tareas + watchdog del RTC ──────────
// El de tareas (60 s, con reinicio) se activa al entrar en app_main, antes
// de inicializar nada: hasta la 1.3 recién se activaba al terminar el
// arranque y un cuelgue durante el arranque dejaba la estación muda.
// El del RTC lo deja corriendo el bootloader
// (CONFIG_BOOTLOADER_WDT_DISABLE_IN_USER_CODE=y): cubre el tramo entre el
// bootloader y app_main y cualquier cuelgue que el de tareas no detecte,
// reiniciando el chip completo. Su plazo es mayor para que actúe primero el
// de tareas, que deja el motivo en errors.csv.
#define TWDT_TIMEOUT_MS   60000
#define RWDT_TIMEOUT_MS   (3 * 60 * 1000)

static void rwdt_configurar(void)
{
#if CONFIG_BOOTLOADER_WDT_DISABLE_IN_USER_CODE
    wdt_hal_context_t ctx = RWDT_HAL_CONTEXT_DEFAULT();
    uint32_t ticks = (uint32_t)((uint64_t)RWDT_TIMEOUT_MS * rtc_clk_slow_freq_get_hz() / 1000ULL);
    wdt_hal_write_protect_disable(&ctx);
    wdt_hal_feed(&ctx);
    // Misma etapa y acción que dejó el bootloader: solo cambia el plazo
    wdt_hal_config_stage(&ctx, WDT_STAGE0, ticks, WDT_STAGE_ACTION_RESET_RTC);
    wdt_hal_write_protect_enable(&ctx);
#endif
}

static void vigilancia_alimentar(void)
{
    esp_task_wdt_reset();
#if CONFIG_BOOTLOADER_WDT_DISABLE_IN_USER_CODE
    wdt_hal_context_t ctx = RWDT_HAL_CONTEXT_DEFAULT();
    wdt_hal_write_protect_disable(&ctx);
    wdt_hal_feed(&ctx);
    wdt_hal_write_protect_enable(&ctx);
#endif
}

// ── Etapa en curso, conservada en memoria RTC ──────────────────
// Sobrevive a los reinicios por watchdog o pánico (no al corte de energía):
// si la ejecución anterior se reinició sola, la línea RESET dice en qué
// etapa estaba.
typedef enum {
    ETAPA_INICIO = 0, ETAPA_RTC, ETAPA_SD, ETAPA_WIFI, ETAPA_NTP,
    ETAPA_MODBUS_DTU, ETAPA_CAMARA, ETAPA_MEDICION, ETAPA_COLA,
    ETAPA_RELOJ, ETAPA_ESPERA, ETAPA_CANTIDAD
} etapa_t;

static const char *const ETAPA_NOMBRE[ETAPA_CANTIDAD] = {
    "inicio", "rtc", "sd", "wifi", "ntp", "modbus_dtu", "camara",
    "medicion", "cola", "reloj", "espera",
};

#define ETAPA_MAGICO 0x4D425234u
static RTC_NOINIT_ATTR uint32_t etapa_magico;
static RTC_NOINIT_ATTR uint32_t etapa_actual;
static uint32_t etapa_previa = ETAPA_CANTIDAD;   // ETAPA_CANTIDAD = desconocida

static void etapa(etapa_t e)
{
    etapa_actual = (uint32_t)e;
    etapa_magico = ETAPA_MAGICO;
}

// ── Tiempo: el reloj del sistema guarda UTC; los textos usan hora local ──
static bool epoch_valido(time_t t)
{
    // 2024-01-01 .. 2099-12-31
    return t >= 1704067200LL && t < 4102444800LL;
}

static void epoch_a_local(time_t utc, struct tm *out)
{
    time_t local = utc - SERVER_TIME_OFFSET_SEC;
    gmtime_r(&local, out);
}

static void format_timestamp(time_t utc, char *buf, size_t len, char sep)
{
    struct tm tm;
    epoch_a_local(utc, &tm);
    snprintf(buf, len, "%04d-%02d-%02d%c%02d:%02d:%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, sep,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
}

// ── Epoch Unix real ───────────────────────────────────────────
static uint32_t datetime_to_unix(const ds3231_datetime_t *dt)
{
    uint16_t year  = 2000 + dt->anio;
    uint16_t month = dt->mes;
    uint16_t day   = dt->fecha;

    if (month < 3) { year--; month += 12; }
    uint32_t days = 365 * year + year/4 - year/100 + year/400
                  + (153 * month - 457) / 5
                  + day - 719469;

    return days * 86400
         + dt->horas   * 3600
         + dt->minutos * 60
         + dt->segundos;
}

static void reloj_fijar(time_t utc, fuente_reloj_t fuente)
{
    struct timeval tv = { .tv_sec = utc, .tv_usec = 0 };
    settimeofday(&tv, NULL);
    fuente_reloj = fuente;
}

// El DS3231 guarda hora local; devuelve el epoch UTC equivalente
static esp_err_t rtc_leer_epoch(time_t *out)
{
    ds3231_datetime_t dt;
    esp_err_t ret = ds3231_get_datetime(&dt);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "RTC fallo (%s) — intentando recuperar bus I2C", esp_err_to_name(ret));
        ds3231_recover_bus();
        vTaskDelay(pdMS_TO_TICKS(20));
        ret = ds3231_get_datetime(&dt);
        if (ret != ESP_OK) return ret;
    }

    time_t t = (time_t)datetime_to_unix(&dt) + SERVER_TIME_OFFSET_SEC;
    if (!epoch_valido(t)) {
        ESP_LOGW(TAG, "RTC con fecha invalida: 20%02d-%02d-%02d", dt.anio, dt.mes, dt.fecha);
        return ESP_ERR_INVALID_RESPONSE;
    }
    *out = t;
    return ESP_OK;
}

static esp_err_t rtc_escribir_epoch(time_t utc)
{
    struct tm tm;
    epoch_a_local(utc, &tm);
    ds3231_datetime_t dt = {
        .anio     = (uint8_t)(tm.tm_year + 1900 - 2000),
        .mes      = (uint8_t)(tm.tm_mon + 1),
        .fecha    = (uint8_t)tm.tm_mday,
        .horas    = (uint8_t)tm.tm_hour,
        .minutos  = (uint8_t)tm.tm_min,
        .segundos = (uint8_t)tm.tm_sec,
        .dia      = (uint8_t)(tm.tm_wday == 0 ? 7 : tm.tm_wday),
    };
    esp_err_t ret = ds3231_set_datetime(&dt);
    if (ret != ESP_OK) {
        ds3231_recover_bus();
        ret = ds3231_set_datetime(&dt);
    }
    return ret;
}

// ── Construir línea CSV ───────────────────────────────────────
static void build_csv_line(const char *timestamp, float rain_mm, float level_m,
                            char *buf, size_t len)
{
    // -1.0 = sensor no disponible
    char rain_str[16];
    char level_str[16];

    if (isnan(rain_mm))  snprintf(rain_str,  sizeof(rain_str),  "-1.0");
    else                 snprintf(rain_str,  sizeof(rain_str),  "%.1f", rain_mm);

    if (isnan(level_m))  snprintf(level_str, sizeof(level_str), "-1.0");
    else                 snprintf(level_str, sizeof(level_str), "%.3f", level_m);

    snprintf(buf, len, "%s,%s,%s", timestamp, rain_str, level_str);
}

// Copia texto apto para una celda CSV: sin comas, saltos ni bytes raros
static void sanear(const char *in, char *out, size_t len)
{
    size_t j = 0;
    for (size_t i = 0; in[i] != '\0' && j + 1 < len; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == ',' || c == '\r' || c == '\n' || c == '\t') out[j++] = ' ';
        else if (isprint(c))                                 out[j++] = (char)c;
        else                                                 out[j++] = '.';
    }
    out[j] = '\0';
}

// ── Log de errores en /errors.csv ─────────────────────────────
// Se llama desde la tarea principal y desde la de la cámara: usa solo el
// reloj del sistema (nunca el I2C) y la SD a través de su mutex.
static void log_error(const char *event, const char *detail)
{
    char ts[32];
    time_t ahora = time(NULL);
    if (epoch_valido(ahora)) format_timestamp(ahora, ts, sizeof(ts), 'T');
    else                     snprintf(ts, sizeof(ts), "0000-00-00T00:00:00");

    char line[240];
    snprintf(line, sizeof(line), "%s,%s,%s", ts, event, detail);
    if (!sd_available || sdcard_append_line(ERROR_LOG_FILE, line) != ESP_OK) {
        ESP_LOGE(TAG, "errors.csv no disponible — evento: %s %s", event, detail);
        return;
    }
    ESP_LOGW(TAG, "[ERROR LOG] %s", line);
}

// ── Pendientes en RAM (sin SD) ────────────────────────────────
static void ram_pend_agregar(const char *line)
{
    if (ram_pend_len == RAM_PEND_MAX) {
        ram_pend_ini = (ram_pend_ini + 1) % RAM_PEND_MAX;
        ram_pend_len--;
        ram_pend_perdidos++;
    }
    int idx = (ram_pend_ini + ram_pend_len) % RAM_PEND_MAX;
    snprintf(ram_pend[idx], CSV_LINE_MAX, "%s", line);
    ram_pend_len++;
    ESP_LOGW(TAG, "Pendiente guardado en RAM (%d/%d)", ram_pend_len, RAM_PEND_MAX);
}

static void ram_pend_quitar_primero(void)
{
    if (ram_pend_len == 0) return;
    ram_pend_ini = (ram_pend_ini + 1) % RAM_PEND_MAX;
    ram_pend_len--;
}

// ── Volcar colas RAM a la SD cuando vuelve a estar disponible ──
static void sd_flush_ram_queue(void)
{
    for (int i = 0; i < ram_queue_len; i++)
        sdcard_append_line(MAIN_LOG_FILE, ram_queue[i]);
    if (ram_queue_len > 0)
        ESP_LOGI(TAG, "SD recuperada — %d entradas volcadas de RAM", ram_queue_len);
    ram_queue_len = 0;

    int volcados = 0;
    while (ram_pend_len > 0 &&
           sdcard_append_line(TEMP_QUEUE_FILE, ram_pend[ram_pend_ini]) == ESP_OK) {
        ram_pend_quitar_primero();
        volcados++;
    }
    if (volcados > 0)
        ESP_LOGI(TAG, "SD recuperada — %d pendientes pasados de RAM a temp.csv", volcados);
}

static void sd_preparar_archivos(void)
{
    sdcard_ensure_file(MAIN_LOG_FILE, CSV_HEADER);
    sdcard_recover_queue(TEMP_QUEUE_FILE);
    sdcard_ensure_file(TEMP_QUEUE_FILE, CSV_HEADER);
    sdcard_ensure_file(DEAD_QUEUE_FILE, CSV_HEADER);
    sdcard_ensure_file(ERROR_LOG_FILE, ERROR_CSV_HEADER);
    sdcard_mkdir("/fotos");
}

static void guardar_en_ram(const char *path, const char *line)
{
    if (strcmp(path, TEMP_QUEUE_FILE) == 0) {
        ram_pend_agregar(line);
    } else if (strcmp(path, MAIN_LOG_FILE) == 0 && ram_queue_len < RAM_QUEUE_MAX) {
        snprintf(ram_queue[ram_queue_len++], CSV_LINE_MAX, "%s", line);
        ESP_LOGW(TAG, "SD no disponible — dato en RAM (%d/%d)", ram_queue_len, RAM_QUEUE_MAX);
    } else {
        ESP_LOGE(TAG, "SD no disponible — dato perdido (%s)", path);
    }
}

// ── Escritura SD con reintento tras remount y respaldo en RAM ──
static esp_err_t sd_append_safe(const char *path, const char *line)
{
    // Sin SD, no intentar montarla en cada escritura (cada intento tarda)
    if (!sd_available && millis() - ultimo_remontaje_ms < SD_REMONTAJE_INTERVALO_MS) {
        guardar_en_ram(path, line);
        return ESP_FAIL;
    }

    // Toda la secuencia (incluido el remontaje) bajo el mutex de la SD
    if (!sdcard_lock()) {
        guardar_en_ram(path, line);
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t r = ESP_FAIL;
    if (!sd_available) {
        ultimo_remontaje_ms = millis();
        if (sdcard_remount() == ESP_OK) {
            sd_available = true;
            sd_preparar_archivos();
            sd_flush_ram_queue();
            log_error("SD_RECUPERADA", path);
        } else {
            guardar_en_ram(path, line);
            sdcard_unlock();
            return ESP_FAIL;
        }
    }

    r = sdcard_append_line(path, line);
    if (r != ESP_OK) {
        log_error("SD_ERROR", path);
        ESP_LOGW(TAG, "Error SD — intentando remontar");
        sdcard_unmount();
        sd_available = false;
        vTaskDelay(pdMS_TO_TICKS(500));
        ultimo_remontaje_ms = millis();
        if (sdcard_remount() != ESP_OK) {
            guardar_en_ram(path, line);
            sdcard_unlock();
            return ESP_FAIL;
        }
        sd_available = true;
        sd_preparar_archivos();
        sd_flush_ram_queue();
        r = sdcard_append_line(path, line);
    }

    sdcard_unlock();
    return r;
}

// ── Envío: WiFi primero, DTU como respaldo ────────────────────
static void registrar_resultado(canal_t *c, bool ok, const char *response)
{
    char evento[32];
    char detalle[96];
    if (ok) {
        c->ok++;
        envios_ok++;
        ultimo_envio_ok_ms = millis();
        if (c->seguidos > 0) {
            snprintf(evento, sizeof(evento), "%s_RECUPERADO", c->nombre);
            snprintf(detalle, sizeof(detalle), "tras %lu fallos seguidos",
                     (unsigned long)c->seguidos);
            log_error(evento, detalle);
        }
        c->seguidos = 0;
        if (!c->primera_respuesta) {
            // Deja en la SD un ejemplo de lo que contesta el servidor
            char resp[64];
            sanear(response, resp, sizeof(resp));
            snprintf(evento, sizeof(evento), "%s_PRIMERA_RESPUESTA", c->nombre);
            log_error(evento, resp);
            c->primera_respuesta = true;
        }
    } else {
        c->fallos++;
        c->seguidos++;
        if (c->seguidos == 1 || c->seguidos % CANAL_LOG_CADA_N_FALLOS == 0) {
            char resp[64];
            sanear(response[0] ? response : "sin respuesta", resp, sizeof(resp));
            snprintf(evento, sizeof(evento), "%s_FALLO", c->nombre);
            snprintf(detalle, sizeof(detalle), "fallo %lu: %s",
                     (unsigned long)c->seguidos, resp);
            log_error(evento, detalle);
        }
    }
}

#if ENVIO_DTU_ACTIVO
static bool enviar_dtu(uint32_t unix_ts, const char *rain_str, const char *level_str)
{
    // Mismo formato que el firmware original: el servidor ya lo entiende
    char payload[80];
    snprintf(payload, sizeof(payload), "d=%lu,%s,%s", (unsigned long)unix_ts, rain_str, level_str);

    char response[256] = {0};
    int bytes = dtu_send_and_receive(payload, response, sizeof(response));

    bool ok;
    if (bytes <= 0) {
        ESP_LOGW(TAG, "Sin respuesta del DTU");
        ok = false;
    } else if (strstr(response, "ERROR") || strstr(response, "FAIL")) {
        ESP_LOGW(TAG, "DTU respondio error: %s", response);
        ok = false;
    } else {
        ESP_LOGI(TAG, "DTU respuesta: %s", response);
        ok = true;
    }

    registrar_resultado(&canal_dtu, ok, response);
    return ok;
}
#endif

static const char *reset_reason_str(esp_reset_reason_t reason);

static bool send_to_server(const char *timestamp, float rain_mm, float level_m)
{
    ds3231_datetime_t dt = {0};
    sscanf(timestamp, "20%hhu-%hhu-%hhu %hhu:%hhu:%hhu",
           &dt.anio, &dt.mes, &dt.fecha,
           &dt.horas, &dt.minutos, &dt.segundos);

    uint32_t unix_ts = datetime_to_unix(&dt) + SERVER_TIME_OFFSET_SEC;

    char rain_str[16];
    char level_str[16];

    if (isnan(rain_mm))  snprintf(rain_str,  sizeof(rain_str),  "-1.0");
    else                 snprintf(rain_str,  sizeof(rain_str),  "%.1f", rain_mm);

    if (isnan(level_m))  snprintf(level_str, sizeof(level_str), "-1.0");
    else                 snprintf(level_str, sizeof(level_str), "%.3f", level_m);

#if ENVIO_WIFI_ACTIVO
    // Con DTU disponible, tras varios fallos seguidos el WiFi se saltea 10 min
    bool probar_wifi = !(ENVIO_DTU_ACTIVO && millis() < wifi_pausa_hasta_ms);
    if (probar_wifi) {
        char resp[96];
        bool ok = envio_wifi_enviar(unix_ts, rain_str, level_str,
                                    reset_reason_str(esp_reset_reason()), resp, sizeof(resp));
        registrar_resultado(&canal_wifi, ok, resp);
        if (ok) return true;
        if (ENVIO_DTU_ACTIVO && canal_wifi.seguidos >= WIFI_FALLOS_PARA_PAUSA) {
            wifi_pausa_hasta_ms = millis() + WIFI_PAUSA_MS;
        }
    }
#endif

#if ENVIO_DTU_ACTIVO
    return enviar_dtu(unix_ts, rain_str, level_str);
#else
    return false;
#endif
}

// ── Cámara en su propia tarea ─────────────────────────────────
// Antes la foto corría dentro del loop de medición con un stack de 3,5 KB:
// una cámara o un servidor lentos frenaban (o reiniciaban) las mediciones.
#if CAMARA_ACTIVA
static void tarea_camara(void *arg)
{
    pedido_foto_t p;
    for (;;) {
        if (xQueueReceive(cola_fotos, &p, portMAX_DELAY) != pdTRUE) continue;
        camara_ocupada = true;

        if (!wifi_esta_conectado()) {
            log_error("CAMARA_ERROR", "sin WiFi");
        } else {
            char ts[24];
            snprintf(ts, sizeof(ts), "%lld", (long long)p.ts);
            bool ok = capturar_y_subir_foto(NOMBRE_ESTACION, ts, p.lluvia);
            if (ok) {
                primera_foto_hecha = true;
            } else {
                log_error("CAMARA_ERROR", "captura o subida fallida");
            }
        }

        ESP_LOGI(TAG, "Tarea camara: stack libre minimo %u bytes",
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
        camara_ocupada = false;
    }
}
#endif

static void pedir_foto(time_t ts, bool lluvia)
{
    if (cola_fotos == NULL) return;
    pedido_foto_t p = { .ts = ts, .lluvia = lluvia };
    if (xQueueSend(cola_fotos, &p, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Camara ocupada — se omite esta foto");
    }
}

// ── Tomar y procesar medición ─────────────────────────────────
static void tomar_medicion(time_t slot)
{
    ESP_LOGI(TAG, "──────────────────────────────────");
    ESP_LOGI(TAG, "Iniciando medicion. Slot=%lld", (long long)slot);

#if CONFIG_ESTACION_SENSORES_SIMULADOS
    // Solo laboratorio (la opción depende de ESTACION_MODO_LAB): valores fijos
    // en lugar de Modbus, para probar el envío de punta a punta
    float level_m = SIM_NIVEL_M;
    float rain_mm = SIM_LLUVIA_MM;
    ESP_LOGW(TAG, "Sensores SIMULADOS: lluvia=%.1f nivel=%.3f", rain_mm, level_m);
#else
    // 1. Leer nivel
    float level_m = NAN;
    esp_err_t ret_level = modbus_read_level(&level_m);
    if (ret_level != ESP_OK) {
        log_error("MODBUS_ERROR", "nivel");
        ESP_LOGW(TAG, "Fallo lectura de nivel");
    } else {
        uint16_t raw_nivel = (uint16_t)(level_m * 1000.0f);
        if (raw_nivel > 10000) {
            char detail[24];
            snprintf(detail, sizeof(detail), "raw=%u", raw_nivel);
            log_error("RAW_FUERA_RANGO", detail);
            ESP_LOGW(TAG, "Raw nivel invalido (%u > 10000). Ignorando.", raw_nivel);
            level_m = NAN;
        }
    }

    vTaskDelay(pdMS_TO_TICKS(INTER_REQUEST_GAP_MS));

    // 2. Leer lluvia
    float rain_mm = NAN;
    esp_err_t ret_rain = modbus_read_rain(&rain_mm);
    if (ret_rain != ESP_OK) {
        log_error("MODBUS_ERROR", "lluvia");
        ESP_LOGW(TAG, "Fallo lectura de lluvia");
    } else {
        uint16_t raw_lluvia = (uint16_t)(rain_mm * 10.0f);
        if (raw_lluvia == 0xFFFF) {
            char detail[24];
            snprintf(detail, sizeof(detail), "raw=%u", raw_lluvia);
            log_error("RAW_FUERA_RANGO", detail);
            ESP_LOGW(TAG, "Raw lluvia invalido (0xFFFF). Ignorando.");
            rain_mm = NAN;
        }
    }

    // 3. Resetear el acumulado enseguida: antes se reseteaba después del envío
    //    y la foto (hasta ~1 min) y la lluvia caída en ese lapso se perdía
    if (!isnan(rain_mm)) {
        if (modbus_reset_rain() != ESP_OK) {
            log_error("MODBUS_ERROR", "reset_lluvia");
            ESP_LOGW(TAG, "No se pudo resetear registro de lluvia.");
        }
    } else {
        ESP_LOGW(TAG, "No se resetea lluvia porque la lectura no fue valida.");
    }
#endif

    // 4. Timestamp desde el reloj del sistema (no depende del I2C)
    time_t ahora = time(NULL);
    char timestamp[24];
    format_timestamp(ahora, timestamp, sizeof(timestamp), ' ');

    ESP_LOGI(TAG, "Medicion: %s → lluvia=%.1f mm  nivel=%.3f m (reloj: %s)",
             timestamp, rain_mm, level_m, fuente_reloj_str(fuente_reloj));

    // 5. Guardar en datalog siempre
    char csv_line[CSV_LINE_MAX];
    build_csv_line(timestamp, rain_mm, level_m, csv_line, sizeof(csv_line));
    sd_append_safe(MAIN_LOG_FILE, csv_line);

    // 6. Enviar el dato nuevo siempre, haya o no pendientes. Antes, con un
    //    solo pendiente en temp.csv no se enviaba nada nuevo, y si ese
    //    pendiente fallaba siempre la estación quedaba muda para siempre.
    if (send_to_server(timestamp, rain_mm, level_m)) {
        ESP_LOGI(TAG, "Enviado correctamente.");
    } else {
        ESP_LOGW(TAG, "Fallo envio. Guardando en temp.csv.");
        sd_append_safe(TEMP_QUEUE_FILE, csv_line);
        // No reintentar la cola enseguida contra un enlace que acaba de fallar
        int64_t minimo = millis() + COLA_REINTENTO_MIN_MS;
        if (proximo_intento_cola_ms < minimo) proximo_intento_cola_ms = minimo;
    }

    // 7. Foto: en cada medicion si el nivel sube, o cada
    //    FOTO_PROGRAMADA_INTERVALO_HORAS horas en punto.
    //    "nivel" es la distancia del sensor al agua: si el agua sube, baja.
    static float   last_level_m = NAN;
    static int64_t ultimo_intento_foto_inicial_ms = -1;

    bool nivel_subiendo = false;
    if (!isnan(last_level_m) && !isnan(level_m)) {
        float delta_nivel = last_level_m - level_m;  // positivo = el agua esta subiendo
        nivel_subiendo = (delta_nivel >= UMBRAL_SUBIDA_NIVEL_M);
    }

    struct tm slot_tm;
    epoch_a_local(slot, &slot_tm);
    bool toca_foto_programada = (slot_tm.tm_min == 0) &&
                                (slot_tm.tm_hour % FOTO_PROGRAMADA_INTERVALO_HORAS == 0);

    // La primera foto se reintenta cada 30 min (antes, cada 5 min sin fin)
    bool toca_foto_inicial = !primera_foto_hecha &&
        (ultimo_intento_foto_inicial_ms < 0 ||
         millis() - ultimo_intento_foto_inicial_ms >= FOTO_INICIAL_REINTENTO_MS);

    if (nivel_subiendo || toca_foto_programada || toca_foto_inicial) {
        if (toca_foto_inicial) ultimo_intento_foto_inicial_ms = millis();
        pedir_foto(ahora, nivel_subiendo);
    }

    // 8. Referencia para el proximo delta (solo lecturas validas)
    if (!isnan(level_m)) {
        last_level_m = level_m;
    }
}

// ── Primer pendiente: primero los de RAM, después temp.csv ─────
static bool cola_leer_primero(char *buf, size_t len, bool *en_ram)
{
    if (ram_pend_len > 0) {
        snprintf(buf, len, "%s", ram_pend[ram_pend_ini]);
        *en_ram = true;
        return true;
    }
    if (sd_available && sdcard_read_first_record(TEMP_QUEUE_FILE, buf, len) == ESP_OK) {
        *en_ram = false;
        return true;
    }
    return false;
}

static void cola_quitar_primero(bool en_ram)
{
    if (en_ram) ram_pend_quitar_primero();
    else        sdcard_remove_first_record(TEMP_QUEUE_FILE, CSV_HEADER);
}

// ── Mover un pendiente que el servidor rechaza siempre ─────────
static void descartar_cabeza(const char *record, bool en_ram, const char *motivo)
{
    if (sd_available) sdcard_append_line(DEAD_QUEUE_FILE, record);
    cola_quitar_primero(en_ram);

    char detalle[96];
    char rec[48];
    sanear(record, rec, sizeof(rec));
    snprintf(detalle, sizeof(detalle), "%s: %s", motivo, rec);
    log_error("COLA_DESCARTE", detalle);
}

// ── Procesar cola de pendientes ───────────────────────────────
static void procesar_cola(void)
{
    int64_t ahora_ms = millis();
    if (ahora_ms < proximo_intento_cola_ms) return;

    char record[CSV_LINE_MAX] = {0};
    bool en_ram = false;
    if (!cola_leer_primero(record, sizeof(record), &en_ram)) {
        fallos_cabeza = 0;
        espera_cola_ms = COLA_REINTENTO_MIN_MS;
        proximo_intento_cola_ms = ahora_ms + COLA_REINTENTO_MIN_MS;
        return;
    }

    ESP_LOGI(TAG, "Reintentando pendiente%s: %s", en_ram ? " (RAM)" : "", record);

    char timestamp[24] = {0};
    float rain_mm = NAN;
    float level_m = NAN;
    int parsed = sscanf(record, "%23[^,],%f,%f", timestamp, &rain_mm, &level_m);

    if (parsed < 2) {
        ESP_LOGW(TAG, "Formato invalido en cola: %s", record);
        descartar_cabeza(record, en_ram, "formato invalido");
        proximo_intento_cola_ms = ahora_ms + COLA_DRENAJE_MS;
        return;
    }

    if (send_to_server(timestamp, rain_mm, level_m)) {
        ESP_LOGI(TAG, "Pendiente enviado. Eliminando de cola.");
        cola_quitar_primero(en_ram);
        fallos_cabeza = 0;
        espera_cola_ms = COLA_REINTENTO_MIN_MS;
        proximo_intento_cola_ms = millis() + COLA_DRENAJE_MS;
        return;
    }

    if (fallos_cabeza == 0) primer_fallo_cabeza_ms = ahora_ms;
    fallos_cabeza++;

    // Si otros envíos funcionaron después de que este empezó a fallar, el
    // problema es este registro y no el enlace: se aparta para no trabar la cola
    bool enlace_ok = envios_ok > 0 && ultimo_envio_ok_ms > primer_fallo_cabeza_ms;
    if (fallos_cabeza >= COLA_FALLOS_PARA_DESCARTE && enlace_ok) {
        descartar_cabeza(record, en_ram, "rechazado con enlace OK");
        fallos_cabeza = 0;
        espera_cola_ms = COLA_REINTENTO_MIN_MS;
        proximo_intento_cola_ms = millis() + COLA_DRENAJE_MS;
        return;
    }

    ESP_LOGW(TAG, "Fallo reenvio (%d). Proximo intento en %lld s.",
             fallos_cabeza, (long long)(espera_cola_ms / 1000));
    proximo_intento_cola_ms = millis() + espera_cola_ms;
    espera_cola_ms *= 2;
    if (espera_cola_ms > COLA_REINTENTO_MAX_MS) espera_cola_ms = COLA_REINTENTO_MAX_MS;
}

// ── Ajuste de RTC desde hora de compilación ────────────────────
static uint8_t compile_month_from_str(const char *mmm)
{
    static const char meses[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *p = strstr(meses, mmm);
    return p ? (uint8_t)((p - meses) / 3 + 1) : 1;
}

static void rtc_datetime_from_compile(ds3231_datetime_t *dt)
{
    char mes_str[4] = {0};
    int dia, anio, horas, minutos, segundos;

    sscanf(__DATE__, "%3s %d %d", mes_str, &dia, &anio);
    sscanf(__TIME__, "%d:%d:%d", &horas, &minutos, &segundos);

    dt->anio     = (uint8_t)(anio - 2000);
    dt->mes      = compile_month_from_str(mes_str);
    dt->fecha    = (uint8_t)dia;
    dt->horas    = (uint8_t)horas;
    dt->minutos  = (uint8_t)minutos;
    dt->segundos = (uint8_t)segundos;
    dt->dia      = 1;
}

// ── Motivo del ultimo reinicio ──────────────────────────────────
static const char *reset_reason_str(esp_reset_reason_t reason)
{
    switch (reason) {
        case ESP_RST_POWERON:   return "POWERON";
        case ESP_RST_EXT:       return "EXT_PIN";
        case ESP_RST_SW:        return "SW_RESET";
        case ESP_RST_PANIC:     return "PANIC";
        case ESP_RST_INT_WDT:   return "INT_WDT";
        case ESP_RST_TASK_WDT:  return "TASK_WDT";
        case ESP_RST_WDT:       return "OTHER_WDT";
        case ESP_RST_DEEPSLEEP: return "DEEPSLEEP_WAKE";
        case ESP_RST_BROWNOUT:  return "BROWNOUT";
        case ESP_RST_SDIO:      return "SDIO";
        default:                return "DESCONOCIDO";
    }
}

// ── NTP en segundo plano ────────────────────────────────────────
// SNTP queda corriendo y resincroniza cada hora (CONFIG_LWIP_SNTP_UPDATE_DELAY);
// el callback corre en otra tarea, así que solo levanta una bandera.
static void ntp_sync_cb(struct timeval *tv)
{
    (void)tv;
    ntp_pendiente = true;
}

static void ntp_iniciar(void)
{
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    config.start         = true;
    config.wait_for_sync = true;
    config.sync_cb       = ntp_sync_cb;
    esp_err_t ret = esp_netif_sntp_init(&config);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "No se pudo iniciar SNTP (%s)", esp_err_to_name(ret));
    }
}

// El sistema ya tiene la hora NTP: copiarla al RTC
static void reloj_aplicar_ntp(void)
{
    bool primera = (fuente_reloj != RELOJ_NTP);
    fuente_reloj  = RELOJ_NTP;
    ultimo_ntp_ms = millis();

    time_t ahora = time(NULL);
    char ts[24];
    format_timestamp(ahora, ts, sizeof(ts), ' ');

    if (rtc_escribir_epoch(ahora) != ESP_OK) {
        log_error("RTC_ERROR", "escritura tras NTP");
        return;
    }
    if (primera) {
        ESP_LOGI(TAG, "RTC sincronizado por NTP: %s (hora local Paraguay, UTC-3)", ts);
        log_error("RTC_SET_NTP", "sincronizado via SNTP");
    }
}

// Mantiene el reloj del sistema alineado con el RTC (o con NTP si hay)
static void mantener_reloj(void)
{
    if (ntp_pendiente) {
        ntp_pendiente = false;
        reloj_aplicar_ntp();
    }

    int64_t ahora_ms = millis();
    if (ahora_ms - ultimo_chequeo_reloj_ms < RELOJ_CHEQUEO_MS) return;
    ultimo_chequeo_reloj_ms = ahora_ms;

    // Con NTP reciente el sistema es la mejor referencia
    if (ultimo_ntp_ms >= 0 && ahora_ms - ultimo_ntp_ms < NTP_VIGENCIA_MS) return;

    time_t rtc_t;
    esp_err_t ret = rtc_leer_epoch(&rtc_t);
    if (ret != ESP_OK) {
        log_error("RTC_ERROR", esp_err_to_name(ret));
        return;
    }

    time_t sistema = time(NULL);
    long long diff = (long long)rtc_t - (long long)sistema;
    if (llabs(diff) <= RELOJ_TOLERANCIA_SEC) return;

    if (fuente_reloj == RELOJ_COMPILACION || fuente_reloj == RELOJ_NINGUNO ||
        llabs(diff) <= RELOJ_MAX_CORRECCION_SEC) {
        reloj_fijar(rtc_t, RELOJ_RTC);
        ESP_LOGI(TAG, "Reloj del sistema corregido desde el RTC (%lld s)", diff);
        if (llabs(diff) > 60) {
            char d[48];
            snprintf(d, sizeof(d), "correccion %lld s", diff);
            log_error("RELOJ_AJUSTE_RTC", d);
        }
    } else {
        char d[48];
        snprintf(d, sizeof(d), "diferencia %lld s ignorada", diff);
        log_error("RTC_SOSPECHOSO", d);
    }
}

// ── Autoprotección y estado periódico ─────────────────────────
static void autoproteccion(void)
{
    int64_t ahora_ms = millis();

    if (ahora_ms - ultimo_estado_ms >= ESTADO_INTERVALO_MS) {
        ultimo_estado_ms = ahora_ms;
        char d[200];
        snprintf(d, sizeof(d),
                 "up=%lldh heap=%lu min=%lu bloque=%u cola=%lu+%dram wifi=%lu/%lu dtu=%lu/%lu reloj=%s sd=%s",
                 (long long)(ahora_ms / 3600000),
                 (unsigned long)esp_get_free_heap_size(),
                 (unsigned long)esp_get_minimum_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                 (unsigned long)(sd_available ? sdcard_count_records(TEMP_QUEUE_FILE) : 0),
                 ram_pend_len,
                 (unsigned long)canal_wifi.ok, (unsigned long)canal_wifi.fallos,
                 (unsigned long)canal_dtu.ok, (unsigned long)canal_dtu.fallos,
                 fuente_reloj_str(fuente_reloj), sd_available ? "si" : "no");
        log_error("ESTADO", d);
        if (ram_pend_perdidos > 0) {
            snprintf(d, sizeof(d), "%lu pendientes descartados por RAM llena",
                     (unsigned long)ram_pend_perdidos);
            log_error("COLA_RAM_LLENA", d);
            ram_pend_perdidos = 0;
        }
    }

    // Último recurso si el envío dejó de funcionar: el reinicio limpia
    // cualquier estado trabado del lado del ESP (UART, memoria, WiFi)
    if (ahora_ms - ultimo_envio_ok_ms > SIN_ENVIO_REINICIO_MS) {
        log_error("REINICIO", "sin envios exitosos en 6 h");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }

    if (!camara_ocupada && esp_get_free_heap_size() < HEAP_MINIMO_REINICIO) {
        char d[32];
        snprintf(d, sizeof(d), "heap=%lu", (unsigned long)esp_get_free_heap_size());
        log_error("REINICIO_HEAP", d);
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
}

// ── Inicialización ────────────────────────────────────────────
static void init_all(void)
{
    ESP_LOGI(TAG, "══════════════════════════════════");
    ESP_LOGI(TAG, "  Estacion lluvia + nivel — v%s", FW_VERSION);
    ESP_LOGI(TAG, "══════════════════════════════════");

    // 1. RTC: si falla se sigue igual (antes ESP_ERROR_CHECK → bucle de reinicios)
    etapa(ETAPA_RTC);
    esp_err_t rtc_init = ds3231_init();
    if (rtc_init != ESP_OK) rtc_init = ds3231_recover_bus();
    if (rtc_init == ESP_OK && ds3231_enable_sqw_1hz() != ESP_OK) {
        ESP_LOGW(TAG, "No se pudo configurar SQW del RTC");
    }

    time_t rtc_t = 0;
    esp_err_t rtc_lectura = rtc_leer_epoch(&rtc_t);
    bool rtc_valido = (rtc_lectura == ESP_OK);
    if (rtc_valido) {
        reloj_fijar(rtc_t, RELOJ_RTC);
        ESP_LOGI(TAG, "Reloj del sistema tomado del RTC");
    }

    // 2. SD
    vigilancia_alimentar();
    etapa(ETAPA_SD);
    if (sdcard_init() == ESP_OK) {
        sd_available = true;
        sd_preparar_archivos();
    } else {
        ESP_LOGE(TAG, "SD no disponible al inicio — operando sin SD");
    }

    // Motivo del reinicio: se anota apenas hay SD, antes del WiFi y el NTP.
    // Hasta la 1.3 se anotaba al final del arranque y un arranque trabado no
    // dejaba ningún rastro. La hora es la del RTC (o 0000-00-00 si no hay).
    esp_reset_reason_t motivo = esp_reset_reason();
    char detalle[64];
    int n = snprintf(detalle, sizeof(detalle), "%s fw=%s", reset_reason_str(motivo), FW_VERSION);
    if (motivo != ESP_RST_POWERON && etapa_previa < ETAPA_CANTIDAD && n > 0 && n < (int)sizeof(detalle)) {
        snprintf(detalle + n, sizeof(detalle) - n, " etapa=%s", ETAPA_NOMBRE[etapa_previa]);
    }
    ESP_LOGW(TAG, "Motivo del ultimo reinicio: %s", detalle);
    log_error("RESET", detalle);

    // 3. WiFi + NTP (SNTP queda activo aunque ahora no haya red)
    vigilancia_alimentar();
    etapa(ETAPA_WIFI);
    ESP_LOGI(TAG, "Conectando WiFi para camara y sincronizacion de hora...");
    bool wifi_ok = wifi_conectar(WIFI_SSID, WIFI_PASSWORD, 15000);
    if (!wifi_ok) {
        ESP_LOGE(TAG, "Sin WiFi — la camara no va a estar disponible");
    }

    vigilancia_alimentar();
    etapa(ETAPA_NTP);
    ntp_iniciar();
    bool ntp_ok = wifi_ok &&
                  esp_netif_sntp_sync_wait(pdMS_TO_TICKS(NTP_ESPERA_INICIAL_MS)) == ESP_OK;
    if (ntp_ok) {
        ntp_pendiente = false;
        reloj_aplicar_ntp();
    } else if (ntp_pendiente) {
        // Sincronizó justo después de vencer la espera: no pisarla con la de compilación
        ntp_ok = true;
        ntp_pendiente = false;
        reloj_aplicar_ntp();
    } else {
        ESP_LOGW(TAG, "Sin NTP por ahora — se reintenta en segundo plano");
    }

    // 4. Sin NTP: hora de compilación solo si el RTC no tiene una hora válida
    if (!ntp_ok && RTC_SET_FROM_COMPILE_AT_STARTUP &&
        (!rtc_valido || FORZAR_RESYNC_RTC_UNA_VEZ)) {
        ds3231_datetime_t compile_dt;
        rtc_datetime_from_compile(&compile_dt);
        time_t compile_t = (time_t)datetime_to_unix(&compile_dt) + SERVER_TIME_OFFSET_SEC;
        reloj_fijar(compile_t, RELOJ_COMPILACION);

        if (rtc_escribir_epoch(compile_t) == ESP_OK) {
            if (FORZAR_RESYNC_RTC_UNA_VEZ) {
                ESP_LOGW(TAG, "FORZAR_RESYNC_RTC_UNA_VEZ=true — RTC resincronizado a la fuerza a %s %s "
                              "(hora local Paraguay, UTC-3). RECORDATORIO: volver este flag a 'false' "
                              "y reflashear cuanto antes.", __DATE__, __TIME__);
                log_error("RTC_FORZADO", "FORZAR_RESYNC_RTC_UNA_VEZ=true, recordar volver a false");
            } else {
                ESP_LOGW(TAG, "RTC invalido o ilegible y sin NTP — ajustado a hora de compilacion: %s %s (hora local Paraguay, UTC-3)",
                         __DATE__, __TIME__);
                log_error("RTC_SET_COMPILE", "hora previa invalida o ilegible, sin NTP");
            }
        } else {
            log_error("RTC_SET_COMPILE_FAIL", "ajuste desde __DATE__/__TIME__");
        }
    } else if (!ntp_ok && rtc_valido) {
        ESP_LOGI(TAG, "RTC ya tiene una hora valida — se mantiene sin tocar");
    }

    if (rtc_init != ESP_OK || !rtc_valido) {
        log_error("RTC_ERROR", rtc_init != ESP_OK ? "init" : esp_err_to_name(rtc_lectura));
    }

    vigilancia_alimentar();
    etapa(ETAPA_MODBUS_DTU);
    ESP_ERROR_CHECK(modbus_rtu_init());
#if ENVIO_DTU_ACTIVO
    ESP_ERROR_CHECK(dtu_init());
#endif

#ifdef DATA_UPLOAD_FORMATO_DTU
    const char *formato_wifi = " wifi=formato_dtu";
#else
    const char *formato_wifi = "";
#endif
    char canales[80];
    snprintf(canales, sizeof(canales), "envio=%s%s%s periodo=%ds camara=%s%s",
             ENVIO_WIFI_ACTIVO ? "WIFI" : "",
             (ENVIO_WIFI_ACTIVO && ENVIO_DTU_ACTIVO) ? "+" : "",
             ENVIO_DTU_ACTIVO ? "DTU" : "",
             MEASUREMENT_PERIOD_SEC, CAMARA_ACTIVA ? "si" : "no", formato_wifi);
    ESP_LOGI(TAG, "Configuracion: %s", canales);
    log_error("CONFIG", canales);

#if CAMARA_ACTIVA
    // 5. Cámara: buffer reservado ahora (heap sin fragmentar) y tarea propia
    vigilancia_alimentar();
    etapa(ETAPA_CAMARA);
    camara_reservar_buffer();
    cola_fotos = xQueueCreate(1, sizeof(pedido_foto_t));
    if (cola_fotos == NULL ||
        xTaskCreate(tarea_camara, "camara", CAMARA_STACK, NULL, tskIDLE_PRIORITY + 1, NULL) != pdPASS) {
        log_error("CAMARA_ERROR", "no se pudo crear la tarea");
        cola_fotos = NULL;
    }
#endif

    char ts[24];
    format_timestamp(time(NULL), ts, sizeof(ts), ' ');
    ESP_LOGI(TAG, "Hora actual: %s (fuente: %s)", ts, fuente_reloj_str(fuente_reloj));

    if (sd_available)
        ESP_LOGI(TAG, "Pendientes en cola: %lu", (unsigned long)sdcard_count_records(TEMP_QUEUE_FILE));
    ESP_LOGI(TAG, "Sistema listo. Heap libre: %lu bytes", (unsigned long)esp_get_free_heap_size());
}

// ── Loop principal ────────────────────────────────────────────
void app_main(void)
{
    // Lo primero de todo: la etapa de la ejecución anterior y los watchdogs,
    // para que también cubran el arranque
    if (etapa_magico == ETAPA_MAGICO && etapa_actual < ETAPA_CANTIDAD) {
        etapa_previa = etapa_actual;
    }
    etapa(ETAPA_INICIO);
    rwdt_configurar();

    esp_task_wdt_config_t wdt_cfg = {
        .timeout_ms     = TWDT_TIMEOUT_MS,
        .idle_core_mask = 0,
        .trigger_panic  = true,
    };
    if (esp_task_wdt_reconfigure(&wdt_cfg) == ESP_ERR_INVALID_STATE) {
        esp_task_wdt_init(&wdt_cfg);
    }
    esp_task_wdt_add(NULL);

    init_all();
    vigilancia_alimentar();

    int64_t arranque_ms = millis();
    ultimo_envio_ok_ms      = arranque_ms;  // el plazo de 6 h corre desde el arranque
    ultimo_chequeo_reloj_ms = arranque_ms;
    ultimo_estado_ms        = arranque_ms - ESTADO_INTERVALO_MS;  // primera línea ESTADO ya
    bool aviso_reloj_invalido = false;

    // El loop ya no consulta el RTC 20 veces por segundo: usa el reloj del
    // sistema, que sigue andando aunque el I2C falle
    while (1) {
        vigilancia_alimentar();

        time_t ahora = time(NULL);
        if (epoch_valido(ahora)) {
            time_t slot = ahora - (ahora % MEASUREMENT_PERIOD_SEC);
            if (slot != last_slot_epoch && (ahora - slot) <= MAX_EXECUTION_LAG_SEC) {
                last_slot_epoch = slot;
                etapa(ETAPA_MEDICION);
                tomar_medicion(slot);
                vigilancia_alimentar();
            }
        } else if (!aviso_reloj_invalido) {
            log_error("RELOJ_INVALIDO", "sin RTC ni NTP ni hora de compilacion");
            aviso_reloj_invalido = true;
        }

        etapa(ETAPA_COLA);
        procesar_cola();
        vigilancia_alimentar();
        etapa(ETAPA_RELOJ);
        mantener_reloj();
        autoproteccion();

        etapa(ETAPA_ESPERA);
        vTaskDelay(pdMS_TO_TICKS(LOOP_IDLE_MS));
    }
}

#include "camera_capture.h"
#include "dvrip_client.h"
#include "foto_upload_php.h"
#include "config_secretos.h"
#include "sdcard.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

// Fotos de prueba: ~44 KB
#define SNAPSHOT_BUF_SIZE (128 * 1024)

// Hora local de Paraguay (UTC-3) para elegir la carpeta del mes
#define FOTO_OFFSET_LOCAL_SEC 10800

static const char *TAG = "camera_capture";

// Buffer reservado al arrancar: evita que la fragmentación del heap impida
// conseguir 128 KB contiguos tras semanas funcionando (el chip no tiene PSRAM)
static uint8_t *s_buf = NULL;

bool camara_reservar_buffer(void) {
    if (s_buf == NULL) {
        s_buf = heap_caps_malloc(SNAPSHOT_BUF_SIZE, MALLOC_CAP_8BIT);
    }
    if (s_buf == NULL) {
        ESP_LOGW(TAG, "no se pudo reservar el buffer de %u bytes al inicio",
                 (unsigned)SNAPSHOT_BUF_SIZE);
    }
    return s_buf != NULL;
}

// Respaldo del JPEG en /sdcard/fotos/AAAAMM/ (sin reintento de subida).
// Una carpeta por mes para que ningún directorio crezca sin límite.
static void guardar_foto_en_sd(const char *timestamp, const char *tipo,
                                const uint8_t *data, size_t len) {
    time_t local = (time_t)atoll(timestamp) - FOTO_OFFSET_LOCAL_SEC;
    struct tm tm;
    gmtime_r(&local, &tm);

    char carpeta[32];
    snprintf(carpeta, sizeof(carpeta), "/fotos/%04d%02d",
             tm.tm_year + 1900, tm.tm_mon + 1);
    sdcard_mkdir("/fotos");
    sdcard_mkdir(carpeta);

    char ruta[80];
    snprintf(ruta, sizeof(ruta), "%s/%s_%s.jpg", carpeta, timestamp, tipo);

    if (sdcard_write_file(ruta, data, len) == ESP_OK) {
        ESP_LOGI(TAG, "copia de respaldo guardada en SD: %s (%u bytes)",
                 ruta, (unsigned)len);
    } else {
        ESP_LOGE(TAG, "no se pudo guardar copia de respaldo en SD: %s", ruta);
    }
}

bool capturar_y_subir_foto(const char *nombre_estacion, const char *timestamp,
                            bool esta_lloviendo) {
#if !CAMARA_ACTIVA
    (void)nombre_estacion; (void)timestamp; (void)esta_lloviendo;
    (void)guardar_foto_en_sd;
    ESP_LOGW(TAG, "camara no configurada (falta CAMERA_IP)");
    return false;
#else
    dvrip_ctx_t cam;

    if (!dvrip_login(&cam, CAMERA_IP, CAMERA_PORT, CAMERA_USER, CAMERA_PASSWORD)) {
        ESP_LOGE(TAG, "no se pudo hacer login en la camara");
        return false;
    }

    uint8_t *buf = s_buf ? s_buf : malloc(SNAPSHOT_BUF_SIZE);
    if (!buf) {
        ESP_LOGE(TAG, "sin memoria para buffer de snapshot (bloque libre mayor: %u bytes)",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        dvrip_close(&cam);
        return false;
    }

    size_t jpeg_len = 0;
    bool captured = dvrip_snapshot(&cam, 0, buf, SNAPSHOT_BUF_SIZE, &jpeg_len);
    dvrip_close(&cam);

    if (!captured) {
        ESP_LOGE(TAG, "fallo la captura del snapshot");
        if (buf != s_buf) free(buf);
        return false;
    }

    ESP_LOGI(TAG, "snapshot capturado en memoria: %u bytes — subiendo...",
             (unsigned)jpeg_len);

    const char *tipo = esta_lloviendo ? "lluvia" : "programada";

    guardar_foto_en_sd(timestamp, tipo, buf, jpeg_len);

    bool uploaded = subir_foto_php(buf, jpeg_len, tipo, timestamp);
    (void)nombre_estacion;

    if (buf != s_buf) free(buf);

    if (!uploaded) {
        ESP_LOGE(TAG, "fallo la subida de la foto (queda respaldada en SD)");
        return false;
    }

    ESP_LOGI(TAG, "foto capturada y subida correctamente");
    return true;
#endif
}

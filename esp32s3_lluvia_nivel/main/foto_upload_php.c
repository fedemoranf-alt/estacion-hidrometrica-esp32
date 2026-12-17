#include "foto_upload_php.h"
#include "config_secretos.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "foto_upload_php";

#ifdef PHP_UPLOAD_URL
#define BOUNDARY "----HydroMETBoundary7331"

// Respuesta del servidor
static char g_response_buf[128];
static int g_response_len = 0;

static esp_err_t http_event_handler(esp_http_client_event_t *evt) {
    if (evt->event_id == HTTP_EVENT_ON_DATA) {
        int copy_len = evt->data_len;
        if (g_response_len + copy_len >= (int)sizeof(g_response_buf)) {
            copy_len = sizeof(g_response_buf) - g_response_len - 1;
        }
        if (copy_len > 0) {
            memcpy(g_response_buf + g_response_len, evt->data, copy_len);
            g_response_len += copy_len;
            g_response_buf[g_response_len] = '\0';
        }
    }
    return ESP_OK;
}
#endif  // PHP_UPLOAD_URL

// Envia el multipart por partes para no duplicar el JPEG en RAM (sin PSRAM)
bool subir_foto_php(const uint8_t *data, size_t len,
                     const char *tipo_captura, const char *timestamp) {
#ifndef PHP_UPLOAD_URL
    ESP_LOGE(TAG, "PHP_UPLOAD_URL no esta definido en camera_config.h");
    return false;
#else
    char parte_timestamp[160];
    int len_timestamp = snprintf(parte_timestamp, sizeof(parte_timestamp),
        "--%s\r\n"
        "Content-Disposition: form-data; name=\"timestamp\"\r\n\r\n"
        "%s\r\n",
        BOUNDARY, timestamp);

    char parte_tipo[160];
    int len_tipo = snprintf(parte_tipo, sizeof(parte_tipo),
        "--%s\r\n"
        "Content-Disposition: form-data; name=\"tipo\"\r\n\r\n"
        "%s\r\n",
        BOUNDARY, tipo_captura);

    char header_foto[200];
    int len_header_foto = snprintf(header_foto, sizeof(header_foto),
        "--%s\r\n"
        "Content-Disposition: form-data; name=\"imagen\"; filename=\"foto.jpg\"\r\n"
        "Content-Type: image/jpeg\r\n\r\n",
        BOUNDARY);

    char cierre[64];
    int len_cierre = snprintf(cierre, sizeof(cierre), "\r\n--%s--\r\n", BOUNDARY);

    int content_length = len_timestamp + len_tipo + len_header_foto + (int)len + len_cierre;

    g_response_len = 0;
    g_response_buf[0] = '\0';

    esp_http_client_config_t config = {
        .url = PHP_UPLOAD_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 15000,
        .event_handler = http_event_handler,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "esp_http_client_init fallo (sin memoria?)");
        return false;
    }

    char content_type[64];
    snprintf(content_type, sizeof(content_type),
             "multipart/form-data; boundary=%s", BOUNDARY);
    esp_http_client_set_header(client, "Content-Type", content_type);

    bool ok = false;

    esp_err_t err = esp_http_client_open(client, content_length);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "error al abrir conexion: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return false;
    }

    int w;
    w = esp_http_client_write(client, parte_timestamp, len_timestamp);
    if (w < 0) goto write_fail;
    w = esp_http_client_write(client, parte_tipo, len_tipo);
    if (w < 0) goto write_fail;
    w = esp_http_client_write(client, header_foto, len_header_foto);
    if (w < 0) goto write_fail;
    w = esp_http_client_write(client, (const char *)data, (int)len);
    if (w < 0) goto write_fail;
    w = esp_http_client_write(client, cierre, len_cierre);
    if (w < 0) goto write_fail;

    {
        int status = esp_http_client_fetch_headers(client);
        (void)status;
        int status_code = esp_http_client_get_status_code(client);

        char tmp[128];
        esp_http_client_read(client, tmp, sizeof(tmp));

        ok = (status_code == 200) && (strncmp(g_response_buf, "OK:", 3) == 0);
        if (ok) {
            ESP_LOGI(TAG, "subida PHP OK, respuesta: %s", g_response_buf);
        } else {
            ESP_LOGE(TAG, "subida PHP fallo, status=%d respuesta=\"%s\"",
                      status_code, g_response_buf);
        }
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return ok;

write_fail:
    ESP_LOGE(TAG, "fallo al escribir datos al servidor");
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return false;
#endif
}
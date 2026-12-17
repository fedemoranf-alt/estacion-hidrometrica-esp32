#include "envio_wifi.h"
#include "config_secretos.h"
#include "wifi_init.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#if ENVIO_WIFI_ACTIVO
static const char *TAG = "envio_wifi";

#define ENVIO_WIFI_TIMEOUT_MS 10000

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
} resp_ctx_t;

static esp_err_t on_evento(esp_http_client_event_t *evt)
{
    resp_ctx_t *r = (resp_ctx_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && r != NULL && r->cap > 0) {
        size_t libre = r->cap - 1 - r->len;
        size_t n = (size_t)evt->data_len < libre ? (size_t)evt->data_len : libre;
        if (n > 0) {
            memcpy(r->buf + r->len, evt->data, n);
            r->len += n;
            r->buf[r->len] = '\0';
        }
    }
    return ESP_OK;
}

#ifndef DATA_UPLOAD_FORMATO_DTU
// Codificación mínima para application/x-www-form-urlencoded
static void urlenc(const char *in, char *out, size_t len)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t j = 0;
    for (size_t i = 0; in[i] != '\0' && j + 4 < len; i++) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out[j++] = (char)c;
        } else {
            out[j++] = '%';
            out[j++] = hex[c >> 4];
            out[j++] = hex[c & 0x0F];
        }
    }
    out[j] = '\0';
}
#endif  // !DATA_UPLOAD_FORMATO_DTU
#endif  // ENVIO_WIFI_ACTIVO

bool envio_wifi_enviar(uint32_t unix_ts, const char *lluvia, const char *nivel,
                       const char *reinicio, char *respuesta, size_t resp_len)
{
    if (resp_len > 0) respuesta[0] = '\0';

#if !ENVIO_WIFI_ACTIVO
    (void)unix_ts; (void)lluvia; (void)nivel; (void)reinicio;
    snprintf(respuesta, resp_len, "canal WiFi deshabilitado");
    return false;
#else
    if (!wifi_esta_conectado()) {
        snprintf(respuesta, resp_len, "sin WiFi");
        return false;
    }

    char cuerpo[384];
#ifdef DATA_UPLOAD_FORMATO_DTU
    // Exactamente el POST que hace el DTU: el PHP del servidor solo lee "d"
    (void)reinicio;
    int largo = snprintf(cuerpo, sizeof(cuerpo), "d=%lu,%s,%s",
                         (unsigned long)unix_ts, lluvia, nivel);
#else
    char estacion[72];
    char token[136];
    urlenc(NOMBRE_ESTACION, estacion, sizeof(estacion));
    urlenc(DATA_UPLOAD_TOKEN, token, sizeof(token));

    char motivo[24];
    urlenc(reinicio, motivo, sizeof(motivo));

    int largo = snprintf(cuerpo, sizeof(cuerpo),
                         "estacion=%s&ts=%lu&lluvia=%s&nivel=%s&up=%lld&heap=%lu&reinicio=%s&token=%s",
                         estacion, (unsigned long)unix_ts, lluvia, nivel,
                         (long long)(esp_timer_get_time() / 1000000),
                         (unsigned long)esp_get_free_heap_size(), motivo, token);
#endif
    if (largo < 0 || largo >= (int)sizeof(cuerpo)) {
        snprintf(respuesta, resp_len, "cuerpo demasiado largo");
        return false;
    }

    resp_ctx_t ctx = { .buf = respuesta, .cap = resp_len, .len = 0 };
    esp_http_client_config_t config = {
        .url               = DATA_UPLOAD_URL,
        .method            = HTTP_METHOD_POST,
        .timeout_ms        = ENVIO_WIFI_TIMEOUT_MS,
        .event_handler     = on_evento,
        .user_data         = &ctx,
        .crt_bundle_attach = esp_crt_bundle_attach,  // solo se usa si la URL es https
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        snprintf(respuesta, resp_len, "sin memoria para HTTP");
        return false;
    }

    esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
    esp_http_client_set_post_field(client, cuerpo, largo);

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK) {
        snprintf(respuesta, resp_len, "HTTP %s", esp_err_to_name(err));
        ESP_LOGW(TAG, "Fallo de conexion: %s", esp_err_to_name(err));
        return false;
    }

    // El PHP del DTU responde HTTP 200 también en los errores ("ERROR_..."):
    // el éxito lo define el texto. Se toleran espacios o BOM antes del "OK".
    const char *texto = respuesta;
    while (*texto == ' ' || *texto == '\r' || *texto == '\n' || *texto == '\t' ||
           (unsigned char)*texto == 0xEF || (unsigned char)*texto == 0xBB ||
           (unsigned char)*texto == 0xBF) {
        texto++;
    }
    bool ok = (status == 200) && strncmp(texto, "OK", 2) == 0;
    if (ok) {
        ESP_LOGI(TAG, "Enviado ts=%lu → %s", (unsigned long)unix_ts, respuesta);
    } else {
        ESP_LOGW(TAG, "Servidor rechazo ts=%lu: status=%d respuesta=\"%s\"",
                 (unsigned long)unix_ts, status, respuesta);
        if (respuesta[0] == '\0') snprintf(respuesta, resp_len, "status %d", status);
    }
    return ok;
#endif
}

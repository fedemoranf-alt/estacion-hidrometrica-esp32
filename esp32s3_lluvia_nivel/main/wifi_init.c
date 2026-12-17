#include "wifi_init.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"

static const char *TAG = "wifi_init";

static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0

// Reintentos inmediatos al desconectarse; después, uno cada 30 s para no
// dejar la radio buscando sin pausa si el AP está caído
#define WIFI_REINTENTOS_RAPIDOS   5
#define WIFI_ESPERA_REINTENTO_US  (30LL * 1000 * 1000)

static int s_reintentos = 0;
static esp_timer_handle_t s_timer_reintento = NULL;

static void reintento_cb(void *arg) {
    esp_wifi_connect();
}

// Reconexion indefinida ante cada desconexion
static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                                int32_t event_id, void *event_data) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)event_data;
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        s_reintentos++;
        if (s_reintentos <= WIFI_REINTENTOS_RAPIDOS || s_timer_reintento == NULL) {
            ESP_LOGW(TAG, "WiFi desconectado (motivo %d) — reintentando...", d->reason);
            esp_wifi_connect();
        } else if (!esp_timer_is_active(s_timer_reintento)) {
            ESP_LOGW(TAG, "WiFi desconectado (motivo %d) — proximo intento en 30 s", d->reason);
            esp_timer_start_once(s_timer_reintento, WIFI_ESPERA_REINTENTO_US);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "IP obtenida: " IPSTR, IP2STR(&event->ip_info.ip));
        s_reintentos = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

bool wifi_esta_conectado(void) {
    if (s_wifi_event_group == NULL) return false;
    return (xEventGroupGetBits(s_wifi_event_group) & WIFI_CONNECTED_BIT) != 0;
}

bool wifi_conectar(const char *ssid, const char *password, int timeout_ms) {
    // NVS es requerido por el driver WiFi
    esp_err_t nvs_ret = nvs_flash_init();
    if (nvs_ret == ESP_ERR_NVS_NO_FREE_PAGES || nvs_ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_ret);

    s_wifi_event_group = xEventGroupCreate();

    const esp_timer_create_args_t timer_args = {
        .callback = reintento_cb,
        .name     = "wifi_retry",
    };
    if (esp_timer_create(&timer_args, &s_timer_reintento) != ESP_OK) {
        s_timer_reintento = NULL;  // sin timer: reintento inmediato como antes
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, &instance_got_ip));

    wifi_config_t wifi_config = {0};
    strncpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password) - 1);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Conectando a SSID '%s'...", ssid);

    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group, WIFI_CONNECTED_BIT,
        pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));

    bool connected = (bits & WIFI_CONNECTED_BIT) != 0;
    if (connected) {
        ESP_LOGI(TAG, "Conectado a '%s'", ssid);
    } else {
        ESP_LOGW(TAG, "No se conecto a '%s' dentro de %d ms — se sigue reintentando en segundo plano",
                 ssid, timeout_ms);
    }
    return connected;
}
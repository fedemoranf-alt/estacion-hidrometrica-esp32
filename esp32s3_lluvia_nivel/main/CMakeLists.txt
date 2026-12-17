idf_component_register(
    SRCS "main.c" "camera_capture.c" "wifi_init.c" "foto_upload_php.c" "envio_wifi.c"
    INCLUDE_DIRS "."
    REQUIRES rtc sdcard modbus_rtu dtu config dvrip_client esp_wifi esp_event nvs_flash esp_netif esp_http_client esp_system esp_timer mbedtls esp_hal_wdt esp_hw_support
)

#include "dtu.h"
#include "rs485_config.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "DTU";

// Espera máxima del primer byte de respuesta. La red celular puede tardar
// varios segundos; antes la ventana era fija de 2,5 s y las respuestas
// tardías quedaban en el buffer y se leían como respuesta del envío siguiente.
#define DTU_RESP_TIMEOUT_MS   8000
// Silencio tras el último byte que marca el fin de la respuesta
#define DTU_RESP_IDLE_MS      300

esp_err_t dtu_init(void)
{
    uart_config_t uart_cfg = {
        .baud_rate  = DTU_BAUD_RATE,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ESP_ERROR_CHECK(uart_param_config(DTU_UART_PORT, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(DTU_UART_PORT,
                                  DTU_UART_TX,
                                  DTU_UART_RX,
                                  UART_PIN_NO_CHANGE,
                                  UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(DTU_UART_PORT,
                                         DTU_BUF_SIZE * 2,
                                         DTU_BUF_SIZE * 2,
                                         0, NULL, 0));
    ESP_ERROR_CHECK(uart_set_mode(DTU_UART_PORT, UART_MODE_RS485_HALF_DUPLEX));

    // Pin DE/RE como salida, modo recepción por defecto
    gpio_reset_pin(DTU_UART_DE_RE);
    gpio_set_direction(DTU_UART_DE_RE, GPIO_MODE_OUTPUT);
    gpio_set_level(DTU_UART_DE_RE, 0);

    ESP_LOGI(TAG, "DTU inicializado en UART%d @ %d", DTU_UART_PORT, DTU_BAUD_RATE);

    ESP_LOGI(TAG, "Esperando que el modem arranque...");
    vTaskDelay(pdMS_TO_TICKS(5000));

    return ESP_OK;
}

int dtu_send_and_receive(const char *data, char *response_buf, size_t buf_len)
{
    if (buf_len < 2) return -1;
    size_t len = strlen(data);
    response_buf[0] = '\0';

    // Descartar restos de respuestas anteriores para no confundirlas con la de este envío
    size_t viejos = 0;
    if (uart_get_buffered_data_len(DTU_UART_PORT, &viejos) == ESP_OK && viejos > 0) {
        ESP_LOGW(TAG, "Descartando %u bytes viejos del modem", (unsigned)viejos);
    }
    uart_flush_input(DTU_UART_PORT);

    // Activar TX
    gpio_set_level(DTU_UART_DE_RE, 1);
    uart_write_bytes(DTU_UART_PORT, data, len);
    esp_err_t tx = uart_wait_tx_done(DTU_UART_PORT, pdMS_TO_TICKS(500));
    gpio_set_level(DTU_UART_DE_RE, 0);  // volver a RX
    if (tx != ESP_OK) {
        ESP_LOGW(TAG, "TX no terminó a tiempo (%s)", esp_err_to_name(tx));
    }

    ESP_LOGI(TAG, "Enviado: %s", data);

    // Esperar el primer byte; después leer hasta que el modem quede en silencio
    int total = uart_read_bytes(DTU_UART_PORT, (uint8_t *)response_buf, 1,
                                pdMS_TO_TICKS(DTU_RESP_TIMEOUT_MS));
    if (total < 0) total = 0;
    while (total > 0 && total < (int)buf_len - 1) {
        int n = uart_read_bytes(DTU_UART_PORT, (uint8_t *)response_buf + total,
                                buf_len - 1 - total, pdMS_TO_TICKS(DTU_RESP_IDLE_MS));
        if (n <= 0) break;
        total += n;
    }

    response_buf[total] = '\0';
    if (total > 0) {
        ESP_LOGI(TAG, "Respuesta (%d bytes): %s", total, response_buf);
    } else {
        ESP_LOGW(TAG, "Sin respuesta del modem en %d ms", DTU_RESP_TIMEOUT_MS);
    }

    return total;
}

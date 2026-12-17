#pragma once

#include "sdkconfig.h"
#include "driver/uart.h"
#include "driver/gpio.h"

/************************************************************
 * Parámetros comunes
 ************************************************************/
#define SENSOR_UART_PORT              UART_NUM_1
#define SENSOR_BAUD_RATE              9600
#define SENSOR_BUF_SIZE               256

// Modbus RTU — Sensor de lluvia (Slave ID 2)
#define RAIN_SLAVE_ID                 2
#define RAIN_REGISTER_ACCUMULATED     0x006F
#define RAIN_SCALE_FACTOR_MM          10.0f

// Modbus RTU — Sensor de nivel (Slave ID 1)
#define LEVEL_SLAVE_ID                1
#define LEVEL_REGISTER_ADDRESS        0x0000
#define LEVEL_SCALE_FACTOR            1000.0f

#define DTU_UART_PORT                 UART_NUM_2
// El firmware que funcionó en campo usaba 115200 (hardcodeado en dtu.c);
// este valor antes decía 9600 pero no se usaba. Debe coincidir con el DTU.
#define DTU_BAUD_RATE                 115200
#define DTU_BUF_SIZE                  256

#if CONFIG_IDF_TARGET_ESP32
/************************************************************
 * Placa de LABORATORIO: ESP32 clásico (WROOM-32 / WROVER-IE)
 *
 * Los pines de la estación no sirven en este chip: 6-11 son de la
 * flash, 16-17 de la PSRAM del WROVER y 1/3 de la consola. Estos
 * pines evitan todo eso; en el laboratorio no hay nada conectado.
 ************************************************************/
#define SENSOR_UART_TX                GPIO_NUM_26
#define SENSOR_UART_RX                GPIO_NUM_27
#define SENSOR_UART_DE_RE             GPIO_NUM_25

#define DTU_UART_TX                   GPIO_NUM_32
#define DTU_UART_RX                   GPIO_NUM_33
#define DTU_UART_DE_RE                GPIO_NUM_4

#define RTC_I2C_SDA                   GPIO_NUM_21
#define RTC_I2C_SCL                   GPIO_NUM_22
#define RTC_SQW_INT                   GPIO_NUM_15

#define SD_SPI_CS                     GPIO_NUM_13
#define SD_SPI_MOSI                   GPIO_NUM_23
#define SD_SPI_CLK                    GPIO_NUM_18
#define SD_SPI_MISO                   GPIO_NUM_19
#define SD_DETECT                     GPIO_NUM_14

#define LED_DBG                       GPIO_NUM_2

#else
/************************************************************
 * ESTACIÓN: ESP32-S3 (pines del cableado real, sin cambios)
 ************************************************************/
// RS485 — Sensor de lluvia y nivel (UART1 compartido)
#define SENSOR_UART_TX                GPIO_NUM_1
#define SENSOR_UART_RX                GPIO_NUM_2
#define SENSOR_UART_DE_RE             GPIO_NUM_4

// RS485 — DTU / Modem
#define DTU_UART_TX                   GPIO_NUM_5
#define DTU_UART_RX                   GPIO_NUM_6
#define DTU_UART_DE_RE                GPIO_NUM_7

// I2C — RTC DS3231M
#define RTC_I2C_SDA                   GPIO_NUM_8
#define RTC_I2C_SCL                   GPIO_NUM_9
#define RTC_SQW_INT                   GPIO_NUM_16

// SPI — MicroSD
#define SD_SPI_CS                     GPIO_NUM_10
#define SD_SPI_MOSI                   GPIO_NUM_11
#define SD_SPI_CLK                    GPIO_NUM_12
#define SD_SPI_MISO                   GPIO_NUM_13
#define SD_DETECT                     GPIO_NUM_15

// Debug
#define LED_DBG                       GPIO_NUM_21
#endif

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Envía una medición por HTTP POST (application/x-www-form-urlencoded) a
// DATA_UPLOAD_URL con los campos estacion, ts, lluvia, nivel y token, más
// diagnóstico: up (segundos encendido), heap (bytes libres) y reinicio
// (motivo del último arranque). El servidor puede ignorar estos tres.
// Éxito = HTTP 200 y cuerpo que empieza con "OK" ("OK:<id>" u "OK:dup").
// En respuesta queda el cuerpo recibido o el motivo del fallo.
bool envio_wifi_enviar(uint32_t unix_ts, const char *lluvia, const char *nivel,
                       const char *reinicio, char *respuesta, size_t resp_len);

#ifndef FOTO_UPLOAD_PHP_H
#define FOTO_UPLOAD_PHP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Sube la foto a PHP_UPLOAD_URL por POST multipart/form-data con los
// campos "timestamp", "tipo" ("programada" o "lluvia") e "imagen" (JPEG).
// Devuelve true si el status es 200 y la respuesta empieza con "OK:".
bool subir_foto_php(const uint8_t *data, size_t len,
                     const char *tipo_captura, const char *timestamp);

#endif // FOTO_UPLOAD_PHP_H
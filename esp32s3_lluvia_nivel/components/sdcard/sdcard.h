#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Todas las funciones son seguras entre tareas (mutex recursivo interno).
// Las rutas son relativas al punto de montaje, p. ej. "/datalog.csv".

// Inicializa SPI y monta la SD
esp_err_t sdcard_init(void);

// Verifica si hay tarjeta insertada
bool sdcard_is_inserted(void);

// true si la SD está montada
bool sdcard_is_mounted(void);

// Bloqueo explícito para secuencias de varias operaciones (recursivo)
bool sdcard_lock(void);
void sdcard_unlock(void);

// Crea archivo con cabecera si no existe
esp_err_t sdcard_ensure_file(const char *path, const char *header);

// Agrega una línea al final de un archivo
esp_err_t sdcard_append_line(const char *path, const char *line);

// Escribe un archivo binario completo (p. ej. una foto)
esp_err_t sdcard_write_file(const char *path, const uint8_t *data, size_t len);

// Crea un directorio (OK si ya existe)
esp_err_t sdcard_mkdir(const char *path);

// Lee la primera línea de datos (saltando cabecera)
esp_err_t sdcard_read_first_record(const char *path, char *buf, size_t buf_len);

// Elimina el primer registro (reescribe sin él)
esp_err_t sdcard_remove_first_record(const char *path, const char *header);

// Cuenta registros (sin cabecera)
uint32_t sdcard_count_records(const char *path);

// true si hay al menos un registro (más rápido que contar)
bool sdcard_has_records(const char *path);

// Repara una cola si se cortó la luz mientras se reescribía (archivo auxiliar huérfano)
void sdcard_recover_queue(const char *path);

// Desmonta la SD sin desinicializar el bus SPI
esp_err_t sdcard_unmount(void);

// Remonta la SD (requiere que el bus SPI ya esté inicializado)
esp_err_t sdcard_remount(void);

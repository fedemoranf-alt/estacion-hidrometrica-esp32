#ifndef CAMERA_CAPTURE_H
#define CAMERA_CAPTURE_H

#include <stdbool.h>

// Captura una foto por DVRIP, la respalda en /sdcard/fotos/ y la sube al
// servidor PHP. esta_lloviendo define el tipo: "lluvia" o "programada".
// Devuelve true si la captura y la subida fueron exitosas.
bool capturar_y_subir_foto(const char *nombre_estacion, const char *timestamp,
                            bool esta_lloviendo);

// Reserva una sola vez el buffer del snapshot (llamar al arrancar, con el heap
// sin fragmentar). Si falla, cada foto intenta reservarlo por su cuenta.
bool camara_reservar_buffer(void);

#endif // CAMERA_CAPTURE_H
#ifndef WIFI_INIT_H
#define WIFI_INIT_H

#include <stdbool.h>

// Conecta en modo estacion. Devuelve true si obtuvo IP antes del timeout;
// si no, sigue reintentando en segundo plano.
bool wifi_conectar(const char *ssid, const char *password, int timeout_ms);

// true si actualmente hay IP
bool wifi_esta_conectado(void);

#endif // WIFI_INIT_H
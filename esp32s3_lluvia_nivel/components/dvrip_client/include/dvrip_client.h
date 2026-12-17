#ifndef DVRIP_CLIENT_H
#define DVRIP_CLIENT_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// Cliente DVRIP (camaras iCSee/XMEye, puerto TCP 34567), basado en
// python-dvr. Solo implementa login y snapshot.

typedef struct {
    int sock;                  // file descriptor del socket TCP
    uint32_t session_id;       // SessionID devuelto por la cámara tras login
    uint32_t packet_count;     // contador de secuencia de paquetes enviados
    bool logged_in;
} dvrip_ctx_t;

// Conecta y hace login contra la cámara. Devuelve true si el login fue exitoso.
bool dvrip_login(dvrip_ctx_t *ctx, const char *ip, uint16_t port,
                  const char *user, const char *password);

// Pide un snapshot JPEG a la cámara (canal 0 = principal).
// out_buf: buffer donde se escribe el JPEG recibido (el llamador lo reserva)
// out_buf_size: tamaño del buffer
// out_len: tamaño real del JPEG recibido
// Devuelve true si se recibió un JPEG válido (empieza con FF D8 FF).
bool dvrip_snapshot(dvrip_ctx_t *ctx, int channel, uint8_t *out_buf,
                     size_t out_buf_size, size_t *out_len);

// Cierra la conexión.
void dvrip_close(dvrip_ctx_t *ctx);

#endif // DVRIP_CLIENT_H
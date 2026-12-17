#include "dvrip_client.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include "esp_log.h"

static const char *TAG = "dvrip";

// MD5 propio (RFC 1321) para no depender de mbedtls/md5.h

typedef struct {
    uint32_t state[4];
    uint32_t count[2];
    uint8_t buffer[64];
} md5_ctx_t;

static const uint8_t MD5_PADDING[64] = { 0x80 };

#define MD5_F(x, y, z) (((x) & (y)) | ((~x) & (z)))
#define MD5_G(x, y, z) (((x) & (z)) | ((y) & (~z)))
#define MD5_H(x, y, z) ((x) ^ (y) ^ (z))
#define MD5_I(x, y, z) ((y) ^ ((x) | (~z)))
#define MD5_ROTL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

#define MD5_FF(a, b, c, d, x, s, ac) \
    a += MD5_F(b, c, d) + x + ac; a = MD5_ROTL(a, s); a += b;
#define MD5_GG(a, b, c, d, x, s, ac) \
    a += MD5_G(b, c, d) + x + ac; a = MD5_ROTL(a, s); a += b;
#define MD5_HH(a, b, c, d, x, s, ac) \
    a += MD5_H(b, c, d) + x + ac; a = MD5_ROTL(a, s); a += b;
#define MD5_II(a, b, c, d, x, s, ac) \
    a += MD5_I(b, c, d) + x + ac; a = MD5_ROTL(a, s); a += b;

static void md5_transform(uint32_t state[4], const uint8_t block[64]) {
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t x[16];
    for (int i = 0; i < 16; i++) {
        x[i] = ((uint32_t)block[i * 4]) | ((uint32_t)block[i * 4 + 1] << 8) |
               ((uint32_t)block[i * 4 + 2] << 16) | ((uint32_t)block[i * 4 + 3] << 24);
    }

    MD5_FF(a, b, c, d, x[0], 7, 0xd76aa478) MD5_FF(d, a, b, c, x[1], 12, 0xe8c7b756)
    MD5_FF(c, d, a, b, x[2], 17, 0x242070db) MD5_FF(b, c, d, a, x[3], 22, 0xc1bdceee)
    MD5_FF(a, b, c, d, x[4], 7, 0xf57c0faf) MD5_FF(d, a, b, c, x[5], 12, 0x4787c62a)
    MD5_FF(c, d, a, b, x[6], 17, 0xa8304613) MD5_FF(b, c, d, a, x[7], 22, 0xfd469501)
    MD5_FF(a, b, c, d, x[8], 7, 0x698098d8) MD5_FF(d, a, b, c, x[9], 12, 0x8b44f7af)
    MD5_FF(c, d, a, b, x[10], 17, 0xffff5bb1) MD5_FF(b, c, d, a, x[11], 22, 0x895cd7be)
    MD5_FF(a, b, c, d, x[12], 7, 0x6b901122) MD5_FF(d, a, b, c, x[13], 12, 0xfd987193)
    MD5_FF(c, d, a, b, x[14], 17, 0xa679438e) MD5_FF(b, c, d, a, x[15], 22, 0x49b40821)

    MD5_GG(a, b, c, d, x[1], 5, 0xf61e2562) MD5_GG(d, a, b, c, x[6], 9, 0xc040b340)
    MD5_GG(c, d, a, b, x[11], 14, 0x265e5a51) MD5_GG(b, c, d, a, x[0], 20, 0xe9b6c7aa)
    MD5_GG(a, b, c, d, x[5], 5, 0xd62f105d) MD5_GG(d, a, b, c, x[10], 9, 0x02441453)
    MD5_GG(c, d, a, b, x[15], 14, 0xd8a1e681) MD5_GG(b, c, d, a, x[4], 20, 0xe7d3fbc8)
    MD5_GG(a, b, c, d, x[9], 5, 0x21e1cde6) MD5_GG(d, a, b, c, x[14], 9, 0xc33707d6)
    MD5_GG(c, d, a, b, x[3], 14, 0xf4d50d87) MD5_GG(b, c, d, a, x[8], 20, 0x455a14ed)
    MD5_GG(a, b, c, d, x[13], 5, 0xa9e3e905) MD5_GG(d, a, b, c, x[2], 9, 0xfcefa3f8)
    MD5_GG(c, d, a, b, x[7], 14, 0x676f02d9) MD5_GG(b, c, d, a, x[12], 20, 0x8d2a4c8a)

    MD5_HH(a, b, c, d, x[5], 4, 0xfffa3942) MD5_HH(d, a, b, c, x[8], 11, 0x8771f681)
    MD5_HH(c, d, a, b, x[11], 16, 0x6d9d6122) MD5_HH(b, c, d, a, x[14], 23, 0xfde5380c)
    MD5_HH(a, b, c, d, x[1], 4, 0xa4beea44) MD5_HH(d, a, b, c, x[4], 11, 0x4bdecfa9)
    MD5_HH(c, d, a, b, x[7], 16, 0xf6bb4b60) MD5_HH(b, c, d, a, x[10], 23, 0xbebfbc70)
    MD5_HH(a, b, c, d, x[13], 4, 0x289b7ec6) MD5_HH(d, a, b, c, x[0], 11, 0xeaa127fa)
    MD5_HH(c, d, a, b, x[3], 16, 0xd4ef3085) MD5_HH(b, c, d, a, x[6], 23, 0x04881d05)
    MD5_HH(a, b, c, d, x[9], 4, 0xd9d4d039) MD5_HH(d, a, b, c, x[12], 11, 0xe6db99e5)
    MD5_HH(c, d, a, b, x[15], 16, 0x1fa27cf8) MD5_HH(b, c, d, a, x[2], 23, 0xc4ac5665)

    MD5_II(a, b, c, d, x[0], 6, 0xf4292244) MD5_II(d, a, b, c, x[7], 10, 0x432aff97)
    MD5_II(c, d, a, b, x[14], 15, 0xab9423a7) MD5_II(b, c, d, a, x[5], 21, 0xfc93a039)
    MD5_II(a, b, c, d, x[12], 6, 0x655b59c3) MD5_II(d, a, b, c, x[3], 10, 0x8f0ccc92)
    MD5_II(c, d, a, b, x[10], 15, 0xffeff47d) MD5_II(b, c, d, a, x[1], 21, 0x85845dd1)
    MD5_II(a, b, c, d, x[8], 6, 0x6fa87e4f) MD5_II(d, a, b, c, x[15], 10, 0xfe2ce6e0)
    MD5_II(c, d, a, b, x[6], 15, 0xa3014314) MD5_II(b, c, d, a, x[13], 21, 0x4e0811a1)
    MD5_II(a, b, c, d, x[4], 6, 0xf7537e82) MD5_II(d, a, b, c, x[11], 10, 0xbd3af235)
    MD5_II(c, d, a, b, x[2], 15, 0x2ad7d2bb) MD5_II(b, c, d, a, x[9], 21, 0xeb86d391)

    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
}

static void md5_init(md5_ctx_t *ctx) {
    ctx->count[0] = ctx->count[1] = 0;
    ctx->state[0] = 0x67452301;
    ctx->state[1] = 0xefcdab89;
    ctx->state[2] = 0x98badcfe;
    ctx->state[3] = 0x10325476;
}

static void md5_update(md5_ctx_t *ctx, const uint8_t *input, size_t len) {
    size_t index = (ctx->count[0] >> 3) & 0x3F;
    if ((ctx->count[0] += (uint32_t)(len << 3)) < (uint32_t)(len << 3)) {
        ctx->count[1]++;
    }
    ctx->count[1] += (uint32_t)(len >> 29);

    size_t part_len = 64 - index;
    size_t i = 0;
    if (len >= part_len) {
        memcpy(&ctx->buffer[index], input, part_len);
        md5_transform(ctx->state, ctx->buffer);
        for (i = part_len; i + 63 < len; i += 64) {
            md5_transform(ctx->state, &input[i]);
        }
        index = 0;
    }
    memcpy(&ctx->buffer[index], &input[i], len - i);
}

static void md5_final(md5_ctx_t *ctx, uint8_t digest[16]) {
    uint8_t bits[8];
    for (int i = 0; i < 4; i++) {
        bits[i] = (uint8_t)(ctx->count[0] >> (8 * i));
        bits[i + 4] = (uint8_t)(ctx->count[1] >> (8 * i));
    }
    size_t index = (ctx->count[0] >> 3) & 0x3F;
    size_t pad_len = (index < 56) ? (56 - index) : (120 - index);
    md5_update(ctx, MD5_PADDING, pad_len);
    md5_update(ctx, bits, 8);
    for (int i = 0; i < 4; i++) {
        digest[i * 4] = (uint8_t)(ctx->state[i]);
        digest[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 8);
        digest[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 16);
        digest[i * 4 + 3] = (uint8_t)(ctx->state[i] >> 24);
    }
}

// Hash de password de las camaras XMEye: MD5 y luego cada par de bytes
// se mapea a CHARS[(a + b) % 62]. Resultado de 8 caracteres.
static void sofia_hash(const char *password, char out[9]) {
    static const char CHARS[] =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

    uint8_t digest[16];
    md5_ctx_t ctx;
    md5_init(&ctx);
    md5_update(&ctx, (const uint8_t *)password, strlen(password));
    md5_final(&ctx, digest);

    for (int i = 0; i < 8; i++) {
        int sum = digest[i * 2] + digest[i * 2 + 1];
        out[i] = CHARS[sum % 62];
    }
    out[8] = '\0';
}

// Header DVRIP de 20 bytes (struct.pack("BB2xII2xHI") en python-dvr)
typedef struct __attribute__((packed)) {
    uint8_t head;
    uint8_t version;
    uint8_t pad1[2];
    uint32_t session;
    uint32_t sequence;
    uint8_t pad2[2];
    uint16_t msg_id;
    uint32_t data_len;
} dvrip_header_t;

#define DVRIP_HEADER_SIZE 20

// Envia un comando DVRIP con payload JSON y terminador 0x0A 0x00
static bool dvrip_send(dvrip_ctx_t *ctx, uint16_t msg_id, const char *json_payload) {
    size_t json_len = json_payload ? strlen(json_payload) : 0;
    size_t data_len = json_len + 2;

    dvrip_header_t hdr = {
        .head = 0xFF,
        .version = 0x00,
        .pad1 = {0, 0},
        .session = ctx->session_id,
        .sequence = ctx->packet_count,
        .pad2 = {0, 0},
        .msg_id = msg_id,
        .data_len = (uint32_t)data_len,
    };

    size_t total_len = DVRIP_HEADER_SIZE + data_len;
    uint8_t *pkt = malloc(total_len);
    if (!pkt) {
        ESP_LOGE(TAG, "sin memoria para paquete de %d bytes", (int)total_len);
        return false;
    }

    memcpy(pkt, &hdr, DVRIP_HEADER_SIZE);
    if (json_len > 0) {
        memcpy(pkt + DVRIP_HEADER_SIZE, json_payload, json_len);
    }
    pkt[DVRIP_HEADER_SIZE + json_len] = 0x0A;
    pkt[DVRIP_HEADER_SIZE + json_len + 1] = 0x00;

    int sent = send(ctx->sock, pkt, total_len, 0);
    free(pkt);

    if (sent != (int)total_len) {
        ESP_LOGE(TAG, "envio incompleto: %d de %d bytes", sent, (int)total_len);
        return false;
    }
    ctx->packet_count++;
    return true;
}

// Recibe exactamente `len` bytes
static bool recv_exact(int sock, uint8_t *buf, size_t len, int timeout_ms) {
    size_t received = 0;
    struct timeval tv = { .tv_sec = timeout_ms / 1000, .tv_usec = (timeout_ms % 1000) * 1000 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    while (received < len) {
        int n = recv(sock, buf + received, len - received, 0);
        if (n <= 0) {
            ESP_LOGE(TAG, "recv fallo/timeout (recibidos %d de %d)", (int)received, (int)len);
            return false;
        }
        received += n;
    }
    return true;
}

// Extrae un entero de "Campo":123 en un JSON plano
static bool json_extract_int(const char *json, const char *field, int *out) {
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\"", field);
    const char *p = strstr(json, pattern);
    if (!p) return false;
    p = strchr(p + strlen(pattern), ':');
    if (!p) return false;
    *out = atoi(p + 1);
    return true;
}

// Extrae un string de "Campo":"valor" en un JSON plano
static bool json_extract_string(const char *json, const char *field, char *out, size_t out_size) {
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\"", field);
    const char *p = strstr(json, pattern);
    if (!p) return false;
    p = strchr(p + strlen(pattern), ':');
    if (!p) return false;
    p = strchr(p, '"');
    if (!p) return false;
    p++;
    const char *end = strchr(p, '"');
    if (!end) return false;
    size_t len = end - p;
    if (len >= out_size) len = out_size - 1;
    memcpy(out, p, len);
    out[len] = '\0';
    return true;
}

// Lee un header de respuesta y su payload JSON
static bool dvrip_recv_json_reply(dvrip_ctx_t *ctx, char *out_json, size_t out_size) {
    uint8_t hdr_buf[DVRIP_HEADER_SIZE];
    if (!recv_exact(ctx->sock, hdr_buf, DVRIP_HEADER_SIZE, 8000)) {
        return false;
    }
    dvrip_header_t *hdr = (dvrip_header_t *)hdr_buf;
    uint32_t data_len = hdr->data_len;

    if (data_len == 0 || data_len >= out_size) {
        ESP_LOGE(TAG, "data_len de respuesta invalido: %u", (unsigned)data_len);
        return false;
    }

    if (!recv_exact(ctx->sock, (uint8_t *)out_json, data_len, 8000)) {
        return false;
    }
    // Recorta el terminador 0x0A 0x00
    if (data_len >= 2) {
        out_json[data_len - 2] = '\0';
    } else {
        out_json[data_len] = '\0';
    }
    return true;
}

// connect() no bloqueante con timeout: en lwIP el connect() bloqueante
// puede superar el timeout del watchdog si la camara no responde
static int connect_with_timeout(int sock, const struct sockaddr *addr, socklen_t len, int timeout_ms) {
    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(sock, addr, len);
    if (rc == 0) {
        fcntl(sock, F_SETFL, flags);
        return 0;
    }
    if (errno != EINPROGRESS) {
        fcntl(sock, F_SETFL, flags);
        return -1;
    }

    fd_set wfds;
    FD_ZERO(&wfds);
    FD_SET(sock, &wfds);
    struct timeval tv = { .tv_sec = timeout_ms / 1000, .tv_usec = (timeout_ms % 1000) * 1000 };

    rc = select(sock + 1, NULL, &wfds, NULL, &tv);
    fcntl(sock, F_SETFL, flags);
    if (rc <= 0) {
        errno = ETIMEDOUT;
        return -1;
    }

    int so_error = 0;
    socklen_t so_error_len = sizeof(so_error);
    getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_error, &so_error_len);
    if (so_error != 0) {
        errno = so_error;
        return -1;
    }
    return 0;
}

bool dvrip_login(dvrip_ctx_t *ctx, const char *ip, uint16_t port,
                  const char *user, const char *password) {
    memset(ctx, 0, sizeof(dvrip_ctx_t));
    ctx->sock = -1;

    // 1. Conectar el socket TCP
    struct sockaddr_in server_addr = {0};
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &server_addr.sin_addr) != 1) {
        ESP_LOGE(TAG, "IP invalida: %s", ip);
        return false;
    }

    ctx->sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ctx->sock < 0) {
        ESP_LOGE(TAG, "no se pudo crear el socket");
        return false;
    }

    struct timeval tv = { .tv_sec = 8, .tv_usec = 0 };
    setsockopt(ctx->sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(ctx->sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    if (connect_with_timeout(ctx->sock, (struct sockaddr *)&server_addr, sizeof(server_addr), 8000) != 0) {
        ESP_LOGE(TAG, "connect() fallo o timeout a %s:%d", ip, port);
        close(ctx->sock);
        ctx->sock = -1;
        return false;
    }

    // 2. Login (msg_id 1000)
    char hashed_pw[9];
    sofia_hash(password, hashed_pw);

    char login_str[256];
    snprintf(login_str, sizeof(login_str),
             "{\"EncryptType\":\"MD5\",\"LoginType\":\"DVRIP-Web\","
             "\"PassWord\":\"%s\",\"UserName\":\"%s\"}",
             hashed_pw, user);

    if (!dvrip_send(ctx, 1000, login_str)) {
        dvrip_close(ctx);
        return false;
    }

    // 3. Extraer SessionID y Ret
    char reply[512];
    if (!dvrip_recv_json_reply(ctx, reply, sizeof(reply))) {
        ESP_LOGE(TAG, "sin respuesta al login");
        dvrip_close(ctx);
        return false;
    }

    int ret_code = 0;
    char session_hex[32] = {0};
    bool has_ret = json_extract_int(reply, "Ret", &ret_code);
    bool has_session = json_extract_string(reply, "SessionID", session_hex, sizeof(session_hex));

    if (!has_ret || !has_session) {
        ESP_LOGE(TAG, "respuesta de login mal formada: %s", reply);
        dvrip_close(ctx);
        return false;
    }

    if (ret_code != 100 && ret_code != 515) {
        ESP_LOGE(TAG, "login rechazado, Ret=%d (100=OK, 106=user/pass incorrecto)", ret_code);
        dvrip_close(ctx);
        return false;
    }

    ctx->session_id = (uint32_t)strtoul(session_hex, NULL, 16);
    ctx->logged_in = true;

    ESP_LOGI(TAG, "login OK, SessionID=0x%08lX", (unsigned long)ctx->session_id);
    return true;
}

bool dvrip_snapshot(dvrip_ctx_t *ctx, int channel, uint8_t *out_buf,
                     size_t out_buf_size, size_t *out_len) {
    if (!ctx->logged_in || ctx->sock < 0) {
        ESP_LOGE(TAG, "dvrip_snapshot: no hay sesion activa");
        return false;
    }

    // 1. Comando OPSNAP (msg_id 1560); la respuesta es el JPEG binario
    char snap_str[192];
    snprintf(snap_str, sizeof(snap_str),
             "{\"Name\":\"OPSNAP\",\"SessionID\":\"0x%08lX\",\"OPSNAP\":{\"Channel\":%d}}",
             (unsigned long)ctx->session_id, channel);

    if (!dvrip_send(ctx, 1560, snap_str)) return false;

    // 2. Header del frame: data_len en los ultimos 4 bytes
    uint8_t hdr_buf[DVRIP_HEADER_SIZE];
    if (!recv_exact(ctx->sock, hdr_buf, DVRIP_HEADER_SIZE, 8000)) {
        ESP_LOGE(TAG, "sin respuesta al snapshot (timeout)");
        return false;
    }
    uint32_t data_len;
    memcpy(&data_len, hdr_buf + 16, 4);

    if (data_len == 0 || data_len > out_buf_size) {
        ESP_LOGE(TAG, "tamano de frame invalido o buffer chico: %u (buffer=%u)",
                  (unsigned)data_len, (unsigned)out_buf_size);
        return false;
    }

    // 3. Payload
    if (!recv_exact(ctx->sock, out_buf, data_len, 8000)) {
        ESP_LOGE(TAG, "recepcion incompleta del JPEG");
        return false;
    }

    // 4. Buscar la firma JPEG (FF D8 FF) tras el mini-header
    size_t jpeg_start = 0;
    bool found = false;
    size_t search_limit = data_len > 32 ? 32 : data_len;
    for (size_t i = 0; i + 2 < search_limit; i++) {
        if (out_buf[i] == 0xFF && out_buf[i + 1] == 0xD8 && out_buf[i + 2] == 0xFF) {
            jpeg_start = i;
            found = true;
            break;
        }
    }

    if (!found) {
        ESP_LOGE(TAG, "no se encontro firma JPEG (FF D8 FF) en la respuesta");
        return false;
    }

    if (jpeg_start > 0) {
        memmove(out_buf, out_buf + jpeg_start, data_len - jpeg_start);
    }
    *out_len = data_len - jpeg_start;

    ESP_LOGI(TAG, "snapshot OK: %u bytes JPEG (offset %u)", (unsigned)*out_len, (unsigned)jpeg_start);
    return true;
}

void dvrip_close(dvrip_ctx_t *ctx) {
    if (ctx->sock >= 0) {
        close(ctx->sock);
        ctx->sock = -1;
    }
    ctx->logged_in = false;
}
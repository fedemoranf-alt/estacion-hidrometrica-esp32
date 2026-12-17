#include "sdcard.h"
#include "rs485_config.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "driver/spi_master.h"
#include "sdmmc_cmd.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <sys/stat.h>

static const char *TAG   = "SDCARD";
#define MOUNT_POINT        "/sdcard"
#define SPI_HOST           SPI2_HOST
#define AUX_FILE           "/temp_aux.csv"
#define SD_LOCK_TIMEOUT_MS 10000

static sdmmc_card_t *card = NULL;
static SemaphoreHandle_t s_lock = NULL;

// La SD la usan la tarea principal y la de la cámara: todo pasa por este mutex
bool sdcard_lock(void)
{
    if (s_lock == NULL) s_lock = xSemaphoreCreateRecursiveMutex();
    if (s_lock == NULL) return false;
    if (xSemaphoreTakeRecursive(s_lock, pdMS_TO_TICKS(SD_LOCK_TIMEOUT_MS)) != pdTRUE) {
        ESP_LOGE(TAG, "Timeout esperando acceso a la SD");
        return false;
    }
    return true;
}

void sdcard_unlock(void)
{
    if (s_lock != NULL) xSemaphoreGiveRecursive(s_lock);
}

static void full_path(char *out, size_t len, const char *path)
{
    snprintf(out, len, "%s%s", MOUNT_POINT, path);
}

static esp_err_t sd_mount(void)
{
    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files              = 5,
        .allocation_unit_size   = 16 * 1024,
    };

    sdspi_device_config_t slot_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_cfg.gpio_cs = SD_SPI_CS;
    slot_cfg.host_id = SPI_HOST;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();

    sdmmc_card_t *nueva = NULL;
    esp_err_t ret = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot_cfg, &mount_cfg, &nueva);
    if (ret == ESP_OK) card = nueva;
    return ret;
}

// Si al arrancar no había tarjeta, el bus se inicializa recién en el remontaje
static bool spi_listo = false;

static esp_err_t spi_init_once(void)
{
    if (spi_listo) return ESP_OK;

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = SD_SPI_MOSI,
        .miso_io_num = SD_SPI_MISO,
        .sclk_io_num = SD_SPI_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };

    esp_err_t ret = spi_bus_initialize(SPI_HOST, &bus_cfg, SDSPI_DEFAULT_DMA);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Error inicializando SPI: %s", esp_err_to_name(ret));
        return ret;
    }
    spi_listo = true;
    return ESP_OK;
}

esp_err_t sdcard_init(void)
{
    if (s_lock == NULL) s_lock = xSemaphoreCreateRecursiveMutex();

    gpio_config_t det_cfg = {
        .pin_bit_mask = (1ULL << SD_DETECT),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&det_cfg);

    // El pin DET es solo informativo: en el diagrama de la estación el módulo
    // SD no tiene card-detect y, sin cable, la pull-up lo deja en alto. Antes
    // eso impedía montar la SD para siempre; ahora se intenta montar igual.
    if (!sdcard_is_inserted()) {
        ESP_LOGW(TAG, "DET indica sin tarjeta — se intenta montar igual");
    }

    esp_err_t ret = spi_init_once();
    if (ret != ESP_OK) return ret;

    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;
    ret = sd_mount();
    sdcard_unlock();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Error montando SD: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "SD montada correctamente");
    sdmmc_card_print_info(stdout, card);
    return ESP_OK;
}

bool sdcard_is_inserted(void)
{
    // DET es activo en bajo cuando hay tarjeta
    return gpio_get_level(SD_DETECT) == 0;
}

bool sdcard_is_mounted(void)
{
    return card != NULL;
}

esp_err_t sdcard_ensure_file(const char *path, const char *header)
{
    char full[64];
    full_path(full, sizeof(full), path);
    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;

    esp_err_t ret = ESP_OK;
    FILE *f = fopen(full, "r");
    if (f) {
        fclose(f);
    } else {
        f = fopen(full, "w");
        if (!f) {
            ESP_LOGE(TAG, "No se pudo crear: %s", full);
            ret = ESP_FAIL;
        } else {
            fprintf(f, "%s\n", header);
            fclose(f);
            ESP_LOGI(TAG, "Archivo creado: %s", full);
        }
    }

    sdcard_unlock();
    return ret;
}

esp_err_t sdcard_append_line(const char *path, const char *line)
{
    char full[64];
    full_path(full, sizeof(full), path);
    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;

    esp_err_t ret = ESP_OK;
    FILE *f = card ? fopen(full, "a") : NULL;
    if (!f) {
        ESP_LOGE(TAG, "No se pudo abrir para append: %s", full);
        ret = ESP_FAIL;
    } else {
        if (fprintf(f, "%s\n", line) < 0) ret = ESP_FAIL;
        if (fclose(f) != 0) ret = ESP_FAIL;
    }

    sdcard_unlock();
    return ret;
}

esp_err_t sdcard_write_file(const char *path, const uint8_t *data, size_t len)
{
    char full[96];
    full_path(full, sizeof(full), path);
    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;

    esp_err_t ret = ESP_OK;
    FILE *f = card ? fopen(full, "wb") : NULL;
    if (!f) {
        ESP_LOGE(TAG, "No se pudo crear: %s", full);
        ret = ESP_FAIL;
    } else {
        size_t escritos = fwrite(data, 1, len, f);
        if (fclose(f) != 0 || escritos != len) {
            ESP_LOGE(TAG, "Escritura incompleta: %s (%u de %u bytes)",
                     full, (unsigned)escritos, (unsigned)len);
            ret = ESP_FAIL;
        }
    }

    sdcard_unlock();
    return ret;
}

esp_err_t sdcard_mkdir(const char *path)
{
    char full[64];
    full_path(full, sizeof(full), path);
    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;

    esp_err_t ret = ESP_OK;
    if (!card) {
        ret = ESP_ERR_INVALID_STATE;
    } else if (mkdir(full, 0775) != 0 && errno != EEXIST) {
        ESP_LOGW(TAG, "No se pudo crear %s (errno=%d)", full, errno);
        ret = ESP_FAIL;
    }

    sdcard_unlock();
    return ret;
}

esp_err_t sdcard_read_first_record(const char *path, char *buf, size_t buf_len)
{
    char full[64];
    full_path(full, sizeof(full), path);
    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;

    FILE *f = card ? fopen(full, "r") : NULL;
    if (!f) {
        sdcard_unlock();
        return ESP_FAIL;
    }

    char tmp[128];
    bool found = false;
    if (fgets(tmp, sizeof(tmp), f)) {  // saltar cabecera
        while (fgets(tmp, sizeof(tmp), f)) {
            size_t len = strlen(tmp);
            while (len > 0 && (tmp[len-1] == '\n' || tmp[len-1] == '\r')) tmp[--len] = 0;
            if (len == 0) continue;
            strncpy(buf, tmp, buf_len - 1);
            buf[buf_len - 1] = '\0';
            found = true;
            break;
        }
    }

    fclose(f);
    sdcard_unlock();
    return found ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t sdcard_remove_first_record(const char *path, const char *header)
{
    char full[64];
    char aux[64];
    full_path(full, sizeof(full), path);
    full_path(aux, sizeof(aux), AUX_FILE);
    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;

    FILE *src = card ? fopen(full, "r") : NULL;
    if (!src) {
        sdcard_unlock();
        return ESP_FAIL;
    }

    FILE *dst = fopen(aux, "w");
    if (!dst) {
        fclose(src);
        sdcard_unlock();
        return ESP_FAIL;
    }

    bool write_ok = fprintf(dst, "%s\n", header) >= 0;

    char tmp[128];
    if (fgets(tmp, sizeof(tmp), src)) {  // saltar cabecera src
        bool skipped = false;
        while (fgets(tmp, sizeof(tmp), src)) {
            size_t len = strlen(tmp);
            while (len > 0 && (tmp[len-1] == '\n' || tmp[len-1] == '\r')) tmp[--len] = 0;
            if (len == 0) continue;
            if (!skipped) { skipped = true; continue; }  // saltar primer registro
            if (fprintf(dst, "%s\n", tmp) < 0) write_ok = false;
        }
    }

    fclose(src);
    if (fclose(dst) != 0) write_ok = false;

    // Si el auxiliar quedó incompleto, se conserva la cola original
    if (!write_ok) {
        ESP_LOGE(TAG, "Fallo reescribiendo %s — se conserva la cola original", path);
        remove(aux);
        sdcard_unlock();
        return ESP_FAIL;
    }

    remove(full);
    esp_err_t ret = ESP_OK;
    if (rename(aux, full) != 0) {
        ESP_LOGE(TAG, "No se pudo renombrar %s → %s (se repara al reiniciar)", AUX_FILE, path);
        ret = ESP_FAIL;
    } else {
        ESP_LOGI(TAG, "Primer registro eliminado de %s", path);
    }

    sdcard_unlock();
    return ret;
}

uint32_t sdcard_count_records(const char *path)
{
    char full[64];
    full_path(full, sizeof(full), path);
    if (!sdcard_lock()) return 0;

    FILE *f = card ? fopen(full, "r") : NULL;
    if (!f) {
        sdcard_unlock();
        return 0;
    }

    char tmp[128];
    uint32_t count = 0;
    if (fgets(tmp, sizeof(tmp), f)) {  // saltar cabecera
        while (fgets(tmp, sizeof(tmp), f)) {
            size_t len = strlen(tmp);
            while (len > 0 && (tmp[len-1] == '\n' || tmp[len-1] == '\r')) tmp[--len] = 0;
            if (len > 0) count++;
        }
    }

    fclose(f);
    sdcard_unlock();
    return count;
}

bool sdcard_has_records(const char *path)
{
    char rec[8];
    // ESP_OK incluso si el registro no entra en rec: solo importa que exista
    return sdcard_read_first_record(path, rec, sizeof(rec)) == ESP_OK;
}

void sdcard_recover_queue(const char *path)
{
    char full[64];
    char aux[64];
    full_path(full, sizeof(full), path);
    full_path(aux, sizeof(aux), AUX_FILE);
    if (!sdcard_lock()) return;

    struct stat st;
    bool hay_aux   = card && stat(aux, &st) == 0;
    bool hay_final = card && stat(full, &st) == 0;

    if (hay_aux && !hay_final) {
        // Corte entre remove() y rename(): el auxiliar tiene la cola completa
        if (rename(aux, full) == 0) ESP_LOGW(TAG, "Cola %s recuperada desde %s", path, AUX_FILE);
    } else if (hay_aux) {
        // Corte antes de remove(): la cola original sigue intacta
        remove(aux);
        ESP_LOGW(TAG, "Eliminado %s huerfano", AUX_FILE);
    }

    sdcard_unlock();
}

esp_err_t sdcard_unmount(void)
{
    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;
    esp_err_t ret = ESP_OK;
    if (card != NULL) {
        ret = esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
        if (ret == ESP_OK) {
            card = NULL;
            ESP_LOGI(TAG, "SD desmontada");
        } else {
            ESP_LOGW(TAG, "Error desmontando SD: %s", esp_err_to_name(ret));
        }
    }
    sdcard_unlock();
    return ret;
}

esp_err_t sdcard_remount(void)
{
    if (!sdcard_lock()) return ESP_ERR_TIMEOUT;

    esp_err_t ret = spi_init_once();
    if (ret == ESP_OK && card == NULL) ret = sd_mount();

    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "SD remontada correctamente");
    } else {
        ESP_LOGE(TAG, "Error remontando SD: %s", esp_err_to_name(ret));
    }
    sdcard_unlock();
    return ret;
}

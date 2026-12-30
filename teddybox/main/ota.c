#include <stdatomic.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "i18n.h"
#include "esp_ota_ops.h"
#include "esp_image_format.h"
#include "esp_app_format.h"
#include "esp_partition.h"

#include "ota.h"
#include "bootsel.h"

static const char *TAG = "OTA";

#define PROJECT_NAME "teddybox"

/* the browser and the online update would write into the same slot; after a
   finished update it stays set until the restart */
static atomic_flag busy = ATOMIC_FLAG_INIT;

const char *ota_check_header(const uint8_t *data, size_t len, size_t total_len, esp_app_desc_t *desc)
{
    const size_t desc_off = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
    if (len < desc_off + sizeof(esp_app_desc_t))
    {
        return L("File is too small", "Datei ist zu klein");
    }

    const esp_image_header_t *hdr = (const esp_image_header_t *)data;
    if (hdr->magic != ESP_IMAGE_HEADER_MAGIC)
    {
        return L("Not an ESP32 firmware", "Keine ESP32-Firmware");
    }
    if (hdr->chip_id != ESP_CHIP_ID_ESP32S3)
    {
        return L("Firmware is not for the ESP32-S3", "Firmware ist nicht für den ESP32-S3");
    }

    memcpy(desc, data + desc_off, sizeof(*desc));
    if (desc->magic_word != ESP_APP_DESC_MAGIC_WORD)
    {
        return L("Firmware without app description", "Firmware ohne App-Beschreibung");
    }
    desc->project_name[sizeof(desc->project_name) - 1] = 0;
    desc->version[sizeof(desc->version) - 1] = 0;
    if (strcmp(desc->project_name, PROJECT_NAME))
    {
        /* also keeps original Boxine apps out of the TeddyBox slots */
        return L("This is not a TeddyBox firmware", "Das ist keine TeddyBox-Firmware");
    }
    if (total_len == 0)
    {
        return L("Empty file", "Leere Datei");
    }
    return NULL;
}

static const char *session_begin(ota_session_t *s, size_t image_len, bool allow_pd, bool *needs_pd)
{

    s->target = bootsel_get_update_target(false);
    if (!s->target)
    {
        if (!bootsel_get_update_target(true))
        {
            return L("No free slot for an update", "Kein freier Slot für ein Update");
        }
        if (!allow_pd)
        {
            *needs_pd = true;
            return L("The first update needs the slot of the emergency app (PD)", "Für das erste Update wird der Slot der Notfall-App (PD) gebraucht");
        }
        s->target = bootsel_get_update_target(true);
    }
    if (image_len > s->target->size)
    {
        return L("Firmware is too big for the slot", "Firmware ist zu groß für den Slot");
    }

    esp_err_t err = esp_ota_begin(s->target, image_len, &s->handle);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_ota_begin failed (%s)", esp_err_to_name(err));
        return L("Could not prepare the slot", "Slot konnte nicht vorbereitet werden");
    }
    s->started = true;
    ESP_LOGI(TAG, "Writing %u bytes to %s @0x%06x", (unsigned)image_len, s->target->label, s->target->address);
    return NULL;
}

const char *ota_session_begin(ota_session_t *s, size_t image_len, bool allow_pd, bool *needs_pd)
{
    memset(s, 0, sizeof(*s));
    *needs_pd = false;
    if (atomic_flag_test_and_set(&busy))
    {
        return L("An update is already running", "Ein Update läuft schon");
    }
    const char *err = session_begin(s, image_len, allow_pd, needs_pd);
    if (err)
    {
        atomic_flag_clear(&busy);
    }
    return err;
}

const char *ota_session_write(ota_session_t *s, const uint8_t *data, size_t len)
{
    esp_err_t err = esp_ota_write(s->handle, data, len);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_ota_write failed (%s)", esp_err_to_name(err));
        return L("Writing failed", "Schreiben fehlgeschlagen");
    }
    s->written += len;
    return NULL;
}

static const char *session_finish(ota_session_t *s)
{
    s->started = false;
    esp_err_t err = esp_ota_end(s->handle);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_ota_end failed (%s)", esp_err_to_name(err));
        return err == ESP_ERR_OTA_VALIDATE_FAILED ? L("Firmware is damaged (wrong checksum)", "Firmware ist beschädigt (Prüfsumme falsch)") : L("Check failed", "Prüfung fehlgeschlagen");
    }
    err = esp_ota_set_boot_partition(s->target);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed (%s)", esp_err_to_name(err));
        return L("Could not select the new firmware for booting", "Konnte die neue Firmware nicht als Start auswählen");
    }
    ESP_LOGW(TAG, "Update in %s installed, it boots on probation", s->target->label);
    return NULL;
}

const char *ota_session_finish(ota_session_t *s)
{
    const char *err = session_finish(s);
    if (err)
    {
        atomic_flag_clear(&busy);
    }
    return err;
}

void ota_session_abort(ota_session_t *s)
{
    if (s->started)
    {
        esp_ota_abort(s->handle);
        s->started = false;
        atomic_flag_clear(&busy);
    }
}

bool ota_on_probation(void)
{
    esp_ota_img_states_t state;
    const esp_partition_t *running = esp_ota_get_running_partition();
    return esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

void ota_reject_running(const char *why)
{
    ESP_LOGE(TAG, "New firmware does not work here (%s), going back to the previous one", why);
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_ota_mark_app_invalid_rollback_and_reboot();
    /* only returns if there is no previous firmware to go back to */
    ESP_LOGE(TAG, "No previous firmware to go back to, keeping this one");
}

void ota_confirm_running(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (ota_on_probation())
    {
        if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK)
        {
            ESP_LOGW(TAG, "New firmware in %s confirmed, rollback cancelled", running->label);
        }
    }
}

#include <inttypes.h>
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* Mote toolchain/boot smoke test. No peripheral initialization yet. */
void app_main(void)
{
    esp_chip_info_t chip;
    uint32_t flash_bytes = 0;
    esp_chip_info(&chip);
    ESP_ERROR_CHECK(esp_flash_get_size(NULL, &flash_bytes));
    ESP_LOGI("mote-p0", "Mote boot: IDF %s; cores %d; revision %d; flash %" PRIu32,
             esp_get_idf_version(), chip.cores, chip.revision, flash_bytes);
    ESP_LOGI("mote-p0", "PSRAM total %u, free %u",
             (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    for (;;) {
        ESP_LOGI("mote-p0", "alive; free heap %" PRIu32 "; PSRAM free %u/%u",
                 esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM));
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

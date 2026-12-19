#include "i2c_bus.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "i2c_bus";

#define SMARTBIN_I2C_PORT           I2C_NUM_0
#define SMARTBIN_I2C_SETTLE_MS      100
#define SMARTBIN_I2C_RESET_WAIT_MS  5
#define SMARTBIN_I2C_LOCK_TIMEOUT   500

static i2c_master_bus_handle_t s_i2c_bus = NULL;
static SemaphoreHandle_t s_i2c_mutex = NULL;

esp_err_t smartbin_i2c_bus_init(void)
{
    if (s_i2c_bus != NULL) {
        return ESP_OK;
    }

    if (s_i2c_mutex == NULL) {
        s_i2c_mutex = xSemaphoreCreateRecursiveMutex();
        if (s_i2c_mutex == NULL) {
            ESP_LOGE(TAG, "Failed to create shared I2C mutex");
            return ESP_ERR_NO_MEM;
        }
    }

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = SMARTBIN_I2C_PORT,
        .sda_io_num = (gpio_num_t)CONFIG_SMARTBIN_OLED_SDA_GPIO,
        .scl_io_num = (gpio_num_t)CONFIG_SMARTBIN_OLED_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags = {
            .enable_internal_pullup = true,
        },
    };

    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_i2c_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus failed: %s", esp_err_to_name(err));
        s_i2c_bus = NULL;
        return err;
    }

    /* Allow slave power rails and POR state machines to settle after boot */
    vTaskDelay(pdMS_TO_TICKS(SMARTBIN_I2C_SETTLE_MS));

    ESP_LOGI(TAG, "Shared I2C_NUM_0 master bus initialized (SDA=GPIO %d, SCL=GPIO %d)",
             CONFIG_SMARTBIN_OLED_SDA_GPIO, CONFIG_SMARTBIN_OLED_SCL_GPIO);
    return ESP_OK;
}

i2c_master_bus_handle_t smartbin_i2c_bus_get(void)
{
    if (s_i2c_bus == NULL) {
        (void)smartbin_i2c_bus_init();
    }
    return s_i2c_bus;
}

bool smartbin_i2c_lock(uint32_t timeout_ms)
{
    if (s_i2c_mutex == NULL) {
        return false;
    }
    return xSemaphoreTakeRecursive(s_i2c_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void smartbin_i2c_unlock(void)
{
    if (s_i2c_mutex != NULL) {
        xSemaphoreGiveRecursive(s_i2c_mutex);
    }
}

esp_err_t smartbin_i2c_bus_reset(void)
{
    i2c_master_bus_handle_t bus = smartbin_i2c_bus_get();
    if (bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!smartbin_i2c_lock(SMARTBIN_I2C_LOCK_TIMEOUT)) {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err = i2c_master_bus_reset(bus);
    vTaskDelay(pdMS_TO_TICKS(SMARTBIN_I2C_RESET_WAIT_MS));
    smartbin_i2c_unlock();

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2c_master_bus_reset returned %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t smartbin_i2c_probe(uint16_t addr, int timeout_ms)
{
    i2c_master_bus_handle_t bus = smartbin_i2c_bus_get();
    if (bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!smartbin_i2c_lock(SMARTBIN_I2C_LOCK_TIMEOUT)) {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err = i2c_master_probe(bus, addr, timeout_ms);
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        (void)i2c_master_bus_reset(bus);
        vTaskDelay(pdMS_TO_TICKS(SMARTBIN_I2C_RESET_WAIT_MS));
    }

    smartbin_i2c_unlock();
    return err;
}

void smartbin_i2c_diag_scan(void)
{
    i2c_master_bus_handle_t bus = smartbin_i2c_bus_get();
    if (bus == NULL) {
        return;
    }
    if (!smartbin_i2c_lock(2000)) {
        ESP_LOGW(TAG, "Skipping diagnostic I2C scan (bus busy)");
        return;
    }

    ESP_LOGW(TAG, "Running one-shot I2C_NUM_0 diagnostic scan (SDA=%d, SCL=%d)...",
             CONFIG_SMARTBIN_OLED_SDA_GPIO, CONFIG_SMARTBIN_OLED_SCL_GPIO);

    int found = 0;
    for (uint16_t addr = 0x08; addr <= 0x77; addr++) {
        if (i2c_master_probe(bus, addr, 30) == ESP_OK) {
            found++;
            if (found <= 16) {
                ESP_LOGI(TAG, "  I2C device ACK at 0x%02X", (unsigned)addr);
            }
        }
    }

    if (found == 0) {
        ESP_LOGW(TAG, "  No I2C devices responded on SDA=%d, SCL=%d",
                 CONFIG_SMARTBIN_OLED_SDA_GPIO, CONFIG_SMARTBIN_OLED_SCL_GPIO);
    } else if (found > 16) {
        ESP_LOGE(TAG, "  %d addresses ACKed — SDA may be stuck LOW or shorted to GND!", found);
    }

    (void)i2c_master_bus_reset(bus);
    vTaskDelay(pdMS_TO_TICKS(SMARTBIN_I2C_RESET_WAIT_MS));
    smartbin_i2c_unlock();
}

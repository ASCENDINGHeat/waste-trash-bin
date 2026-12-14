#include "i2c_bus.h"
#include "sdkconfig.h"
#include "esp_log.h"

static const char *TAG = "i2c_bus";

#define SMARTBIN_I2C_PORT I2C_NUM_0

static i2c_master_bus_handle_t s_i2c_bus = NULL;

esp_err_t smartbin_i2c_bus_init(void)
{
    if (s_i2c_bus != NULL) {
        return ESP_OK;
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

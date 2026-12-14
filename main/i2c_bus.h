#ifndef I2C_BUS_H
#define I2C_BUS_H

#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the shared I2C_NUM_0 master bus (SCL=GPIO 6, SDA=GPIO 7).
 *        Idempotent: safe to call from multiple subsystems (OLED, INA219, etc.).
 */
esp_err_t smartbin_i2c_bus_init(void);

/**
 * @brief Return the shared I2C_NUM_0 master bus handle (initializes if needed).
 */
i2c_master_bus_handle_t smartbin_i2c_bus_get(void);

#ifdef __cplusplus
}
#endif

#endif /* I2C_BUS_H */

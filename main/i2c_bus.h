#ifndef I2C_BUS_H
#define I2C_BUS_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the shared I2C_NUM_0 master bus (SCL=GPIO 6, SDA=GPIO 7)
 *        and its cross-core mutex. Idempotent: safe to call from multiple subsystems.
 */
esp_err_t smartbin_i2c_bus_init(void);

/**
 * @brief Return the shared I2C_NUM_0 master bus handle (initializes if needed).
 */
i2c_master_bus_handle_t smartbin_i2c_bus_get(void);

/**
 * @brief Acquire the shared I2C_NUM_0 bus mutex (coordinates Core 0 INA219 & Core 1 OLED).
 *
 * @param timeout_ms Maximum wait time in milliseconds.
 * @return true if lock acquired, false on timeout or uninitialized bus.
 */
bool smartbin_i2c_lock(uint32_t timeout_ms);

/**
 * @brief Release the shared I2C_NUM_0 bus mutex.
 */
void smartbin_i2c_unlock(void);

/**
 * @brief Perform a thread-safe I2C_NUM_0 bus reset (clears stuck FSM / NACK state).
 */
esp_err_t smartbin_i2c_bus_reset(void);

/**
 * @brief Thread-safe probe of a single 7-bit I2C address.
 *        Resets the bus automatically if the probe returns an error so NACKs
 *        do not poison subsequent transactions.
 */
esp_err_t smartbin_i2c_probe(uint16_t addr, int timeout_ms);

/**
 * @brief Run a one-shot diagnostic scan across 0x08..0x77, logging found
 *        addresses (and warning on phantom ACKs / SDA-stuck-low), then reset bus.
 */
void smartbin_i2c_diag_scan(void);

#ifdef __cplusplus
}
#endif

#endif /* I2C_BUS_H */

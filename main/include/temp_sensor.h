#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_err.h"

#define TMP102_DEFAULT_ADDR        0x48
#define TMP102_DEFAULT_I2C_FREQ_HZ 100000

typedef struct {
    i2c_port_t i2c_port;
    gpio_num_t sda_gpio;
    gpio_num_t scl_gpio;
    uint32_t i2c_freq_hz;
    uint8_t device_addr;
} temp_sensor_config_t;

/**
 * Initialize the I2C bus and verify that the TMP102 responds.
 */
esp_err_t temp_sensor_init(const temp_sensor_config_t *config);

/**
 * Remove the I2C driver installed by temp_sensor_init().
 */
esp_err_t temp_sensor_deinit(void);

/**
 * Read the current TMP102 temperature in degrees Celsius.
 */
esp_err_t temp_sensor_read_celsius(float *out_celsius);

/**
 * Read the current TMP102 temperature in degrees Fahrenheit.
 */
esp_err_t temp_sensor_read_fahrenheit(float *out_fahrenheit);

/**
 * Put the TMP102 into low-power shutdown mode or return it to continuous mode.
 */
esp_err_t temp_sensor_set_shutdown(bool shutdown);

/**
 * quick setup without choosing setup config
 */
esp_err_t quick_setup_temp_sensor(void);
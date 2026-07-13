#include "temp_sensor.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "esp_log.h"

#define TMP102_REG_TEMP    0x00
#define TMP102_REG_CONFIG  0x01

#define TMP102_CONFIG_SD_BIT 0x0100
#define TMP102_I2C_TIMEOUT_MS 1000

static const char *TAG = "temp_sensor";

static temp_sensor_config_t s_config;
static bool s_initialized = false;

static uint8_t sensor_addr(void)
{
    return s_config.device_addr ? s_config.device_addr : TMP102_DEFAULT_ADDR;
}

static esp_err_t tmp102_write_register(uint8_t reg, uint16_t value)
{
    uint8_t data[3] = {
        reg,
        (uint8_t)(value >> 8),
        (uint8_t)(value & 0xFF),
    };

    return i2c_master_write_to_device(s_config.i2c_port, sensor_addr(),
                                      data, sizeof(data),
                                      pdMS_TO_TICKS(TMP102_I2C_TIMEOUT_MS));
}

static esp_err_t tmp102_read_register(uint8_t reg, uint16_t *out_value)
{
    if (!out_value) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t data[2] = {0};
    esp_err_t err = i2c_master_write_read_device(s_config.i2c_port, sensor_addr(),
                                                 &reg, 1,
                                                 data, sizeof(data),
                                                 pdMS_TO_TICKS(TMP102_I2C_TIMEOUT_MS));
    if (err != ESP_OK) {
        return err;
    }

    *out_value = ((uint16_t)data[0] << 8) | data[1];
    return ESP_OK;
}

esp_err_t temp_sensor_init(const temp_sensor_config_t *config)
{
    if (!config) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_initialized) {
        return ESP_OK;
    }

    s_config = *config;
    if (s_config.i2c_freq_hz == 0) {
        s_config.i2c_freq_hz = TMP102_DEFAULT_I2C_FREQ_HZ;
    }
    if (s_config.device_addr == 0) {
        s_config.device_addr = TMP102_DEFAULT_ADDR;
    }

    i2c_config_t i2c_config = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = s_config.sda_gpio,
        .scl_io_num = s_config.scl_gpio,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = s_config.i2c_freq_hz,
        .clk_flags = 0,
    };

    esp_err_t err = i2c_param_config(s_config.i2c_port, &i2c_config);
    if (err != ESP_OK) {
        return err;
    }

    err = i2c_driver_install(s_config.i2c_port, I2C_MODE_MASTER, 0, 0, 0);
    if (err != ESP_OK) {
        return err;
    }

    s_initialized = true;

    uint16_t config_reg = 0;
    err = tmp102_read_register(TMP102_REG_CONFIG, &config_reg);
    if (err != ESP_OK) {
        i2c_driver_delete(s_config.i2c_port);
        s_initialized = false;
        ESP_LOGE(TAG, "TMP102 not found at 0x%02X: %s", sensor_addr(), esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "TMP102 initialized at I2C address 0x%02X", sensor_addr());
    return ESP_OK;
}

esp_err_t temp_sensor_deinit(void)
{
    if (!s_initialized) {
        return ESP_OK;
    }

    esp_err_t err = i2c_driver_delete(s_config.i2c_port);
    if (err == ESP_OK) {
        memset(&s_config, 0, sizeof(s_config));
        s_initialized = false;
    }
    return err;
}

esp_err_t temp_sensor_read_celsius(float *out_celsius)
{
    if (!out_celsius) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    uint16_t reg_value = 0;
    esp_err_t err = tmp102_read_register(TMP102_REG_TEMP, &reg_value);
    if (err != ESP_OK) {
        return err;
    }

    // In normal mode the TMP102 stores a signed 12-bit value in bits 15:4.
    // Convert the 12-bit two's-complement sample without relying on a signed
    // right shift, whose behavior is implementation-defined in C.
    int16_t raw = (int16_t)(reg_value >> 4);
    if (raw & 0x0800) {
        raw -= 0x1000;
    }

    *out_celsius = raw * 0.0625f;
    return ESP_OK;
}

esp_err_t temp_sensor_read_fahrenheit(float *out_fahrenheit)
{
    if (!out_fahrenheit) {
        return ESP_ERR_INVALID_ARG;
    }

    float celsius = 0.0f;
    esp_err_t err = temp_sensor_read_celsius(&celsius);
    if (err != ESP_OK) {
        return err;
    }

    *out_fahrenheit = (celsius * 1.8f) + 32.0f;
    return ESP_OK;
}

esp_err_t temp_sensor_set_shutdown(bool shutdown)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    uint16_t config_reg = 0;
    esp_err_t err = tmp102_read_register(TMP102_REG_CONFIG, &config_reg);
    if (err != ESP_OK) {
        return err;
    }

    if (shutdown) {
        config_reg |= TMP102_CONFIG_SD_BIT;
    } else {
        config_reg &= ~TMP102_CONFIG_SD_BIT;
    }

    return tmp102_write_register(TMP102_REG_CONFIG, config_reg);
}

esp_err_t quick_setup_temp_sensor(void) {
    temp_sensor_config_t temp_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_gpio = GPIO_NUM_8,
        .scl_gpio = GPIO_NUM_9,
        .i2c_freq_hz = TMP102_DEFAULT_I2C_FREQ_HZ,
        .device_addr = TMP102_DEFAULT_ADDR,
    };

    return temp_sensor_init(&temp_cfg);
}

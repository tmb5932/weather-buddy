#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"

#define WEATHER_LCD_WIDTH   480
#define WEATHER_LCD_HEIGHT  320

/*
 * Edit these for your board wiring. The display and shared button are expected
 * to be present.
 */
#define WEATHER_LCD_SPI_HOST            SPI2_HOST
#define WEATHER_LCD_PIN_MOSI            GPIO_NUM_11
#define WEATHER_LCD_PIN_MISO            GPIO_NUM_NC
#define WEATHER_LCD_PIN_SCLK            GPIO_NUM_12
#define WEATHER_LCD_PIN_CS              GPIO_NUM_10
#define WEATHER_LCD_PIN_DC              GPIO_NUM_14
#define WEATHER_LCD_PIN_RST             GPIO_NUM_18
#define WEATHER_LCD_PIN_BK              GPIO_NUM_17
#define WEATHER_LCD_PIXEL_CLOCK_HZ      (40 * 1000 * 1000)
#define WEATHER_LCD_BACKLIGHT_ON_LEVEL  1

/*
 * Same physical button:
 * - held during startup: open captive portal
 * - pressed after display init: toggle display on/off
 */
#define WEATHER_DISPLAY_BUTTON_GPIO          GPIO_NUM_2
#define WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL  0
#define WEATHER_DISPLAY_BUTTON_DEBOUNCE_MS   50

#define WEATHER_LCD_RGB565(r, g, b) \
    (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

typedef struct weather_display_t *weather_display_handle_t;

typedef enum {
    WEATHER_ICON_UNKNOWN = 0,
    WEATHER_ICON_CLEAR,
    WEATHER_ICON_CLOUDS,
    WEATHER_ICON_RAIN,
    WEATHER_ICON_THUNDERSTORM,
    WEATHER_ICON_SNOW,
    WEATHER_ICON_FOG,
} weather_icon_t;

esp_err_t weather_display_init(weather_display_handle_t *out_display);
esp_err_t weather_display_deinit(weather_display_handle_t display);

esp_err_t weather_display_draw_background(weather_display_handle_t display);
esp_err_t weather_display_draw_background_bitmap(weather_display_handle_t display,
                                                const uint16_t *rgb565_pixels,
                                                int width,
                                                int height);
esp_err_t weather_display_draw_static_chrome(weather_display_handle_t display);
esp_err_t weather_display_set_enabled(weather_display_handle_t display, bool enabled);
bool weather_display_is_enabled(weather_display_handle_t display);
esp_err_t weather_display_update_clock(weather_display_handle_t display,
                                       int month,
                                       int day,
                                       int year,
                                       int hour,
                                       int minute,
                                       bool valid);
esp_err_t weather_display_update_temps(weather_display_handle_t display,
                                       float inside_temp_f,
                                       bool inside_valid,
                                       float outside_temp_f,
                                       bool outside_valid);
esp_err_t weather_display_update_weather(weather_display_handle_t display,
                                         const char *weather_text,
                                         weather_icon_t icon);
esp_err_t weather_display_update(weather_display_handle_t display,
                                 float inside_temp_f,
                                 bool inside_valid,
                                 float outside_temp_f,
                                 bool outside_valid,
                                 const char *weather_text);

#include "weather_display.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define LCD_CMD_MADCTL_BGR  0x08

#define COLOR_BG        WEATHER_LCD_RGB565(0, 0, 0)
#define COLOR_PANEL     WEATHER_LCD_RGB565(21, 32, 44)
#define COLOR_PANEL_2   WEATHER_LCD_RGB565(18, 48, 66)
#define COLOR_PANEL_3   WEATHER_LCD_RGB565(28, 38, 52)
#define COLOR_TEXT      WEATHER_LCD_RGB565(235, 242, 248)
#define COLOR_SHADOW    WEATHER_LCD_RGB565(0, 0, 0)
#define COLOR_MUTED     WEATHER_LCD_RGB565(135, 155, 170)
#define COLOR_ACCENT    WEATHER_LCD_RGB565(42, 178, 132)
#define COLOR_WARN      WEATHER_LCD_RGB565(234, 178, 74)
#define COLOR_RAIN      WEATHER_LCD_RGB565(88, 177, 232)
#define COLOR_SNOW      WEATHER_LCD_RGB565(220, 242, 255)
#define COLOR_STORM     WEATHER_LCD_RGB565(248, 214, 74)
#define COLOR_SUN       WEATHER_LCD_RGB565(247, 190, 66)
#define COLOR_CLOUD     WEATHER_LCD_RGB565(174, 190, 202)

#define SECTION_MARGIN  16
#define SECTION_GAP     12
#define SECTION_W       218
#define SECTION_H       138

#define INDOOR_X    (SECTION_MARGIN + SECTION_W + SECTION_GAP)
#define INDOOR_Y    SECTION_MARGIN
#define INDOOR_W    SECTION_W
#define INDOOR_H    SECTION_H
#define OUTDOOR_X   SECTION_MARGIN
#define OUTDOOR_Y   SECTION_MARGIN
#define OUTDOOR_W   SECTION_W
#define OUTDOOR_H   SECTION_H
#define WEATHER_X   SECTION_MARGIN
#define WEATHER_Y   (SECTION_MARGIN + SECTION_H + SECTION_GAP)
#define WEATHER_W   SECTION_W
#define WEATHER_H   SECTION_H
#define CLOCK_X     (SECTION_MARGIN + SECTION_W + SECTION_GAP)
#define CLOCK_Y     (SECTION_MARGIN + SECTION_H + SECTION_GAP)
#define CLOCK_W     SECTION_W
#define CLOCK_H     SECTION_H

#define MIN(a, b) ((a) < (b) ? (a) : (b))

struct weather_display_t {
    esp_lcd_panel_io_handle_t io;
    const uint16_t *background_pixels;
    SemaphoreHandle_t lock;
    SemaphoreHandle_t color_trans_done;
    TaskHandle_t button_task;
    bool bus_initialized;
    bool button_isr_added;
    bool enabled;
};

static const char *TAG = "weather_display";

extern const uint8_t weather_icon_sun_start[] asm("_binary_sun_sprite_start");
extern const uint8_t weather_icon_rain_start[] asm("_binary_rain_sprite_start");
extern const uint8_t weather_icon_cloudy_start[] asm("_binary_cloudy_sprite_start");
extern const uint8_t weather_icon_snow_start[] asm("_binary_snow_sprite_start");
extern const uint8_t weather_icon_thunder_start[] asm("_binary_thunder_sprite_start");

static const uint8_t font5x7[][7] = {
    ['0'] = {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
    ['1'] = {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    ['2'] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
    ['3'] = {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E},
    ['4'] = {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
    ['5'] = {0x1F, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x1E},
    ['6'] = {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
    ['7'] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    ['8'] = {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
    ['9'] = {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    ['A'] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    ['B'] = {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    ['C'] = {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
    ['D'] = {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E},
    ['E'] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
    ['F'] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    ['G'] = {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},
    ['H'] = {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    ['I'] = {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
    ['J'] = {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C},
    ['K'] = {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
    ['L'] = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    ['M'] = {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},
    ['N'] = {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
    ['O'] = {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    ['P'] = {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    ['Q'] = {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},
    ['R'] = {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    ['S'] = {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},
    ['T'] = {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    ['U'] = {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    ['V'] = {0x11, 0x11, 0x11, 0x11, 0x0A, 0x0A, 0x04},
    ['W'] = {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11},
    ['X'] = {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
    ['Y'] = {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},
    ['Z'] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},
    ['-'] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00},
    ['.'] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},
    ['/'] = {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10},
    [':'] = {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00},
    ['%'] = {0x19, 0x19, 0x02, 0x04, 0x08, 0x13, 0x13},
    ['?'] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04},
};

static esp_err_t lcd_send_cmd(weather_display_handle_t display, uint8_t cmd)
{
    return esp_lcd_panel_io_tx_param(display->io, cmd, NULL, 0);
}

static esp_err_t lcd_send_cmd_data(weather_display_handle_t display, uint8_t cmd, const void *data, size_t size)
{
    return esp_lcd_panel_io_tx_param(display->io, cmd, data, size);
}

static bool IRAM_ATTR color_trans_done_cb(esp_lcd_panel_io_handle_t panel_io,
                                         esp_lcd_panel_io_event_data_t *edata,
                                         void *user_ctx)
{
    weather_display_handle_t display = (weather_display_handle_t)user_ctx;
    BaseType_t higher_priority_task_woken = pdFALSE;
    xSemaphoreGiveFromISR(display->color_trans_done, &higher_priority_task_woken);
    return higher_priority_task_woken == pdTRUE;
}

static esp_err_t lcd_send_color_sync(weather_display_handle_t display,
                                     const void *color,
                                     size_t size)
{
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_color(display->io, LCD_CMD_RAMWR, color, size),
                        TAG, "queue color transfer failed");
    ESP_RETURN_ON_FALSE(xSemaphoreTake(display->color_trans_done, portMAX_DELAY) == pdTRUE,
                        ESP_ERR_TIMEOUT, TAG, "color transfer did not complete");
    return ESP_OK;
}

static esp_err_t lcd_set_backlight(bool on)
{
    if (WEATHER_LCD_PIN_BK == GPIO_NUM_NC) {
        return ESP_OK;
    }
    gpio_set_level(WEATHER_LCD_PIN_BK, on ? WEATHER_LCD_BACKLIGHT_ON_LEVEL : !WEATHER_LCD_BACKLIGHT_ON_LEVEL);
    return ESP_OK;
}

static TickType_t ms_to_ticks(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    return ticks > 0 ? ticks : 1;
}

static esp_err_t display_lock(weather_display_handle_t display)
{
    if (display->lock && xSemaphoreTake(display->lock, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

static void display_unlock(weather_display_handle_t display)
{
    if (display->lock) {
        xSemaphoreGive(display->lock);
    }
}

static void IRAM_ATTR button_isr_handler(void *arg)
{
    weather_display_handle_t display = (weather_display_handle_t)arg;
    BaseType_t higher_priority_task_woken = pdFALSE;

    if (display && display->button_task) {
        vTaskNotifyGiveFromISR(display->button_task, &higher_priority_task_woken);
        portYIELD_FROM_ISR(higher_priority_task_woken);
    }
}

static void button_task(void *arg)
{
    weather_display_handle_t display = (weather_display_handle_t)arg;
    const int button_gpio = WEATHER_DISPLAY_BUTTON_GPIO;

    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        vTaskDelay(ms_to_ticks(WEATHER_DISPLAY_BUTTON_DEBOUNCE_MS));

        if (gpio_get_level(button_gpio) == WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL) {
            ESP_ERROR_CHECK_WITHOUT_ABORT(weather_display_set_enabled(display, !weather_display_is_enabled(display)));

            while (gpio_get_level(button_gpio) == WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL) {
                vTaskDelay(ms_to_ticks(10));
            }
        }
    }
}

static esp_err_t lcd_reset(weather_display_handle_t display)
{
    if (WEATHER_LCD_PIN_RST == GPIO_NUM_NC) {
        ESP_RETURN_ON_ERROR(lcd_send_cmd(display, LCD_CMD_SWRESET), TAG, "software reset failed");
        vTaskDelay(pdMS_TO_TICKS(150));
        return ESP_OK;
    }

    gpio_set_level(WEATHER_LCD_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(WEATHER_LCD_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
    return ESP_OK;
}

static esp_err_t lcd_init_panel(weather_display_handle_t display)
{
    const uint8_t cmd_f0_enable[] = {0xC3};
    const uint8_t cmd_f0_magic[] = {0x96};
    // Landscape orientation: swap row/column addressing without mirroring X.
    const uint8_t madctl[] = {LCD_CMD_MV_BIT | LCD_CMD_MADCTL_BGR};
    const uint8_t colmod[] = {0x55};
    const uint8_t cmd_b4[] = {0x01};
    const uint8_t cmd_b6[] = {0x80, 0x02, 0x3B};
    const uint8_t cmd_e8[] = {0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33};
    const uint8_t cmd_c1[] = {0x06};
    const uint8_t cmd_c2[] = {0xA7};
    const uint8_t cmd_c5[] = {0x18};
    const uint8_t gamma_pos[] = {0xF0, 0x09, 0x0B, 0x06, 0x04, 0x15, 0x2F, 0x54, 0x42, 0x3C, 0x17, 0x14, 0x18, 0x1B};
    const uint8_t gamma_neg[] = {0xE0, 0x09, 0x0B, 0x06, 0x04, 0x03, 0x2B, 0x43, 0x42, 0x3B, 0x16, 0x14, 0x17, 0x1B};
    const uint8_t cmd_f0_disable[] = {0x3C};
    const uint8_t cmd_f0_end[] = {0x69};

    ESP_RETURN_ON_ERROR(lcd_reset(display), TAG, "panel reset failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xF0, cmd_f0_enable, sizeof(cmd_f0_enable)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xF0, cmd_f0_magic, sizeof(cmd_f0_magic)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, LCD_CMD_MADCTL, madctl, sizeof(madctl)), TAG, "madctl failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, LCD_CMD_COLMOD, colmod, sizeof(colmod)), TAG, "colmod failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xB4, cmd_b4, sizeof(cmd_b4)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xB6, cmd_b6, sizeof(cmd_b6)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xE8, cmd_e8, sizeof(cmd_e8)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xC1, cmd_c1, sizeof(cmd_c1)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xC2, cmd_c2, sizeof(cmd_c2)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xC5, cmd_c5, sizeof(cmd_c5)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xE0, gamma_pos, sizeof(gamma_pos)), TAG, "gamma failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xE1, gamma_neg, sizeof(gamma_neg)), TAG, "gamma failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xF0, cmd_f0_disable, sizeof(cmd_f0_disable)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, 0xF0, cmd_f0_end, sizeof(cmd_f0_end)), TAG, "init failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd(display, LCD_CMD_SLPOUT), TAG, "sleep out failed");
    vTaskDelay(pdMS_TO_TICKS(120));
    ESP_RETURN_ON_ERROR(lcd_send_cmd(display, LCD_CMD_DISPON), TAG, "display on failed");
    vTaskDelay(pdMS_TO_TICKS(20));

    return ESP_OK;
}

static esp_err_t set_window(weather_display_handle_t display, int x, int y, int width, int height)
{
    const int x1 = x + width - 1;
    const int y1 = y + height - 1;
    const uint8_t caset[] = {(uint8_t)(x >> 8), (uint8_t)x, (uint8_t)(x1 >> 8), (uint8_t)x1};
    const uint8_t raset[] = {(uint8_t)(y >> 8), (uint8_t)y, (uint8_t)(y1 >> 8), (uint8_t)y1};

    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, LCD_CMD_CASET, caset, sizeof(caset)), TAG, "set columns failed");
    ESP_RETURN_ON_ERROR(lcd_send_cmd_data(display, LCD_CMD_RASET, raset, sizeof(raset)), TAG, "set rows failed");
    return ESP_OK;
}

static esp_err_t fill_rect(weather_display_handle_t display, int x, int y, int width, int height, uint16_t color)
{
    if (width <= 0 || height <= 0) {
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(x >= 0 && y >= 0 && x + width <= WEATHER_LCD_WIDTH && y + height <= WEATHER_LCD_HEIGHT,
                        ESP_ERR_INVALID_ARG, TAG, "draw rectangle out of bounds");
    const size_t chunk_pixels = (size_t)width * MIN(height, 24);
    uint8_t *chunk = heap_caps_malloc(chunk_pixels * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(chunk != NULL, ESP_ERR_NO_MEM, TAG, "no memory for fill buffer");

    for (size_t i = 0; i < chunk_pixels; i++) {
        chunk[i * 2] = color >> 8;
        chunk[i * 2 + 1] = color & 0xFF;
    }

    esp_err_t ret = ESP_OK;
    for (int row = 0; row < height && ret == ESP_OK; row += 24) {
        int rows = MIN(24, height - row);
        size_t now = (size_t)width * rows;
        ret = set_window(display, x, y + row, width, rows);
        if (ret == ESP_OK) {
            ret = lcd_send_color_sync(display, chunk, now * 2);
        }
    }

    heap_caps_free(chunk);
    return ret;
}

static esp_err_t draw_rgb565_bitmap(weather_display_handle_t display,
                                    int x,
                                    int y,
                                    const uint16_t *pixels,
                                    int width,
                                    int height)
{
    ESP_RETURN_ON_FALSE(pixels != NULL, ESP_ERR_INVALID_ARG, TAG, "bitmap pixels are NULL");
    ESP_RETURN_ON_FALSE(width > 0 && height > 0, ESP_ERR_INVALID_ARG, TAG, "bad bitmap size");
    ESP_RETURN_ON_FALSE(x >= 0 && y >= 0 && x + width <= WEATHER_LCD_WIDTH && y + height <= WEATHER_LCD_HEIGHT,
                        ESP_ERR_INVALID_ARG, TAG, "bitmap out of bounds");
    const int rows_per_chunk = MIN(height, 16);
    const size_t chunk_pixels = (size_t)width * rows_per_chunk;
    uint8_t *chunk = heap_caps_malloc(chunk_pixels * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(chunk != NULL, ESP_ERR_NO_MEM, TAG, "no memory for bitmap buffer");

    esp_err_t ret = ESP_OK;
    for (int row = 0; row < height && ret == ESP_OK; row += rows_per_chunk) {
        int rows = MIN(rows_per_chunk, height - row);
        size_t pixels_now = (size_t)width * rows;
        for (size_t i = 0; i < pixels_now; i++) {
            uint16_t color = pixels[(size_t)row * width + i];
            chunk[i * 2] = color >> 8;
            chunk[i * 2 + 1] = color & 0xFF;
        }
        ret = set_window(display, x, y + row, width, rows);
        if (ret == ESP_OK) {
            ret = lcd_send_color_sync(display, chunk, pixels_now * 2);
        }
    }

    heap_caps_free(chunk);
    return ret;
}

static esp_err_t restore_background_rect(weather_display_handle_t display,
                                         int x, int y, int width, int height)
{
    if (!display->background_pixels) {
        return fill_rect(display, x, y, width, height, COLOR_BG);
    }

    ESP_RETURN_ON_FALSE(x >= 0 && y >= 0 && x + width <= WEATHER_LCD_WIDTH &&
                        y + height <= WEATHER_LCD_HEIGHT,
                        ESP_ERR_INVALID_ARG, TAG, "background restore out of bounds");

    const int rows_per_chunk = MIN(height, 16);
    const size_t chunk_pixels = (size_t)width * rows_per_chunk;
    uint8_t *chunk = heap_caps_malloc(chunk_pixels * 2,
                                      MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(chunk != NULL, ESP_ERR_NO_MEM, TAG, "no memory for background restore");

    esp_err_t ret = ESP_OK;
    for (int row = 0; row < height && ret == ESP_OK; row += rows_per_chunk) {
        int rows = MIN(rows_per_chunk, height - row);
        for (int chunk_row = 0; chunk_row < rows; chunk_row++) {
            const uint16_t *source = display->background_pixels +
                                     (size_t)(y + row + chunk_row) * WEATHER_LCD_WIDTH + x;
            for (int col = 0; col < width; col++) {
                uint16_t color = source[col];
                size_t i = (size_t)chunk_row * width + col;
                chunk[i * 2] = color >> 8;
                chunk[i * 2 + 1] = color & 0xFF;
            }
        }
        ret = set_window(display, x, y + row, width, rows);
        if (ret == ESP_OK) {
            ret = lcd_send_color_sync(display, chunk, (size_t)width * rows * 2);
        }
    }

    heap_caps_free(chunk);
    return ret;
}

static esp_err_t draw_panel_outline(weather_display_handle_t display,
                                    int x, int y, int width, int height)
{
    const int thickness = 2;
    ESP_RETURN_ON_ERROR(fill_rect(display, x, y, width, thickness, COLOR_MUTED), TAG, "panel border failed");
    ESP_RETURN_ON_ERROR(fill_rect(display, x, y + height - thickness, width, thickness, COLOR_MUTED),
                        TAG, "panel border failed");
    ESP_RETURN_ON_ERROR(fill_rect(display, x, y + thickness, thickness, height - thickness * 2, COLOR_MUTED),
                        TAG, "panel border failed");
    return fill_rect(display, x + width - thickness, y + thickness, thickness,
                     height - thickness * 2, COLOR_MUTED);
}

static esp_err_t draw_char(weather_display_handle_t display, int x, int y, char c, int scale, uint16_t color)
{
    if (c >= 'a' && c <= 'z') {
        c = (char)toupper((int)c);
    }
    if (c == ' ') {
        return ESP_OK;
    }
    bool glyph_defined = (unsigned char)c < sizeof(font5x7) / sizeof(font5x7[0]);
    if (glyph_defined) {
        glyph_defined = false;
        for (int row = 0; row < 7; row++) {
            if (font5x7[(int)c][row] != 0) {
                glyph_defined = true;
                break;
            }
        }
    }
    if (!glyph_defined) {
        c = '-';
    }

    for (int row = 0; row < 7; row++) {
        uint8_t bits = font5x7[(int)c][row];
        for (int col = 0; col < 5; col++) {
            if (bits & (1 << (4 - col))) {
                ESP_RETURN_ON_ERROR(fill_rect(display, x + col * scale, y + row * scale, scale, scale, color),
                                    TAG, "draw char failed");
            }
        }
    }
    return ESP_OK;
}

static esp_err_t draw_text(weather_display_handle_t display, int x, int y, const char *text, int scale, uint16_t color)
{
    int cursor_x = x;
    while (text && *text) {
        ESP_RETURN_ON_ERROR(draw_char(display, cursor_x, y, *text, scale, color), TAG, "draw text failed");
        cursor_x += 6 * scale;
        text++;
    }
    return ESP_OK;
}

static int text_width(const char *text, int scale)
{
    return text ? (int)strlen(text) * 6 * scale : 0;
}

static esp_err_t draw_weather_word(weather_display_handle_t display, const char *weather_text)
{
    char line[64];
    if (weather_text && weather_text[0]) {
        snprintf(line, sizeof(line), "%s", weather_text);
    } else {
        snprintf(line, sizeof(line), "UNKNOWN");
    }

    for (char *p = line; *p; p++) {
        *p = (char)toupper((int)*p);
        if (!isalnum((int)*p) && *p != ' ' && *p != '-' && *p != '.') {
            *p = ' ';
        }
    }

    int scale = text_width(line, 3) <= WEATHER_W - 32 ? 3 : 2;
    int max_chars = (WEATHER_W - 16) / (6 * scale);
    if ((int)strlen(line) > max_chars) {
        line[max_chars] = '\0';
    }
    int x = WEATHER_X + (WEATHER_W - text_width(line, scale)) / 2;
    if (x < WEATHER_X + 8) {
        x = WEATHER_X + 8;
    }
    ESP_RETURN_ON_ERROR(draw_text(display, x + 2, WEATHER_Y + 114,
                                  line, scale, COLOR_SHADOW),
                        TAG, "draw weather text shadow failed");
    return draw_text(display, x, WEATHER_Y + 112, line, scale, COLOR_TEXT);
}

static esp_err_t draw_weather_sprite(weather_display_handle_t display, const uint8_t *sprite)
{
    ESP_RETURN_ON_FALSE(sprite && memcmp(sprite, "WIC1", 4) == 0,
                        ESP_ERR_INVALID_ARG, TAG, "invalid weather sprite");

    const int width = sprite[4] | (sprite[5] << 8);
    const int height = sprite[6] | (sprite[7] << 8);
    ESP_RETURN_ON_FALSE(width > 0 && height > 0 && width <= WEATHER_W - 4 && height <= WEATHER_H - 38,
                        ESP_ERR_INVALID_SIZE, TAG, "weather sprite dimensions are invalid");

    const uint8_t *rgb565 = sprite + 8;
    const uint8_t *mask = rgb565 + (size_t)width * height * 2;
    const int x = WEATHER_X + (WEATHER_W - width) / 2;
    const int y = WEATHER_Y + 36;
    const int rows_per_chunk = MIN(height, 16);
    const size_t chunk_pixels = (size_t)width * rows_per_chunk;
    uint8_t *chunk = heap_caps_malloc(chunk_pixels * 2,
                                      MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(chunk != NULL, ESP_ERR_NO_MEM, TAG, "no memory for weather sprite");

    esp_err_t ret = ESP_OK;
    for (int row = 0; row < height && ret == ESP_OK; row += rows_per_chunk) {
        int rows = MIN(rows_per_chunk, height - row);
        for (int chunk_row = 0; chunk_row < rows; chunk_row++) {
            for (int col = 0; col < width; col++) {
                size_t sprite_index = (size_t)(row + chunk_row) * width + col;
                uint16_t color;
                if (mask[sprite_index / 8] & (0x80 >> (sprite_index % 8))) {
                    color = rgb565[sprite_index * 2] | (rgb565[sprite_index * 2 + 1] << 8);
                } else if (display->background_pixels) {
                    color = display->background_pixels[(size_t)(y + row + chunk_row) * WEATHER_LCD_WIDTH + x + col];
                } else {
                    color = COLOR_BG;
                }
                size_t chunk_index = (size_t)chunk_row * width + col;
                chunk[chunk_index * 2] = color >> 8;
                chunk[chunk_index * 2 + 1] = color & 0xFF;
            }
        }
        ret = set_window(display, x, y + row, width, rows);
        if (ret == ESP_OK) {
            ret = lcd_send_color_sync(display, chunk, (size_t)width * rows * 2);
        }
    }

    heap_caps_free(chunk);
    return ret;
}

static esp_err_t draw_weather_icon(weather_display_handle_t display, weather_icon_t icon)
{
    esp_err_t ret = ESP_OK;

    switch (icon) {
        case WEATHER_ICON_CLEAR:
            ret = draw_weather_sprite(display, weather_icon_sun_start);
            break;
        case WEATHER_ICON_CLOUDS:
            ret = draw_weather_sprite(display, weather_icon_cloudy_start);
            break;
        case WEATHER_ICON_RAIN:
            ret = draw_weather_sprite(display, weather_icon_rain_start);
            break;
        case WEATHER_ICON_THUNDERSTORM:
            ret = draw_weather_sprite(display, weather_icon_thunder_start);
            break;
        case WEATHER_ICON_SNOW:
            ret = draw_weather_sprite(display, weather_icon_snow_start);
            break;
        case WEATHER_ICON_FOG:
            for (int i = 0; i < 4 && ret == ESP_OK; i++) {
                int line_width = (i == 1 || i == 2) ? 82 : 64;
                int line_x = WEATHER_X + (WEATHER_W - line_width) / 2;
                ret = fill_rect(display, line_x, WEATHER_Y + 53 + i * 12,
                                line_width, 5, COLOR_TEXT);
            }
            break;
        case WEATHER_ICON_UNKNOWN:
        default:
            ret = draw_text(display, WEATHER_X + (WEATHER_W - text_width("?", 6)) / 2 + 2,
                            WEATHER_Y + 51, "?", 6, COLOR_SHADOW);
            if (ret == ESP_OK) {
                ret = draw_text(display, WEATHER_X + (WEATHER_W - text_width("?", 6)) / 2,
                                WEATHER_Y + 49, "?", 6, COLOR_TEXT);
            }
            break;
    }

    return ret;
}

esp_err_t weather_display_init(weather_display_handle_t *out_display)
{
    esp_err_t ret = ESP_OK;

    ESP_RETURN_ON_FALSE(out_display != NULL, ESP_ERR_INVALID_ARG, TAG, "out_display is NULL");
    ESP_RETURN_ON_FALSE(WEATHER_LCD_PIN_MOSI != GPIO_NUM_NC, ESP_ERR_INVALID_ARG, TAG, "MOSI pin is required");
    ESP_RETURN_ON_FALSE(WEATHER_LCD_PIN_SCLK != GPIO_NUM_NC, ESP_ERR_INVALID_ARG, TAG, "SCLK pin is required");
    ESP_RETURN_ON_FALSE(WEATHER_LCD_PIN_CS != GPIO_NUM_NC, ESP_ERR_INVALID_ARG, TAG, "CS pin is required");
    ESP_RETURN_ON_FALSE(WEATHER_LCD_PIN_DC != GPIO_NUM_NC, ESP_ERR_INVALID_ARG, TAG, "DC pin is required");
    ESP_RETURN_ON_FALSE(WEATHER_DISPLAY_BUTTON_GPIO != GPIO_NUM_NC, ESP_ERR_INVALID_ARG, TAG, "button pin is required");

    weather_display_handle_t display = calloc(1, sizeof(*display));
    ESP_RETURN_ON_FALSE(display != NULL, ESP_ERR_NO_MEM, TAG, "no memory for display");

    display->lock = xSemaphoreCreateMutex();
    ESP_GOTO_ON_FALSE(display->lock != NULL, ESP_ERR_NO_MEM, fail, TAG, "no memory for display lock");
    display->color_trans_done = xSemaphoreCreateBinary();
    ESP_GOTO_ON_FALSE(display->color_trans_done != NULL, ESP_ERR_NO_MEM, fail, TAG,
                      "no memory for color transfer semaphore");

    if (WEATHER_LCD_PIN_BK != GPIO_NUM_NC || WEATHER_LCD_PIN_RST != GPIO_NUM_NC) {
        uint64_t pin_mask = 0;
        if (WEATHER_LCD_PIN_BK != GPIO_NUM_NC) {
            pin_mask |= 1ULL << WEATHER_LCD_PIN_BK;
        }
        if (WEATHER_LCD_PIN_RST != GPIO_NUM_NC) {
            pin_mask |= 1ULL << WEATHER_LCD_PIN_RST;
        }
        gpio_config_t io_conf = {
            .pin_bit_mask = pin_mask,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        ESP_GOTO_ON_ERROR(gpio_config(&io_conf), fail, TAG, "gpio config failed");
    }
    ESP_GOTO_ON_ERROR(lcd_set_backlight(false), fail, TAG, "backlight off failed");

    spi_bus_config_t bus_config = {
        .mosi_io_num = WEATHER_LCD_PIN_MOSI,
        .miso_io_num = WEATHER_LCD_PIN_MISO,
        .sclk_io_num = WEATHER_LCD_PIN_SCLK,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = WEATHER_LCD_WIDTH * 40 * 2,
    };

    ret = spi_bus_initialize(WEATHER_LCD_SPI_HOST, &bus_config, SPI_DMA_CH_AUTO);
    if (ret == ESP_OK) {
        display->bus_initialized = true;
    } else if (ret != ESP_ERR_INVALID_STATE) {
        ESP_GOTO_ON_ERROR(ret, fail, TAG, "spi bus init failed");
    } else {
        ret = ESP_OK;
    }

    esp_lcd_panel_io_spi_config_t io_config = {
        .cs_gpio_num = WEATHER_LCD_PIN_CS,
        .dc_gpio_num = WEATHER_LCD_PIN_DC,
        .spi_mode = 0,
        .pclk_hz = WEATHER_LCD_PIXEL_CLOCK_HZ,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)WEATHER_LCD_SPI_HOST, &io_config, &display->io),
                      fail, TAG, "create LCD SPI IO failed");
    const esp_lcd_panel_io_callbacks_t io_callbacks = {
        .on_color_trans_done = color_trans_done_cb,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(display->io, &io_callbacks, display),
                      fail, TAG, "register LCD IO callbacks failed");
    ESP_GOTO_ON_ERROR(lcd_init_panel(display), fail, TAG, "LCD panel init failed");
    ESP_GOTO_ON_ERROR(weather_display_set_enabled(display, true), fail, TAG, "display on failed");

    int button_gpio = WEATHER_DISPLAY_BUTTON_GPIO;
    gpio_config_t button_conf = {
        .pin_bit_mask = 1ULL << button_gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL == 0 ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL == 1 ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .intr_type = WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL == 0 ? GPIO_INTR_NEGEDGE : GPIO_INTR_POSEDGE,
    };
    ESP_GOTO_ON_ERROR(gpio_config(&button_conf), fail, TAG, "button gpio config failed");

    BaseType_t task_ok = xTaskCreate(button_task, "display_button", 3072, display, 5, &display->button_task);
    ESP_GOTO_ON_FALSE(task_ok == pdPASS, ESP_ERR_NO_MEM, fail, TAG, "button task create failed");

    ret = gpio_install_isr_service(0);
    if (ret == ESP_ERR_INVALID_STATE) {
        ret = ESP_OK;
    }
    ESP_GOTO_ON_ERROR(ret, fail, TAG, "gpio isr service install failed");
    ESP_GOTO_ON_ERROR(gpio_isr_handler_add(button_gpio, button_isr_handler, display),
                      fail, TAG, "button isr add failed");
    display->button_isr_added = true;

    *out_display = display;
    ESP_LOGI(TAG, "ST7796 display ready via esp_lcd SPI IO");
    return ESP_OK;

fail:
    weather_display_deinit(display);
    return ret;
}

esp_err_t weather_display_deinit(weather_display_handle_t display)
{
    if (display == NULL) {
        return ESP_OK;
    }
    if (display->button_isr_added) {
        gpio_isr_handler_remove(WEATHER_DISPLAY_BUTTON_GPIO);
    }
    if (display->button_task) {
        vTaskDelete(display->button_task);
    }
    lcd_set_backlight(false);
    if (display->io) {
        esp_lcd_panel_io_del(display->io);
    }
    if (display->bus_initialized) {
        spi_bus_free(WEATHER_LCD_SPI_HOST);
    }
    if (display->lock) {
        vSemaphoreDelete(display->lock);
    }
    if (display->color_trans_done) {
        vSemaphoreDelete(display->color_trans_done);
    }
    free(display);
    return ESP_OK;
}

esp_err_t weather_display_set_enabled(weather_display_handle_t display, bool enabled)
{
    ESP_RETURN_ON_FALSE(display != NULL, ESP_ERR_INVALID_ARG, TAG, "display is NULL");
    ESP_RETURN_ON_ERROR(display_lock(display), TAG, "display lock failed");
    esp_err_t ret = lcd_send_cmd(display, enabled ? LCD_CMD_DISPON : LCD_CMD_DISPOFF);
    if (ret == ESP_OK) {
        ret = lcd_set_backlight(enabled);
    }
    if (ret == ESP_OK) {
        display->enabled = enabled;
    }
    display_unlock(display);
    ESP_RETURN_ON_ERROR(ret, TAG, "display on/off failed");
    ESP_LOGI(TAG, "Display %s", enabled ? "on" : "off");
    return ESP_OK;
}

bool weather_display_is_enabled(weather_display_handle_t display)
{
    return display ? display->enabled : false;
}

esp_err_t weather_display_draw_background(weather_display_handle_t display)
{
    ESP_RETURN_ON_FALSE(display != NULL, ESP_ERR_INVALID_ARG, TAG, "display is NULL");
    ESP_RETURN_ON_ERROR(display_lock(display), TAG, "display lock failed");
    if (!display->enabled) {
        display_unlock(display);
        return ESP_OK;
    }
    esp_err_t ret = fill_rect(display, 0, 0, WEATHER_LCD_WIDTH, WEATHER_LCD_HEIGHT, COLOR_BG);
    display_unlock(display);
    return ret;
}

esp_err_t weather_display_draw_background_bitmap(weather_display_handle_t display,
                                                const uint16_t *rgb565_pixels,
                                                int width,
                                                int height)
{
    ESP_RETURN_ON_FALSE(display != NULL, ESP_ERR_INVALID_ARG, TAG, "display is NULL");
    ESP_RETURN_ON_FALSE(width == WEATHER_LCD_WIDTH && height == WEATHER_LCD_HEIGHT,
                        ESP_ERR_INVALID_ARG, TAG, "background bitmap must match LCD size");
    display->background_pixels = rgb565_pixels;
    ESP_RETURN_ON_ERROR(display_lock(display), TAG, "display lock failed");
    if (!display->enabled) {
        display_unlock(display);
        return ESP_OK;
    }
    esp_err_t ret = draw_rgb565_bitmap(display, 0, 0, rgb565_pixels, width, height);
    display_unlock(display);
    return ret;
}

esp_err_t weather_display_draw_static_chrome(weather_display_handle_t display)
{
    ESP_RETURN_ON_FALSE(display != NULL, ESP_ERR_INVALID_ARG, TAG, "display is NULL");
    ESP_RETURN_ON_ERROR(display_lock(display), TAG, "display lock failed");
    if (!display->enabled) {
        display_unlock(display);
        return ESP_OK;
    }

    esp_err_t ret = draw_panel_outline(display, INDOOR_X, INDOOR_Y, INDOOR_W, INDOOR_H);
    if (ret == ESP_OK) ret = draw_panel_outline(display, OUTDOOR_X, OUTDOOR_Y, OUTDOOR_W, OUTDOOR_H);
    if (ret == ESP_OK) ret = draw_panel_outline(display, WEATHER_X, WEATHER_Y, WEATHER_W, WEATHER_H);
    if (ret == ESP_OK) ret = draw_panel_outline(display, CLOCK_X, CLOCK_Y, CLOCK_W, CLOCK_H);
    if (ret == ESP_OK) ret = draw_text(display, INDOOR_X + 20, INDOOR_Y + 20, "INDOOR", 2, COLOR_SHADOW);
    if (ret == ESP_OK) ret = draw_text(display, INDOOR_X + 18, INDOOR_Y + 18, "INDOOR", 2, COLOR_TEXT);
    if (ret == ESP_OK) ret = draw_text(display, OUTDOOR_X + 16, OUTDOOR_Y + 20, "OUTDOOR", 2, COLOR_SHADOW);
    if (ret == ESP_OK) ret = draw_text(display, OUTDOOR_X + 14, OUTDOOR_Y + 18, "OUTDOOR", 2, COLOR_TEXT);
    if (ret == ESP_OK) ret = draw_text(display, WEATHER_X + 20, WEATHER_Y + 20, "WEATHER", 2, COLOR_SHADOW);
    if (ret == ESP_OK) ret = draw_text(display, WEATHER_X + 18, WEATHER_Y + 18, "WEATHER", 2, COLOR_TEXT);
    if (ret == ESP_OK) ret = draw_text(display, CLOCK_X + 20, CLOCK_Y + 20, "DATE TIME", 2, COLOR_SHADOW);
    if (ret == ESP_OK) ret = draw_text(display, CLOCK_X + 18, CLOCK_Y + 18, "DATE TIME", 2, COLOR_TEXT);

    display_unlock(display);
    return ret;
}

esp_err_t weather_display_update_clock(weather_display_handle_t display,
                                       int month,
                                       int day,
                                       int year,
                                       int hour,
                                       int minute,
                                       bool valid)
{
    ESP_RETURN_ON_FALSE(display != NULL, ESP_ERR_INVALID_ARG, TAG, "display is NULL");
    ESP_RETURN_ON_ERROR(display_lock(display), TAG, "display lock failed");
    if (!display->enabled) {
        display_unlock(display);
        return ESP_OK;
    }

    esp_err_t ret = restore_background_rect(display, CLOCK_X + 10, CLOCK_Y + 48,
                                            CLOCK_W - 20, CLOCK_H - 58);
    if (valid) {
        char time_text[8];
        char date_text[16];
        int display_hour = hour % 12;
        if (display_hour == 0) {
            display_hour = 12;
        }
        snprintf(time_text, sizeof(time_text), "%d:%02d", display_hour, minute);
        snprintf(date_text, sizeof(date_text), "%02d/%02d/%04d", month, day, year);
        int time_x = CLOCK_X + (CLOCK_W - text_width(time_text, 4)) / 2;
        int date_x = CLOCK_X + (CLOCK_W - text_width(date_text, 2)) / 2;
        if (ret == ESP_OK) ret = draw_text(display, time_x + 2, CLOCK_Y + 56,
                                           time_text, 4, COLOR_SHADOW);
        if (ret == ESP_OK) ret = draw_text(display, time_x, CLOCK_Y + 54,
                                           time_text, 4, COLOR_TEXT);
        if (ret == ESP_OK) ret = draw_text(display, date_x + 2, CLOCK_Y + 106,
                                           date_text, 2, COLOR_SHADOW);
        if (ret == ESP_OK) ret = draw_text(display, date_x, CLOCK_Y + 104,
                                           date_text, 2, COLOR_TEXT);
    } else {
        if (ret == ESP_OK) ret = draw_text(display, CLOCK_X + 56, CLOCK_Y + 68, "SYNCING TIME", 2, COLOR_MUTED);
    }

    display_unlock(display);
    return ret;
}

esp_err_t weather_display_update_temps(weather_display_handle_t display,
                                       float inside_temp_f,
                                       bool inside_valid,
                                       float outside_temp_f,
                                       bool outside_valid)
{
    ESP_RETURN_ON_FALSE(display != NULL, ESP_ERR_INVALID_ARG, TAG, "display is NULL");
    ESP_RETURN_ON_ERROR(display_lock(display), TAG, "display lock failed");
    if (!display->enabled) {
        display_unlock(display);
        return ESP_OK;
    }

    char inside_text[16];
    char outside_text[16];
    if (inside_valid) {
        snprintf(inside_text, sizeof(inside_text), "%.0fF", inside_temp_f);
    } else {
        snprintf(inside_text, sizeof(inside_text), "--F");
    }
    if (outside_valid) {
        snprintf(outside_text, sizeof(outside_text), "%.0fF", outside_temp_f);
    } else {
        snprintf(outside_text, sizeof(outside_text), "--F");
    }

    int inside_scale = text_width(inside_text, 7) <= INDOOR_W - 20 ? 7 : 5;
    int outside_scale = text_width(outside_text, 7) <= OUTDOOR_W - 20 ? 7 : 5;
    int inside_x = INDOOR_X + (INDOOR_W - text_width(inside_text, inside_scale)) / 2;
    int outside_x = OUTDOOR_X + (OUTDOOR_W - text_width(outside_text, outside_scale)) / 2;

    esp_err_t ret = restore_background_rect(display, INDOOR_X + 10, INDOOR_Y + 50,
                                            INDOOR_W - 20, 76);
    if (ret == ESP_OK) ret = restore_background_rect(display, OUTDOOR_X + 10, OUTDOOR_Y + 50,
                                                     OUTDOOR_W - 20, 76);
    if (ret == ESP_OK) ret = draw_text(display, inside_x + 2, INDOOR_Y + 66,
                                       inside_text, inside_scale, COLOR_SHADOW);
    if (ret == ESP_OK) ret = draw_text(display, inside_x, INDOOR_Y + 64,
                                       inside_text, inside_scale, COLOR_TEXT);
    if (ret == ESP_OK) ret = draw_text(display, outside_x + 2, OUTDOOR_Y + 66,
                                       outside_text, outside_scale, COLOR_SHADOW);
    if (ret == ESP_OK) ret = draw_text(display, outside_x, OUTDOOR_Y + 64,
                                       outside_text, outside_scale, COLOR_TEXT);

    display_unlock(display);
    return ret;
}

esp_err_t weather_display_update_weather(weather_display_handle_t display,
                                         const char *weather_text,
                                         weather_icon_t icon)
{
    ESP_RETURN_ON_FALSE(display != NULL, ESP_ERR_INVALID_ARG, TAG, "display is NULL");
    ESP_RETURN_ON_ERROR(display_lock(display), TAG, "display lock failed");
    if (!display->enabled) {
        display_unlock(display);
        return ESP_OK;
    }

    esp_err_t ret = restore_background_rect(display, WEATHER_X + 2, WEATHER_Y + 36,
                                            WEATHER_W - 4, WEATHER_H - 38);
    if (ret == ESP_OK) ret = draw_weather_icon(display, icon);
    if (ret == ESP_OK) ret = draw_weather_word(display, weather_text);

    display_unlock(display);
    return ret;
}

esp_err_t weather_display_update(weather_display_handle_t display,
                                 float inside_temp_f,
                                 bool inside_valid,
                                 float outside_temp_f,
                                 bool outside_valid,
                                 const char *weather_text)
{
    ESP_RETURN_ON_ERROR(weather_display_update_temps(display,
                                                     inside_temp_f,
                                                     inside_valid,
                                                     outside_temp_f,
                                                     outside_valid),
                        TAG, "temp update failed");
    return weather_display_update_weather(display, weather_text, WEATHER_ICON_UNKNOWN);
}

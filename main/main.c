/*
 * ESP32 Weather Buddy
 *
 */

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <string.h>
#include <strings.h>
#include <time.h>

#include "esp_system.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sntp.h"
#include "nvs_flash.h"
#include "driver/gpio.h"

#include "esp_netif.h"

#include "nvs_storage.h"
#include "cap_portal.h"
#include "temp_sensor.h"
#include "weather_client.h"
#include "wifi_sta.h"
#include "weather_display.h"

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------

// How long to poll
#define POLL_SECONDS 60
#define POLL_INTERVAL_MS (POLL_SECONDS * 1000)
#define TEMP_READ_INTERVAL_MS 1000
#define DISPLAY_SENSOR_REFRESH_MS 60000
#define WIFI_RECONNECT_FIRST_DELAY_MS 30000
#define WIFI_RECONNECT_SECOND_DELAY_MS 30000
#define WIFI_RECONNECT_BACKOFF_MS (30 * 60 * 1000)

// ---------------------------------------------------------------------------
static const char *TAG = "main";

extern const uint8_t weather_background_start[] asm("_binary_background_rgb565_start");
extern const uint8_t weather_background_end[] asm("_binary_background_rgb565_end");

typedef struct {
    location_coords_t coords;
    SemaphoreHandle_t lock;
    weather_reading_t reading;
    uint32_t generation;
    bool have_reading;
    bool weather_valid;
    bool offline;
    bool offline_published;
} weather_fetch_context_t;

// ---------------------------------------------------------------------------
// Keep app logs readable by quieting noisy ESP-IDF internals
// ---------------------------------------------------------------------------
static void configure_log_levels(void)
{
    esp_log_level_set("wifi", ESP_LOG_WARN);
    esp_log_level_set("wifi_init", ESP_LOG_WARN);
    esp_log_level_set("phy_init", ESP_LOG_WARN);
    esp_log_level_set("pp", ESP_LOG_WARN);
    esp_log_level_set("net80211", ESP_LOG_WARN);
    esp_log_level_set("esp_netif_handlers", ESP_LOG_WARN);
    esp_log_level_set("sleep_gpio", ESP_LOG_WARN);
    esp_log_level_set("esp-x509-crt-bundle", ESP_LOG_WARN);
}

// ---------------------------------------------------------------------------
// Check if the trigger button is held on boot
// ---------------------------------------------------------------------------
static bool portal_button_pressed(void)
{
    const gpio_num_t button_gpio = WEATHER_DISPLAY_BUTTON_GPIO;
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << button_gpio),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL == 0 ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL == 1 ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);

    // Sample a few times over 50 ms to debounce
    int pressed_count = 0;
    for (int i = 0; i < 5; i++) {
        ESP_LOGI(TAG, "Button GPIO %d level: %d", button_gpio, gpio_get_level(button_gpio));
        if (gpio_get_level(button_gpio) == WEATHER_DISPLAY_BUTTON_ACTIVE_LEVEL) {
            pressed_count++;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    bool pressed = (pressed_count >= 3);
    if (pressed) {
        ESP_LOGI(TAG, "Shared button held at boot — launching captive portal.");
    }
    return pressed;
}

static bool run_setup_portal(location_coords_t *coords, wifi_credentials_t *wifi)
{
    ESP_LOGI(TAG, "Starting captive portal...");
    if (captive_portal_run(coords, wifi)) {
        nvs_set_coords(coords);
        nvs_set_wifi_credentials(wifi);
        ESP_LOGI(TAG, "Coordinates set to: %.6f, %.6f", coords->latitude, coords->longitude);
        ESP_LOGI(TAG, "WiFi SSID set to: \"%s\"", wifi->ssid);
        return true;
    }

    ESP_LOGE(TAG, "Portal exited without setup values — halting.");
    return false;
}

static esp_err_t init_lcd(weather_display_handle_t *display)
{
    ESP_RETURN_ON_ERROR(weather_display_init(display), TAG, "LCD init failed");
    const size_t background_size = weather_background_end - weather_background_start;
    if (background_size == WEATHER_LCD_WIDTH * WEATHER_LCD_HEIGHT * 2) {
        ESP_RETURN_ON_ERROR(weather_display_draw_background_bitmap(*display,
                                                                   (const uint16_t *)weather_background_start,
                                                                   WEATHER_LCD_WIDTH,
                                                                   WEATHER_LCD_HEIGHT),
                            TAG, "LCD bitmap background failed");
    } else {
        ESP_LOGW(TAG, "Background asset size is %u bytes; expected %u bytes. Using solid background.",
                 (unsigned)background_size,
                 (unsigned)(WEATHER_LCD_WIDTH * WEATHER_LCD_HEIGHT * 2));
        ESP_RETURN_ON_ERROR(weather_display_draw_background(*display), TAG, "LCD background failed");
    }
    ESP_RETURN_ON_ERROR(weather_display_draw_static_chrome(*display), TAG, "LCD chrome failed");
    ESP_RETURN_ON_ERROR(weather_display_update_clock(*display, 0, 0, 0, 0, 0, false), TAG, "LCD clock failed");
    ESP_RETURN_ON_ERROR(weather_display_update_temps(*display, 0.0f, false, 0.0f, false), TAG, "LCD temps failed");
    ESP_RETURN_ON_ERROR(weather_display_update_weather(*display, NULL, WEATHER_ICON_UNKNOWN), TAG, "LCD weather failed");
    ESP_LOGI(TAG, "Weather display initialized");
    return ESP_OK;
}

static void start_time_sync(void)
{
    if (esp_sntp_enabled()) {
        return;
    }

    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP time sync started");
}

static bool get_weather_local_time(const weather_reading_t *weather, struct tm *out_time)
{
    time_t now = time(NULL);
    if (now < 1704067200 || !weather || !weather->has_timezone_offset || !out_time) {
        return false;
    }

    time_t local_now = now + weather->timezone_offset_sec;
    return gmtime_r(&local_now, out_time) != NULL;
}

static weather_icon_t icon_from_weather_id(int condition_id, const char *condition)
{
    if (condition_id >= 200 && condition_id < 300) return WEATHER_ICON_THUNDERSTORM;
    if (condition_id >= 300 && condition_id < 600) return WEATHER_ICON_RAIN;
    if (condition_id >= 600 && condition_id < 700) return WEATHER_ICON_SNOW;
    if (condition_id >= 700 && condition_id < 800) return WEATHER_ICON_FOG;
    if (condition_id == 800) return WEATHER_ICON_CLEAR;
    if (condition_id > 800 && condition_id < 900) return WEATHER_ICON_CLOUDS;

    if (condition) {
        if (strcasecmp(condition, "Thunderstorm") == 0) return WEATHER_ICON_THUNDERSTORM;
        if (strcasecmp(condition, "Drizzle") == 0 || strcasecmp(condition, "Rain") == 0) return WEATHER_ICON_RAIN;
        if (strcasecmp(condition, "Snow") == 0) return WEATHER_ICON_SNOW;
        if (strcasecmp(condition, "Clear") == 0) return WEATHER_ICON_CLEAR;
        if (strcasecmp(condition, "Clouds") == 0) return WEATHER_ICON_CLOUDS;
        if (strcasecmp(condition, "Mist") == 0 || strcasecmp(condition, "Fog") == 0 ||
            strcasecmp(condition, "Haze") == 0 || strcasecmp(condition, "Smoke") == 0) {
            return WEATHER_ICON_FOG;
        }
    }

    return WEATHER_ICON_UNKNOWN;
}

static void publish_weather_snapshot(weather_fetch_context_t *ctx,
                                     const weather_reading_t *reading,
                                     bool offline)
{
    if (xSemaphoreTake(ctx->lock, portMAX_DELAY) == pdTRUE) {
        if (reading) {
            ctx->reading = *reading;
        }
        ctx->have_reading = true;
        ctx->weather_valid = reading != NULL && !offline;
        ctx->offline = offline;
        ctx->generation++;
        xSemaphoreGive(ctx->lock);
    }
}

static void wifi_reconnect_task(void *arg)
{
    (void)arg;

    while (true) {
        if (wifi_sta_is_connected()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        vTaskDelay(pdMS_TO_TICKS(WIFI_RECONNECT_FIRST_DELAY_MS));
        if (!wifi_sta_is_connected()) {
            wifi_sta_request_reconnect();
        }

        vTaskDelay(pdMS_TO_TICKS(WIFI_RECONNECT_SECOND_DELAY_MS));
        if (!wifi_sta_is_connected()) {
            wifi_sta_request_reconnect();
        }

        while (!wifi_sta_is_connected()) {
            vTaskDelay(pdMS_TO_TICKS(WIFI_RECONNECT_BACKOFF_MS));
            if (!wifi_sta_is_connected()) {
                wifi_sta_request_reconnect();
            }
        }
    }
}

static void weather_fetch_task(void *arg)
{
    weather_fetch_context_t *ctx = (weather_fetch_context_t *)arg;

    while (true) {
        if (!wifi_sta_is_connected()) {
            if (!ctx->offline_published) {
                publish_weather_snapshot(ctx, NULL, true);
                ctx->offline_published = true;
            }
            ESP_LOGW(TAG, "WiFi offline; weather display will show NO WIFI.");
            vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
            continue;
        }

        if (ctx->offline_published) {
            publish_weather_snapshot(ctx, NULL, false);
            ctx->offline_published = false;
        }

        weather_reading_t reading = {0};
        if (weather_client_fetch(&ctx->coords, &reading)) {
            publish_weather_snapshot(ctx, &reading, false);
        }

        ESP_LOGI(TAG, "Next weather request in %d s...", POLL_SECONDS);
        vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
    }
}

static esp_err_t start_weather_fetcher(weather_fetch_context_t *ctx, const location_coords_t *coords)
{
    ESP_RETURN_ON_FALSE(ctx != NULL && coords != NULL, ESP_ERR_INVALID_ARG, TAG, "bad weather fetch args");
    memset(ctx, 0, sizeof(*ctx));
    ctx->coords = *coords;
    ctx->lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(ctx->lock != NULL, ESP_ERR_NO_MEM, TAG, "no memory for weather lock");

    BaseType_t task_ok = xTaskCreate(weather_fetch_task, "weather_fetch", 6144, ctx, 4, NULL);
    ESP_RETURN_ON_FALSE(task_ok == pdPASS, ESP_ERR_NO_MEM, TAG, "weather task create failed");
    return ESP_OK;
}

static bool weather_fetch_get_latest(weather_fetch_context_t *ctx,
                                     weather_reading_t *out_reading,
                                     uint32_t *out_generation,
                                     bool *out_offline,
                                     bool *out_weather_valid)
{
    bool have_reading = false;

    if (!ctx || !out_reading || !out_generation || !out_offline || !out_weather_valid) {
        return false;
    }

    if (xSemaphoreTake(ctx->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        have_reading = ctx->have_reading;
        if (have_reading) {
            *out_reading = ctx->reading;
            *out_generation = ctx->generation;
            *out_offline = ctx->offline;
            *out_weather_valid = ctx->weather_valid;
        }
        xSemaphoreGive(ctx->lock);
    }

    return have_reading;
}

// ---------------------------------------------------------------------------
// app_main
// ---------------------------------------------------------------------------
void app_main(void)
{
    configure_log_levels();

    // 1. NVS init
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // setup temp sensor
    ESP_ERROR_CHECK(quick_setup_temp_sensor());

    // Shared init required by both STA and AP modes
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // 2. Decide whether to run captive portal
    location_coords_t coords = {0};
    wifi_credentials_t wifi = {0};

    bool force_portal = portal_button_pressed();
    bool have_coords = !force_portal && nvs_get_coords(&coords);
    bool have_wifi = !force_portal && nvs_get_wifi_credentials(&wifi);

    if (!have_coords || !have_wifi) {
        if (!run_setup_portal(&coords, &wifi)) return;
    }

    weather_display_handle_t display = NULL;
    ESP_ERROR_CHECK(init_lcd(&display));

    ESP_LOGI(TAG, "Using coordinates: %.6f, %.6f", coords.latitude, coords.longitude);

    // 3. Connect to WiFi (STA mode)
    if (!wifi_sta_connect(&wifi)) {
        ESP_LOGW(TAG, "Saved WiFi failed at startup; reopening setup portal.");
        if (!run_setup_portal(&coords, &wifi)) return;
        if (!wifi_sta_connect(&wifi)) {
            ESP_LOGE(TAG, "WiFi connection failed after setup; halting.");
            return;
        }
    }
    start_time_sync();

    BaseType_t reconnect_task_ok = xTaskCreate(wifi_reconnect_task, "wifi_reconnect", 3072, NULL, 4, NULL);
    ESP_ERROR_CHECK(reconnect_task_ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    weather_fetch_context_t weather_fetch = {0};
    ESP_ERROR_CHECK(start_weather_fetcher(&weather_fetch, &coords));

    float temp_f = 0.0f;
    bool have_inside_temp = false;
    weather_reading_t weather = {0};
    bool have_weather = false;
    bool weather_offline = false;
    uint64_t last_temp_read = 0;
    uint64_t last_display_sensor_refresh = 0;
    uint64_t last_clock_refresh = 0;
    bool clock_rendered = false;
    bool last_clock_valid = false;
    int last_clock_year = 0;
    int last_clock_month = 0;
    int last_clock_day = 0;
    int last_clock_hour = 0;
    int last_clock_minute = 0;
    uint64_t current_ms = 0;
    uint32_t last_weather_generation = 0;
    bool temps_need_update = true;
    bool weather_need_update = true;
    // 4. Main polling loop
    while (true) {
        current_ms = esp_timer_get_time() / 1000;

        weather_reading_t latest_weather = {0};
        uint32_t latest_weather_generation = 0;
        bool latest_weather_offline = false;
        bool latest_weather_valid = false;
        if (weather_fetch_get_latest(&weather_fetch,
                                     &latest_weather,
                                     &latest_weather_generation,
                                     &latest_weather_offline,
                                     &latest_weather_valid) &&
            latest_weather_generation != last_weather_generation) {
            int old_weather_id = weather.condition_id;
            char old_description[WEATHER_DESC_MAX_LEN];
            snprintf(old_description, sizeof(old_description), "%s", weather.description);
            bool was_offline = weather_offline;

            bool had_weather = have_weather;
            weather_offline = latest_weather_offline;
            have_weather = latest_weather_valid;
            if (latest_weather_valid) {
                weather = latest_weather;
            }
            temps_need_update = true;
            if (latest_weather_offline) {
                if (!was_offline) {
                    weather_need_update = true;
                }
            } else if (!latest_weather_valid) {
                if (had_weather || was_offline) {
                    weather_need_update = true;
                }
            } else if (!had_weather || was_offline ||
                weather.condition_id != old_weather_id ||
                strncmp(weather.description, old_description, sizeof(old_description)) != 0) {
                weather_need_update = true;
            }
            last_weather_generation = latest_weather_generation;
        }

        if ((last_temp_read == 0 || current_ms - last_temp_read >= TEMP_READ_INTERVAL_MS) &&
            temp_sensor_read_fahrenheit(&temp_f) == ESP_OK) {
            have_inside_temp = true;
            last_temp_read = current_ms;
            ESP_LOGI(TAG, "TMP102: %.2f F", temp_f);
        }

        if (display && weather_display_is_enabled(display)) {
            if (last_clock_refresh == 0 || current_ms - last_clock_refresh >= 1000) {
                struct tm local_time = {0};
                bool clock_valid = get_weather_local_time(&weather, &local_time);
                int year = local_time.tm_year + 1900;
                int month = local_time.tm_mon + 1;
                bool clock_changed = !clock_rendered ||
                                     clock_valid != last_clock_valid ||
                                     (clock_valid &&
                                      (year != last_clock_year ||
                                       month != last_clock_month ||
                                       local_time.tm_mday != last_clock_day ||
                                       local_time.tm_hour != last_clock_hour ||
                                       local_time.tm_min != last_clock_minute));
                if (clock_changed) {
                    ESP_ERROR_CHECK(weather_display_update_clock(display,
                                                                 month,
                                                                 local_time.tm_mday,
                                                                 year,
                                                                 local_time.tm_hour,
                                                                 local_time.tm_min,
                                                                 clock_valid));
                    clock_rendered = true;
                    last_clock_valid = clock_valid;
                    last_clock_year = year;
                    last_clock_month = month;
                    last_clock_day = local_time.tm_mday;
                    last_clock_hour = local_time.tm_hour;
                    last_clock_minute = local_time.tm_min;
                }
                last_clock_refresh = current_ms;
            }

            if (last_display_sensor_refresh == 0 ||
                current_ms - last_display_sensor_refresh >= DISPLAY_SENSOR_REFRESH_MS) {
                temps_need_update = true;
                weather_need_update = true;
                last_display_sensor_refresh = current_ms;
            }

            if (temps_need_update) {
                ESP_ERROR_CHECK(weather_display_update_temps(display,
                                                             temp_f,
                                                             have_inside_temp,
                                                             (float)weather.temperature_f,
                                                             have_weather));
                temps_need_update = false;
            }

            if (weather_need_update) {
                weather_icon_t icon = (have_weather && !weather_offline) ?
                    icon_from_weather_id(weather.condition_id, weather.condition) :
                    WEATHER_ICON_UNKNOWN;
                ESP_ERROR_CHECK(weather_display_update_weather(display,
                                                               weather_offline ? "NO WIFI" :
                                                               (have_weather ? weather.condition : NULL),
                                                               icon));
                weather_need_update = false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(TEMP_READ_INTERVAL_MS));
    }
}

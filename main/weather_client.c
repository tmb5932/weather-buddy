#include "weather_client.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_log.h"
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif

#define API_BASE_URL "https://api.openweathermap.org/data/2.5/weather"
#define HTTP_RESPONSE_BUFFER_SIZE 2048

#ifndef CONFIG_OPENWEATHER_API_KEY
#define CONFIG_OPENWEATHER_API_KEY ""
#endif

static const char *TAG = "weather_client";

static char response_buffer[HTTP_RESPONSE_BUFFER_SIZE];
static int response_len = 0;

static bool parse_weather_response(const char *json_text, weather_reading_t *out_reading)
{
    if (!json_text || !out_reading) {
        return false;
    }

    cJSON *root = cJSON_Parse(json_text);
    if (!root) {
        ESP_LOGE(TAG, "Failed to parse weather JSON.");
        return false;
    }

    bool ok = false;
    const cJSON *main_obj = cJSON_GetObjectItemCaseSensitive(root, "main");
    const cJSON *temp = cJSON_GetObjectItemCaseSensitive(main_obj, "temp");
    const cJSON *weather = cJSON_GetObjectItemCaseSensitive(root, "weather");
    const cJSON *weather0 = cJSON_IsArray(weather) ? cJSON_GetArrayItem(weather, 0) : NULL;
    const cJSON *condition_id = cJSON_GetObjectItemCaseSensitive(weather0, "id");
    const cJSON *condition = cJSON_GetObjectItemCaseSensitive(weather0, "main");
    const cJSON *description = cJSON_GetObjectItemCaseSensitive(weather0, "description");
    const cJSON *timezone = cJSON_GetObjectItemCaseSensitive(root, "timezone");

    if (cJSON_IsNumber(temp) && cJSON_IsString(condition) && cJSON_IsString(description)) {
        memset(out_reading, 0, sizeof(*out_reading));
        snprintf(out_reading->condition, sizeof(out_reading->condition), "%s", condition->valuestring);
        snprintf(out_reading->description, sizeof(out_reading->description), "%s", description->valuestring);
        out_reading->temperature_f = temp->valuedouble;
        if (cJSON_IsNumber(condition_id)) {
            out_reading->condition_id = condition_id->valueint;
        }
        if (cJSON_IsNumber(timezone)) {
            out_reading->timezone_offset_sec = timezone->valueint;
            out_reading->has_timezone_offset = true;
        }
        ok = true;
    } else {
        ESP_LOGE(TAG, "Weather JSON missing required temp/weather fields.");
    }

    cJSON_Delete(root);
    return ok;
}

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    switch (evt->event_id) {
        case HTTP_EVENT_ON_CONNECTED:
            response_len = 0;
            memset(response_buffer, 0, sizeof(response_buffer));
            break;
        case HTTP_EVENT_ON_DATA: {
            int copy_len = evt->data_len;
            if (response_len + copy_len >= HTTP_RESPONSE_BUFFER_SIZE) {
                copy_len = HTTP_RESPONSE_BUFFER_SIZE - response_len - 1;
                ESP_LOGW(TAG, "Response buffer full, truncating.");
            }
            if (copy_len > 0) {
                memcpy(response_buffer + response_len, evt->data, copy_len);
                response_len += copy_len;
                response_buffer[response_len] = '\0';
            }
            break;
        }
        default:
            break;
    }
    return ESP_OK;
}

bool weather_client_fetch(const location_coords_t *coords, weather_reading_t *out_reading)
{
    if (!coords) {
        return false;
    }
    if (strlen(CONFIG_OPENWEATHER_API_KEY) == 0) {
        ESP_LOGE(TAG, "CONFIG_OPENWEATHER_API_KEY is not set.");
        return false;
    }

    char url[256];
    snprintf(url, sizeof(url), "%s?lat=%.6f&lon=%.6f&appid=%s&units=imperial",
             API_BASE_URL, coords->latitude, coords->longitude, CONFIG_OPENWEATHER_API_KEY);

    ESP_LOGI(TAG, "GET %s?lat=%.6f&lon=%.6f&appid=<redacted>&units=imperial",
             API_BASE_URL, coords->latitude, coords->longitude);

    esp_http_client_config_t config = {
        .url = url,
        .event_handler = http_event_handler,
        .timeout_ms = 10000,
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
        .crt_bundle_attach = esp_crt_bundle_attach,
#endif
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        ESP_LOGE(TAG, "Failed to init HTTP client");
        return false;
    }

    bool ok = false;
    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status_code = esp_http_client_get_status_code(client);
        if (status_code == 200) {
            weather_reading_t reading;
            if (parse_weather_response(response_buffer, &reading)) {
                ESP_LOGI(TAG, "Weather: %s (%s), %.1f F",
                         reading.condition, reading.description, reading.temperature_f);
                if (out_reading) {
                    *out_reading = reading;
                }
                ok = true;
            }
        } else {
            ESP_LOGW(TAG, "HTTP %d | %s", status_code, response_buffer);
        }
    } else {
        ESP_LOGE(TAG, "HTTP GET failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return ok;
}

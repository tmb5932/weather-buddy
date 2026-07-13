#include "nvs_storage.h"

#include <string.h>

#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "nvs_storage";

static bool coords_valid(const location_coords_t *coords)
{
    return coords &&
           coords->latitude == coords->latitude &&
           coords->longitude == coords->longitude &&
           coords->latitude >= -90.0 && coords->latitude <= 90.0 &&
           coords->longitude >= -180.0 && coords->longitude <= 180.0;
}

static bool wifi_valid(const wifi_credentials_t *wifi)
{
    if (!wifi) {
        return false;
    }

    size_t ssid_len = strnlen(wifi->ssid, sizeof(wifi->ssid));
    size_t pass_len = strnlen(wifi->password, sizeof(wifi->password));

    return ssid_len > 0 && ssid_len <= WIFI_SSID_MAX_LEN &&
           (pass_len == 0 || pass_len >= 8) &&
           pass_len <= WIFI_PASS_MAX_LEN;
}

bool nvs_get_coords(location_coords_t *out_coords)
{
    if (!out_coords) {
        return false;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        // Namespace doesn't exist yet — no value saved
        return false;
    }

    size_t required_size = sizeof(*out_coords);
    err = nvs_get_blob(handle, NVS_KEY_COORDS, out_coords, &required_size);
    nvs_close(handle);

    if (err == ESP_OK && required_size == sizeof(*out_coords) && coords_valid(out_coords)) {
        ESP_LOGI(TAG, "Loaded coordinates: %.6f, %.6f",
                 out_coords->latitude, out_coords->longitude);
        return true;
    }

    ESP_LOGD(TAG, "No coordinates saved in NVS.");
    return false;
}

esp_err_t nvs_set_coords(const location_coords_t *coords)
{
    if (!coords_valid(coords)) {
        ESP_LOGE(TAG, "Invalid coordinates: %.6f, %.6f",
                 coords ? coords->latitude : 0.0,
                 coords ? coords->longitude : 0.0);
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_blob(handle, NVS_KEY_COORDS, coords, sizeof(*coords));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Saved coordinates: %.6f, %.6f",
                 coords->latitude, coords->longitude);
    } else {
        ESP_LOGE(TAG, "nvs_set_blob failed: %s", esp_err_to_name(err));
    }
    return err;
}

bool nvs_get_wifi_credentials(wifi_credentials_t *out_wifi)
{
    if (!out_wifi) {
        return false;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return false;
    }

    size_t required_size = sizeof(*out_wifi);
    err = nvs_get_blob(handle, NVS_KEY_WIFI, out_wifi, &required_size);
    nvs_close(handle);

    if (err == ESP_OK && required_size == sizeof(*out_wifi) && wifi_valid(out_wifi)) {
        ESP_LOGI(TAG, "Loaded WiFi SSID: \"%s\"", out_wifi->ssid);
        return true;
    }

    ESP_LOGD(TAG, "No WiFi credentials saved in NVS.");
    return false;
}

esp_err_t nvs_set_wifi_credentials(const wifi_credentials_t *wifi)
{
    if (!wifi_valid(wifi)) {
        ESP_LOGE(TAG, "Invalid WiFi credentials.");
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_blob(handle, NVS_KEY_WIFI, wifi, sizeof(*wifi));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Saved WiFi SSID: \"%s\"", wifi->ssid);
    } else {
        ESP_LOGE(TAG, "nvs_set_blob failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t nvs_clear_coords(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    err = nvs_erase_key(handle, NVS_KEY_COORDS);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    esp_err_t wifi_err = nvs_erase_key(handle, NVS_KEY_WIFI);
    if (wifi_err != ESP_OK && wifi_err != ESP_ERR_NVS_NOT_FOUND && err == ESP_OK) {
        err = wifi_err;
    }
    if (err == ESP_OK) {
        nvs_commit(handle);
    }
    nvs_close(handle);
    ESP_LOGI(TAG, "Setup values cleared from NVS.");
    return err;
}

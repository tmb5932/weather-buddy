#pragma once

#include <stdbool.h>
#include "esp_err.h"

#define NVS_NAMESPACE       "app_storage"
#define NVS_KEY_COORDS      "coords"
#define NVS_KEY_WIFI        "wifi"
#define WIFI_SSID_MAX_LEN   32
#define WIFI_PASS_MAX_LEN   63

typedef struct {
    double latitude;
    double longitude;
} location_coords_t;

typedef struct {
    char ssid[WIFI_SSID_MAX_LEN + 1];
    char password[WIFI_PASS_MAX_LEN + 1];
} wifi_credentials_t;

/**
 * Read the saved coordinates from NVS.
 * @return true if valid coordinates were found and copied, false if not set yet.
 */
bool nvs_get_coords(location_coords_t *out_coords);

/**
 * Save coordinates to NVS.
 */
esp_err_t nvs_set_coords(const location_coords_t *coords);

/**
 * Read the saved WiFi credentials from NVS.
 * @return true if valid credentials were found and copied, false if not set yet.
 */
bool nvs_get_wifi_credentials(wifi_credentials_t *out_wifi);

/**
 * Save WiFi credentials to NVS.
 */
esp_err_t nvs_set_wifi_credentials(const wifi_credentials_t *wifi);

/**
 * Erase the saved setup values (forces captive portal on next boot).
 */
esp_err_t nvs_clear_coords(void);

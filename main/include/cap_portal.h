#pragma once

#include <stdbool.h>
#include "nvs_storage.h"

/**
 * Start the captive portal:
 *  - Brings up a SoftAP named CONFIG_PORTAL_AP_SSID
 *  - Serves a tiny web form on 192.168.4.1
 *  - Blocks until the user submits coordinates (or timeout if set)
 *
 * @param out_coords  Filled with the submitted latitude/longitude.
 * @param out_wifi    Filled with the submitted WiFi credentials.
 * @return true if setup values were submitted, false on timeout/error.
 */
bool captive_portal_run(location_coords_t *out_coords, wifi_credentials_t *out_wifi);

#pragma once

#include <stdbool.h>
#include "nvs_storage.h"

/**
 * Initialise WiFi in station mode and block until connected or failed.
 * @return true on success, false if all retries exhausted.
 */
bool wifi_sta_connect(const wifi_credentials_t *wifi);
bool wifi_sta_is_connected(void);
void wifi_sta_request_reconnect(void);

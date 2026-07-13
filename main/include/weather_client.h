#pragma once

#include <stdbool.h>

#include "nvs_storage.h"

#define WEATHER_TEXT_MAX_LEN 32
#define WEATHER_DESC_MAX_LEN 64

typedef struct {
    char condition[WEATHER_TEXT_MAX_LEN];
    char description[WEATHER_DESC_MAX_LEN];
    double temperature_f;
    int condition_id;
    int timezone_offset_sec;
    bool has_timezone_offset;
} weather_reading_t;

bool weather_client_fetch(const location_coords_t *coords, weather_reading_t *out_reading);

# Weather Buddy

Weather Buddy is an ESP-IDF project for an ESP32-S3 weather display. It shows
the current indoor temperature, outdoor temperature, outdoor conditions, a
weather icon, and the current date/time on a 3.5 inch ST7796 SPI TFT display.

The display is intended to run in landscape orientation at `480x320`.

## Main Features

- Reads indoor temperature from a TMP102 temperature sensor.
- Fetches outdoor weather from OpenWeather using saved latitude/longitude.
- Shows a clean four-section dashboard:
  - top left: indoor temperature
  - top right: outdoor temperature
  - bottom left: outdoor weather icon and short condition text
  - bottom right: date and time
- Draws a full-screen RGB565 background image before drawing the UI sections.
- Uses SNTP after WiFi connects so the clock can keep real time.
- Stores WiFi credentials and coordinates in NVS after setup.
- Uses one shared button:
  - hold during boot to open the captive portal
  - press after startup to turn the display on/off

## Boot Flow

On startup, the firmware checks whether the shared button is being held. If it
is, Weather Buddy starts a captive portal so WiFi credentials and weather
coordinates can be entered.

If the button is not held, the firmware loads saved WiFi credentials and
coordinates from NVS. If either value is missing, it also starts the captive
portal.

After setup is complete, the firmware initializes the display, connects to
WiFi, starts SNTP time sync, then begins the weather/display loop.

## Display Updates

The display is updated by region instead of redrawing the entire screen every
time:

- clock region: every 1 second
- indoor temperature: read every 1 second
- outdoor weather: fetched about every 60 seconds
- temperature/weather display regions: refreshed about every 60 seconds
- weather icon/text: refreshed when the reported weather condition changes

This keeps the SPI traffic lower and avoids unnecessary full-screen redraws.

## Display Hardware

The display driver targets a 3.5 inch SPI TFT LCD with an ST7796 controller.
The project uses ESP-IDF's `esp_lcd` SPI panel IO for the transport and local
ST7796 initialization commands.

Display pins are configured with `#define`s in:

```text
main/include/weather_display.h
```

That file also contains the shared button GPIO.

## Background Image

The project embeds a pre-converted RGB565 background:

```text
assets/background.rgb565
```

This is generated from the PNG background asset and embedded into the firmware
at build time. The ESP32 does not decode PNG at runtime; it streams the RGB565
pixels directly to the display. That keeps the display path simple and avoids
pulling in a large PNG/LVGL dependency.

For the current landscape layout, the background asset should match:

```text
480 x 320, RGB565
```

## Configuration

Important project settings live in:

```text
sdkconfig.defaults
main/Kconfig.projbuild
```

The main values to set are:

- `CONFIG_OPENWEATHER_API_KEY`
- `CONFIG_PORTAL_AP_SSID`
- `CONFIG_PORTAL_AP_PASS`

The project is configured for an ESP32-S3 with 4 MB flash.

## Captive Portal

When setup mode is triggered, the ESP32 starts a WiFi access point. Connect to
that network and open:

```text
http://192.168.4.1
```

The portal collects:

- WiFi SSID
- WiFi password
- latitude
- longitude

Those values are saved to NVS and reused on later boots.

## Build

Set up ESP-IDF v5.4.x, then build with:

```sh
idf.py build
```

Flash with:

```sh
idf.py flash monitor
```

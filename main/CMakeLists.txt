idf_component_register(SRCS "temp_sensor.c" "main.c" "cap_portal.c" "nvs_storage.c" "wifi_sta.c" "weather_display.c" "weather_client.c"
                    INCLUDE_DIRS "." "include"
                    REQUIRES driver esp_lcd nvs_flash esp_wifi esp_event esp_netif esp_http_client esp-tls mbedtls lwip esp_http_server json esp_timer
                    EMBED_FILES "../assets/background.rgb565"
                                "../assets/icons/sun.sprite"
                                "../assets/icons/rain.sprite"
                                "../assets/icons/cloudy.sprite"
                                "../assets/icons/snow.sprite"
                                "../assets/icons/thunder.sprite"
            )

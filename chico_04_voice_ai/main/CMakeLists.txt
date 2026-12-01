idf_component_register(SRCS "main.c" "ssd1306.c" "eyes.c"
                    INCLUDE_DIRS "."
                    REQUIRES esp_driver_i2c esp_driver_i2s esp_driver_dac esp_wifi esp_netif esp_event nvs_flash esp_timer)

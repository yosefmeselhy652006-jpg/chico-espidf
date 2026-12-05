idf_component_register(SRCS "main.c" "ssd1306.c" "eyes.c"
                    INCLUDE_DIRS "."
                    REQUIRES esp_driver_i2c esp_driver_ledc esp_adc esp_timer)

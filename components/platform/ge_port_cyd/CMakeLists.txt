idf_component_register(SRCS "ge_port_cyd.c"
                    INCLUDE_DIRS "include"
                    REQUIRES ge_core ge_touch_cal
                    PRIV_REQUIRES cyd_lcd xpt2046_softspi cyd_buttons_i2c cyd_pad_uart nvs_flash esp_driver_gpio esp_timer)

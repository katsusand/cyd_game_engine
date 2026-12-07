idf_component_register(SRCS "cyd_buttons_i2c.c" "cyd_buttons_i2c_logic.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_driver_i2c esp_driver_gpio)

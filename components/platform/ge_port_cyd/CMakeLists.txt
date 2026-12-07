idf_component_register(SRCS "ge_port_cyd.c"
                    INCLUDE_DIRS "include"
                    REQUIRES ge_core
                    PRIV_REQUIRES cyd_lcd esp_driver_gpio esp_timer)

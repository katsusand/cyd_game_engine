idf_component_register(SRCS "cyd_pad_uart.c" "cyd_pad_uart_logic.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES pad_proto esp_driver_uart esp_driver_gpio esp_timer)

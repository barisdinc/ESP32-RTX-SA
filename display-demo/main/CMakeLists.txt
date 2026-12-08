idf_component_register(SRCS "main.c" "lcd.c" "gfx.c" "radio_ui.c" "assets.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_driver_pcnt esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

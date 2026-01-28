idf_component_register(SRCS "main.c" "i2c-lcd.c"
                       PRIV_REQUIRES spi_flash esp_wifi nvs_flash mqtt driver esp_lcd
                       EMBED_TXTFILES "isrgrootx1.pem"
                       INCLUDE_DIRS "")

idf_component_register(
    SRCS main.cpp network.cpp dock.cpp boards/lcd7/board.cpp
    INCLUDE_DIRS .
    PRIV_REQUIRES nacboruiforlvgl nawserver espressif__cbor lvgl__lvgl
                  esp_timer esp_lcd esp_driver_gpio esp_driver_i2c esp_wifi esp_event esp_netif nvs_flash
                  espressif__esp_lcd_touch espressif__esp_lcd_touch_gt911
    EMBED_FILES ui/project.cbor)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_LCD7_TOUCH=1)

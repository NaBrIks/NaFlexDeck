include("${CMAKE_CURRENT_LIST_DIR}/../cmake/font-data.cmake")
naflexdeck_font_data(font_data)
idf_component_register(
    SRCS main.cpp network.cpp dock.cpp dock_panel.cpp chat_snapshot.cpp panel_palette.cpp panel_settings.cpp dock_project.cpp dock_obs.cpp dock_capture.cpp dock_ui_state.cpp dock_network.cpp obs.cpp audio_meter_widget.cpp audio_fader_widget.cpp font_sample_widget.cpp panel_probe.cpp ui/fonts/obs_font_14.c ui/fonts/obs_font_20.c ui/fonts/obs_digits_32.c boards/lcd7/board.cpp "${font_data}"
    INCLUDE_DIRS .
    PRIV_REQUIRES nawfstore nacboruiforlvgl nawserver espressif__cbor lvgl__lvgl
                  esp_timer esp_lcd esp_driver_gpio esp_driver_i2c esp_event nvs_flash mbedtls
                  espressif__esp_lcd_touch espressif__esp_lcd_touch_gt911
    EMBED_FILES ui/project.cbor)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../local/NaFlexDeck/include")
target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_LCD7_TOUCH=1)
idf_component_get_property(web_component nawserver COMPONENT_DIR)
include("${web_component}/cmake/NaWServerJson.cmake")
nawserver_attach_json(${COMPONENT_LIB} bounded)

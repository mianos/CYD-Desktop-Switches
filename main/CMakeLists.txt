set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

idf_component_register(SRCS "main.cpp" "Config.cpp" "Display.cpp" "LightSensor.cpp" "Ui.cpp" "PanelWebServer.cpp"
                       INCLUDE_DIRS "."
                       EMBED_TXTFILES "default_config.json"
                       REQUIRES
                         esp_lcd
                         esp_lcd_touch
                         # Both panel drivers and both touch controllers are
                         # always linked; Board.h picks one at compile time and
                         # the other costs a few hundred bytes of image.
                         esp_lcd_st7796
                         esp_lcd_ili9341
                         esp_lcd_touch_gt911
                         esp_lcd_touch_cst816s
                         esp32-camera
                         esp_adc
                         esp_https_ota
                         esp_driver_i2c
                         esp_driver_spi
                         esp_driver_gpio
                         esp_driver_ledc
                         esp_wifi
                         esp_netif
                         esp_event
                         nvs_flash
                         app_update
                         webserver
                         wifiwebserver
                         nvsstoragemanager
                         wifimanager
                         settingsbase
                         mqttwrapper
                         jsonwrapper
                         otawrapper
                         espressif__mqtt
                         espressif__network_provisioning)

# The factory-default device name, passed as NAME= to build.sh (see the case
# statement there for the per-board defaults). It belongs to a unit rather than
# to a board, so it is a define and not a Kconfig entry; the stored NVS value
# wins as soon as the panel has been named once.
if(PANEL_SENSOR_NAME)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PANEL_SENSOR_NAME="${PANEL_SENSOR_NAME}")
endif()

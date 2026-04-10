idf_component_register(
    SRCS "config_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        log
        esp_wifi
        nvs_flash
        json
        system_events
        mqtt_manager
)
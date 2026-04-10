idf_component_register(
    SRCS "mqtt_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        log
        mqtt
        mbedtls
        json
        system_events
        time_manager
        esp_wifi
        esp_timer
        config_manager
)


idf_component_register(
    SRCS "door_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        driver
        log
        esp_timer
        system_events
        mqtt_manager
        time_manager
        rfid_manager
        config_manager
        ui_manager
        system_monitor
)
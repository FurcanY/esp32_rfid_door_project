idf_component_register(
    SRCS "door_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        driver
        log
        esp_timer
        system_events
        system_monitor
        mqtt_manager
        time_manager
        rfid_manager
    PRIV_REQUIRES
        ui_manager
)
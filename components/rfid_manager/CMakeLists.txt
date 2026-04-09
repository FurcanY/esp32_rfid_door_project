idf_component_register(
    SRCS "rfid_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        driver
        log
        esp_timer
        system_events
        system_monitor
)
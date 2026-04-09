idf_component_register(
    SRCS "ui_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        driver
        log
        system_events
        system_monitor
        door_manager
        time_manager
        ssd1306
)
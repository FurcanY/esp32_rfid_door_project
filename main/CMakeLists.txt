idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES
        system_events
        wifi_manager
        time_manager
        mqtt_manager
        config_manager
        rfid_manager
        door_manager
        ui_manager
        system_monitor
        ota_manager
        nvs_flash
        esp_timer
)
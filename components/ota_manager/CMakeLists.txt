idf_component_register(
    SRCS "ota_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        log
        esp_system
        esp_event
        esp_http_client
        esp_https_ota
        app_update
        json
        esp-tls
        system_events
)

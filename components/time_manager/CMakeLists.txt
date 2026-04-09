idf_component_register(
    SRCS "time_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        log
        lwip
        system_events
)
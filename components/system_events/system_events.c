#include "system_events.h"
#include "esp_log.h"

static const char *TAG = "SYSTEM_EVENTS";

EventGroupHandle_t system_event_group = NULL;

void system_events_init(void)
{
    if (system_event_group != NULL) return;

    system_event_group = xEventGroupCreate();
    if (system_event_group == NULL) {
        ESP_LOGE(TAG, "KRITIK: EventGroup oluşturulamadı! Heap yetersiz.");
        esp_restart();
    }
    ESP_LOGI(TAG, "Merkezi EventGroup oluşturuldu.");
}

void system_events_set(EventBits_t bits)
{
    if (!system_event_group) return;
    xEventGroupSetBits(system_event_group, bits);
    system_events_update_ready_bit();
}

void system_events_clear(EventBits_t bits)
{
    if (!system_event_group) return;
    xEventGroupClearBits(system_event_group, bits);
    system_events_update_ready_bit();
}

EventBits_t system_events_get(void)
{
    if (!system_event_group) return 0;
    return xEventGroupGetBits(system_event_group);
}

void system_events_update_ready_bit(void)
{
    if (!system_event_group) return;

    EventBits_t bits = xEventGroupGetBits(system_event_group);

    if ((bits & SYSTEM_READY_MASK) == SYSTEM_READY_MASK) {
        xEventGroupSetBits(system_event_group, SYSTEM_READY_BIT);
    } else {
        xEventGroupClearBits(system_event_group, SYSTEM_READY_BIT);
    }
}

EventBits_t system_events_wait(EventBits_t bits_to_wait_for, bool clear_on_exit, bool wait_for_all, TickType_t ticks_to_wait)
{
    if (!system_event_group) return 0;
    return xEventGroupWaitBits(system_event_group, bits_to_wait_for, clear_on_exit ? pdTRUE : pdFALSE, wait_for_all ? pdTRUE : pdFALSE, ticks_to_wait);
}
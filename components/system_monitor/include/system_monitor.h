#ifndef SYSTEM_MONITOR_H
#define SYSTEM_MONITOR_H

#include <stdint.h>
#include <stdbool.h>

/**
 * @brief İzlenecek sistem görevleri (Tasks)
 */
typedef enum {
    MONITOR_TASK_RFID = 0,
    MONITOR_TASK_DOOR,
    MONITOR_TASK_UI,
    MONITOR_TASK_COUNT
} monitor_task_id_t;

/**
 * @brief Sistem monitörünü başlatır.
 */
void system_monitor_start_task(void);

/**
 * @brief İlgili görevin yaşadığını belirtmek için zaman damgasını günceller.
 *        Bu fonksiyonu her task'ın ana döngüsünde (while(1) içinde) çağırın.
 */
void system_monitor_update(monitor_task_id_t task_id);

#endif // SYSTEM_MONITOR_H

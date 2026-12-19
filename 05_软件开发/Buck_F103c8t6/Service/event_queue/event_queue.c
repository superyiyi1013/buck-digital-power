#include "event_queue.h"

/* ---------- 环形事件队列（Service 层，无 HAL 依赖）----------
   head == tail 视为空；牺牲一个槽位区分"满"，实际可存 EVENT_QUEUE_DEPTH-1 条。 */

static Event_t q[EVENT_QUEUE_DEPTH];
static uint8_t head = 0u;
static uint8_t tail = 0u;

void Event_Init(void)
{
    head = 0u;
    tail = 0u;
}

bool Event_Push(const Event_t *e)
{
    uint8_t next = (uint8_t)((tail + 1u) % EVENT_QUEUE_DEPTH);

    if (next == head) {
        return false;               /* 队列满，丢弃 */
    }
    q[tail] = *e;
    tail = next;
    return true;
}

bool Event_Pop(Event_t *e)
{
    if (head == tail) {
        return false;               /* 空 */
    }
    *e = q[head];
    head = (uint8_t)((head + 1u) % EVENT_QUEUE_DEPTH);
    return true;
}



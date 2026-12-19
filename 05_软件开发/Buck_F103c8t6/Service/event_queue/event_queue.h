#ifndef __EVENT_QUEUE_H
#define __EVENT_QUEUE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EVENT_QUEUE_DEPTH 8

typedef enum {
    EVT_SRC_NONE = 0,
    EVT_SRC_KEY,
    EVT_SRC_MAX
} EventSrc_e;

typedef struct {
    EventSrc_e src;
    uint8_t    id;
    uint8_t    evt;
} Event_t;

/* 初始化事件队列（清空） */
void Event_Init(void);

/* 入队：队列满时返回 false（丢弃，不阻塞调用方）。
   上下文约定：当前所有调用点都在主循环上下文（按键扫描 → 回调 → 入队），
   所以这里没有临界区；若将来改由中断入队，必须补关中断保护
   （head/tail 的读-改-写不是原子操作）。 */
bool Event_Push(const Event_t *e);

/* 出队一个事件到 *e：取到返回 true，队列空返回 false。
   事件含义由调用者（Core/App）解释分发，队列本身不做业务判断。 */
bool Event_Pop(Event_t *e);

#ifdef __cplusplus
}
#endif

#endif /* __EVENT_QUEUE_H */

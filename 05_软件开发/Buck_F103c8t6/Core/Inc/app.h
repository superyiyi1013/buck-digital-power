#ifndef __APP_H
#define __APP_H

#ifdef __cplusplus
extern "C" {
#endif

/* 应用层入口：main() 只调用 App_Init() 和 App_Task() */
void App_Init(void);
void App_Task(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_H */

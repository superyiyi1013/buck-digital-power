#ifndef __FW_VERSION_H
#define __FW_VERSION_H

/* 固件版本集中定义：上电横幅（app.c）与 OLED SYSTEM 页（ui.c）共用，
 * 升版本只改这里，避免两处字符串漂移。 */
#define FW_VERSION_TEXT     "v4.2"
#define FW_BUILD_TEXT       "12-17"

#endif /* __FW_VERSION_H */

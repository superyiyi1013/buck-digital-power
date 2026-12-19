#ifndef __TEST_UTIL_H
#define __TEST_UTIL_H

#include <stdint.h>

/* 轻量字符串拼接工具（不引入 stdio/printf，控制 Flash 占用） */
uint16_t Str_Len(const char *s);
void Str_Copy(char *dst, const char *src, uint16_t size);
void Str_Append(char *dst, const char *src, uint16_t size);
void Str_AppendChar(char *dst, char c, uint16_t size);
void Str_AppendUInt(char *dst, uint32_t v, uint16_t size);
void Str_AppendInt(char *dst, int32_t v, uint16_t size);
void Str_AppendHex(char *dst, uint32_t v, uint8_t digits, uint16_t size);
void Str_AppendFixed(char *dst, int32_t v, uint8_t decimals, uint16_t size);

#endif /* __TEST_UTIL_H */

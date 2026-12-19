#include "test_util.h"

uint16_t Str_Len(const char *s)
{
    uint16_t n = 0U;

    if (s == 0) {
        return 0U;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

void Str_Copy(char *dst, const char *src, uint16_t size)
{
    uint16_t i = 0U;

    if ((dst == 0) || (size == 0U)) {
        return;
    }
    if (src != 0) {
        while ((src[i] != '\0') && ((uint16_t)(i + 1U) < size)) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

void Str_Append(char *dst, const char *src, uint16_t size)
{
    uint16_t len;
    uint16_t i = 0U;

    if ((dst == 0) || (src == 0) || (size == 0U)) {
        return;
    }
    len = Str_Len(dst);
    while ((src[i] != '\0') && ((uint16_t)(len + i + 1U) < size)) {
        dst[len + i] = src[i];
        i++;
    }
    dst[len + i] = '\0';
}

void Str_AppendChar(char *dst, char c, uint16_t size)
{
    uint16_t len;

    if ((dst == 0) || (size == 0U)) {
        return;
    }
    len = Str_Len(dst);
    if ((uint16_t)(len + 1U) < size) {
        dst[len] = c;
        dst[len + 1U] = '\0';
    }
}

void Str_AppendUInt(char *dst, uint32_t v, uint16_t size)
{
    char buf[11];
    uint8_t pos = 0U;

    if (v == 0U) {
        buf[pos++] = '0';
    } else {
        while ((v > 0U) && (pos < 10U)) {
            buf[pos++] = (char)('0' + (v % 10U));
            v /= 10U;
        }
    }
    while (pos > 0U) {
        pos--;
        Str_AppendChar(dst, buf[pos], size);
    }
}

void Str_AppendInt(char *dst, int32_t v, uint16_t size)
{
    uint32_t mag;

    if (v < 0) {
        Str_AppendChar(dst, '-', size);
        mag = (uint32_t)(-(v + 1)) + 1U;
    } else {
        mag = (uint32_t)v;
    }
    Str_AppendUInt(dst, mag, size);
}

void Str_AppendHex(char *dst, uint32_t v, uint8_t digits, uint16_t size)
{
    static const char hex_chars[] = "0123456789ABCDEF";
    uint8_t i;

    if (digits > 8U) {
        digits = 8U;
    }
    for (i = 0U; i < digits; i++) {
        uint8_t shift = (uint8_t)((digits - 1U - i) * 4U);
        Str_AppendChar(dst, hex_chars[(v >> shift) & 0x0FU], size);
    }
}

void Str_AppendFixed(char *dst, int32_t v, uint8_t decimals, uint16_t size)
{
    uint32_t mag;
    uint32_t div = 1U;
    uint32_t frac;
    uint8_t i;

    if (decimals > 4U) {
        decimals = 4U;
    }
    if (v < 0) {
        Str_AppendChar(dst, '-', size);
        mag = (uint32_t)(-(v + 1)) + 1U;
    } else {
        mag = (uint32_t)v;
    }
    for (i = 0U; i < decimals; i++) {
        div *= 10U;
    }
    Str_AppendUInt(dst, mag / div, size);
    if (decimals > 0U) {
        Str_AppendChar(dst, '.', size);
        frac = mag % div;
        while ((div > 1U) && (frac < (div / 10U))) {
            Str_AppendChar(dst, '0', size);
            div /= 10U;
        }
        Str_AppendUInt(dst, frac, size);
    }
}

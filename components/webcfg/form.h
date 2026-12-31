#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

typedef struct {
    const char *name;
    size_t max_bytes;
    char *value;
} form_field_t;

static inline int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* 先按原始 & 和首个 = 分隔，再原地解码。密码中的 %26 不能成为分隔符。 */
static inline bool form_parse(char *body, form_field_t *fields, size_t count)
{
    while (*body) {
        char *next = strchr(body, '&');
        if (next) *next++ = 0;
        char *value = strchr(body, '=');
        if (!value) return false;
        *value++ = 0;
        size_t i = 0;
        while (i < count && strcmp(body, fields[i].name)) i++;
        if (i == count || fields[i].value) return false;
        char *dst = value;
        for (char *p = value; *p; p++) {
            if (*p == '%') {
                if (!p[1] || !p[2]) return false;
                int hi = hex_digit(p[1]), lo = hex_digit(p[2]);
                if (hi < 0 || lo < 0 || (hi == 0 && lo == 0)) return false;
                *dst++ = (char)(hi * 16 + lo);
                p += 2;
            } else {
                *dst++ = *p == '+' ? ' ' : *p;
            }
        }
        *dst = 0;
        if ((size_t)(dst - value) > fields[i].max_bytes) return false;
        fields[i].value = value;
        if (!next) break;
        body = next;
    }
    return true;
}

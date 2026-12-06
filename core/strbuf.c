#include "strbuf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void clack_sb_init(ClackStrBuf *sb)
{
    sb->data = NULL;
    sb->len = sb->cap = 0;
    sb->failed = false;
}

void clack_sb_free(ClackStrBuf *sb)
{
    free(sb->data);
    clack_sb_init(sb);
}

static bool reserve(ClackStrBuf *sb, size_t extra)
{
    if (sb->failed)
        return false;
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap)
        return true;
    size_t cap = sb->cap ? sb->cap : 64;
    while (cap < need)
        cap *= 2;
    char *p = realloc(sb->data, cap);
    if (!p) {
        sb->failed = true;
        return false;
    }
    sb->data = p;
    sb->cap = cap;
    return true;
}

void clack_sb_append_n(ClackStrBuf *sb, const char *s, size_t n)
{
    if (!reserve(sb, n))
        return;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void clack_sb_append(ClackStrBuf *sb, const char *s)
{
    clack_sb_append_n(sb, s, strlen(s));
}

void clack_sb_append_char(ClackStrBuf *sb, char c)
{
    clack_sb_append_n(sb, &c, 1);
}

void clack_sb_printf(ClackStrBuf *sb, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        sb->failed = true;
        return;
    }
    if (!reserve(sb, (size_t)n))
        return;
    va_start(ap, fmt);
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb->len += (size_t)n;
}

char *clack_sb_take(ClackStrBuf *sb)
{
    if (sb->failed) {
        clack_sb_free(sb);
        return NULL;
    }
    if (!sb->data && !reserve(sb, 0))
        return NULL;
    if (sb->len == 0)
        sb->data[0] = '\0';
    char *s = sb->data;
    clack_sb_init(sb);
    return s;
}

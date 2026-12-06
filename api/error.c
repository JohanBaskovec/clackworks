#include "error.h"

#include <stdarg.h>
#include <stdio.h>

void clack_error_clear(ClackError *err)
{
    err->code = NULL;
    err->message[0] = '\0';
    err->where[0] = '\0';
}

void clack_error_set(ClackError *err, const char *code, const char *fmt, ...)
{
    va_list ap;
    err->code = code;
    va_start(ap, fmt);
    vsnprintf(err->message, sizeof err->message, fmt, ap);
    va_end(ap);
    err->where[0] = '\0';
}

void clack_error_where(ClackError *err, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err->where, sizeof err->where, fmt, ap);
    va_end(ap);
}

/*
 * A growable string, for writing files and messages.
 *
 * Out of memory is sticky: once an append fails, the buffer is marked failed
 * and later appends do nothing, so a long sequence of appends can be checked
 * once at the end.
 */
#ifndef CLACK_STRBUF_H
#define CLACK_STRBUF_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *data; /* always NUL-terminated once anything was appended */
    size_t len, cap;
    bool failed;
} ClackStrBuf;

void clack_sb_init(ClackStrBuf *sb);
void clack_sb_free(ClackStrBuf *sb);
void clack_sb_append(ClackStrBuf *sb, const char *s);
void clack_sb_append_n(ClackStrBuf *sb, const char *s, size_t n);
void clack_sb_append_char(ClackStrBuf *sb, char c);

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
void clack_sb_printf(ClackStrBuf *sb, const char *fmt, ...);

/* Hands over the string (the caller frees it) and resets the buffer.
 * Returns NULL if any append failed. Never returns NULL for an empty but
 * healthy buffer: it returns "". */
char *clack_sb_take(ClackStrBuf *sb);

#endif

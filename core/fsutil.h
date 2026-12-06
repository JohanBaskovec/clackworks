/*
 * The few file-system operations the game needs, behind one portable
 * interface (POSIX and Windows): reading and writing whole text files,
 * creating folders, and listing the files of a folder.
 *
 * Paths are passed through to the operating system as they are. Writes go
 * to a temporary file that is then renamed over the target, so a crash or a
 * full disk never leaves a half-written chip file behind.
 */
#ifndef CLACK_FSUTIL_H
#define CLACK_FSUTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "strbuf.h"

/* Reads a whole file into a NUL-terminated malloc'd string. Fails for files
 * that contain NUL bytes (they aren't text) or are over 64 MiB. */
bool clack_fs_read(const char *path, char **text);

/* Writes `len` bytes to path, replacing the file atomically. */
bool clack_fs_write(const char *path, const char *data, size_t len);

/* Creates a folder; succeeds if it already exists. */
bool clack_fs_mkdir(const char *path);

bool clack_fs_is_dir(const char *path);
bool clack_fs_remove(const char *path);

/*
 * The names of the regular files in `dir` that end in `suffix` (".chip"),
 * without the suffix, sorted bytewise. A missing folder gives an empty list.
 * The caller frees each name and the array (clack_fs_free_list).
 */
bool clack_fs_list(const char *dir, const char *suffix, char ***names, uint32_t *n);
void clack_fs_free_list(char **names, uint32_t n);

/* Appends "a/b" to sb (no doubled separators). */
void clack_fs_join(ClackStrBuf *sb, const char *a, const char *b);

#endif

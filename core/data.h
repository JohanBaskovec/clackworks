/*
 * The game's data files (design.md §2.4): job types, shop items, staff,
 * grants and their test benches, as plain text under data/, embedded into
 * the binary at build time (cmake/embed_data.cmake). Being text, they can be
 * read, tuned and modded without touching code.
 */
#ifndef CLACK_DATA_H
#define CLACK_DATA_H

#include <stddef.h>

typedef struct {
    const char *path; /* relative to data/, e.g. "career/era0.txt" */
    const char *text; /* NUL-terminated */
    size_t size;
} ClackDataFile;

extern const ClackDataFile clack_data_files[];
extern const unsigned clack_data_file_count;

/* The text of a data file, or NULL if there is none by that path. */
const char *clack_data_get(const char *path);

#endif

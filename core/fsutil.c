#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "fsutil.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif

#define MAX_FILE (64u * 1024u * 1024u)

bool clack_fs_read(const char *path, char **text)
{
    *text = NULL;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    ClackStrBuf sb;
    clack_sb_init(&sb);
    char buf[8192];
    size_t got;
    bool ok = true;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
        if (memchr(buf, '\0', got) || sb.len + got > MAX_FILE) {
            ok = false;
            break;
        }
        clack_sb_append_n(&sb, buf, got);
    }
    if (ferror(f))
        ok = false;
    fclose(f);
    char *s = clack_sb_take(&sb);
    if (!ok || !s) {
        free(s);
        clack_sb_free(&sb);
        return false;
    }
    *text = s;
    return true;
}

bool clack_fs_write(const char *path, const char *data, size_t len)
{
    ClackStrBuf tmp;
    clack_sb_init(&tmp);
    clack_sb_printf(&tmp, "%s.tmp", path);
    char *tmp_path = clack_sb_take(&tmp);
    if (!tmp_path)
        return false;
    FILE *f = fopen(tmp_path, "wb");
    if (!f) {
        free(tmp_path);
        return false;
    }
    bool ok = fwrite(data, 1, len, f) == len;
    if (fclose(f) != 0)
        ok = false;
#ifdef _WIN32
    if (ok)
        ok = MoveFileExA(tmp_path, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    if (ok)
        ok = rename(tmp_path, path) == 0;
#endif
    if (!ok)
        remove(tmp_path);
    free(tmp_path);
    return ok;
}

bool clack_fs_is_dir(const char *path)
{
#ifdef _WIN32
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool clack_fs_mkdir(const char *path)
{
#ifdef _WIN32
    if (CreateDirectoryA(path, NULL))
        return true;
#else
    if (mkdir(path, 0777) == 0)
        return true;
#endif
    return clack_fs_is_dir(path);
}

bool clack_fs_remove(const char *path)
{
    return remove(path) == 0;
}

static int cmp_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

typedef struct {
    char **names;
    uint32_t n, cap;
    bool failed;
} List;

static void list_add(List *l, const char *file, const char *suffix)
{
    size_t fl = strlen(file), sl = strlen(suffix);
    if (l->failed || fl <= sl || strcmp(file + fl - sl, suffix) != 0)
        return;
    if (l->n == l->cap) {
        uint32_t cap = l->cap ? l->cap * 2 : 16;
        char **p = realloc(l->names, cap * sizeof *p);
        if (!p) {
            l->failed = true;
            return;
        }
        l->names = p;
        l->cap = cap;
    }
    char *s = malloc(fl - sl + 1);
    if (!s) {
        l->failed = true;
        return;
    }
    memcpy(s, file, fl - sl);
    s[fl - sl] = '\0';
    l->names[l->n++] = s;
}

bool clack_fs_list(const char *dir, const char *suffix, char ***names, uint32_t *n)
{
    List l = {0};
    *names = NULL;
    *n = 0;
#ifdef _WIN32
    ClackStrBuf pat;
    clack_sb_init(&pat);
    clack_fs_join(&pat, dir, "*");
    char *pattern = clack_sb_take(&pat);
    if (!pattern)
        return false;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    free(pattern);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
    }
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            list_add(&l, fd.cFileName, suffix);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d)
        return errno == ENOENT;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        ClackStrBuf p;
        clack_sb_init(&p);
        clack_fs_join(&p, dir, ent->d_name);
        char *full = clack_sb_take(&p);
        struct stat st;
        if (!full) {
            l.failed = true;
            break;
        }
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode))
            list_add(&l, ent->d_name, suffix);
        free(full);
    }
    closedir(d);
#endif
    if (l.failed) {
        clack_fs_free_list(l.names, l.n);
        return false;
    }
    if (l.n)
        qsort(l.names, l.n, sizeof *l.names, cmp_names);
    *names = l.names;
    *n = l.n;
    return true;
}

void clack_fs_free_list(char **names, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        free(names[i]);
    free(names);
}

void clack_fs_join(ClackStrBuf *sb, const char *a, const char *b)
{
    size_t la = strlen(a);
    clack_sb_append(sb, a);
    if (la && a[la - 1] != '/' && a[la - 1] != '\\')
        clack_sb_append_char(sb, '/');
    clack_sb_append(sb, b);
}

/*
 * Projects (design.md §10): a folder holding a design and its settings.
 *
 *   myproject/
 *     project.clack    settings (this milestone: top chip, timing, seeds)
 *     chips/NAME.chip  one chip per file, named after the chip
 *     tests/NAME.test  the player's test benches
 *     career.clack     the career's state, in career mode
 *     sheets/NAME.sheet      coding sheets (career mode)
 *     machines/NAME.machine  built machines' frozen designs (career mode)
 *
 * Loading reads everything into memory; saving writes every file again
 * (unchanged files come out byte-identical, since the chip writer is
 * canonical) and removes chip, test, sheet and machine files that are no
 * longer in the project. Files of other kinds in the folder are left alone.
 *
 * project.clack:
 *
 *   # clackworks project v1
 *   top ADDER
 *   timing physical      # or unit
 *   seed 1               # everything random during a run
 *   hardware_seed 1      # this machine's manufacturing variation
 */
#ifndef CLACK_PROJECT_H
#define CLACK_PROJECT_H

#include <stdbool.h>
#include <stdint.h>

#include "career.h"
#include "model.h"
#include "sim.h"

#define CLACK_PROJECT_VERSION 1

typedef struct {
    char *name;
    char *text;
} ClackTestText;

/* Named texts, sorted by name: test benches, coding sheets, machines. */
typedef struct {
    ClackTestText *items;
    uint32_t n, cap;
} ClackTextSet;

const ClackTestText *clack_textset_find(const ClackTextSet *s, const char *name);
/* Copies the text, replacing any text with that name. */
bool clack_textset_set(ClackTextSet *s, const char *name, const char *text);
bool clack_textset_remove(ClackTextSet *s, const char *name);
void clack_textset_clear(ClackTextSet *s);

typedef struct {
    char *top; /* the board: the chip the machine is built from; NULL if unset */
    ClackTiming timing;
    uint64_t seed, hardware_seed;
    ClackDesign *design;
    ClackTextSet tests;
    ClackTextSet sheets;   /* coding sheets (career) */
    ClackTextSet machines; /* built machines' designs, as chip text (career) */
    /* Career mode (career.clack): the live career, or, just after loading,
     * its text, which the session turns into a career with the game data. */
    ClackCareer *career;
    char *career_text;
} ClackProject;

typedef struct {
    char file[256]; /* relative to the project folder, "" if not about a file */
    uint32_t line;
    char message[256];
    bool io; /* the file system failed (else: a file's contents are wrong) */
} ClackProjectError;

/* An empty project with default settings. NULL when out of memory. */
ClackProject *clack_project_new(void);
void clack_project_free(ClackProject *p);

bool clack_project_load(const char *dir, ClackProject **out, ClackProjectError *err);
bool clack_project_save(const ClackProject *p, const char *dir, ClackProjectError *err);

/* The text of project.clack, and parsing it into p's settings. */
char *clack_project_settings_write(const ClackProject *p);
bool clack_project_settings_parse(ClackProject *p, const char *text, ClackProjectError *err);

/* Test benches by name. set copies the text, replacing any test with that name. */
const ClackTestText *clack_project_find_test(const ClackProject *p, const char *name);
bool clack_project_set_test(ClackProject *p, const char *name, const char *text);
bool clack_project_remove_test(ClackProject *p, const char *name);

#endif

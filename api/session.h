/*
 * A session: the state one client works on.
 *
 * Every client — headless JSON Lines, MCP, the GUI — talks to the game through
 * a ClackSession and the commands in commands.h. Several sessions can exist at
 * once (there is no global state), which is what makes tests and attaching an
 * MCP client to a running GUI possible.
 *
 * A session always has a project. It starts as an empty one that lives only
 * in memory, so a client can write chips and run tests without touching the
 * disk; project.save gives it a folder.
 *
 * The bench is the simulation the session is looking at: one chip,
 * elaborated, with its simulator. It is built from the design as it was at
 * sim.open; later edits don't change it until the chip is opened again
 * (sim.status reports it as stale).
 */
#ifndef CLACK_API_SESSION_H
#define CLACK_API_SESSION_H

#include <stdbool.h>
#include <stdint.h>

#include "elaborate.h"
#include "project.h"
#include "sim.h"

typedef struct {
    char *chip;        /* NULL: nothing open */
    ClackElab *elab;
    ClackSim *sim;
    uint64_t revision; /* the design revision it was built from */
    uint32_t diags_seen; /* runtime diagnostics already reported */
} ClackBench;

typedef struct ClackSession {
    uint64_t requests_handled; /* commands run so far, successful or not */
    ClackProject *project;     /* never NULL */
    char *project_path;        /* the project's folder; NULL until saved or opened */
    uint64_t revision;         /* bumped by every change to the project */
    uint64_t saved_revision;   /* the revision last loaded or saved */
    uint64_t design_revision;  /* bumped by changes to the design only */
    ClackBench bench;
    /* The game data (data/career), loaded once. NULL only if the embedded
     * data is broken (a bug): data_error says why. */
    ClackCareerData *career_data;
    ClackDataError data_error;
} ClackSession;

/* Returns NULL when out of memory. */
ClackSession *clack_session_new(void);
void clack_session_free(ClackSession *session);

/* Records a change to the project. */
void clack_session_changed(ClackSession *session);
/* The same for a change to the career only: the design is untouched, so the
 * bench stays current. */
void clack_session_career_changed(ClackSession *session);

/* Replaces the project (taking ownership) and its path (copied; may be
 * NULL), closing the bench. False when out of memory (nothing changes, and
 * the project passed in is freed). */
bool clack_session_set_project(ClackSession *session, ClackProject *project, const char *path);

void clack_session_close_bench(ClackSession *session);

/* The simulator parameters the project's settings give. */
void clack_session_sim_params(const ClackSession *session, ClackSimParams *params);

#endif

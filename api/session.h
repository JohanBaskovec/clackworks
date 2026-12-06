/*
 * A session: the state one client works on.
 *
 * Every client — headless JSON Lines, MCP, the GUI — talks to the game through
 * a ClackSession and the commands in commands.h. Several sessions can exist at
 * once (there is no global state), which is what makes tests and attaching an
 * MCP client to a running GUI possible.
 *
 * For now a session holds almost nothing; the open project, the simulation
 * and the career will live here as they are built.
 */
#ifndef CLACK_API_SESSION_H
#define CLACK_API_SESSION_H

#include <stdint.h>

typedef struct ClackSession {
    uint64_t requests_handled; /* commands run so far, successful or not */
} ClackSession;

/* Returns NULL when out of memory. */
ClackSession *clack_session_new(void);
void clack_session_free(ClackSession *session);

#endif

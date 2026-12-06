#include "session.h"

#include <stdlib.h>

ClackSession *clack_session_new(void)
{
    return calloc(1, sizeof(ClackSession));
}

void clack_session_free(ClackSession *session)
{
    free(session);
}

#include "session.h"

#include <stdlib.h>

ClackSession *clack_session_new(void)
{
    ClackSession *s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    s->project = clack_project_new();
    if (!s->project) {
        free(s);
        return NULL;
    }
    s->career_data = clack_career_data_load(&s->data_error);
    return s;
}

void clack_session_free(ClackSession *session)
{
    if (!session)
        return;
    clack_session_close_bench(session);
    clack_project_free(session->project);
    free(session->project_path);
    clack_career_data_free(session->career_data);
    free(session);
}

void clack_session_changed(ClackSession *session)
{
    session->revision++;
    session->design_revision++;
}

void clack_session_career_changed(ClackSession *session)
{
    session->revision++;
}

bool clack_session_set_project(ClackSession *session, ClackProject *project, const char *path)
{
    char *p = NULL;
    if (path && !(p = clack_strdup(path))) {
        clack_project_free(project);
        return false;
    }
    clack_session_close_bench(session);
    clack_project_free(session->project);
    free(session->project_path);
    session->project = project;
    session->project_path = p;
    session->revision++;
    session->design_revision++;
    session->saved_revision = session->revision;
    return true;
}

void clack_session_close_bench(ClackSession *session)
{
    ClackBench *b = &session->bench;
    clack_sim_free(b->sim);
    clack_elab_free(b->elab);
    free(b->chip);
    *b = (ClackBench){0};
}

void clack_session_sim_params(const ClackSession *session, ClackSimParams *params)
{
    clack_sim_params_default(params);
    params->timing = session->project->timing;
    params->seed = session->project->seed;
    params->hardware_seed = session->project->hardware_seed;
    if (params->timing == CLACK_TIMING_UNIT)
        params->init = CLACK_INIT_RANDOM;
}

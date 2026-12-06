/* project.*: opening, saving and configuring the project folder. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cmd_util.h"
#include "commands_internal.h"
#include "fsutil.h"
#include "strbuf.h"

static bool project_error(ClackError *err, const ClackProjectError *pe)
{
    clack_error_set(err, pe->io ? CLACK_ERR_IO : CLACK_ERR_SYNTAX, "%s", pe->message);
    if (pe->file[0] && pe->line)
        clack_error_where(err, "%s:%u", pe->file, (unsigned)pe->line);
    else if (pe->file[0])
        clack_error_where(err, "%s", pe->file);
    return false;
}

static bool add_settings(const ClackProject *p, cJSON *o)
{
    return (p->top ? cJSON_AddStringToObject(o, "top", p->top) : cJSON_AddNullToObject(o, "top")) &&
           cJSON_AddStringToObject(o, "timing",
                                   p->timing == CLACK_TIMING_UNIT ? "unit" : "physical") &&
           cJSON_AddNumberToObject(o, "seed", (double)p->seed) &&
           cJSON_AddNumberToObject(o, "hardware_seed", (double)p->hardware_seed);
}

static bool add_info(const ClackSession *s, cJSON *result)
{
    const ClackProject *p = s->project;
    return (s->project_path ? cJSON_AddStringToObject(result, "path", s->project_path)
                            : cJSON_AddNullToObject(result, "path")) &&
           cJSON_AddBoolToObject(result, "unsaved_changes", s->revision != s->saved_revision) &&
           cJSON_AddNumberToObject(result, "chips", p->design->n_chips) &&
           cJSON_AddNumberToObject(result, "tests", p->tests.n) &&
           cJSON_AddStringToObject(result, "mode", p->career ? "career" : "sandbox") &&
           add_settings(p, result);
}

CMD(clack_cmd_project_info)
{
    (void)args;
    return add_info(s, result) || clack_oom(err);
}

static bool is_project(const char *path)
{
    ClackStrBuf sb;
    clack_sb_init(&sb);
    clack_fs_join(&sb, path, "project.clack");
    char *f = clack_sb_take(&sb);
    char *text = NULL;
    bool yes = f && clack_fs_read(f, &text);
    free(f);
    free(text);
    return yes;
}

CMD(clack_cmd_project_new)
{
    const char *path = NULL;
    if (!clack_arg_str(args, "path", true, &path, err))
        return false;
    if (is_project(path)) {
        clack_error_set(err, CLACK_ERR_EXISTS,
                        "there is already a project at %s (project.open opens it)", path);
        clack_error_where(err, "args.path");
        return false;
    }
    ClackProject *p = clack_project_new();
    if (!p)
        return clack_oom(err);
    ClackProjectError pe;
    if (!clack_project_save(p, path, &pe)) {
        clack_project_free(p);
        return project_error(err, &pe);
    }
    if (!clack_session_set_project(s, p, path))
        return clack_oom(err);
    return add_info(s, result) || clack_oom(err);
}

CMD(clack_cmd_project_open)
{
    const char *path = NULL;
    if (!clack_arg_str(args, "path", true, &path, err))
        return false;
    ClackProject *p;
    ClackProjectError pe;
    if (!clack_project_load(path, &p, &pe))
        return project_error(err, &pe);
    if (p->career_text) {
        ClackDataError de = {0};
        p->career = s->career_data ? clack_career_read(s->career_data, p->career_text, &de)
                                   : NULL;
        if (!p->career) {
            clack_error_set(err, CLACK_ERR_SYNTAX, "%s",
                            s->career_data ? de.message : s->data_error.message);
            if (s->career_data)
                clack_error_where(err, "career.clack:%u", (unsigned)de.line);
            clack_project_free(p);
            return false;
        }
        free(p->career_text);
        p->career_text = NULL;
        /* Every built machine has its frozen design in machines/. */
        for (uint32_t i = 0; i < p->career->n_machines; i++) {
            const char *name = p->career->machines[i].name;
            if (!clack_textset_find(&p->machines, name)) {
                clack_error_set(err, CLACK_ERR_IO, "machine %s has no design (machines/%s.machine)",
                                name, name);
                clack_error_where(err, "machines/%s.machine", name);
                clack_project_free(p);
                return false;
            }
        }
    }
    if (!clack_session_set_project(s, p, path))
        return clack_oom(err);
    return add_info(s, result) || clack_oom(err);
}

CMD(clack_cmd_project_save)
{
    const char *path = s->project_path;
    if (!clack_arg_str(args, "path", false, &path, err))
        return false;
    if (!path) {
        clack_error_set(err, CLACK_ERR_NO_PATH,
                        "the project has no folder yet: give 'path' to save it somewhere");
        clack_error_where(err, "args.path");
        return false;
    }
    char *copy = clack_strdup(path);
    if (!copy)
        return clack_oom(err);
    ClackProjectError pe;
    if (!clack_project_save(s->project, copy, &pe)) {
        free(copy);
        return project_error(err, &pe);
    }
    free(s->project_path);
    s->project_path = copy;
    s->saved_revision = s->revision;
    return add_info(s, result) || clack_oom(err);
}

CMD(clack_cmd_project_settings_get)
{
    (void)args;
    return add_settings(s->project, result) || clack_oom(err);
}

CMD(clack_cmd_project_settings_set)
{
    ClackProject *p = s->project;
    const char *top = NULL, *timing = NULL;
    uint64_t seed = p->seed, hw = p->hardware_seed;
    if (!clack_arg_str(args, "top", false, &top, err) ||
        !clack_arg_str(args, "timing", false, &timing, err) ||
        !clack_arg_uint(args, "seed", false, UINT64_MAX, &seed, err) ||
        !clack_arg_uint(args, "hardware_seed", false, UINT64_MAX, &hw, err))
        return false;
    /* Check everything before changing anything. */
    if (top && top[0] && !clack_design_find(p->design, top)) {
        clack_error_set(err, CLACK_ERR_NOT_FOUND, "there is no chip named %s", top);
        clack_error_where(err, "args.top");
        return false;
    }
    ClackTiming t = p->timing;
    if (timing) {
        if (strcmp(timing, "physical") == 0)
            t = CLACK_TIMING_PHYSICAL;
        else if (strcmp(timing, "unit") == 0)
            t = CLACK_TIMING_UNIT;
        else {
            clack_error_set(err, CLACK_ERR_INVALID_ARGS, "timing is \"physical\" or \"unit\"");
            clack_error_where(err, "args.timing");
            return false;
        }
    }
    if (top) {
        char *copy = NULL;
        if (top[0] && !(copy = clack_strdup(top)))
            return clack_oom(err);
        free(p->top);
        p->top = copy;
    }
    p->timing = t;
    p->seed = seed;
    p->hardware_seed = hw;
    clack_session_changed(s);
    return add_settings(p, result) || clack_oom(err);
}

/* The GUI's main loop: window, input, the office clock, the screens. */
#include "gui.h"

#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "commands.h"
#include "fsutil.h"
#include "gui_internal.h"
#include "protocol_jsonl.h"
#include "strbuf.h"

#define TOP_BAR 40.0f

/* ------------------------------------------------------------------------ */
/* Commands                                                                  */

void gui_status(Gui *g, bool error, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->status, sizeof g->status, fmt, ap);
    va_end(ap);
    g->status_error = error;
    g->status_until = g->now_ms + (error ? 6000 : 3500);
}

cJSON *gui_cmd(Gui *g, const char *cmd, cJSON *args)
{
    cJSON *result = cJSON_CreateObject();
    ClackError err;
    clack_error_clear(&err);
    bool ok = result && clack_command_run(g->s, cmd, args, result, &err);
    cJSON_Delete(args);
    if (!ok) {
        cJSON_Delete(result);
        gui_status(g, true, "%s", err.message[0] ? err.message : "out of memory");
        return NULL;
    }
    return result;
}

cJSON *gui_cmdf(Gui *g, const char *cmd, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    cJSON *args = cJSON_Parse(buf);
    if (!args) {
        gui_status(g, true, "internal: bad arguments for %s", cmd);
        return NULL;
    }
    return gui_cmd(g, cmd, args);
}

bool gui_do(Gui *g, const char *cmd, cJSON *args)
{
    cJSON *r = gui_cmd(g, cmd, args);
    cJSON_Delete(r);
    return r != NULL;
}

bool gui_key(const Gui *g, SDL_Keycode k)
{
    for (int i = 0; i < g->n_keys; i++)
        if (g->keys[i] == k)
            return true;
    return false;
}

/* ------------------------------------------------------------------------ */
/* The project                                                               */

/* Opens `dir`, or makes a new career there. */
static bool open_project(Gui *g, const char *dir)
{
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "path", dir);
    bool exists = clack_fs_is_dir(dir);
    if (exists && gui_do(g, "project.open", cJSON_Duplicate(args, true))) {
        cJSON_Delete(args);
        if (!g->s->project->career && !gui_do(g, "career.start", NULL))
            return false;
        gui_status(g, false, "Opened %s", dir);
        return true;
    }
    if (exists) {
        cJSON_Delete(args);
        return false;
    }
    if (!gui_do(g, "project.new", args))
        return false;
    if (!gui_do(g, "career.start", NULL))
        return false;
    gui_status(g, false, "A new career in %s. Click the stack of orders to start.", dir);
    return true;
}

static void save_project(Gui *g)
{
    if (gui_do(g, "project.save", NULL))
        gui_status(g, false, "Saved.");
}

/* Debug: runs protocol lines from a file before the first frame. */
/* Debug scripts (--run FILE): protocol lines, run before the first frame,
 * and GUI input at given frames:
 *
 *   @30 click X Y        press and release the left button at (X, Y)
 *   @30 down X Y / @30 up X Y / @30 move X Y / @30 rclick X Y
 *   @30 wheel N          scroll
 *   @30 type TEXT        type text
 *   @30 key NAME         press a key (SDL key names: Return, Escape, Up...)
 *   @30 shot FILE        save a screenshot after drawing this frame
 *   @30 cmd {...}        a protocol line, run at that frame
 */
typedef struct {
    int frame;
    char op[8];
    float x, y;
    char text[256];
} ScriptAct;

typedef struct {
    ScriptAct *acts;
    int n, cap;
} Script;

static void run_line(Gui *g, const char *line)
{
    char *response = clack_jsonl_handle_line(g->s, line, strlen(line));
    if (response && strstr(response, "\"ok\":false"))
        fprintf(stderr, "clackworks: %s\n", response);
    clack_jsonl_free(response);
}

static void run_script(Gui *g, const char *path, Script *sc)
{
    char *text = NULL;
    if (!clack_fs_read(path, &text)) {
        fprintf(stderr, "clackworks: can't read %s\n", path);
        return;
    }
    for (char *line = text; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl)
            *nl = '\0';
        size_t len = strlen(line);
        if (len && line[len - 1] == '\r')
            line[len - 1] = '\0';
        if (*line == '@') {
            ScriptAct a;
            memset(&a, 0, sizeof a);
            int used = 0;
            if (sscanf(line, "@%d %7s %n", &a.frame, a.op, &used) >= 2) {
                const char *rest = line + used;
                snprintf(a.text, sizeof a.text, "%s", rest);
                if (sscanf(rest, "%f %f", &a.x, &a.y) < 1)
                    a.x = a.y = 0;
                if (sc->n == sc->cap) {
                    int cap = sc->cap ? sc->cap * 2 : 16;
                    ScriptAct *grown = realloc(sc->acts, (size_t)cap * sizeof *grown);
                    if (!grown)
                        break;
                    sc->acts = grown;
                    sc->cap = cap;
                }
                sc->acts[sc->n++] = a;
            } else {
                fprintf(stderr, "clackworks: bad script line '%s'\n", line);
            }
        } else if (*line && *line != '#') {
            run_line(g, line);
        }
        line = nl ? nl + 1 : NULL;
    }
    free(text);
}

/* Applies this frame's scripted input; returns a screenshot to save, if any. */
static const char *script_frame(Gui *g, const Script *sc, int frame, bool *release_next)
{
    const char *shot = NULL;
    if (*release_next) {
        g->mouse_down = false;
        g->mouse_released = true;
        *release_next = false;
    }
    for (int i = 0; i < sc->n; i++) {
        const ScriptAct *a = &sc->acts[i];
        if (a->frame != frame)
            continue;
        if (strcmp(a->op, "click") == 0 || strcmp(a->op, "down") == 0 ||
            strcmp(a->op, "up") == 0 || strcmp(a->op, "move") == 0 ||
            strcmp(a->op, "rclick") == 0) {
            g->mx = a->x;
            g->my = a->y;
        }
        if (strcmp(a->op, "click") == 0) {
            g->mouse_down = g->mouse_pressed = true;
            *release_next = true;
        } else if (strcmp(a->op, "down") == 0) {
            g->mouse_down = g->mouse_pressed = true;
        } else if (strcmp(a->op, "up") == 0) {
            g->mouse_down = false;
            g->mouse_released = true;
        } else if (strcmp(a->op, "move") == 0) {
            /* the mouse is already there */
        } else if (strcmp(a->op, "rclick") == 0) {
            g->right_pressed = true;
        } else if (strcmp(a->op, "wheel") == 0) {
            g->wheel += a->x;
        } else if (strcmp(a->op, "type") == 0) {
            size_t n = strlen(g->typed);
            snprintf(g->typed + n, sizeof g->typed - n, "%s", a->text);
        } else if (strcmp(a->op, "key") == 0) {
            SDL_Keycode k = SDL_GetKeyFromName(a->text);
            if (k == SDLK_UNKNOWN)
                fprintf(stderr, "clackworks: unknown key '%s'\n", a->text);
            else if (g->n_keys < (int)(sizeof g->keys / sizeof g->keys[0]))
                g->keys[g->n_keys++] = k;
        } else if (strcmp(a->op, "shot") == 0) {
            shot = a->text;
        } else if (strcmp(a->op, "cmd") == 0) {
            run_line(g, a->text);
        } else {
            fprintf(stderr, "clackworks: unknown script action '%s'\n", a->op);
        }
    }
    return shot;
}

/* ------------------------------------------------------------------------ */
/* The office clock and events                                               */

static void advance_office(Gui *g)
{
    if (!g->s->project->career || g->paused)
        return;
    g->office_ms += (double)g->dt * 1000.0;
    if (g->office_ms < 1.0)
        return;
    uint64_t ms = (uint64_t)g->office_ms;
    if (ms > 1000)
        ms = 1000; /* after a stall, don't jump far ahead */
    g->office_ms -= (double)(uint64_t)g->office_ms;
    cJSON *r = gui_cmdf(g, "career.advance", "{\"time\": \"%llums\"}", (unsigned long long)ms);
    cJSON_Delete(r);
}

/* New career events: floaters, sounds, the log. */
static void poll_events(Gui *g)
{
    const ClackCareer *c = g->s->project->career;
    if (!c || c->event_seq == g->last_event)
        return;
    cJSON *r = gui_cmdf(g, "career.events", "{\"since\": %llu}", (unsigned long long)g->last_event);
    if (!r)
        return;
    const cJSON *e;
    cJSON_ArrayForEach(e, cJSON_GetObjectItem(r, "events")) desk_event(g, e);
    g->last_event = (uint64_t)cJSON_GetNumberValue(cJSON_GetObjectItem(r, "last_event"));
    cJSON_Delete(r);
}

/* ------------------------------------------------------------------------ */
/* Frame                                                                     */

static const char *const screen_names[SCREEN_COUNT] = {"Desk", "Drawing board", "Grants",
                                                       "Machines"};

static void top_bar(Gui *g)
{
    ui_fill(g, 0, 0, (float)g->w, TOP_BAR, (Color){28, 29, 33, 255});
    float x = 8;
    const ClackCareer *c = g->s->project->career;
    for (int i = 0; i < SCREEN_COUNT; i++) {
        /* The drawing board comes with era 1's parts. */
        bool open = i == SCREEN_DESK || (c && c->era >= 1);
        float w = ui_text_width(screen_names[i], TEXT_NORMAL) + 24;
        if (open ? ui_toggle(g, x, 6, w, 28, screen_names[i], g->screen == (Screen)i)
                 : ui_button(g, x, 6, w, 28, screen_names[i], false))
            g->screen = (Screen)i;
        x += w + 6;
    }
    if (!c)
        return;
    char money[32];
    clack_format_money(money, sizeof money, c->money);
    uint64_t sec = c->clock / 1000;
    char right[160];
    snprintf(right, sizeof right, "$%s   era %u   %02llu:%02llu:%02llu%s", money,
             (unsigned)c->era, (unsigned long long)(sec / 3600),
             (unsigned long long)(sec / 60 % 60), (unsigned long long)(sec % 60),
             g->paused ? "  PAUSED" : "");
    float tw = ui_text_width(right, TEXT_NORMAL);
    ui_text(g, (float)g->w - tw - 12, 13, TEXT_NORMAL, c->money < 0 ? C_RED : C_ACCENT, right);
}

#define STATUS_H 30

/* The status bar along the bottom; screens draw above it. */
static void status_line(Gui *g)
{
    float y = (float)g->h - STATUS_H;
    bool shown = g->status[0] && g->now_ms <= g->status_until;
    ui_fill(g, 0, y, (float)g->w, STATUS_H,
            !shown              ? (Color){24, 25, 29, 255}
            : g->status_error ? (Color){90, 30, 28, 255}
                              : (Color){30, 60, 40, 255});
    if (shown)
        ui_text(g, 10, y + 8, TEXT_NORMAL, C_TEXT, g->status);
}

static void frame(Gui *g)
{
    if (gui_key(g, SDLK_S) && (g->mods & SDL_KMOD_CTRL))
        save_project(g);
    if (gui_key(g, SDLK_PAUSE) || (gui_key(g, SDLK_P) && (g->mods & SDL_KMOD_CTRL)))
        g->paused = !g->paused;
    advance_office(g);
    poll_events(g);
    ui_fill(g, 0, 0, (float)g->w, (float)g->h, C_PANEL);
    int full_h = g->h;
    g->h -= STATUS_H; /* screens lay out above the status bar */
    switch (g->screen) {
    case SCREEN_DESK: desk_frame(g); break;
    case SCREEN_BOARD: board_frame(g); break;
    case SCREEN_GRANTS: grants_frame(g); break;
    case SCREEN_MACHINES: machines_frame(g); break;
    default: break;
    }
    g->h = full_h;
    top_bar(g);
    status_line(g);
}

static void read_input(Gui *g)
{
    g->mouse_pressed = g->mouse_released = g->right_pressed = false;
    g->wheel = 0;
    g->typed[0] = '\0';
    g->n_keys = 0;
    g->ui_hot = false;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT: g->quit = true; break;
        case SDL_EVENT_MOUSE_MOTION:
            g->mx = ev.motion.x;
            g->my = ev.motion.y;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            g->mx = ev.button.x;
            g->my = ev.button.y;
            if (ev.button.button == SDL_BUTTON_LEFT) {
                g->mouse_down = g->mouse_pressed = true;
            } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                g->right_pressed = g->right_down = true;
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (ev.button.button == SDL_BUTTON_LEFT) {
                g->mouse_down = false;
                g->mouse_released = true;
            } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                g->right_down = false;
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL: g->wheel += ev.wheel.y; break;
        case SDL_EVENT_TEXT_INPUT: {
            size_t n = strlen(g->typed);
            snprintf(g->typed + n, sizeof g->typed - n, "%s", ev.text.text);
            break;
        }
        case SDL_EVENT_KEY_DOWN:
            if (g->n_keys < (int)(sizeof g->keys / sizeof g->keys[0]))
                g->keys[g->n_keys++] = ev.key.key;
            break;
        default: break;
        }
    }
    g->mods = SDL_GetModState();
}

static void save_screenshot(Gui *g, const char *path)
{
    SDL_Surface *s = SDL_RenderReadPixels(g->r, NULL);
    if (!s || !SDL_SaveBMP(s, path))
        fprintf(stderr, "clackworks: can't save %s: %s\n", path, SDL_GetError());
    SDL_DestroySurface(s);
}

static bool open_window(Gui *g)
{
    const char *driver = SDL_GetCurrentVideoDriver();
    if (!driver || strcmp(driver, "offscreen") != 0)
        return SDL_CreateWindowAndRenderer("Clackworks", g->w, g->h, SDL_WINDOW_RESIZABLE,
                                           &g->window, &g->r);
    /* Offscreen (tests): on macOS SDL would give the window OpenGL by
     * default, which the offscreen driver can't load there; the software
     * renderer needs none. */
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Clackworks");
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, g->w);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, g->h);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_EXTERNAL_GRAPHICS_CONTEXT_BOOLEAN, true);
    g->window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!g->window)
        return false;
    g->r = SDL_CreateRenderer(g->window, NULL);
    if (!g->r) {
        SDL_DestroyWindow(g->window);
        g->window = NULL;
        return false;
    }
    return true;
}

int clack_gui_run(const ClackGuiOptions *opt)
{
    SDL_SetMainReady();
    SDL_SetAppMetadata("Clackworks", NULL, "org.clackworks.game");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        fprintf(stderr, "clackworks: can't start the GUI: %s\n", SDL_GetError());
        return 1;
    }
    Gui *g = calloc(1, sizeof *g);
    if (!g) {
        SDL_Quit();
        return 1;
    }
    g->w = opt->width > 0 ? opt->width : 1280;
    g->h = opt->height > 0 ? opt->height : 800;
    if (!open_window(g)) {
        fprintf(stderr, "clackworks: can't open a window: %s\n", SDL_GetError());
        free(g);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderDrawBlendMode(g->r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderVSync(g->r, 1);
    SDL_StartTextInput(g->window);
    g->audio = audio_open();
    g->s = clack_session_new();
    g->now_ms = SDL_GetTicks();
    if (opt->screen) {
        for (int i = 0; i < SCREEN_COUNT; i++)
            if (SDL_strncasecmp(opt->screen, screen_names[i], strlen(opt->screen)) == 0)
                g->screen = (Screen)i;
        if (strcmp(opt->screen, "board") == 0)
            g->screen = SCREEN_BOARD;
    }

    int status = 0;
    char *pref = NULL, *dir = NULL;
    if (!g->s) {
        status = 1;
    } else if (opt->project) {
        if (!open_project(g, opt->project)) {
            fprintf(stderr, "clackworks: can't open %s: %s\n", opt->project, g->status);
            status = 1;
        }
    } else {
        pref = SDL_GetPrefPath("clackworks", "clackworks");
        if (pref) {
            ClackStrBuf sb;
            clack_sb_init(&sb);
            clack_fs_join(&sb, pref, "career");
            dir = clack_sb_take(&sb);
        }
        if (!dir || !open_project(g, dir)) {
            fprintf(stderr, "clackworks: can't open the default career: %s\n", g->status);
            status = 1;
        }
    }
    Script script = {NULL, 0, 0};
    bool release_next = false;
    if (status == 0 && opt->script)
        run_script(g, opt->script, &script);
    if (g->s && g->s->project->career)
        g->last_event = g->s->project->career->event_seq;

    for (int n = 0; status == 0 && !g->quit; n++) {
        uint64_t t = SDL_GetTicks();
        g->dt = (float)(t - g->now_ms) / 1000.0f;
        if (opt->frames)
            g->dt = 1.0f / 60.0f; /* scripted runs are repeatable */
        g->now_ms = t;
        read_input(g);
        const char *shot = script_frame(g, &script, n, &release_next);
        SDL_GetWindowSize(g->window, &g->w, &g->h);
        frame(g);
        bool last = opt->frames && n + 1 >= opt->frames;
        if (shot)
            save_screenshot(g, shot);
        if (last && opt->screenshot)
            save_screenshot(g, opt->screenshot);
        SDL_RenderPresent(g->r);
        if (last)
            break;
    }
    /* Leaving saves the career, as closing a shop for the night. */
    if (status == 0 && !opt->frames && g->s->project_path)
        save_project(g);
    free(script.acts);
    board_free(g);
    clack_session_free(g->s);
    audio_close(g->audio);
    SDL_DestroyRenderer(g->r);
    SDL_DestroyWindow(g->window);
    SDL_free(pref);
    free(dir);
    free(g);
    SDL_Quit();
    return status;
}

/* What the GUI's files share. */
#ifndef CLACK_GUI_INTERNAL_H
#define CLACK_GUI_INTERNAL_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "session.h"

typedef enum { SCREEN_DESK, SCREEN_BOARD, SCREEN_GRANTS, SCREEN_MACHINES, SCREEN_COUNT } Screen;

typedef struct {
    Uint8 r, g, b, a;
} Color;

/* A multi-line text being edited. */
typedef struct {
    char text[4096];
    int cursor; /* byte offset */
    int scroll; /* first line shown */
    bool focused;
} TextArea;

/* Money and other numbers drifting up from where they were earned. */
typedef struct {
    float x, y, age;
    char text[24];
    Color color;
} Floater;

#define MAX_FLOATERS 32
#define MAX_STAFF_ANIM 64

typedef struct {
    uint32_t id;
    float x, y;
} StaffAnim;

typedef struct Audio Audio;

typedef struct Gui {
    SDL_Window *window;
    SDL_Renderer *r;
    ClackSession *s;
    Audio *audio;
    int w, h;

    /* Input for this frame. */
    float mx, my;
    bool mouse_down, mouse_pressed, mouse_released; /* left button */
    bool right_pressed, right_down;
    float wheel;
    char typed[64];  /* text typed this frame */
    SDL_Keycode keys[16];
    int n_keys;
    SDL_Keymod mods;
    bool ui_hot; /* a widget took the mouse this frame */

    Screen screen;
    uint64_t now_ms;  /* wall clock */
    float dt;         /* seconds since the last frame */
    double office_ms; /* office time owed to the career */
    bool paused;
    bool quit;

    char status[300];
    bool status_error;
    uint64_t status_until;

    uint64_t last_event; /* career events seen */
    Floater floaters[MAX_FLOATERS];

    /* Desk */
    bool page_up;       /* the top page is in front of you */
    uint32_t page_id;   /* ...which one */
    char answer[16];
    StaffAnim staff_anim[MAX_STAFF_ANIM];
    char log[6][120];

    /* Board */
    struct Board *board;
    struct Board *machine_view; /* a built machine, shown on the machines screen */

    /* Grants */
    int grant_sel;
    int hints_shown[16];
    int grant_chip;

    /* Machines */
    int sheet_sel;
    int machine_sel;
    int job_sel;
    TextArea sheet_text;
    char sheet_name[32];
    char commission_result[400];
} Gui;

/* ---- Commands (gui.c) ---- */

/* Runs a command; `args` (may be NULL) is consumed. Returns the result for
 * the caller to free, or NULL after showing the error on the status line. */
cJSON *gui_cmd(Gui *g, const char *cmd, cJSON *args);
/* The same with arguments as JSON text built from a format (numbers and
 * names only: nothing that needs escaping). */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
cJSON *gui_cmdf(Gui *g, const char *cmd, const char *fmt, ...);
/* Runs a command for its effect only. */
bool gui_do(Gui *g, const char *cmd, cJSON *args);

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
void gui_status(Gui *g, bool error, const char *fmt, ...);

bool gui_key(const Gui *g, SDL_Keycode k); /* pressed this frame */

/* ---- Drawing and widgets (ui.c) ---- */

extern const Color C_TEXT, C_DIM, C_PAPER, C_INK, C_RED, C_GREEN, C_WOOD, C_WOOD_DARK, C_PANEL,
    C_PANEL_LIGHT, C_ACCENT, C_YELLOW, C_WHITE, C_BLACK;

#define TEXT_SMALL 1.0f /* 8 px */
#define TEXT_NORMAL 2.0f
#define TEXT_LARGE 3.0f

void ui_color(Gui *g, Color c);
void ui_fill(Gui *g, float x, float y, float w, float h, Color c);
void ui_frame(Gui *g, float x, float y, float w, float h, Color c);
void ui_line(Gui *g, float x0, float y0, float x1, float y1, Color c);
void ui_thick_line(Gui *g, float x0, float y0, float x1, float y1, float width, Color c);
void ui_circle(Gui *g, float cx, float cy, float radius, Color c, bool filled);
void ui_text(Gui *g, float x, float y, float size, Color c, const char *text);
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 6, 7)))
#endif
void ui_textf(Gui *g, float x, float y, float size, Color c, const char *fmt, ...);
float ui_text_width(const char *text, float size);
/* Word-wrapped text; returns the height used. */
float ui_text_wrapped(Gui *g, float x, float y, float width, float size, Color c,
                      const char *text);
bool ui_hover(const Gui *g, float x, float y, float w, float h);
/* A button: true when clicked. */
bool ui_button(Gui *g, float x, float y, float w, float h, const char *label, bool enabled);
/* A toggle that looks pressed while `on`. */
bool ui_toggle(Gui *g, float x, float y, float w, float h, const char *label, bool on);
/* Edits `ta` with this frame's keys; draws it. */
void ui_text_area(Gui *g, TextArea *ta, float x, float y, float w, float h);
void ui_text_area_set(TextArea *ta, const char *text);

/* ---- Screens ---- */

void desk_frame(Gui *g);
void board_frame(Gui *g);
void board_free(Gui *g);
/* Shows built machine `machine` (its frozen design, chip `chip` at the top)
 * in a rectangle, still: zoom with the wheel, pan with the right button. */
void board_machine_view(Gui *g, const char *machine, const char *chip, float x, float y,
                        float w, float h);
void grants_frame(Gui *g);
void machines_frame(Gui *g);
/* Career events, as they arrive (for floaters, sounds, the log). */
void desk_event(Gui *g, const cJSON *event);

/* ---- Sound (audio.c) ---- */

Audio *audio_open(void);
void audio_close(Audio *a);
/* A relay pulling in (louder) or dropping out. */
void audio_relay(Audio *a, bool pull_in);
void audio_typewriter(Audio *a);

#endif

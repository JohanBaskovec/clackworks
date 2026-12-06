/* Drawing primitives and a few immediate-mode widgets. Text uses SDL's
 * built-in 8x8 debug font, scaled: crude, but it needs no font files. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "gui_internal.h"

const Color C_TEXT = {235, 230, 215, 255};
const Color C_DIM = {150, 145, 130, 255};
const Color C_PAPER = {246, 240, 222, 255};
const Color C_INK = {40, 44, 70, 255};
const Color C_RED = {200, 60, 50, 255};
const Color C_GREEN = {70, 160, 80, 255};
const Color C_WOOD = {121, 85, 58, 255};
const Color C_WOOD_DARK = {92, 62, 41, 255};
const Color C_PANEL = {44, 46, 52, 255};
const Color C_PANEL_LIGHT = {66, 69, 78, 255};
const Color C_ACCENT = {214, 160, 72, 255};
const Color C_YELLOW = {255, 214, 90, 255};
const Color C_WHITE = {255, 255, 255, 255};
const Color C_BLACK = {0, 0, 0, 255};

#define GLYPH 8.0f

void ui_color(Gui *g, Color c)
{
    SDL_SetRenderDrawColor(g->r, c.r, c.g, c.b, c.a);
}

void ui_fill(Gui *g, float x, float y, float w, float h, Color c)
{
    ui_color(g, c);
    SDL_FRect rc = {x, y, w, h};
    SDL_RenderFillRect(g->r, &rc);
}

void ui_frame(Gui *g, float x, float y, float w, float h, Color c)
{
    ui_color(g, c);
    SDL_FRect rc = {x, y, w, h};
    SDL_RenderRect(g->r, &rc);
}

void ui_line(Gui *g, float x0, float y0, float x1, float y1, Color c)
{
    ui_color(g, c);
    SDL_RenderLine(g->r, x0, y0, x1, y1);
}

void ui_thick_line(Gui *g, float x0, float y0, float x1, float y1, float width, Color c)
{
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f || width <= 1.0f) {
        ui_line(g, x0, y0, x1, y1, c);
        return;
    }
    float nx = -dy / len * width * 0.5f, ny = dx / len * width * 0.5f;
    SDL_FColor fc = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    SDL_Vertex v[4] = {
        {{x0 + nx, y0 + ny}, fc, {0, 0}},
        {{x1 + nx, y1 + ny}, fc, {0, 0}},
        {{x1 - nx, y1 - ny}, fc, {0, 0}},
        {{x0 - nx, y0 - ny}, fc, {0, 0}},
    };
    static const int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(g->r, NULL, v, 4, idx, 6);
}

void ui_circle(Gui *g, float cx, float cy, float radius, Color c, bool filled)
{
    enum { N = 24 };
    SDL_FColor fc = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    if (filled) {
        SDL_Vertex v[N + 1];
        int idx[N * 3];
        v[0] = (SDL_Vertex){{cx, cy}, fc, {0, 0}};
        for (int i = 0; i < N; i++) {
            float a = (float)i * 6.2831853f / (float)N;
            v[i + 1] = (SDL_Vertex){{cx + cosf(a) * radius, cy + sinf(a) * radius}, fc, {0, 0}};
            idx[i * 3] = 0;
            idx[i * 3 + 1] = i + 1;
            idx[i * 3 + 2] = (i + 1) % N + 1;
        }
        SDL_RenderGeometry(g->r, NULL, v, N + 1, idx, N * 3);
    } else {
        SDL_FPoint p[N + 1];
        for (int i = 0; i <= N; i++) {
            float a = (float)i * 6.2831853f / (float)N;
            p[i] = (SDL_FPoint){cx + cosf(a) * radius, cy + sinf(a) * radius};
        }
        ui_color(g, c);
        SDL_RenderLines(g->r, p, N + 1);
    }
}

void ui_text(Gui *g, float x, float y, float size, Color c, const char *text)
{
    ui_color(g, c);
    SDL_SetRenderScale(g->r, size, size);
    SDL_RenderDebugText(g->r, x / size, y / size, text);
    SDL_SetRenderScale(g->r, 1.0f, 1.0f);
}

void ui_textf(Gui *g, float x, float y, float size, Color c, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    ui_text(g, x, y, size, c, buf);
}

float ui_text_width(const char *text, float size)
{
    return (float)strlen(text) * GLYPH * size;
}

float ui_text_wrapped(Gui *g, float x, float y, float width, float size, Color c,
                      const char *text)
{
    int per_line = (int)(width / (GLYPH * size));
    if (per_line < 8)
        per_line = 8;
    float line_h = GLYPH * size + 4.0f;
    float yy = y;
    const char *p = text;
    char buf[256];
    while (*p) {
        /* Take as many words as fit. */
        int n = 0, last_space = -1;
        while (p[n] && p[n] != '\n' && n < per_line) {
            if (p[n] == ' ')
                last_space = n;
            n++;
        }
        int take = n;
        if (p[n] && p[n] != '\n' && last_space > 0)
            take = last_space;
        if (take > (int)sizeof buf - 1)
            take = (int)sizeof buf - 1;
        memcpy(buf, p, (size_t)take);
        buf[take] = '\0';
        ui_text(g, x, yy, size, c, buf);
        yy += line_h;
        p += take;
        while (*p == ' ')
            p++;
        if (*p == '\n')
            p++;
    }
    return yy - y;
}

bool ui_hover(const Gui *g, float x, float y, float w, float h)
{
    return g->mx >= x && g->mx < x + w && g->my >= y && g->my < y + h;
}

/* The largest label size that fits a width. */
static float fit_size(const char *label, float w)
{
    if (ui_text_width(label, TEXT_NORMAL) <= w - 8)
        return TEXT_NORMAL;
    if (ui_text_width(label, 1.5f) <= w - 8)
        return 1.5f;
    return TEXT_SMALL;
}

bool ui_button(Gui *g, float x, float y, float w, float h, const char *label, bool enabled)
{
    bool hover = enabled && ui_hover(g, x, y, w, h);
    Color bg = !enabled ? (Color){52, 52, 56, 255}
               : hover && g->mouse_down ? (Color){150, 110, 50, 255}
               : hover                  ? (Color){96, 100, 112, 255}
                                        : C_PANEL_LIGHT;
    ui_fill(g, x, y, w, h, bg);
    ui_frame(g, x, y, w, h, enabled ? (Color){120, 124, 136, 255} : (Color){70, 70, 74, 255});
    float size = fit_size(label, w);
    float tw = ui_text_width(label, size);
    ui_text(g, x + (w - tw) * 0.5f, y + (h - GLYPH * size) * 0.5f, size, enabled ? C_TEXT : C_DIM,
            label);
    if (hover)
        g->ui_hot = true;
    return hover && g->mouse_pressed;
}

bool ui_toggle(Gui *g, float x, float y, float w, float h, const char *label, bool on)
{
    bool hover = ui_hover(g, x, y, w, h);
    ui_fill(g, x, y, w, h, on ? (Color){150, 110, 50, 255} : hover ? (Color){96, 100, 112, 255}
                                                                   : C_PANEL_LIGHT);
    ui_frame(g, x, y, w, h, on ? C_ACCENT : (Color){120, 124, 136, 255});
    float size = fit_size(label, w);
    float tw = ui_text_width(label, size);
    ui_text(g, x + (w - tw) * 0.5f, y + (h - GLYPH * size) * 0.5f, size, C_TEXT, label);
    if (hover)
        g->ui_hot = true;
    return hover && g->mouse_pressed;
}

/* ------------------------------------------------------------------------ */
/* Text area                                                                 */

void ui_text_area_set(TextArea *ta, const char *text)
{
    snprintf(ta->text, sizeof ta->text, "%s", text);
    ta->cursor = (int)strlen(ta->text);
    ta->scroll = 0;
}

static int line_start(const char *t, int pos)
{
    while (pos > 0 && t[pos - 1] != '\n')
        pos--;
    return pos;
}

static int line_end(const char *t, int pos)
{
    while (t[pos] && t[pos] != '\n')
        pos++;
    return pos;
}

static void insert(TextArea *ta, const char *s)
{
    size_t len = strlen(ta->text), add = strlen(s);
    if (len + add >= sizeof ta->text)
        return;
    memmove(ta->text + ta->cursor + add, ta->text + ta->cursor, len - (size_t)ta->cursor + 1);
    memcpy(ta->text + ta->cursor, s, add);
    ta->cursor += (int)add;
}

static void edit_keys(Gui *g, TextArea *ta)
{
    char *t = ta->text;
    if (g->typed[0])
        insert(ta, g->typed);
    for (int i = 0; i < g->n_keys; i++) {
        SDL_Keycode k = g->keys[i];
        int len = (int)strlen(t);
        if (k == SDLK_BACKSPACE && ta->cursor > 0) {
            memmove(t + ta->cursor - 1, t + ta->cursor, (size_t)(len - ta->cursor + 1));
            ta->cursor--;
        } else if (k == SDLK_DELETE && ta->cursor < len) {
            memmove(t + ta->cursor, t + ta->cursor + 1, (size_t)(len - ta->cursor));
        } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
            insert(ta, "\n");
        } else if (k == SDLK_TAB) {
            insert(ta, "  ");
        } else if (k == SDLK_LEFT && ta->cursor > 0) {
            ta->cursor--;
        } else if (k == SDLK_RIGHT && ta->cursor < len) {
            ta->cursor++;
        } else if (k == SDLK_HOME) {
            ta->cursor = line_start(t, ta->cursor);
        } else if (k == SDLK_END) {
            ta->cursor = line_end(t, ta->cursor);
        } else if (k == SDLK_UP || k == SDLK_DOWN) {
            int ls = line_start(t, ta->cursor), col = ta->cursor - ls;
            int target;
            if (k == SDLK_UP) {
                if (ls == 0)
                    continue;
                target = line_start(t, ls - 1);
            } else {
                int le = line_end(t, ta->cursor);
                if (!t[le])
                    continue;
                target = le + 1;
            }
            int te = line_end(t, target);
            ta->cursor = target + col < te ? target + col : te;
        }
    }
}

void ui_text_area(Gui *g, TextArea *ta, float x, float y, float w, float h)
{
    const float size = 1.5f; /* small enough for a coding sheet's lines */
    float lh = GLYPH * size + 4.0f, cw = GLYPH * size;
    if (g->mouse_pressed) {
        ta->focused = ui_hover(g, x, y, w, h);
        if (ta->focused) {
            /* Put the cursor where the click was. */
            int want_line = ta->scroll + (int)((g->my - y - 4) / lh);
            int want_col = (int)((g->mx - x - 6) / cw + 0.5f);
            int line = 0, off = 0, len = (int)strlen(ta->text);
            while (off < len && line < want_line) {
                if (ta->text[off] == '\n')
                    line++;
                off++;
            }
            for (int col = 0; col < want_col && off < len && ta->text[off] != '\n'; col++)
                off++;
            ta->cursor = off;
        }
    }
    if (ta->focused)
        edit_keys(g, ta);
    ui_fill(g, x, y, w, h, (Color){30, 31, 36, 255});
    ui_frame(g, x, y, w, h, ta->focused ? C_ACCENT : (Color){90, 92, 100, 255});
    int rows = (int)((h - 8) / lh);
    /* Keep the cursor's line in view. */
    int cur_line = 0;
    for (int i = 0; i < ta->cursor; i++)
        cur_line += ta->text[i] == '\n';
    if (cur_line < ta->scroll)
        ta->scroll = cur_line;
    if (cur_line >= ta->scroll + rows)
        ta->scroll = cur_line - rows + 1;
    int line = 0;
    const char *p = ta->text;
    int max_cols = (int)((w - 12) / cw);
    while (true) {
        const char *e = strchr(p, '\n');
        int len = e ? (int)(e - p) : (int)strlen(p);
        if (line >= ta->scroll && line < ta->scroll + rows) {
            char buf[256];
            int n = len < max_cols ? len : max_cols;
            if (n > (int)sizeof buf - 1)
                n = (int)sizeof buf - 1;
            memcpy(buf, p, (size_t)n);
            buf[n] = '\0';
            float ty = y + 4 + (float)(line - ta->scroll) * lh;
            ui_text(g, x + 6, ty, size, C_TEXT, buf);
            int start = (int)(p - ta->text);
            if (ta->focused && ta->cursor >= start && ta->cursor <= start + len &&
                (g->now_ms / 500) % 2 == 0) {
                float cx = x + 6 + (float)(ta->cursor - start) * cw;
                ui_fill(g, cx, ty - 1, 2, GLYPH * size + 2, C_ACCENT);
            }
        }
        if (!e)
            break;
        p = e + 1;
        line++;
    }
    if (ui_hover(g, x, y, w, h))
        g->ui_hot = true;
}

/* The desk (design.md §2.5): the stack of orders, the page in front of you,
 * the office with your staff, hiring, the shop. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "gui_internal.h"

#define TOP 40.0f
#define LOG_H 120.0f

static const ClackPage *find_page(const ClackCareer *c, uint32_t id)
{
    for (uint32_t i = 0; i < c->n_stack; i++)
        if (c->stack[i].id == id)
            return &c->stack[i];
    return NULL;
}

static void add_floater(Gui *g, float x, float y, Color color, const char *text)
{
    Floater *f = NULL;
    for (int i = 0; i < MAX_FLOATERS && !f; i++)
        if (g->floaters[i].text[0] == '\0' || g->floaters[i].age > 1.6f)
            f = &g->floaters[i];
    if (!f)
        f = &g->floaters[0];
    f->x = x;
    f->y = y;
    f->age = 0;
    f->color = color;
    snprintf(f->text, sizeof f->text, "%s", text);
}

static void log_line(Gui *g, const char *text)
{
    memmove(g->log[1], g->log[0], sizeof g->log - sizeof g->log[0]);
    snprintf(g->log[0], sizeof g->log[0], "%s", text);
}

static StaffAnim *anim_for(Gui *g, uint32_t id, float x, float y)
{
    StaffAnim *free_slot = NULL;
    for (int i = 0; i < MAX_STAFF_ANIM; i++) {
        if (g->staff_anim[i].id == id)
            return &g->staff_anim[i];
        if (!g->staff_anim[i].id && !free_slot)
            free_slot = &g->staff_anim[i];
    }
    if (!free_slot)
        return &g->staff_anim[0];
    *free_slot = (StaffAnim){id, x, y};
    return free_slot;
}

void desk_event(Gui *g, const cJSON *e)
{
    const char *kind = cJSON_GetStringValue(cJSON_GetObjectItem(e, "kind"));
    const char *amount = cJSON_GetStringValue(cJSON_GetObjectItem(e, "amount_text"));
    double staff = cJSON_GetNumberValue(cJSON_GetObjectItem(e, "staff"));
    bool by_staff = staff > 0;
    char line[120];
    if (!kind)
        return;
    float fx = 640, fy = 200;
    if (by_staff) {
        /* Where that person is, if they've been drawn yet. */
        for (int i = 0; i < MAX_STAFF_ANIM; i++)
            if (g->staff_anim[i].id == (uint32_t)staff) {
                fx = g->staff_anim[i].x;
                fy = g->staff_anim[i].y - 14;
            }
    }
    if (strcmp(kind, "earned") == 0) {
        char t[24];
        snprintf(t, sizeof t, "+%s", amount ? amount : "");
        add_floater(g, fx, fy, C_GREEN, t);
        if (!by_staff)
            return;
        return; /* too frequent for the log */
    }
    if (strcmp(kind, "mistake") == 0) {
        add_floater(g, fx, fy, C_RED, "wrong!");
        snprintf(line, sizeof line, "A wrong answer went out%s. Reputation suffers.",
                 by_staff ? " from your office" : "");
    } else if (strcmp(kind, "wages") == 0) {
        snprintf(line, sizeof line, "Wages paid: %s", amount ? amount : "");
    } else if (strcmp(kind, "hired") == 0) {
        snprintf(line, sizeof line, "Hired a %s.",
                 cJSON_GetStringValue(cJSON_GetObjectItem(e, "role")));
    } else if (strcmp(kind, "fired") == 0) {
        snprintf(line, sizeof line, "A %s left.",
                 cJSON_GetStringValue(cJSON_GetObjectItem(e, "role")));
    } else if (strcmp(kind, "bought") == 0) {
        snprintf(line, sizeof line, "Bought: %s.",
                 cJSON_GetStringValue(cJSON_GetObjectItem(e, "item")));
        audio_typewriter(g->audio);
    } else if (strcmp(kind, "grant") == 0) {
        snprintf(line, sizeof line, "Grant received: %s (%s).",
                 cJSON_GetStringValue(cJSON_GetObjectItem(e, "grant")), amount ? amount : "");
    } else if (strcmp(kind, "era") == 0) {
        snprintf(line, sizeof line, "A new era begins: era %d. The drawing board is open.",
                 (int)cJSON_GetNumberValue(cJSON_GetObjectItem(e, "era")));
    } else if (strcmp(kind, "built") == 0) {
        snprintf(line, sizeof line, "Machine %s built (%s in parts).",
                 cJSON_GetStringValue(cJSON_GetObjectItem(e, "machine")), amount ? amount : "");
    } else if (strcmp(kind, "commissioned") == 0) {
        snprintf(line, sizeof line, "Machine %s commissioned: it can take paid work.",
                 cJSON_GetStringValue(cJSON_GetObjectItem(e, "machine")));
    } else if (strcmp(kind, "assigned") == 0) {
        snprintf(line, sizeof line, "An operator now runs machine %s.",
                 cJSON_GetStringValue(cJSON_GetObjectItem(e, "machine")));
    } else {
        return;
    }
    log_line(g, line);
}

/* ------------------------------------------------------------------------ */
/* The desk itself                                                           */

static void draw_paper(Gui *g, float x, float y, float w, float h)
{
    ui_fill(g, x + 3, y + 4, w, h, (Color){0, 0, 0, 70});
    ui_fill(g, x, y, w, h, C_PAPER);
    ui_frame(g, x, y, w, h, (Color){205, 196, 170, 255});
}

static void put_page_back(Gui *g)
{
    g->page_up = false;
    g->answer[0] = '\0';
}

static void pick_top(Gui *g, const ClackCareer *c)
{
    if (!c->n_stack) {
        put_page_back(g);
        return;
    }
    g->page_up = true;
    g->page_id = c->stack[c->n_stack - 1].id;
    g->answer[0] = '\0';
}

static void send_answer(Gui *g, const ClackCareer *c)
{
    if (!g->answer[0])
        return;
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "answer", g->answer);
    cJSON_AddNumberToObject(args, "page", g->page_id);
    cJSON *r = gui_cmd(g, "career.job.answer", args);
    if (!r)
        return;
    if (cJSON_IsTrue(cJSON_GetObjectItem(r, "right"))) {
        gui_status(g, false, "Right: %s.",
                   cJSON_GetStringValue(cJSON_GetObjectItem(r, "paid_text")));
    } else {
        gui_status(g, true, "Wrong: %s is %d. The customer complains.",
                   cJSON_GetStringValue(cJSON_GetObjectItem(r, "text")),
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItem(r, "correct")));
    }
    cJSON_Delete(r);
    pick_top(g, c); /* straight on to the next page */
}

static void page_in_front(Gui *g, const ClackCareer *c, float x, float y)
{
    const ClackPage *pg = find_page(c, g->page_id);
    if (!pg) {
        gui_status(g, false, "One of your computers took that page.");
        pick_top(g, c);
        return;
    }
    const ClackJobType *jt = &c->data->jobs[pg->job];
    float w = 460, h = 330;
    draw_paper(g, x, y, w, h);
    ui_textf(g, x + 16, y + 14, TEXT_SMALL * 1.5f, C_DIM, "ORDER No. %u - %s", (unsigned)pg->id,
             jt->title);
    for (float ly = y + 40; ly < y + h - 10; ly += 22)
        ui_line(g, x + 10, ly, x + w - 10, ly, (Color){214, 222, 236, 255});
    ui_line(g, x + 46, y + 30, x + 46, y + h - 6, (Color){230, 170, 170, 255});
    ui_text(g, x + 60, y + 70, 4.0f, C_INK, pg->text);
    char pay[32];
    clack_format_money(pay, sizeof pay, jt->pay);
    ui_textf(g, x + w - 140, y + 14, TEXT_SMALL * 1.5f, C_DIM, "pays $%s", pay);

    /* One box per digit, as on old forms. */
    float bx = x + 60, by = y + 140;
    int boxes = 8, n = (int)strlen(g->answer);
    for (int i = 0; i < boxes; i++) {
        float cx = bx + (float)i * 44;
        ui_frame(g, cx, by, 38, 50, (Color){150, 150, 170, 255});
        if (i < n) {
            char d[2] = {g->answer[i], 0};
            /* Before the typewriter, answers look written by hand. */
            float jitter = c->typewriter ? 0 : (float)((pg->id * 7 + (unsigned)i * 13) % 5) - 2;
            ui_text(g, cx + 7, by + 9 + jitter, 3.0f, c->typewriter ? C_BLACK : C_INK, d);
        }
    }
    ui_text_wrapped(g, x + 60, by + 62, w - 80, TEXT_SMALL * 1.5f, C_DIM,
                    c->typewriter
                        ? "Type the answer. Enter sends it, Esc puts the page back."
                        : "Write the answer (type digits). Enter sends it, Esc puts it back.");

    /* Keys. */
    for (const char *t = g->typed; *t; t++)
        if (((*t >= '0' && *t <= '9') || (*t == '-' && n == 0)) && n < boxes) {
            g->answer[n++] = *t;
            g->answer[n] = '\0';
            if (c->typewriter)
                audio_typewriter(g->audio);
        }
    if (gui_key(g, SDLK_BACKSPACE) && n > 0)
        g->answer[--n] = '\0';
    bool send = gui_key(g, SDLK_RETURN) || gui_key(g, SDLK_KP_ENTER);
    if (ui_button(g, x + 60, y + h - 60, 140, 36, "Send", n > 0))
        send = true;
    if (ui_button(g, x + 220, y + h - 60, 160, 36, "Put back", true) || gui_key(g, SDLK_ESCAPE)) {
        put_page_back(g);
        return;
    }
    if (send)
        send_answer(g, c);
}

static void desk_area(Gui *g, const ClackCareer *c, float w)
{
    float h = (float)g->h - TOP - LOG_H;
    ui_fill(g, 0, TOP, w, h, C_WOOD);
    for (float yy = TOP + 18; yy < TOP + h; yy += 37)
        ui_line(g, 0, yy, w, yy + 6, C_WOOD_DARK);

    /* The stack of orders. */
    float sx = 40, sy = TOP + 40, pw = 180, ph = 190;
    int shown = c->n_stack > 14 ? 14 : (int)c->n_stack;
    for (int i = 0; i < shown; i++)
        draw_paper(g, sx + (float)(i % 3) - 1, sy - (float)i * 3, pw, ph);
    float top_y = sy - (float)(shown ? shown - 1 : 0) * 3;
    if (!shown)
        ui_frame(g, sx, sy, pw, ph, (Color){150, 110, 80, 255});
    ui_textf(g, sx + 14, top_y + 20, TEXT_NORMAL, C_INK, "%u", (unsigned)c->n_stack);
    ui_text(g, sx + 14, top_y + 44, TEXT_SMALL * 1.5f, C_INK,
            c->n_stack == 1 ? "page waiting" : "pages waiting");
    if (shown)
        ui_text(g, sx + 14, top_y + ph - 30, TEXT_SMALL * 1.5f, C_DIM, "click to work");
    bool hover_stack = ui_hover(g, sx, top_y, pw, ph + (float)shown * 3);
    if (hover_stack && shown) {
        ui_frame(g, sx - 2, top_y - 2, pw + 4, ph + 4, C_ACCENT);
        g->ui_hot = true;
        if (g->mouse_pressed && !g->page_up)
            pick_top(g, c);
    }

    /* The outbox. */
    float ox = w - 170, oy = TOP + 50;
    ui_fill(g, ox, oy, 140, 110, (Color){70, 50, 34, 255});
    ui_frame(g, ox, oy, 140, 110, C_WOOD_DARK);
    ui_text(g, ox + 12, oy + 10, TEXT_SMALL * 1.5f, C_PAPER, "OUTBOX");
    ui_textf(g, ox + 12, oy + 40, TEXT_NORMAL, C_PAPER, "%u done", (unsigned)c->answered);
    ui_textf(g, ox + 12, oy + 66, TEXT_SMALL * 1.5f, C_DIM, "%u wrong", (unsigned)c->wrong);

    /* The typewriter, once bought. */
    if (c->typewriter) {
        float tx = w * 0.5f - 110, ty = TOP + h - 120;
        ui_fill(g, tx, ty, 220, 90, (Color){40, 40, 44, 255});
        ui_fill(g, tx + 20, ty - 18, 180, 22, (Color){30, 30, 32, 255});
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 10; k++)
                ui_circle(g, tx + 26 + (float)k * 19 + (float)r * 6, ty + 24 + (float)r * 20, 6,
                          (Color){210, 205, 190, 255}, true);
    } else {
        ui_thick_line(g, w * 0.5f - 60, TOP + h - 50, w * 0.5f + 60, TOP + h - 70, 6,
                      (Color){220, 180, 60, 255});
    }

    if (g->page_up)
        page_in_front(g, c, 250, TOP + 30);
    else if (c->n_stack && c->answered == 0)
        ui_text_wrapped(g, sx, sy + ph + 24, w - sx - 200, TEXT_NORMAL, C_PAPER,
                        "^ Customers have sent you sums. Click the stack to work on one.");
}

/* ------------------------------------------------------------------------ */
/* The office and the business                                               */

static void office(Gui *g, const ClackCareer *c, float x, float y, float w, float h)
{
    ui_fill(g, x, y, w, h, (Color){188, 176, 150, 255});
    ui_frame(g, x, y, w, h, (Color){90, 80, 64, 255});
    ui_text(g, x + 8, y + 6, TEXT_SMALL * 1.5f, (Color){80, 70, 55, 255}, "THE OFFICE");
    /* The stack of orders sits by your desk, top left. */
    float stack_x = x + 50, stack_y = y + 50;
    ui_fill(g, x + 20, y + 30, 70, 40, C_WOOD);
    ui_fill(g, stack_x - 8, stack_y - 10, 16, 20, C_PAPER);
    ui_circle(g, x + 55, y + 82, 9, C_ACCENT, true); /* you */
    float speed = c->data->walk_ms ? (float)(w * 0.6) / ((float)c->data->walk_ms / 1000.0f) : 200;
    for (uint32_t i = 0; i < c->n_staff; i++) {
        const ClackStaff *st = &c->staff[i];
        int col = (int)(i % 6), row = (int)(i / 6);
        float dx = x + 150 + (float)col * 62, dy = y + 40 + (float)row * 70;
        ui_fill(g, dx - 20, dy - 14, 40, 24, C_WOOD);
        bool at_stack = st->state == CLACK_STAFF_TO_STACK || st->state == CLACK_STAFF_WAITING;
        float tx = at_stack ? stack_x + 14 + (float)(i % 4) * 6 : dx;
        float ty = at_stack ? stack_y + 18 + (float)(i / 4) * 6 : dy + 22;
        StaffAnim *a = anim_for(g, st->id, dx, dy + 22);
        float ddx = tx - a->x, ddy = ty - a->y, dist = sqrtf(ddx * ddx + ddy * ddy);
        float step = speed * g->dt;
        if (dist <= step || dist < 0.5f) {
            a->x = tx;
            a->y = ty;
        } else {
            a->x += ddx / dist * step;
            a->y += ddy / dist * step;
        }
        bool op = st->machine != 0;
        ui_circle(g, a->x, a->y, 8, op ? C_GREEN : (Color){70, 110, 180, 255}, true);
        if (st->n_pages)
            ui_fill(g, a->x + 6, a->y - 10, 8, 10, C_PAPER);
        if (st->state == CLACK_STAFF_WORKING && (g->now_ms / 250) % 2)
            ui_line(g, dx - 6, dy - 4, dx + 6, dy + 2, C_INK); /* the pencil moving */
    }
}

static void business(Gui *g, const ClackCareer *c, float x, float y, float w)
{
    char m[32];
    /* Staff. */
    int64_t wages = 0;
    for (uint32_t i = 0; i < c->n_staff; i++)
        wages += c->data->roles[c->staff[i].role].wage;
    clack_format_money(m, sizeof m, wages);
    ui_textf(g, x, y, TEXT_NORMAL, C_TEXT, "Staff: %u   wages $%s/min", (unsigned)c->n_staff, m);
    y += 26;
    float bx = x;
    for (uint32_t i = 0; i < c->data->n_roles; i++) {
        const ClackRole *r = &c->data->roles[i];
        if (r->era > c->era)
            continue;
        char label[128];
        clack_format_money(m, sizeof m, r->hire);
        snprintf(label, sizeof label, "Hire %s $%s", r->id, m);
        float bw = ui_text_width(label, TEXT_NORMAL) + 20;
        if (bx > x && bx + bw > x + w) {
            bx = x;
            y += 36;
        }
        if (ui_button(g, bx, y, bw, 30, label, c->money >= r->hire)) {
            cJSON *args = cJSON_CreateObject();
            cJSON_AddStringToObject(args, "role", r->id);
            gui_do(g, "career.staff.hire", args);
        }
        bx += bw + 8;
    }
    y += 40;
    uint32_t shown = c->n_staff < 5 ? c->n_staff : 5;
    for (uint32_t i = 0; i < shown; i++) {
        const ClackStaff *st = &c->staff[c->n_staff - 1 - i];
        static const char *const doing[] = {"idle", "to the stack", "waiting for work",
                                            "back to desk", "working"};
        ui_textf(g, x, y + 6, TEXT_SMALL * 1.5f, C_TEXT, "#%u %-9s %-16s %u",
                 (unsigned)st->id, c->data->roles[st->role].id, doing[st->state],
                 (unsigned)st->done);
        if (ui_button(g, x + w - 80, y, 76, 24, "Let go", true)) {
            cJSON *r = gui_cmdf(g, "career.staff.fire", "{\"id\": %u}", (unsigned)st->id);
            cJSON_Delete(r);
            return;
        }
        y += 28;
    }
    if (c->n_staff > shown)
        ui_textf(g, x, y + 4, TEXT_SMALL * 1.5f, C_DIM, "...and %u more",
                 (unsigned)(c->n_staff - shown));
    y += 30;

    /* The shop. */
    ui_text(g, x, y, TEXT_NORMAL, C_TEXT, "Shop");
    y += 26;
    for (uint32_t i = 0; i < c->data->n_items; i++) {
        const ClackShopItem *it = &c->data->items[i];
        if (it->era > c->era)
            continue;
        clack_format_money(m, sizeof m, it->price);
        ui_text(g, x, y + 4, TEXT_SMALL * 1.5f, C_TEXT, it->title);
        if (c->owned[i]) {
            ui_text(g, x + w - 80, y + 4, TEXT_SMALL * 1.5f, C_GREEN, "owned");
        } else {
            char label[64];
            snprintf(label, sizeof label, "$%s", m);
            if (ui_button(g, x + w - 130, y, 126, 26, label, c->money >= it->price)) {
                cJSON *args = cJSON_CreateObject();
                cJSON_AddStringToObject(args, "item", it->id);
                gui_do(g, "career.shop.buy", args);
            }
        }
        y += 22;
        y += ui_text_wrapped(g, x + 10, y, w - 130, TEXT_SMALL, C_DIM, it->text) + 8;
    }
}

void desk_frame(Gui *g)
{
    const ClackCareer *c = g->s->project->career;
    if (!c) {
        ui_text(g, 40, 80, TEXT_NORMAL, C_TEXT, "This project is not a career.");
        return;
    }
    float desk_w = (float)g->w * 0.58f;
    if (desk_w < 700)
        desk_w = 700;
    desk_area(g, c, desk_w);
    float px = desk_w + 12, pw = (float)g->w - desk_w - 24;
    office(g, c, px, TOP + 10, pw, 200);
    business(g, c, px, TOP + 224, pw);

    /* The log. */
    float ly = (float)g->h - LOG_H;
    ui_fill(g, 0, ly, desk_w, LOG_H, (Color){34, 30, 26, 255});
    for (int i = 0; i < 6; i++)
        if (g->log[i][0])
            ui_text(g, 12, ly + 8 + (float)i * 18, TEXT_SMALL * 1.5f,
                    i == 0 ? C_TEXT : C_DIM, g->log[i]);

    /* Floaters. */
    for (int i = 0; i < MAX_FLOATERS; i++) {
        Floater *f = &g->floaters[i];
        if (!f->text[0] || f->age > 1.6f)
            continue;
        f->age += g->dt;
        Color col = f->color;
        col.a = (Uint8)(255.0f * (1.0f - f->age / 1.6f));
        ui_text(g, f->x, f->y - f->age * 40.0f, TEXT_NORMAL, col, f->text);
    }
}

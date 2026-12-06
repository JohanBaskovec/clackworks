/*
 * Career mode (design.md §2.5): the computing business.
 *
 * The career is a small deterministic model, advanced by an office clock in
 * milliseconds: the GUI advances it with the wall clock while the game runs,
 * headless clients advance it explicitly (clack_career_advance). Everything
 * random (orders, staff speed and mistakes) comes from a generator seeded
 * from the project, so the same actions at the same times give the same
 * career.
 *
 * What exists so far (M3b): orders arriving on a stack of pages, answered by
 * the player or by human computers who walk to the stack, take pages, work
 * them at their desks and earn money; wages; the shop (a
 * typewriter, era 1's parts); grants for components shown working on the
 * drawing board; machines built from the player's designs, commissioned
 * with a coding sheet and run by operators. The game data (job types, prices, grants) comes from the
 * text files under data/career.
 *
 * Money is in cents. Times are office-clock milliseconds.
 */
#ifndef CLACK_CAREER_H
#define CLACK_CAREER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "model.h"
#include "rng.h"
#include "sim.h"

#define CLACK_CAREER_MAX_OPERANDS 6
#define CLACK_CAREER_TEXT 160

/* ------------------------------------------------------------------------ */
/* Game data                                                                 */

typedef enum { CLACK_REQ_NONE, CLACK_REQ_TYPEWRITER, CLACK_REQ_MACHINE } ClackRequirement;

typedef struct {
    char id[32];
    char title[64];
    uint32_t era;
    char op;              /* + - * / */
    uint32_t operands;
    int64_t lo, hi;       /* operand range (for /: the quotient) */
    int64_t lo2, hi2;     /* for /: the divisor */
    int64_t pay;          /* cents */
    uint64_t human_ms;    /* how long a human computer takes, on average */
    uint32_t after;       /* pages answered before it appears */
    ClackRequirement requires;
} ClackJobType;

typedef enum { CLACK_GIVES_TYPEWRITER, CLACK_GIVES_ERA } ClackGiftKind;

typedef struct {
    char id[32];
    char title[64];
    char text[CLACK_CAREER_TEXT * 2];
    uint32_t era;
    int64_t price;
    ClackGiftKind gives;
    uint32_t gives_era;
} ClackShopItem;

typedef struct {
    char id[32];
    char title[64];
    char text[CLACK_CAREER_TEXT * 2];
    uint32_t era;
    int64_t hire, wage; /* cents; wage per minute */
} ClackRole;

typedef struct {
    char id[32];
    char title[64];
    char giver[64];
    uint32_t era;
    int64_t pay;
    char test[64]; /* data path of the test bench */
    char brief[600];
    char hints[3][200];
    uint32_t n_hints;
    char note[300];
} ClackGrant;

typedef struct {
    ClackPartKind kind;
    int64_t price;
} ClackPartPrice;

typedef struct {
    int64_t money;
    /* Orders: `stack` at the start; never fewer than `min_stack` waiting
     * (a new one within `refill_ms`), a new one every `arrival_ms` up to
     * `max_stack`. */
    uint32_t stack, min_stack, max_stack, take;
    uint64_t arrival_ms, refill_ms, walk_ms;
    uint32_t mistakes_milli;
    /* Commissioning: sample jobs, and what an operator's hands take. */
    uint32_t samples;
    uint64_t op_switch_ms, op_lamp_ms, op_page_ms;

    ClackJobType *jobs;
    uint32_t n_jobs;
    ClackShopItem *items;
    uint32_t n_items;
    ClackRole *roles;
    uint32_t n_roles;
    ClackGrant *grants;
    uint32_t n_grants;
    ClackPartPrice *prices;
    uint32_t n_prices;
} ClackCareerData;

typedef struct {
    char file[64];
    uint32_t line;
    char message[200];
} ClackDataError;

/* Parses the career data files (the .txt files in data/career). NULL on error. */
ClackCareerData *clack_career_data_load(ClackDataError *err);
void clack_career_data_free(ClackCareerData *d);

int32_t clack_career_find_job(const ClackCareerData *d, const char *id);
int32_t clack_career_find_item(const ClackCareerData *d, const char *id);
int32_t clack_career_find_role(const ClackCareerData *d, const char *id);
int32_t clack_career_find_grant(const ClackCareerData *d, const char *id);

/* ------------------------------------------------------------------------ */
/* State                                                                     */

typedef struct {
    uint32_t id;    /* page number, unique in the career */
    uint16_t job;   /* job type index */
    uint8_t n;
    int64_t operands[CLACK_CAREER_MAX_OPERANDS];
    int64_t answer;
    char text[CLACK_CAREER_TEXT];
} ClackPage;

/* What a member of staff is doing. */
typedef enum {
    CLACK_STAFF_IDLE,        /* at their desk, nothing to do */
    CLACK_STAFF_TO_STACK,    /* walking to the stack */
    CLACK_STAFF_WAITING,     /* at the stack, waiting for pages */
    CLACK_STAFF_TO_DESK,     /* walking back with pages */
    CLACK_STAFF_WORKING,     /* working through the pages */
} ClackStaffState;

#define CLACK_STAFF_MAX_PAGES 8

typedef struct {
    uint32_t id;
    uint16_t role;
    ClackStaffState state;
    uint64_t until; /* when the current walk or page is done */
    ClackPage pages[CLACK_STAFF_MAX_PAGES];
    uint32_t n_pages;
    uint32_t done;    /* pages finished, ever */
    uint32_t machine; /* operators: the machine they run (its id), 0 if none */
} ClackStaff;

/* A built machine: a frozen copy of a design (kept by the project, as
 * machines/NAME.machine), commissioned for one job type. */
typedef struct {
    uint32_t id;
    char name[32];
    char chip[64]; /* the top chip of the copy */
    int64_t cost;  /* what its parts cost */
    bool commissioned;
    uint16_t job;        /* when commissioned */
    char sheet[32];      /* the coding sheet it was commissioned with */
    uint64_t ms_per_job; /* measured: operator and machine together */
    uint32_t done;       /* jobs done, ever */
} ClackMachine;

typedef enum {
    CLACK_EV_PAGE_ARRIVED,
    CLACK_EV_EARNED,    /* amount, staff (0 = the player), page */
    CLACK_EV_MISTAKE,   /* a wrong answer went out: staff, page */
    CLACK_EV_WAGES,     /* amount paid (negative) */
    CLACK_EV_HIRED,     /* staff */
    CLACK_EV_FIRED,     /* staff */
    CLACK_EV_BOUGHT,    /* item index in `index`, amount */
    CLACK_EV_GRANT,     /* grant index in `index`, amount */
    CLACK_EV_ERA,       /* a new era: index */
    CLACK_EV_BUILT,     /* machine id in `index`, amount */
    CLACK_EV_COMMISSIONED, /* machine id in `index` */
    CLACK_EV_ASSIGNED,  /* staff (an operator) now runs machine `index` */
} ClackCareerEventKind;

typedef struct {
    uint64_t seq;  /* increasing, for clients that poll */
    uint64_t time;
    ClackCareerEventKind kind;
    uint32_t staff; /* staff id, 0 for the player */
    uint32_t page;
    uint32_t index;
    int64_t amount;
} ClackCareerEvent;

#define CLACK_CAREER_EVENTS 256 /* the most recent events are kept */

typedef struct ClackCareer {
    const ClackCareerData *data;
    uint32_t era;
    int64_t money;
    uint64_t clock;
    uint64_t next_arrival, next_wages;
    uint32_t answered; /* pages answered, by anyone */
    uint32_t wrong;    /* ...wrongly */
    bool typewriter;
    uint8_t *owned;      /* per shop item */
    uint8_t *grant_paid; /* per grant */
    ClackPage *stack;    /* the top of the stack is the last page */
    uint32_t n_stack, cap_stack;
    ClackStaff *staff;
    uint32_t n_staff, cap_staff;
    ClackMachine *machines;
    uint32_t n_machines, cap_machines;
    uint32_t next_page_id, next_staff_id, next_machine_id;
    ClackRng rng;
    ClackCareerEvent events[CLACK_CAREER_EVENTS];
    uint64_t event_seq; /* events[seq % N] is the next slot */
} ClackCareer;

/* A new career at its start (era 0, the opening stack of pages). `data`
 * must outlive it. NULL when out of memory. */
ClackCareer *clack_career_new(const ClackCareerData *data, uint64_t seed);
void clack_career_free(ClackCareer *c);

/* Runs the office for `ms` milliseconds: pages arrive, staff work, wages
 * are paid. */
void clack_career_advance(ClackCareer *c, uint64_t ms);

/* Why an action was refused; NULL when it succeeded. Stable codes:
 * "empty_stack", "not_enough_money", "already_owned", "not_available",
 * "not_found", "already_paid", "not_era_legal", "test_failed",
 * "test_error". */
typedef struct {
    const char *code;
    char message[600];
} ClackCareerError;

/* Answers the top page of the stack (or page `page_id` if not 0). Sets
 * *right. The answer is text: digits, an optional minus sign. */
bool clack_career_answer(ClackCareer *c, uint32_t page_id, const char *answer, bool *right,
                         ClackCareerError *err);

bool clack_career_buy(ClackCareer *c, const char *item, ClackCareerError *err);
bool clack_career_hire(ClackCareer *c, const char *role, uint32_t *staff_id,
                       ClackCareerError *err);
bool clack_career_fire(ClackCareer *c, uint32_t staff_id, ClackCareerError *err);

/* Is a job type available to customers now (era, pages answered, typewriter,
 * a commissioned machine for machine work)? */
bool clack_career_job_open(const ClackCareer *c, uint32_t job);

/*
 * Submits a chip of `design` for a grant: checks era-legality (only parts
 * of eras reached so far, in the chip and everything it contains), runs the
 * grant's test bench on it, and pays once on success. `params` may be NULL.
 * Fills `report` with the test summary (checks, failures).
 */
typedef struct {
    uint32_t checks, failed;
    char first_failure[400];
} ClackGrantReport;

bool clack_career_submit_grant(ClackCareer *c, const char *grant, const ClackDesign *design,
                               const char *chip, const ClackSimParams *params,
                               ClackGrantReport *report, ClackCareerError *err);

/* ------------------------------------------------------------------------ */
/* Machines                                                                  */

int32_t clack_career_find_machine(const ClackCareer *c, const char *name);

/* What the parts of `chip` (and every chip in it) cost; parts without a
 * price (power, wiring) are free. */
int64_t clack_career_parts_cost(const ClackCareerData *d, const ClackDesign *design,
                                const char *chip);

/* The chip text of `chip` and every chip it contains (each once, contained
 * chips first): a machine's frozen design. NULL when out of memory. */
char *clack_career_snapshot(const ClackDesign *design, const char *chip);

/*
 * Builds a machine from `chip`: checks era-legality, buys the parts and
 * returns the frozen design in *snapshot (the caller keeps it, and frees
 * it). `name` must be new. Refusals: "not_available" (era 0), "not_found",
 * "already_exists", "not_era_legal", "not_enough_money".
 */
bool clack_career_build(ClackCareer *c, const ClackDesign *design, const char *chip,
                        const char *name, char **snapshot, uint32_t *machine_id,
                        ClackCareerError *err);

/*
 * Commissions machine `name` (whose frozen design is `snapshot`) for job
 * type `job`, run as coding sheet `sheet_text` says: sample jobs go through
 * the machine on the simulator (an operator setting switches, pressing,
 * waiting, reading lamps) and the time per job is measured. Every sample
 * must come out right. On success the machine takes paid work, and an idle
 * operator starts running it. Refusals: "not_found", "not_available",
 * "bad_sheet" (with `report.line` when the text is wrong), "design_errors",
 * "commission_failed".
 */
typedef struct {
    uint32_t samples, right;
    uint64_t ms_per_job;
    uint32_t line; /* of the sheet, for "bad_sheet" */
    char first_failure[300];
} ClackCommissionReport;

bool clack_career_commission(ClackCareer *c, const char *name, const char *snapshot,
                             const char *job, const char *sheet_name, const char *sheet_text,
                             const ClackSimParams *params, ClackCommissionReport *report,
                             ClackCareerError *err);

/* Era-legality: the first part (by kind) of `chip`, or the chips it
 * contains, from an era after `era`; CLACK_PART_KIND_COUNT if none. */
ClackPartKind clack_career_illegal_part(const ClackDesign *design, const char *chip, uint32_t era);

/* Events since `seq` (exclusive), oldest first: returns how many, filling up
 * to `max`. Older events than the last CLACK_CAREER_EVENTS are gone. */
uint32_t clack_career_events_since(const ClackCareer *c, uint64_t seq, ClackCareerEvent *out,
                                   uint32_t max);

/* Saving and loading (the project's career.clack). */
char *clack_career_write(const ClackCareer *c);
ClackCareer *clack_career_read(const ClackCareerData *data, const char *text,
                               ClackDataError *err);

/* Formats cents as "12.50" (no currency sign). */
void clack_format_money(char *out, size_t size, int64_t cents);

#endif

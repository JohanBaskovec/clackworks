/*
 * The design model: what the player builds (design.md §4).
 *
 * A design is a set of chips. A chip has interface pins, parts (primitives
 * and instances of other chips), geometric wires and abstract nets. This is
 * the editable form, read from and written to .chip files (chipfile.h); to
 * simulate it, elaboration (elaborate.h) flattens it into a netlist.
 *
 * Coordinates are in nanometres (design.md §4.4). Part pin positions come
 * from each part kind's footprint, laid out in steps of the containing
 * chip's snapping pitch.
 */
#ifndef CLACK_MODEL_H
#define CLACK_MODEL_H

#include <stdbool.h>
#include <stdint.h>

#include "netlist.h"

#define CLACK_MAX_WIDTH 64 /* widest bus */
#define CLACK_NAME_MAX 64  /* names are at most 63 characters */

typedef struct {
    int64_t x, y;
} ClackPoint;

/* A chip's physical form (design.md §4.2); it sets the snapping pitch. */
typedef enum { CLACK_FORM_PANEL, CLACK_FORM_CHASSIS, CLACK_FORM_BOARD, CLACK_FORM_DIE } ClackForm;

typedef enum { CLACK_DIR_IN, CLACK_DIR_OUT, CLACK_DIR_INOUT } ClackPinDir;
typedef enum { CLACK_SIDE_LEFT, CLACK_SIDE_RIGHT, CLACK_SIDE_TOP, CLACK_SIDE_BOTTOM } ClackSide;

/* Part kinds: the primitives of design.md §4.1 implemented so far, plus chip
 * instances. */
typedef enum {
    CLACK_PART_CHIP, /* an instance of another chip */
    CLACK_PART_VDD,
    CLACK_PART_GND,
    CLACK_PART_RESISTOR,
    CLACK_PART_PULLUP,
    CLACK_PART_PULLDOWN,
    CLACK_PART_RELAY,
    CLACK_PART_LAMP,
    CLACK_PART_DIODE,
    CLACK_PART_TRIODE,
    CLACK_PART_NMOS,
    CLACK_PART_PMOS,
    CLACK_PART_SPLIT,
    CLACK_PART_PROBE,
    CLACK_PART_SWITCH, /* a toggle switch the player flips (design.md §8.1) */
    CLACK_PART_BUTTON, /* a push button: closed only while pressed */
    CLACK_PART_KIND_COUNT
} ClackPartKind;

/* A chip's interface pin. */
typedef struct {
    char *name;
    ClackPinDir dir;
    uint32_t width;
    ClackSide side; /* where it sits on the edge of instances */
    bool placed;    /* has a position inside the chip */
    ClackPoint at;
    uint32_t line; /* source line (0 if not from a file) */
} ClackPinDef;

typedef struct {
    ClackPartKind kind;
    char *chip; /* CLACK_PART_CHIP: the chip's name */
    char *name;
    bool placed; /* parts may be unplaced: connected by abstract nets only */
    ClackPoint at;
    uint8_t rot; /* quarter turns clockwise, 0-3 */
    bool mirror; /* flipped left-right before rotating */
    /* Parameters; which ones apply depends on the kind. */
    uint32_t w;      /* MOS width (default 1) */
    ClackOhms r;     /* RESISTOR, PULLUP, PULLDOWN */
    uint32_t poles;  /* RELAY, SWITCH, BUTTON (default 1) */
    uint32_t width;  /* SPLIT: the bus width */
    uint32_t *split; /* SPLIT: widths of the pieces, low bits first */
    uint32_t n_split;
    uint32_t tier; /* chip instances: requested tier, 0 = automatic */
    uint32_t line;
} ClackPart;

typedef struct {
    uint32_t width;
    ClackPoint *pts;
    uint32_t n_pts;
    uint32_t line;
} ClackWire;

/* A net endpoint: a part's pin ("p1.G"), or the chip's own pin ("A"). */
typedef struct {
    char *part; /* NULL for the chip's own pin */
    char *pin;
} ClackEndpoint;

typedef struct {
    char *name;
    ClackEndpoint *eps;
    uint32_t n_eps;
    bool has_length; /* explicit length override */
    int64_t length;
    uint32_t line;
} ClackNet;

typedef struct ClackChip {
    char *name;
    ClackForm form;
    bool integrated;
    ClackPinDef *pins;
    uint32_t n_pins, cap_pins;
    ClackPart *parts;
    uint32_t n_parts, cap_parts;
    ClackWire *wires;
    uint32_t n_wires, cap_wires;
    ClackNet *nets;
    uint32_t n_nets, cap_nets;
} ClackChip;

typedef struct ClackDesign {
    ClackChip **chips;
    uint32_t n_chips, cap_chips;
} ClackDesign;

/* ------------------------------------------------------------------------ */
/* Part kinds                                                                */

/* Name as written in files ("RELAY"), and the era it arrives in. */
const char *clack_part_kind_name(ClackPartKind kind);
uint32_t clack_part_kind_era(ClackPartKind kind);
/* CLACK_PART_KIND_COUNT if unknown. "chip:..." is handled by the caller. */
ClackPartKind clack_part_kind_from_name(const char *name);

/* Snapping pitch of a form, in nanometres. Placeholders until the era data
 * files exist: 5 mm for relay panels and tube chassis, 2.54 mm for boards,
 * 1 um on a die. */
int64_t clack_form_pitch(ClackForm form);
const char *clack_form_name(ClackForm form);

/* ------------------------------------------------------------------------ */
/* Part pins                                                                 */

typedef struct {
    char name[CLACK_NAME_MAX];
    uint32_t width;
    ClackPinDir dir;   /* for diagnostics: an IN pin left unconnected floats */
    ClackPoint offset; /* in grid steps, before rotation */
} ClackPartPin;

/*
 * The pins of a part. For a chip instance, `def` is the chip it instantiates
 * (NULL if unknown: the part then has no pins). Returns the number of pins;
 * fills pins[0..max) when pins isn't NULL.
 */
uint32_t clack_part_pins(const ClackPart *part, const ClackChip *def, ClackPartPin *pins,
                         uint32_t max);

/* Where a part pin is, in nanometres, for a part in a chip with this pitch. */
ClackPoint clack_part_pin_position(const ClackPart *part, ClackPoint offset, int64_t pitch);

/* The footprint's size in grid steps (before rotation). */
ClackPoint clack_part_size(const ClackPart *part, const ClackChip *def);

/* ------------------------------------------------------------------------ */
/* Chips                                                                     */

ClackChip *clack_chip_new(const char *name);
void clack_chip_free(ClackChip *chip);
ClackChip *clack_chip_clone(const ClackChip *chip);

/* Each returns a pointer to the new zeroed item (valid until the next add of
 * the same kind), or NULL when out of memory. Strings are copied by the
 * caller into the item with clack_strdup. */
ClackPinDef *clack_chip_add_pin(ClackChip *chip);
ClackPart *clack_chip_add_part(ClackChip *chip);
ClackWire *clack_chip_add_wire(ClackChip *chip);
ClackNet *clack_chip_add_net(ClackChip *chip);

const ClackPinDef *clack_chip_find_pin(const ClackChip *chip, const char *name);
const ClackPart *clack_chip_find_part(const ClackChip *chip, const char *name);

/* Puts parts and nets in canonical order (by name), so files and listings
 * don't depend on editing history. Pin order is kept: it is meaningful. */
void clack_chip_sort(ClackChip *chip);

/* ------------------------------------------------------------------------ */
/* Designs                                                                   */

ClackDesign *clack_design_new(void);
void clack_design_free(ClackDesign *d);

ClackChip *clack_design_find(const ClackDesign *d, const char *name);
/* Adds a chip, replacing (and freeing) any chip with the same name. Takes
 * ownership. Returns false when out of memory (the chip is then freed). */
bool clack_design_put(ClackDesign *d, ClackChip *chip);
bool clack_design_remove(ClackDesign *d, const char *name);
/* Renames a chip and every instance of it. False if the new name is taken,
 * the old one doesn't exist, or out of memory. */
bool clack_design_rename(ClackDesign *d, const char *from, const char *to);

/* malloc'd copy; NULL when out of memory. */
char *clack_strdup(const char *s);

/* A valid name: a letter or '_', then letters, digits and '_', at most
 * CLACK_NAME_MAX - 1 characters. */
bool clack_is_name(const char *s);

#endif

/*
 * Netlist internals, shared by netlist.c and the simulator. Not part of the
 * public API.
 */
#ifndef CLACK_NETLIST_INTERNAL_H
#define CLACK_NETLIST_INTERNAL_H

#include "netlist.h"

/*
 * Element kinds. Every basic part becomes one or more elements:
 * a relay is one LOAD (its coil) plus a CONTACT_NO and a CONTACT_NC per pole.
 */
typedef enum {
    EL_NMOS,       /* ctrl = gate node, param = width */
    EL_PMOS,       /* ctrl = gate node, param = width */
    EL_RESISTOR,   /* param = resistance */
    EL_DIODE,      /* a = anode, b = cathode */
    EL_TRIODE,     /* a = plate, b = cathode, ctrl = grid node */
    EL_CONTACT_NO, /* ctrl = relay index; closed while the armature is pulled in */
    EL_CONTACT_NC, /* ctrl = relay index; closed while the armature is at rest */
    EL_LOAD,       /* ctrl = load index */
    EL_SWITCH_NO,  /* ctrl = switch index; closed while the switch is on (or pressed) */
    EL_SWITCH_NC,  /* ctrl = switch index; closed while it is off */
} ElemKind;

typedef struct {
    uint8_t kind;
    ClackNode a, b;
    uint32_t ctrl;
    uint64_t param;
} Element;

typedef enum {
    LOAD_COIL, /* a relay coil; owner = relay index */
    LOAD_LAMP, /* owner = lamp index */
} LoadKind;

typedef struct {
    uint8_t kind;
    uint32_t element;
    uint32_t owner;
} Load;

typedef struct {
    uint32_t coil_load;
    uint32_t poles;
} Relay;

struct ClackNetlist {
    uint32_t node_count, node_cap;
    char **node_names;  /* NULL entries for unnamed nodes */
    uint8_t *is_input;
    uint64_t *length_nm;

    Element *elems;
    uint32_t elem_count, elem_cap;

    Load *loads;
    uint32_t load_count, load_cap;

    Relay *relays;
    uint32_t relay_count, relay_cap;

    uint32_t *lamp_load; /* lamp index -> load index */
    uint32_t lamp_count, lamp_cap;

    uint32_t *switch_poles; /* per switch */
    uint32_t switch_count, switch_cap;

    char error[256];
    bool failed;
};

/* True for element kinds that only conduct from a to b. */
static inline bool clack_elem_is_oneway(uint8_t kind)
{
    return kind == EL_DIODE || kind == EL_TRIODE;
}

#endif

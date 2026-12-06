/*
 * Coding sheets (design.md §2.5): how staff run a machine on a job.
 *
 * A sheet is a short text the player writes, in a small formal language
 * that operators (that is, the game) follow mechanically. It describes a
 * format, never a program: which switches hold each input, how to start the
 * machine, which lamps show the answer.
 *
 *   sheet ADD4
 *     input  a   : switches S0..S3, binary, lsb first
 *     input  b   : switches S4..S7, binary, lsb first
 *     start      : press GO, wait 1s
 *     output sum : lamps L0..L4, binary, lsb first
 *   end
 *
 * - Inputs are set from the job's operands, in order; there is one output,
 *   the answer.
 * - Devices are the top chip's parts, by instance name: a list separated by
 *   spaces, or a range `S0..S3` (a common prefix and numbers, either way
 *   round). With `lsb first` the first device holds the least significant
 *   bit; `msb first` is the other way. Lamps lit read as 1.
 * - `start` is a list of steps: `press NAME` (a push button, held for 200 ms
 *   or `press NAME for 500ms`) and `wait TIME`. Without it, the answer is
 *   read once the switches are set.
 * - `#` starts a comment.
 */
#ifndef CLACK_SHEET_H
#define CLACK_SHEET_H

#include <stdbool.h>
#include <stdint.h>

#include "chipfile.h"

#define CLACK_SHEET_NAME 32
#define CLACK_SHEET_MAX_DEVICES 32 /* bits in one field */
#define CLACK_SHEET_MAX_INPUTS 6
#define CLACK_SHEET_MAX_STEPS 16

typedef struct {
    char name[CLACK_SHEET_NAME];
    char devices[CLACK_SHEET_MAX_DEVICES][CLACK_SHEET_NAME];
    uint32_t n_devices;
    bool msb_first;
    uint32_t line;
} ClackSheetField;

typedef enum { CLACK_STEP_PRESS, CLACK_STEP_WAIT } ClackSheetStepKind;

typedef struct {
    ClackSheetStepKind kind;
    char device[CLACK_SHEET_NAME]; /* for press */
    uint64_t ps;                   /* how long */
    uint32_t line;
} ClackSheetStep;

typedef struct {
    char name[CLACK_SHEET_NAME];
    ClackSheetField inputs[CLACK_SHEET_MAX_INPUTS];
    uint32_t n_inputs;
    ClackSheetField output;
    ClackSheetStep steps[CLACK_SHEET_MAX_STEPS];
    uint32_t n_steps;
} ClackSheet;

/* Parses a sheet; on failure fills err (line, message). */
bool clack_sheet_parse(const char *text, ClackSheet *sheet, ClackParseError *err);

#endif

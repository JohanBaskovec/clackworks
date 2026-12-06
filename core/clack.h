/*
 * libclack — the core of Clackworks.
 *
 * The core owns the design model, the simulator, devices and the era rules.
 * It is pure C17 and must never depend on SDL or on the command layer, so it
 * can run headless, in tests, and in several independent simulations at once.
 * For that reason it has no global mutable state: everything lives in context
 * structs passed in by the caller.
 */
#ifndef CLACK_H
#define CLACK_H

/* Version of the game, as "MAJOR.MINOR.PATCH". */
const char *clack_version(void);

#endif

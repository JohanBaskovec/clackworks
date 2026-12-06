/*
 * The SDL3 GUI (design.md §13). A client of the command layer like any
 * other: every action goes through the same commands as the headless
 * protocol, so no feature exists only here. It reads the session's model
 * directly only to draw it.
 */
#ifndef CLACK_GUI_H
#define CLACK_GUI_H

typedef struct {
    const char *project;    /* folder to open (created if missing); NULL: the default career */
    const char *script;     /* debug: protocol lines to run before the first frame */
    const char *screenshot; /* debug: save the last frame as a BMP */
    const char *screen;     /* debug: start on this screen (desk, board, grants, machines) */
    int frames;             /* debug: quit after this many frames (0: run until closed) */
    int width, height;
} ClackGuiOptions;

/* Runs the GUI until the window is closed; returns the exit status. */
int clack_gui_run(const ClackGuiOptions *opt);

#endif

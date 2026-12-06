/*
 * clackworks — the single game binary.
 *
 *   clackworks [PROJECT]           the GUI (on the default career, or PROJECT)
 *   clackworks --headless          JSON Lines protocol on stdin/stdout
 *   clackworks --version | --help
 *
 * Debug options for the GUI (not in --help): --frames N, --screenshot FILE,
 * --run FILE (protocol lines run before the first frame), --screen NAME,
 * --size WxH.
 *
 * Later: --mcp (MCP server on stdio), --listen <port>.
 *
 * In headless mode stdout carries only protocol lines; anything meant for a
 * person goes to stderr.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "clack.h"
#include "protocol_jsonl.h"
#include "session.h"

#ifdef CLACK_HAVE_GUI
#include "gui.h"
#endif

static void print_usage(FILE *f)
{
    fputs("usage: clackworks [PROJECT] [--headless] [--version] [--help]\n"
          "\n"
          "  PROJECT      a project folder to open in the game (created if missing)\n"
          "  --headless   speak the JSON Lines protocol on stdin/stdout\n"
          "  --version    print the version and exit\n"
          "  --help       print this help and exit\n",
          f);
}

static int run_headless(void)
{
#ifdef _WIN32
    /* Protocol lines end in "\n" on every platform: stop the C runtime from
     * turning them into "\r\n" (and from treating ^Z in input as end of file). */
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    ClackSession *session = clack_session_new();
    if (!session) {
        fputs("clackworks: out of memory\n", stderr);
        return 1;
    }
    int rc = clack_jsonl_serve(session, stdin, stdout);
    clack_session_free(session);
    if (rc != 0)
        fputs("clackworks: stopped: could not write a response (or out of memory)\n", stderr);
    return rc;
}

int main(int argc, char **argv)
{
    int headless = 0;
    const char *project = NULL, *script = NULL, *screenshot = NULL, *screen = NULL;
    int frames = 0, width = 1280, height = 800;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *next = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(a, "--headless") == 0) {
            headless = 1;
        } else if (strcmp(a, "--version") == 0) {
            printf("clackworks %s\n", clack_version());
            return 0;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            print_usage(stdout);
            return 0;
        } else if (next && strcmp(a, "--frames") == 0) {
            frames = atoi(next);
            i++;
        } else if (next && strcmp(a, "--screenshot") == 0) {
            screenshot = next;
            i++;
        } else if (next && strcmp(a, "--run") == 0) {
            script = next;
            i++;
        } else if (next && strcmp(a, "--screen") == 0) {
            screen = next;
            i++;
        } else if (next && strcmp(a, "--size") == 0) {
            if (sscanf(next, "%dx%d", &width, &height) != 2 || width < 320 || height < 240) {
                fprintf(stderr, "clackworks: bad size '%s' (want WxH)\n", next);
                return 2;
            }
            i++;
        } else if (a[0] == '-') {
            fprintf(stderr, "clackworks: unknown option '%s'\n", a);
            print_usage(stderr);
            return 2;
        } else if (!project) {
            project = a;
        } else {
            fprintf(stderr, "clackworks: one project at a time ('%s')\n", a);
            return 2;
        }
    }

    if (headless)
        return run_headless();

#ifdef CLACK_HAVE_GUI
    ClackGuiOptions opt = {project, script, screenshot, screen, frames, width, height};
    return clack_gui_run(&opt);
#else
    (void)project;
    (void)script;
    (void)screenshot;
    (void)screen;
    (void)frames;
    (void)width;
    (void)height;
    fputs("clackworks: this build has no GUI; use --headless\n", stderr);
    return 2;
#endif
}

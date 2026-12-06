/*
 * clackworks — the single game binary.
 *
 *   clackworks                     the GUI (not built yet; arrives with M3b)
 *   clackworks --headless          JSON Lines protocol on stdin/stdout
 *   clackworks --version | --help
 *
 * Later: --mcp (MCP server on stdio), --listen <port>, a project argument.
 *
 * In headless mode stdout carries only protocol lines; anything meant for a
 * person goes to stderr.
 */
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "clack.h"
#include "protocol_jsonl.h"
#include "session.h"

static void print_usage(FILE *f)
{
    fputs("usage: clackworks [--headless] [--version] [--help]\n"
          "\n"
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

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--headless") == 0) {
            headless = 1;
        } else if (strcmp(a, "--version") == 0) {
            printf("clackworks %s\n", clack_version());
            return 0;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            print_usage(stdout);
            return 0;
        } else if (a[0] == '-') {
            fprintf(stderr, "clackworks: unknown option '%s'\n", a);
            print_usage(stderr);
            return 2;
        } else {
            fprintf(stderr, "clackworks: opening a project ('%s') is not supported yet\n", a);
            return 2;
        }
    }

    if (headless)
        return run_headless();

    fputs("clackworks: the GUI is not built yet; use --headless\n", stderr);
    return 2;
}

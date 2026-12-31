#include "pi/env/pi_env.h"
#include "pi/base/pi_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
#ifdef _WIN32
    /* The daemon protocol is binary framed and line based: disable CRLF translation. */
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    if (argc > 1 && strcmp(argv[1], "paths") == 0) {
        char *home = pi_home_dir();
        char *data = pi_asprintf("%s/.local/share/pi", home);
        char *state = pi_asprintf("%s/.local/state/pi", home);
        char *tools = pi_asprintf("%s/.local/share/pi/tools", home);
        printf("data=%s\nstate=%s\ntools=%s\n", data, state, tools);
        free(home);
        free(data);
        free(state);
        free(tools);
        return 0;
    }
    return pi_env_daemon_main(argc, argv);
}

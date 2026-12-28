/* Build driver for tools/gcrecomp, using the single root nobuild.h. */
#define NOBUILD_IMPLEMENTATION
#include "../../nobuild.h"

int main(int argc, char **argv)
{
    REBUILD_URSELF(argv[0], __FILE__);
    GO_REBUILD_URSELF(argc, argv);

    const char *cc = getenv("CC") && getenv("CC")[0] ? getenv("CC") : "cc";
    CMD(cc, "-std=c23", "-O2", "-Wall", "-Wextra", "-Werror", "-I../..", "-o", "gcrecomp", "gcrecomp.c");
    if (argc > 1 && strcmp(argv[1], "test") == 0) CMD("./gcrecomp", "--selftest");
    else if (argc > 1) {
        Cstr_Array args = cstr_array_make("./gcrecomp", NULL);
        for (int i = 1; i < argc; i++) args = cstr_array_append(args, argv[i]);
        cmd_run_sync((Cmd){.line = args});
    }
    return 0;
}

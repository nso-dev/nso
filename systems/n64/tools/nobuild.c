/* Build driver for systems/n64/tools, using the single root nobuild.h. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#define REBUILD_URSELF(binary_path, source_path) \
    CMD(getenv("CC") && getenv("CC")[0] ? getenv("CC") : "cc", "-std=c23", "-O2", \
        "-Wall", "-Wextra", "-Werror", "-o", binary_path, source_path)
#define NOBUILD_IMPLEMENTATION
#include "../../../nobuild.h"

int main(int argc, char **argv)
{
    GO_REBUILD_URSELF(argc, argv);
    const char *cc = getenv("CC") && getenv("CC")[0] ? getenv("CC") : "cc";
    CMD(cc, "-std=c23", "-O2", "-Wall", "-Wextra", "-Werror", "-o", "n64scan", "n64scan.c");
    return 0;
}


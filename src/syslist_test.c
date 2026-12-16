/* syslist_test.c - Wiki title list (syslist.h): parse, USA/Japan filter, slugs.
 */
#include <stdio.h>
#include <string.h>
#define SYSLIST_IMPLEMENTATION
#include "syslist.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    SysListGame games[SYSLIST_MAX];
    int idx[SYSLIST_MAX];
    int n;
    char slug[64];

    {
        const char *tiny = "# comment\n"
                           "UJ\tSuper Mario World\tSuper Mario World: Super Mario Bros. 4\n"
                           "U\tFrogger\n"
                           "J\tFire Emblem: Thracia 776\n";
        n = SysList_Parse(tiny, games, SYSLIST_MAX);
        CHECK(n == 3);
        CHECK(games[0].usa && games[0].jp);
        CHECK(strcmp(games[0].title, "Super Mario World") == 0);
        CHECK(strcmp(games[0].alias, "Super Mario World: Super Mario Bros. 4") == 0);
        CHECK(games[0].boxartUsa[0] == '\0' && games[0].boxartJp[0] == '\0');
        CHECK(games[1].usa && !games[1].jp);
        {
            SysListGame one[1];
            const char *mapped =
                "UJ\tSuper Mario World\t\tSuper Mario World (USA).png\t"
                "Super Mario World - Super Mario Bros. 4 (Japan).png\n";
            int n1 = SysList_Parse(mapped, one, 1);
            CHECK(n1 == 1);
            CHECK(strcmp(SysList_Boxart(&one[0], SYSLIST_USA), "Super Mario World (USA).png") == 0);
            CHECK(strcmp(SysList_Boxart(&one[0], SYSLIST_JP),
                         "Super Mario World - Super Mario Bros. 4 (Japan).png") == 0);
            CHECK(strcmp(SysList_Boxart(&one[0], SYSLIST_ALL), "Super Mario World (USA).png") == 0);
        }
        CHECK(games[2].jp && !games[2].usa);
        CHECK(SysList_Filter(games, n, SYSLIST_ALL, idx, SYSLIST_MAX) == 3);
        CHECK(SysList_Filter(games, n, SYSLIST_USA, idx, SYSLIST_MAX) == 2);
        CHECK(idx[0] == 0 && idx[1] == 1);
        CHECK(SysList_Filter(games, n, SYSLIST_JP, idx, SYSLIST_MAX) == 2);
        CHECK(idx[0] == 0 && idx[1] == 2);
        CHECK(SysList_Parse("X\tBad\n", games, SYSLIST_MAX) == -1);
        SysList_Slug("Super Mario World", slug, sizeof(slug));
        CHECK(strcmp(slug, "super-mario-world") == 0);
        SysList_Slug("F-ZERO", slug, sizeof(slug));
        CHECK(strcmp(slug, "f-zero") == 0);
    }

    if (fails) {
        fprintf(stderr, "%d failed\n", fails);
        return 1;
    }
    printf("syslist_test: ok\n");
    return 0;
}

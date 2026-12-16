/* gamesel_test.c - ROM name -> catalog title matching. */
#include <stdio.h>
#include <string.h>
#define GAMESEL_IMPLEMENTATION
#include "gamesel.h"


static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int Match(const char *rom, const char *const *titles, int n)
{
    int out = -2;
    Gs_MatchAll(&rom, 1, titles, n, &out);
    return out;
}

int main(void)
{
    char b[256];

    Gs_RomBase("Super Mario Bros (U).nes", b, sizeof(b));
    CHECK(strcmp(b, "Super Mario Bros (U)") == 0);
    Gs_RomBase("Mega Man 3 (U) [!].nes", b, sizeof(b));
    CHECK(strcmp(b, "Mega Man 3 (U) [!]") == 0);
    Gs_RomBase("Gun.Smoke", b, sizeof(b));
    CHECK(strcmp(b, "Gun") == 0 || strcmp(b, "Gun.Smoke") == 0);
    Gs_Norm("Castlevania II: Simon's Quest", b, sizeof(b));
    CHECK(strcmp(b, "castlevania 2 simon s quest") == 0);
    Gs_Norm("Legend of Kage, The (U)", b, sizeof(b));
    CHECK(strcmp(b, "legend of kage") == 0);
    Gs_Norm("Mega Man X", b, sizeof(b));
    CHECK(strcmp(b, "mega man x") == 0);

    {
        static const char *const t[] = { "Mega Man", "Mega Man 2", "Galaga: Demons of Death",
            "Garry Kitchen's Battletank", "Battletoads & Double Dragon", "Battletoads",
            "Ms. Pac-Man (Namco)", "Ms. Pac-Man (USA) (Tengen) (Unl)", "DuckTales 2",
            "The Legend of Kage", "Super Mario Bros", "A Bug's Life" };
        int n = (int)(sizeof(t) / sizeof(t[0]));
        CHECK(Match("Mega Man 2 (U)", t, n) == 1);
        CHECK(Match("Mega Man (U)", t, n) == 0);
        CHECK(Match("Galaga (U)", t, n) == 2);
        CHECK(Match("Battle Tank (U)", t, n) == 3);
        CHECK(Match("Battletoads Double Dragon (U)", t, n) == 4);
        CHECK(Match("Battletoads (U)", t, n) == 5);
        CHECK(Match("Duck Tales 2 (U)", t, n) == 8);
        CHECK(Match("Legend of Kage, The (U)", t, n) == 9);
        CHECK(Match("Super Mario Bros (U)", t, n) == 10);
        CHECK(Match("A Bug_s Life (U) [!]", t, n) == 11);
        CHECK(Match("Contra (U)", t, n) == -1);
        {   /* two ROMs, two titles: the second takes the one left */
            const char *roms[2] = { "Ms Pac-Man (Namco) (U)", "Ms Pac-Man (U)" };
            int out[2];
            Gs_MatchAll(roms, 2, t, n, out);
            CHECK(out[0] == 6 && out[1] == 7);
        }
    }

    if (fails) return 1;
    printf("gamesel_test: ok\n");
    return 0;
}

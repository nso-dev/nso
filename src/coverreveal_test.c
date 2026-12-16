/* coverreveal_test.c - newly-installed-still-placeholder, flip once, persist. */
#define COVERREVEAL_IMPLEMENTATION
#include "coverreveal.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    /* A cover that already existed (no unrevealed record) is shown as itself. */
    CHECK(!CoverReveal_Has(NULL, "Battletoads\tart/battletoads.png"));
    CHECK(!CoverReveal_Has("", "Battletoads\tart/battletoads.png"));
    CHECK(!CoverReveal_Has("Other\tx.png\n", "Battletoads\tart/battletoads.png"));

    {   /* A newly installed game: stay NEW even though the cover exists. */
        char afterInstall[256];
        const char *key = "Battletoads\tart/battletoads.png";
        CHECK(CoverReveal_Write("", key, 1, afterInstall, sizeof(afterInstall)) == 0);
        CHECK(strcmp(afterInstall, "Battletoads\tart/battletoads.png\n") == 0);
        CHECK(CoverReveal_Has(afterInstall, key));
        /* Restart: the saved list still asks for the placeholder until A. */
        CHECK(CoverReveal_Has("Battletoads\tart/battletoads.png\n", key));
        {   /* Flip finished: revealed once, do not show NEW again. */
            char afterFlip[256];
            CHECK(CoverReveal_Write(afterInstall, key, 0, afterFlip, sizeof(afterFlip)) == 0);
            CHECK(afterFlip[0] == '\0');
            CHECK(!CoverReveal_Has(afterFlip, key));
            CHECK(!CoverReveal_Has("", key));
        }
    }

    {   /* A later new install of a (again) NEW placeholder can be armed once more. */
        char out[256];
        const char *key = "Game\tc.png";
        CHECK(CoverReveal_Write("", key, 1, out, sizeof(out)) == 0);
        CHECK(CoverReveal_Write(out, key, 0, out, sizeof(out)) == 0);
        CHECK(!CoverReveal_Has(out, key));
        CHECK(CoverReveal_Write(out, key, 1, out, sizeof(out)) == 0);
        CHECK(CoverReveal_Has(out, key));
    }

    {   /* Other unrevealed games are kept; overflow fails cleanly. */
        char out[64];
        CHECK(CoverReveal_Write("Keep\ta.png\n", "New\tb.png", 1, out, sizeof(out)) == 0);
        CHECK(CoverReveal_Has(out, "Keep\ta.png"));
        CHECK(CoverReveal_Has(out, "New\tb.png"));
        CHECK(CoverReveal_Write("Keep\ta.png\n", "New\tb.png", 1, out, 8) == -1);
        CHECK(out[0] == '\0');
    }

    if (fails) {
        fprintf(stderr, "coverreveal_test: %d failed\n", fails);
        return 1;
    }
    printf("coverreveal_test: ok\n");
    return 0;
}

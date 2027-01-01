/* order_test.c - grid navigation, Y Move reorder, saved-order parsing. */
#define ORDER_IMPLEMENTATION
#include "order.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* Reference grid navigation; selection stops at the list boundaries. */
static int OldNav(int idx, int count, int cols, OrderNav d)
{
    int row = idx / cols, col = idx % cols, rows = (count + cols - 1) / cols;
    if (d == ORDER_NAV_RIGHT) {
        if (col < cols - 1 && idx + 1 < count) return idx + 1;
        int t = (row + 1) * cols;
        return t < count ? t : idx;
    }
    if (d == ORDER_NAV_LEFT) return col > 0 ? idx - 1 : idx;
    int target = d == ORDER_NAV_DOWN ? row + 1 : row - 1;
    if (target < 0 || target >= rows) return idx;
    int t = target * cols + col;
    return t >= count ? count - 1 : t;
}

int main(void)
{
    for (int count = 1; count <= 23; count++)
        for (int cols = 1; cols <= 7; cols++)
            for (int i = 0; i < count; i++)
                for (int d = 0; d < 4; d++)
                    CHECK(Order_GridNav(i, count, cols, (OrderNav)d) == OldNav(i, count, cols, (OrderNav)d));
    CHECK(Order_GridNav(0, 0, 5, ORDER_NAV_RIGHT) == 0);
    CHECK(Order_GridNav(3, 5, 0, ORDER_NAV_RIGHT) == 3);
    CHECK(Order_GridNav(4, 5, 5, ORDER_NAV_RIGHT) == 4);  /* one row: stops at end */
    CHECK(Order_GridNav(7, 8, 5, ORDER_NAV_UP) == 2);
    CHECK(Order_GridNav(3, 8, 5, ORDER_NAV_DOWN) == 7);   /* clamped to last */
    CHECK(Order_GridNav(0, 8, 5, ORDER_NAV_UP) == 0);
    CHECK(Order_GridNav(7, 8, 5, ORDER_NAV_DOWN) == 7);

    int a[5] = { 0, 1, 2, 3, 4 };
    Order_Move(a, sizeof(int), 5, 1, 3);
    CHECK(a[0] == 0 && a[1] == 2 && a[2] == 3 && a[3] == 1 && a[4] == 4);
    Order_Move(a, sizeof(int), 5, 3, 0);
    CHECK(a[0] == 1 && a[1] == 0 && a[2] == 2 && a[3] == 3 && a[4] == 4);
    Order_Move(a, sizeof(int), 5, 4, 9);  /* out of range: untouched */
    Order_Move(a, sizeof(int), 5, -1, 2);
    CHECK(a[0] == 1 && a[4] == 4);

    const char *t[4] = { "Super Mario Bros", "The Wing of Madoola", "Fire 'n Ice", "Zelda" };
    int p[4];
    Order_Perm(NULL, t, 4, p);
    CHECK(p[0] == 0 && p[1] == 1 && p[2] == 2 && p[3] == 3);
    Order_Perm("Fire 'n Ice\r\nGone\nSuper Mario Bros\nFire 'n Ice\n", t, 4, p);
    CHECK(p[0] == 2 && p[1] == 0 && p[2] == 1 && p[3] == 3);
    Order_Perm("Zelda", t, 4, p);  /* no trailing newline */
    CHECK(p[0] == 3 && p[1] == 0 && p[2] == 1 && p[3] == 2);
    Order_Perm("Super Mario\n", t, 4, p);  /* prefix is not a match */
    CHECK(p[0] == 0 && p[3] == 3);

    char buf[128];
    const char *u[3] = { t[2], t[0], t[1] };
    CHECK(Order_Format(buf, sizeof(buf), u, 3) == 0);
    CHECK(strcmp(buf, "Fire 'n Ice\nSuper Mario Bros\nThe Wing of Madoola\n") == 0);
    Order_Perm(buf, t, 3, p);
    CHECK(p[0] == 2 && p[1] == 0 && p[2] == 1);
    CHECK(Order_Format(buf, 8, u, 3) == -1 && buf[0] == '\0');
    {
        const char *d[4] = { "A", "B", "A", "C" };   /* a repeated title is written once */
        CHECK(Order_Format(buf, sizeof(buf), d, 4) == 0 && strcmp(buf, "A\nB\nC\n") == 0);
    }

    /* Move mode: B puts the lifted game back at its entry index, which restores
     * the order exactly; A keeps the new order, and that is what gets saved. */
    {
        const char *g[6] = { "A", "B", "C", "D", "E", "F" };
        const char *w[6];
        memcpy(w, g, sizeof(w));
        int from = 1, cur = from;
        int path[4] = { 2, 3, 4, 0 };
        for (int k = 0; k < 4; k++) { Order_Move(w, sizeof(w[0]), 6, cur, path[k]); cur = path[k]; }
        CHECK(strcmp(w[0], "B") == 0 && strcmp(w[1], "A") == 0);
        Order_Move(w, sizeof(w[0]), 6, cur, from);   /* cancel */
        for (int k = 0; k < 6; k++) CHECK(w[k] == g[k]);

        cur = from;
        Order_Move(w, sizeof(w[0]), 6, cur, 3); cur = 3;   /* confirm at 3 */
        char sv[64];
        CHECK(Order_Format(sv, sizeof(sv), w, 6) == 0);
        CHECK(strcmp(sv, "A\nC\nD\nB\nE\nF\n") == 0);
        int q[6];
        Order_Perm(sv, g, 6, q);   /* reload of the saved file gives the new order */
        CHECK(q[0] == 0 && q[1] == 2 && q[2] == 3 && q[3] == 1 && q[4] == 4 && q[5] == 5);
    }

    {
        static char names[300][8];
        const char *big[300];
        int bp[300];
        for (int i = 0; i < 300; i++) { snprintf(names[i], sizeof(names[i]), "g%d", i); big[i] = names[i]; }
        Order_Perm("g299\ng0\n", big, 300, bp);   /* lists longer than 256 */
        CHECK(bp[0] == 299 && bp[1] == 0 && bp[2] == 1 && bp[298] == 297 && bp[299] == 298);
    }
    if (fails) return 1;
    puts("order_test: ok");
    return 0;
}

/* coverreveal.h - a cover scraped for a NEW placeholder stays hidden behind
 * that placeholder until A plays the flip, once. The unrevealed set is
 * saved (one key per line) so a restart still shows NEW until A. Games
 * with no record show their cover, so existing art is unchanged. Pure C,
 * unit-tested in coverreveal_test.c. */
#ifndef NSO_COVERREVEAL_H
#define NSO_COVERREVEAL_H

#include <stddef.h>

/* True when `key` is listed as unrevealed (draw NEW even if a cover exists). */
int CoverReveal_Has(const char *text, const char *key);
/* After a scrape of a NEW placeholder: `want` 1 adds the key (stay NEW).
 * After the flip: `want` 0 removes it (do not flip again). Other lines
 * are kept. Returns 0, or -1 if the result did not fit. */
int CoverReveal_Write(const char *text, const char *key, int want,
                      char *out, size_t n);

#endif /* NSO_COVERREVEAL_H */

#ifdef COVERREVEAL_IMPLEMENTATION
#ifndef COVERREVEAL_IMPLEMENTATION_ONCE
#define COVERREVEAL_IMPLEMENTATION_ONCE

#include <stdio.h>
#include <string.h>
#include "order.h"

static int CoverReveal_KeyEq(const char *p, size_t len, const char *key)
{
    return key && strlen(key) == len && (len == 0 || strncmp(p, key, len) == 0);
}

int CoverReveal_Has(const char *text, const char *key)
{
    const char *p;
    if (!text || !key || !key[0]) return 0;
    for (p = text; p && *p; ) {
        const char *next;
        size_t len = Order_LineLen(p, &next);
        if (CoverReveal_KeyEq(p, len, key)) return 1;
        p = next;
    }
    return 0;
}

int CoverReveal_Write(const char *text, const char *key, int want,
                      char *out, size_t n)
{
    size_t used = 0;
    int written = 0;
    const char *p = text ? text : "";
    if (!out || n == 0) return -1;
    out[0] = '\0';
    if (!key || !key[0]) return 0;
    while (p && *p) {
        const char *next;
        size_t len = Order_LineLen(p, &next);
        if (CoverReveal_KeyEq(p, len, key)) {
            if (want && !written) {
                int w = snprintf(out + used, n - used, "%s\n", key);
                if (w < 0 || (size_t)w >= n - used) { out[0] = '\0'; return -1; }
                used += (size_t)w;
                written = 1;
            }
        } else if (len) {
            int w = snprintf(out + used, n - used, "%.*s\n", (int)len, p);
            if (w < 0 || (size_t)w >= n - used) { out[0] = '\0'; return -1; }
            used += (size_t)w;
        }
        p = next;
    }
    if (want && !written) {
        int w = snprintf(out + used, n - used, "%s\n", key);
        if (w < 0 || (size_t)w >= n - used) { out[0] = '\0'; return -1; }
    }
    return 0;
}

#endif /* COVERREVEAL_IMPLEMENTATION_ONCE */
#endif /* COVERREVEAL_IMPLEMENTATION */

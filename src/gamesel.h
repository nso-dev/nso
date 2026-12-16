/* gamesel.h - title matching: ROM names matched to catalog titles (used by the catalog pick and
 * the version list). Pure logic (no raylib), unit-tested in gamesel_test.c. ROMs are only read. */
#ifndef NSO_GAMESEL_H
#define NSO_GAMESEL_H

#include <stdbool.h>
#include <stddef.h>

/* "Name (U) [!].nes" -> "Name (U) [!]" (extension dropped). */
void Gs_RomBase(const char *file, char *dst, size_t n);
/* Lowercase words: tags in () [] dropped, punctuation -> space, "_" = "'",
 * "the" / "and" / "&" dropped, roman ii..ix -> digits. */
void Gs_Norm(const char *s, char *dst, size_t n);
/* How well a ROM base name fits a catalog title: 0 = no match, higher is
 * better (same name > one name starts the other > same letters inside > same
 * first three words). */
int Gs_MatchScore(const char *romBase, const char *title);
/* The same for two names already made by Gs_Norm. */
int Gs_MatchScoreNorm(const char *a, const char *b);
/* Catalog index for each ROM (out[r], -1 = none). Best score wins; on a tie a
 * title no earlier ROM took is preferred, then the one sharing more tag words
 * ("Namco", "Tengen"). */
void Gs_MatchAll(const char *const *romBases, int romCount,
                 const char *const *titles, int titleCount, int *out);

#endif /* NSO_GAMESEL_H */

#ifdef GAMESEL_IMPLEMENTATION
#ifndef GAMESEL_IMPLEMENTATION_ONCE
#define GAMESEL_IMPLEMENTATION_ONCE

#include <ctype.h>
#include <string.h>

void Gs_RomBase(const char *file, char *dst, size_t n)
{
    const char *dot;
    size_t len;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!file) return;
    dot = strrchr(file, '.');
    len = (dot && dot != file && strlen(dot) <= 5 && !strchr(dot, ' ')) ? (size_t)(dot - file) : strlen(file);
    if (len >= n) len = n - 1;
    memcpy(dst, file, len);
    dst[len] = '\0';
}

/* Words of s into dst, keeping (keepTags) or dropping text in () []. */
static void Gs_Words(const char *s, char *dst, size_t n, bool keepTags)
{
    /* No single letters: "Mega Man X" stays X. */
    static const char *const roman[] = { "ii", "iii", "iv", "vi", "vii", "viii", "ix" };
    static const char *const digit[] = { "2", "3", "4", "6", "7", "8", "9" };
    char word[128];
    size_t u = 0, w = 0;
    int depth = 0;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!s) return;
    for (const char *p = s;; p++) {
        unsigned char c = (unsigned char)*p;
        bool alnum = c && isalnum(c) && (depth == 0 || keepTags);
        if (c == '(' || c == '[') depth++;
        else if ((c == ')' || c == ']') && depth > 0) depth--;
        if (alnum) {
            if (w + 1 < sizeof(word)) word[w++] = (char)tolower(c);
            continue;
        }
        if (w > 0) {
            const char *out = word;
            word[w] = '\0';
            for (size_t k = 0; k < sizeof(roman) / sizeof(roman[0]); k++)
                if (strcmp(word, roman[k]) == 0) out = digit[k];
            if (strcmp(out, "the") != 0 && strcmp(out, "and") != 0) {
                size_t len = strlen(out);
                if (u + len + 2 < n) {
                    if (u > 0) dst[u++] = ' ';
                    memcpy(dst + u, out, len);
                    u += len;
                    dst[u] = '\0';
                }
            }
            w = 0;
        }
        if (!c) break;
    }
}

void Gs_Norm(const char *s, char *dst, size_t n)
{
    Gs_Words(s, dst, n, false);
}

static void Gs_Squash(const char *norm, char *dst, size_t n)
{
    size_t u = 0;
    for (const char *p = norm; *p && u + 1 < n; p++) if (*p != ' ') dst[u++] = *p;
    dst[u] = '\0';
}

/* Leading words a and b share. */
static int Gs_CommonWords(const char *a, const char *b, bool *aAll, bool *bAll)
{
    int words = 0;
    while (*a && *b) {
        size_t la = strcspn(a, " "), lb = strcspn(b, " ");
        if (la != lb || strncmp(a, b, la) != 0) break;
        words++;
        a += la;
        b += lb;
        while (*a == ' ') a++;
        while (*b == ' ') b++;
    }
    *aAll = (*a == '\0');
    *bAll = (*b == '\0');
    return words;
}

int Gs_MatchScore(const char *romBase, const char *title)
{
    char a[256], b[256];
    Gs_Norm(romBase, a, sizeof(a));
    Gs_Norm(title, b, sizeof(b));
    return Gs_MatchScoreNorm(a, b);
}

int Gs_MatchScoreNorm(const char *a, const char *b)
{
    char sa[256], sb[256];
    bool aAll, bAll;
    int common;
    if (!a[0] || !b[0]) return 0;
    Gs_Squash(a, sa, sizeof(sa));
    Gs_Squash(b, sb, sizeof(sb));
    if (strcmp(sa, sb) == 0) return 1000;
    common = Gs_CommonWords(a, b, &aAll, &bAll);
    if (common > 0 && (aAll || bAll)) return 500 + common;
    if ((strlen(sa) >= 5 && strstr(sb, sa)) || (strlen(sb) >= 5 && strstr(sa, sb))) return 300;
    if (common >= 3) return 100 + common;
    return 0;
}

/* Tag words of the ROM name also in the title ("namco", "tengen", ...). */
static int Gs_TagScore(const char *romBase, const char *title)
{
    char a[256], b[256];
    int score = 0;
    Gs_Words(romBase, a, sizeof(a), true);
    Gs_Words(title, b, sizeof(b), true);
    for (char *w = b; *w;) {
        size_t len = strcspn(w, " ");
        for (const char *p = a; *p;) {
            size_t lp = strcspn(p, " ");
            if (lp == len && strncmp(p, w, len) == 0) { score++; break; }
            p += lp;
            while (*p == ' ') p++;
        }
        w += len;
        while (*w == ' ') w++;
    }
    return score;
}

void Gs_MatchAll(const char *const *romBases, int romCount,
                 const char *const *titles, int titleCount, int *out)
{
    enum { GS_TAKEN_MAX = 1024 };
    bool taken[GS_TAKEN_MAX] = { false };
    for (int r = 0; r < romCount; r++) {
        int best = -1, bestScore = 0, bestTag = -1;
        bool bestFree = false;
        for (int t = 0; t < titleCount; t++) {
            int s = Gs_MatchScore(romBases[r], titles[t]);
            bool free;
            int tag;
            if (s <= 0 || s < bestScore) continue;
            free = !(t < GS_TAKEN_MAX && taken[t]);
            tag = Gs_TagScore(romBases[r], titles[t]);
            if (s == bestScore && (bestFree && !free)) continue;
            if (s == bestScore && bestFree == free && tag <= bestTag) continue;
            best = t;
            bestScore = s;
            bestFree = free;
            bestTag = tag;
        }
        out[r] = best;
        if (best >= 0 && best < GS_TAKEN_MAX) taken[best] = true;
    }
}

#endif /* GAMESEL_IMPLEMENTATION_ONCE */
#endif /* GAMESEL_IMPLEMENTATION */

/* update.h - self-update helpers: version compare and GitHub release JSON
 * parsing. Pure functions (no I/O), unit-tested in update_test.c. */
#ifndef NSO_UPDATE_H
#define NSO_UPDATE_H

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define UPDATE_ASSET_SUFFIX "linux-x86_64"
#define UPDATE_URL_PREFIX "https://github.com/nso-dev/nso/"
#define UPDATE_API_LATEST "https://api.github.com/repos/nso-dev/nso/releases/latest"

/* "v0.2.1" / "0.2" -> {0,2,1}; missing parts are 0. 0 if no digit leads. */
static inline int Update_VersionParse(const char *s, int v[3])
{
    int i;
    v[0] = v[1] = v[2] = 0;
    if (!s) return 0;
    if (*s == 'v' || *s == 'V') s++;
    if (*s < '0' || *s > '9') return 0;
    for (i = 0; i < 3; i++) {
        long n = 0;
        if (*s < '0' || *s > '9') break;
        while (*s >= '0' && *s <= '9') {
            n = n * 10 + (*s - '0');
            if (n > 100000) n = 100000;
            s++;
        }
        v[i] = (int)n;
        if (*s != '.') break;
        s++;
    }
    return 1;
}

/* 1 when tag is a strictly newer version than cur (both must parse). */
static inline int Update_VersionNewer(const char *tag, const char *cur)
{
    int a[3], b[3], i;
    if (!Update_VersionParse(tag, a) || !Update_VersionParse(cur, b)) return 0;
    for (i = 0; i < 3; i++) {
        if (a[i] != b[i]) return a[i] > b[i];
    }
    return 0;
}

static inline const char *Update_JsonString(const char *p, const char *end, char *dst, size_t n)
{
    size_t u = 0;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ':')) p++;
    if (p >= end || *p != '"') return NULL;
    p++;
    while (p < end && *p != '"') {
        if (*p == '\\' || u + 1 >= n) return NULL;
        dst[u++] = *p++;
    }
    if (p >= end) return NULL;
    dst[u] = '\0';
    return p + 1;
}

static inline int Update_SafeText(const char *s, int url)
{
    if (!s || !s[0]) return 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
            || c == '.' || c == '-' || c == '_') continue;
        if (url && (c == ':' || c == '/' || c == '%' || c == '+' || c == '~')) continue;
        return 0;
    }
    return 1;
}

/* Reads tag_name and the plain Linux x86_64 binary asset (browser_download_url and,
 * when GitHub reports it, the sha256 digest as bare hex; digest is "" if none).
 * Asset URLs must live under github.com/nso-dev/nso unless allowAnyUrl (tests). */
static inline int Update_ParseRelease(const char *json, char *tag, size_t tn,
                                      char *url, size_t un, char *digest, size_t dn,
                                      int allowAnyUrl)
{
    static const char kUrl[] = "\"browser_download_url\"";
    const char *end, *p, *segStart;
    size_t sl = strlen(UPDATE_ASSET_SUFFIX);
    if (!json || !tag || !url || !digest || tn == 0 || un == 0 || dn == 0) return 0;
    tag[0] = url[0] = digest[0] = '\0';
    end = json + strlen(json);
    p = strstr(json, "\"tag_name\"");
    if (!p || !Update_JsonString(p + 10, end, tag, tn) || !Update_SafeText(tag, 0)) return 0;
    segStart = json;
    for (p = json; (p = strstr(p, kUrl)) != NULL; ) {
        char u[1024];
        const char *after;
        size_t ul;
        after = Update_JsonString(p + sizeof(kUrl) - 1, end, u, sizeof(u));
        ul = strlen(u);
        if (after && ul > sl && strcmp(u + ul - sl, UPDATE_ASSET_SUFFIX) == 0
            && Update_SafeText(u, 1)
            && (allowAnyUrl || strncmp(u, UPDATE_URL_PREFIX, strlen(UPDATE_URL_PREFIX)) == 0)
            && ul < un) {
            const char *d = NULL, *q;
            for (q = segStart; (q = strstr(q, "\"digest\"")) != NULL && q < p; q += 8) d = q;
            memcpy(url, u, ul + 1);
            if (d) {
                char dv[128];
                if (Update_JsonString(d + 8, end, dv, sizeof(dv))
                    && strncmp(dv, "sha256:", 7) == 0 && strlen(dv + 7) == 64
                    && Update_SafeText(dv + 7, 0))
                    memcpy(digest, dv + 7, 65);
            }
            return 1;
        }
        segStart = after ? after : p + 1;
        p = after ? after : p + 1;
    }
    return 0;
}


/* ---- release info for the Updates screen ---- */

#define UPDATE_NOTES_MAX 8192

typedef struct {
    char tag[64], name[128], url[1024], digest[80];
    long long size;               /* the package's bytes, 0 when GitHub gave none */
    char body[UPDATE_NOTES_MAX];  /* the release notes (markdown), unescaped */
    int restart;                  /* 1: the package replaces the running nso, so NSO restarts */
} UpdateInfo;

static inline int Update_Hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static inline size_t Update_Utf8(unsigned cp, char out[4])
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F)); return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static inline unsigned Update_U4(const char *p, const char *end)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        int h = p + i < end ? Update_Hex(p[i]) : -1;
        if (h < 0) return 0xFFFFFFFFu;
        v = v * 16u + (unsigned)h;
    }
    return v;
}

/* A JSON string value after a key (escapes decoded, \uXXXX and surrogate pairs to UTF-8). Text that
 * does not fit is cut at a whole character. Returns the position after the closing quote, NULL if
 * there is no string. */
static inline const char *Update_JsonText(const char *p, const char *end, char *dst, size_t n)
{
    size_t u = 0;
    if (!dst || n == 0) return NULL;
    dst[0] = '\0';
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ':')) p++;
    if (p >= end || *p != '"') return NULL;
    p++;
    while (p < end && *p != '"') {
        char tmp[4];
        size_t k = 1;
        if (*p == '\\' && p + 1 < end) {
            char e = p[1];
            p += 2;
            switch (e) {
                case 'n': tmp[0] = '\n'; break;
                case 't': tmp[0] = ' '; break;
                case 'r': tmp[0] = '\r'; break;
                case 'b': case 'f': tmp[0] = ' '; break;
                case 'u': {
                    unsigned cp = Update_U4(p, end);
                    if (cp == 0xFFFFFFFFu) return NULL;
                    p += 4;
                    if (cp >= 0xD800 && cp <= 0xDBFF && p + 6 <= end && p[0] == '\\' && p[1] == 'u') {
                        unsigned lo = Update_U4(p + 2, end);
                        if (lo >= 0xDC00 && lo <= 0xDFFF) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6; }
                    }
                    if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
                    if (cp == 0) cp = ' ';
                    k = Update_Utf8(cp, tmp);
                    break;
                }
                default: tmp[0] = e; break;   /* \" \\ \/ */
            }
        } else {
            tmp[0] = *p++;
        }
        if (u + k < n) { memcpy(dst + u, tmp, k); u += k; }
    }
    if (p >= end) return NULL;
    dst[u] = '\0';
    return p + 1;
}

/* Update_ParseRelease plus the release's name, notes, the package size and whether it restarts NSO. */
/* ---- text the menu font can draw ----
 * The UI font (main.c, LoadCodepoints) only has these characters; anything else is drawn as '?'.
 * Update_FontSafe rewrites release-note text so every character is one of them. */
#define UPDATE_FONT_CHARS \
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789" \
    " .,!?()[]{}@'#-:/_+%&\"~*$=;<>|" \
    "\xc3\xa1\xc3\xa0\xc3\xa2\xc3\xa3\xc3\xa9\xc3\xaa\xc3\xad\xc3\xb3\xc3\xb4\xc3\xb5\xc3\xba\xc3\xa7" \
    "\xc3\x81\xc3\x82\xc3\x83\xc3\x89\xc3\x8a\xc3\x8d\xc3\x93\xc3\x94\xc3\x95\xc3\x9a\xc3\x87\xc3\xab\xc3\x8b" \
    "\xc4\x81\xc4\x93\xc4\xab\xc5\x8d\xc5\xab\xc3\xbf\xc3\xa4\xc3\xb6\xc3\xbc\xc4\x80\xc4\x92\xc4\xaa\xc5\x8c\xc5\xaa\xc3\x84\xc3\x96\xc3\x9c" \
    "\xc3\x97\xc2\xbd\xc2\xb2\xc2\xb3\xe2\x98\x86\xe2\x80\xbc\xe2\x80\x94\xe2\x80\x93\xe2\x80\xb2\xe2\x80\xb9\xe2\x80\xba"

static inline int Update_FontHas(const char *ch, size_t len)
{
    const char *set = UPDATE_FONT_CHARS;
    for (size_t i = 0; set[i]; ) {
        unsigned char c = (unsigned char)set[i];
        size_t l = (c & 0x80) == 0 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
        if (l == len && memcmp(set + i, ch, len) == 0) return 1;
        i += l;
    }
    return 0;
}

static inline unsigned Update_Utf8Decode(const char *s, size_t len, size_t *l)
{
    unsigned char c = (unsigned char)s[0];
    *l = 1;
    if (c < 0x80) return c;
    if ((c & 0xE0) == 0xC0 && len >= 2) { *l = 2; return ((c & 0x1Fu) << 6) | ((unsigned char)s[1] & 0x3Fu); }
    if ((c & 0xF0) == 0xE0 && len >= 3) { *l = 3; return ((c & 0x0Fu) << 12) | (((unsigned char)s[1] & 0x3Fu) << 6) | ((unsigned char)s[2] & 0x3Fu); }
    if ((c & 0xF8) == 0xF0 && len >= 4) { *l = 4; return ((c & 0x07u) << 18) | (((unsigned char)s[1] & 0x3Fu) << 12) | (((unsigned char)s[2] & 0x3Fu) << 6) | ((unsigned char)s[3] & 0x3Fu); }
    return 0xFFFD;
}

/* Common symbols the font lacks, as plain text it has; NULL = drop the character. */
static inline const char *Update_FontFallback(unsigned cp)
{
    switch (cp) {
        case 0x2010: case 0x2011: case 0x2012: case 0x2015: case 0x2212: return "-";   /* hyphens, minus */
        case 0x2018: case 0x2019: case 0x201A: return "'";
        case 0x201C: case 0x201D: case 0x201E: case 0x2033: return "\"";
        case 0x2026: return "...";
        case 0x2192: case 0x21D2: case 0x2794: case 0x27A1: return "->";
        case 0x2190: case 0x21D0: return "<-";
        case 0x2194: return "<->";
        case 0x2022: case 0x2023: case 0x25E6: case 0x2043: case 0x00B7: case 0x2219: return "-";
        case 0x00A0: case 0x2002: case 0x2003: case 0x2009: case 0x202F: return " ";
        case 0x200B: case 0x200C: case 0x200D: case 0xFE0F: case 0xFEFF: return "";
        case 0x00F7: case 0x2044: case 0x2215: return "/";
        case 0x2264: return "<=";
        case 0x2265: return ">=";
        case 0x2260: return "!=";
        case 0x2122: return "(TM)";
        case 0x2713: case 0x2714: return "+";
        case 0x00B9: return "1";
        case 0x00AB: return "\xe2\x80\xb9";   /* ‹ › are loaded */
        case 0x00BB: return "\xe2\x80\xba";
        default: return NULL;
    }
}

/* Rewrites s in place: characters the font lacks become plain equivalents or are dropped, so nothing
 * is drawn as '?'. Spaces left doubled by a dropped character are collapsed. */
static inline void Update_FontSafe(char *s)
{
    size_t len = strlen(s), i = 0, u = 0, w = 0;
    while (i < len) {
        size_t l;
        unsigned cp = Update_Utf8Decode(s + i, len - i, &l);
        if (l > len - i) l = len - i;
        if (Update_FontHas(s + i, l)) {
            for (size_t k = 0; k < l; k++) s[u++] = s[i + k];
        } else {
            const char *rep = Update_FontFallback(cp);
            if (!rep && cp >= 0x20 && cp < 0x7F) { s[u++] = (char)cp; rep = ""; }   /* printable ASCII: keep */
            if (rep) for (const char *r = rep; *r; r++) s[u++] = *r;
        }
        i += l;
    }
    s[u] = '\0';
    for (size_t r = 0; s[r]; r++) {
        if (s[r] == ' ' && w > 0 && s[w - 1] == ' ') continue;
        s[w++] = s[r];
    }
    while (w > 0 && s[w - 1] == ' ') w--;
    s[w] = '\0';
    if (s[0] == ' ') memmove(s, s + 1, strlen(s));
}

static inline int Update_ParseInfo(const char *json, UpdateInfo *u, int allowAnyUrl)
{
    const char *end, *tagAt, *p, *at;
    if (!u) return 0;
    memset(u, 0, sizeof(*u));
    if (!Update_ParseRelease(json, u->tag, sizeof(u->tag), u->url, sizeof(u->url),
                             u->digest, sizeof(u->digest), allowAnyUrl)) return 0;
    end = json + strlen(json);
    tagAt = strstr(json, "\"tag_name\"");
    p = tagAt ? strstr(tagAt, "\"name\"") : NULL;   /* the release's own name follows its tag */
    if (p) Update_JsonText(p + 6, end, u->name, sizeof(u->name));
    if (!u->name[0]) snprintf(u->name, sizeof(u->name), "NSO %s", u->tag);
    else Update_FontSafe(u->name);
    p = strstr(json, "\"body\"");
    if (p) Update_JsonText(p + 6, end, u->body, sizeof(u->body));
    at = strstr(json, u->url);
    if (at) {   /* the last "size" before the package's URL is the package's (GitHub lists size first) */
        const char *q, *last = NULL;
        for (q = json; (q = strstr(q, "\"size\"")) != NULL && q < at; q += 6) last = q;
        if (last) {
            long long v = 0;
            for (q = last + 6; q < at && (*q == ' ' || *q == ':' || *q == '\n'); q++) {}
            while (q < at && *q >= '0' && *q <= '9') { v = v * 10 + (*q - '0'); q++; if (v > (1LL << 40)) break; }
            u->size = v;
        }
    }
    /* The package is NSO itself (nso): the running binary is replaced, so a
     * restart is always needed to finish. */
    u->restart = 1;
    return 1;
}

/* Inline markdown to plain text: **b**, __b__, *i*, `c`, [text](url) -> text, ![img](url) dropped,
 * <tags> dropped, runs of spaces collapsed. *boldEnd gets the length of a leading bold run (0 none). */
static inline void Update_PlainText(const char *s, size_t len, char *out, size_t n, size_t *boldEnd)
{
    size_t u = 0, i = 0;
    int bold = 0, leading = 1;
    if (boldEnd) *boldEnd = 0;
    if (n == 0) return;
    while (i < len) {
        char c = s[i];
        if ((c == '*' || c == '_') && i + 1 < len && s[i + 1] == c) {
            if (bold && leading && boldEnd && u > 0) { *boldEnd = u; leading = 0; }
            if (!bold && u > 0) leading = 0;
            bold = !bold;
            i += 2;
            continue;
        }
        if (c == '`' || c == '*') { i++; continue; }
        if (c == '_' && (i == 0 || s[i - 1] == ' ' || i + 1 >= len || s[i + 1] == ' ')) { i++; continue; }
        if (c == '!' && i + 1 < len && s[i + 1] == '[') {   /* image: drop it */
            const char *close = memchr(s + i, ')', len - i);
            i = close ? (size_t)(close - s) + 1 : len;
            continue;
        }
        if (c == '[') {
            const char *rb = memchr(s + i, ']', len - i);
            if (rb && (size_t)(rb - s) + 1 < len && rb[1] == '(') {
                const char *rp = memchr(rb, ')', len - (size_t)(rb - s));
                size_t tl = (size_t)(rb - s) - i - 1;
                for (size_t k = 0; k < tl && u + 1 < n; k++) out[u++] = s[i + 1 + k];
                i = rp ? (size_t)(rp - s) + 1 : len;
                continue;
            }
        }
        if (c == '<') {
            const char *gt = memchr(s + i, '>', len - i);
            if (gt && gt - (s + i) < 80 && i + 1 < len && (s[i + 1] == '/' || s[i + 1] == '!' || (s[i + 1] >= 'a' && s[i + 1] <= 'z'))) {
                i = (size_t)(gt - s) + 1;
                continue;
            }
        }
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        if (c == ' ' && (u == 0 || out[u - 1] == ' ')) { i++; continue; }
        if (u + 1 < n) out[u++] = c;
        i++;
    }
    while (u > 0 && out[u - 1] == ' ') u--;
    out[u] = '\0';
    if (boldEnd && *boldEnd > u) *boldEnd = u;
}

/* One summary line of a change: a leading bold title when it says enough ("**Fix: X.** details" ->
 * "Fix: X."), else the first sentence; at most maxLen bytes, cut at a word with "...". */
static inline void Update_Shorten(char *s, size_t boldEnd, size_t maxLen)
{
    size_t len = strlen(s), cut = len;
    if (boldEnd > 0) {
        char last = s[boldEnd - 1];
        if (boldEnd >= 12 || last == '.' || last == '!' || last == '?' || last == ':') cut = boldEnd;
    }
    if (cut == len) {
        for (size_t i = 10; i + 1 < len; i++)
            if ((s[i] == '.' || s[i] == '!' || s[i] == '?') && s[i + 1] == ' ') { cut = i + 1; break; }
    }
    if (cut < len) s[cut] = '\0';
    len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == ':')) s[--len] = '\0';
    if (len > maxLen && maxLen > 8) {
        size_t c = maxLen - 3;
        while (c > 0 && s[c] != ' ') c--;
        if (c < maxLen / 2) { c = maxLen - 3; while (c > 0 && ((unsigned char)s[c] & 0xC0) == 0x80) c--; }
        while (c > 0 && (s[c - 1] == ' ' || s[c - 1] == ',' || s[c - 1] == ';')) c--;
        memcpy(s + c, "...", 4);
    }
}

/* The release notes as a short list: one line per change ('\n' between them). The top-level bullets
 * when the notes have any, else the paragraphs; headings, code blocks, HTML comments and "Full
 * Changelog" links are left out. Returns the number of lines written; *more gets how many changes
 * did not fit in maxItems. */
static inline int Update_Summary(const char *body, char *out, size_t n, int maxItems, int *more)
{
    enum { ITEM = 1024 };
    char item[ITEM], plain[ITEM];
    size_t il = 0, used = 0;
    int written = 0, total = 0, bullets = 0, pass, inCode = 0, kind = 0;   /* kind: 0 none, 1 bullet, 2 paragraph */
    const char *p;
    if (more) *more = 0;
    if (!out || n == 0) return 0;
    out[0] = '\0';
    if (!body) return 0;
    for (p = body; *p; ) {   /* bullets? (top level, outside code) */
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len >= 3 && !strncmp(p, "```", 3)) inCode = !inCode;
        else if (!inCode && len >= 2 && (p[0] == '-' || p[0] == '*' || p[0] == '+') && p[1] == ' ') bullets++;
        p += len + (e ? 1 : 0);
    }
    for (pass = 0; pass < 1; pass++) {
        inCode = 0;
        for (p = body; ; ) {
            const char *e = strchr(p, '\n');
            size_t len = e ? (size_t)(e - p) : strlen(p), ind = 0;
            const char *line = p;
            int flush = 0, start = 0, isBullet = 0, done = !*p;
            while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) len--;
            while (ind < len && line[ind] == ' ') ind++;
            if (!done) {
                if (len - ind >= 3 && !strncmp(line + ind, "```", 3)) { inCode = !inCode; flush = 1; }
                else if (inCode) { }
                else if (ind == len) flush = 1;
                else if (line[ind] == '#' || !strncmp(line + ind, "<!--", 4) || !strncmp(line + ind, "---", 3)) flush = 1;
                else {
                    size_t k = ind;
                    if (k + 1 < len && (line[k] == '-' || line[k] == '*' || line[k] == '+') && line[k + 1] == ' ') { isBullet = 1; k += 2; }
                    else { size_t d = k; while (d < len && line[d] >= '0' && line[d] <= '9') d++;
                           if (d > k && d + 1 < len && (line[d] == '.' || line[d] == ')') && line[d + 1] == ' ') { isBullet = 1; k = d + 2; } }
                    if (isBullet && ind >= 2) { flush = 0; isBullet = -1; }   /* nested: dropped */
                    else if (isBullet) { flush = 1; start = 1; ind = k; }
                    else if (kind == 0 && !bullets) { start = 2; }
                    else if (kind == 0) { }
                }
            }
            if (flush || done || start) {
                if (kind && il > 0) {
                    size_t be = 0;
                    item[il] = '\0';
                    Update_PlainText(item, il, plain, sizeof(plain), &be);
                    if (plain[0] && strncmp(plain, "Full Changelog", 14) != 0) {
                        total++;
                        if (written < maxItems) {
                            size_t pl;
                            Update_Shorten(plain, be, 110);
                            Update_FontSafe(plain);
                            pl = strlen(plain);
                            if (used + pl + 2 < n) {
                                if (used) out[used++] = '\n';
                                memcpy(out + used, plain, pl + 1);
                                used += pl;
                                written++;
                            }
                        }
                    }
                }
                il = 0;
                kind = start;
            }
            if (done) break;
            if (!inCode && isBullet != -1 && kind && ind < len && !(flush && !start)) {
                if (il > 0 && il + 1 < ITEM - 1) item[il++] = ' ';
                for (size_t k = ind; k < len && il + 1 < ITEM; k++) item[il++] = line[k];
            }
            p += (e ? (size_t)(e - p) + 1 : strlen(p));
        }
    }
    if (more) *more = total > written ? total - written : 0;
    return written;
}

/* ---- the Updates screen's pacing and its Update button ---- */

#define UPDATE_CHECK_MIN_SEC 0.8   /* a check started on the screen shows "Checking..." at least this long */

/* "Checking for updates..." is shown while the check runs and, for a check started while the screen
 * was open, until it has been up minSec (a fast answer would only flicker). */
static inline int Update_ShowChecking(int checking, double checkStartedAt, double screenOpenedAt,
                                      double now, double minSec)
{
    if (checking) return 1;
    return checkStartedAt >= screenOpenedAt - 0.05 && now - checkStartedAt < minSec;
}

/* Update can be pressed only with an update shown, an install folder, and nothing running. */
static inline int Update_ButtonEnabled(int available, int canInstall, int busy)
{
    return available && canInstall && !busy;
}

#endif /* NSO_UPDATE_H */

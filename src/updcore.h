/* updcore.h - NSO's self-update in plain C23 + POSIX, no external programs: SHA-256 (FIPS 180-4),
 * CRC-32, a streaming gzip / DEFLATE inflater (RFC 1952 / RFC 1951, 32 KB window, no size cap), a
 * streaming tar extractor (ustar, pax "path", GNU long names; no absolute paths, no "..", no links),
 * an HTTP/1.1 client on POSIX sockets for http:// (Content-Length, chunked, redirects), file:// for
 * tests, and https:// through the system's libcurl loaded with dlopen at run time (no link-time
 * dependency, no process; without libcurl an https check just fails, as offline). The check and the
 * install run on a worker thread (UpdJob) that reports its stage and bytes. No raylib: unit-tested in
 * updcore_test.c. */
#ifndef NSO_UPDCORE_H
#define NSO_UPDCORE_H

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

/* ---- SHA-256 ---- */

typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; } UpdSha256;

static const uint32_t updShaK[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline uint32_t UpdRotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static inline void UpdSha256_Block(UpdSha256 *s, const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = UpdRotr(w[i - 15], 7) ^ UpdRotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = UpdRotr(w[i - 2], 17) ^ UpdRotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (UpdRotr(e, 6) ^ UpdRotr(e, 11) ^ UpdRotr(e, 25)) + ((e & f) ^ (~e & g)) + updShaK[i] + w[i];
        uint32_t t2 = (UpdRotr(a, 2) ^ UpdRotr(a, 13) ^ UpdRotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static inline void UpdSha256_Init(UpdSha256 *s)
{
    static const uint32_t iv[8] = { 0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u };
    memcpy(s->h, iv, sizeof(iv));
    s->len = 0;
    s->n = 0;
}

static inline void UpdSha256_Update(UpdSha256 *s, const void *data, size_t n)
{
    const uint8_t *p = data;
    s->len += (uint64_t)n;
    while (n > 0) {
        size_t k = 64 - s->n < n ? 64 - s->n : n;
        memcpy(s->buf + s->n, p, k);
        s->n += k; p += k; n -= k;
        if (s->n == 64) { UpdSha256_Block(s, s->buf); s->n = 0; }
    }
}

/* The digest as 64 lowercase hex characters + NUL. */
static inline void UpdSha256_Hex(UpdSha256 *s, char out[65])
{
    uint64_t bits = s->len * 8u;
    uint8_t pad = 0x80, z = 0, len[8];
    UpdSha256_Update(s, &pad, 1);
    while (s->n != 56) UpdSha256_Update(s, &z, 1);
    for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    UpdSha256_Update(s, len, 8);
    for (int i = 0; i < 8; i++) snprintf(out + i * 8, 9, "%08x", s->h[i]);
}

/* ---- CRC-32 (gzip) ---- */

static inline uint32_t UpdCrc32(uint32_t crc, const uint8_t *p, size_t n)
{
    static uint32_t table[256];
    static atomic_bool ready;
    if (!atomic_load(&ready)) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        atomic_store(&ready, true);
    }
    crc = ~crc;
    while (n--) crc = table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

/* ---- streaming inflate ---- */

typedef int (*UpdSink)(void *ctx, const uint8_t *p, size_t n);   /* 0 = go on */

typedef struct { short count[16]; short symbol[320]; } UpdHuff;

typedef struct {
    FILE *in;
    uint32_t bitbuf;
    int bitcnt, err;
    uint8_t win[32768];
    uint64_t total;          /* bytes out so far */
    uint8_t out[32768];
    size_t on;
    uint32_t crc;
    UpdSink sink;
    void *ctx;
} UpdInflate;

static inline int UpdInf_Flush(UpdInflate *s)
{
    if (s->on && !s->err) {
        s->crc = UpdCrc32(s->crc, s->out, s->on);
        if (s->sink && s->sink(s->ctx, s->out, s->on) != 0) s->err = 2;
    }
    s->on = 0;
    return s->err;
}

static inline void UpdInf_Put(UpdInflate *s, uint8_t b)
{
    s->win[s->total & 32767u] = b;
    s->total++;
    s->out[s->on++] = b;
    if (s->on == sizeof(s->out)) UpdInf_Flush(s);
}

static inline int UpdInf_Bits(UpdInflate *s, int need)
{
    uint32_t v = s->bitbuf;
    while (s->bitcnt < need) {
        int c = getc(s->in);
        if (c == EOF) { s->err = 1; return 0; }
        v |= (uint32_t)c << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (uint32_t)((uint64_t)v >> need);
    s->bitcnt -= need;
    return (int)(v & ((1u << need) - 1u));
}

static inline int UpdInf_Build(UpdHuff *h, const short *length, int n)
{
    short offs[16];
    int left = 1;
    for (int len = 0; len < 16; len++) h->count[len] = 0;
    for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;
    for (int len = 1; len < 16; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return -1;   /* over-subscribed */
    }
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int sym = 0; sym < n; sym++) if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (short)sym;
    return left;
}

static inline int UpdInf_Decode(UpdInflate *s, const UpdHuff *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        int count;
        code |= UpdInf_Bits(s, 1);
        if (s->err) return -1;
        count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s->err = 3;
    return -1;
}

static inline int UpdInf_Codes(UpdInflate *s, const UpdHuff *lencode, const UpdHuff *distcode)
{
    static const short lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                     35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                     257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const short dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    for (;;) {
        int sym = UpdInf_Decode(s, lencode);
        if (s->err) return s->err;
        if (sym < 256) { UpdInf_Put(s, (uint8_t)sym); if (s->err) return s->err; continue; }
        if (sym == 256) return 0;
        sym -= 257;
        if (sym >= 29) { s->err = 4; return s->err; }
        {
            int len = lbase[sym] + UpdInf_Bits(s, lext[sym]), dsym, dist;
            if (s->err) return s->err;
            dsym = UpdInf_Decode(s, distcode);
            if (s->err) return s->err;
            if (dsym < 0 || dsym >= 30) { s->err = 4; return s->err; }
            dist = dbase[dsym] + UpdInf_Bits(s, dext[dsym]);
            if (s->err) return s->err;
            if ((uint64_t)dist > s->total || dist > 32768) { s->err = 5; return s->err; }   /* too far back */
            while (len--) {
                UpdInf_Put(s, s->win[(s->total - (uint64_t)dist) & 32767u]);
                if (s->err) return s->err;
            }
        }
    }
}

static inline int UpdInf_Stored(UpdInflate *s)
{
    int a, b, c, d;
    unsigned len;
    s->bitbuf = 0;
    s->bitcnt = 0;   /* to a byte boundary */
    a = getc(s->in); b = getc(s->in); c = getc(s->in); d = getc(s->in);
    if (d == EOF) { s->err = 1; return 1; }
    len = (unsigned)a | (unsigned)b << 8;
    if ((len ^ 0xFFFFu) != ((unsigned)c | (unsigned)d << 8)) { s->err = 6; return 6; }
    while (len--) {
        int x = getc(s->in);
        if (x == EOF) { s->err = 1; return 1; }
        UpdInf_Put(s, (uint8_t)x);
        if (s->err) return s->err;
    }
    return 0;
}

static inline int UpdInf_Fixed(UpdInflate *s)
{
    static UpdHuff lencode, distcode;
    static atomic_bool built;
    if (!atomic_load(&built)) {   /* the same tables every time: a race only builds them twice */
        short lengths[288 + 30];
        int sym = 0;
        for (; sym < 144; sym++) lengths[sym] = 8;
        for (; sym < 256; sym++) lengths[sym] = 9;
        for (; sym < 280; sym++) lengths[sym] = 7;
        for (; sym < 288; sym++) lengths[sym] = 8;
        UpdInf_Build(&lencode, lengths, 288);
        for (sym = 0; sym < 30; sym++) lengths[sym] = 5;
        UpdInf_Build(&distcode, lengths, 30);
        atomic_store(&built, true);
    }
    return UpdInf_Codes(s, &lencode, &distcode);
}

static inline int UpdInf_Dynamic(UpdInflate *s)
{
    static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short lengths[320];
    UpdHuff lencode, distcode;
    int nlen = UpdInf_Bits(s, 5) + 257, ndist = UpdInf_Bits(s, 5) + 1, ncode = UpdInf_Bits(s, 4) + 4, index;
    if (s->err) return s->err;
    if (nlen > 286 || ndist > 30) { s->err = 7; return 7; }
    for (index = 0; index < ncode; index++) lengths[order[index]] = (short)UpdInf_Bits(s, 3);
    for (; index < 19; index++) lengths[order[index]] = 0;
    if (s->err) return s->err;
    if (UpdInf_Build(&lencode, lengths, 19) != 0) { s->err = 7; return 7; }
    for (index = 0; index < nlen + ndist; ) {
        int sym = UpdInf_Decode(s, &lencode), len = 0, rep;
        if (s->err) return s->err;
        if (sym < 16) { lengths[index++] = (short)sym; continue; }
        if (sym == 16) {
            if (index == 0) { s->err = 7; return 7; }
            len = lengths[index - 1];
            rep = 3 + UpdInf_Bits(s, 2);
        } else if (sym == 17) {
            rep = 3 + UpdInf_Bits(s, 3);
        } else {
            rep = 11 + UpdInf_Bits(s, 7);
        }
        if (s->err) return s->err;
        if (index + rep > nlen + ndist) { s->err = 7; return 7; }
        while (rep--) lengths[index++] = (short)len;
    }
    if (lengths[256] == 0) { s->err = 7; return 7; }
    {
        int e = UpdInf_Build(&lencode, lengths, nlen);
        if (e < 0 || (e > 0 && nlen - lencode.count[0] != 1)) { s->err = 7; return 7; }
        e = UpdInf_Build(&distcode, lengths + nlen, ndist);
        if (e < 0 || (e > 0 && ndist - distcode.count[0] != 1)) { s->err = 7; return 7; }
    }
    return UpdInf_Codes(s, &lencode, &distcode);
}

/* Raw DEFLATE from in to sink. 0 = ok. */
static inline int UpdInflateRaw(UpdInflate *s)
{
    int last;
    do {
        int type;
        last = UpdInf_Bits(s, 1);
        type = UpdInf_Bits(s, 2);
        if (s->err) break;
        if (type == 0) UpdInf_Stored(s);
        else if (type == 1) UpdInf_Fixed(s);
        else if (type == 2) UpdInf_Dynamic(s);
        else s->err = 8;
    } while (!last && !s->err);
    UpdInf_Flush(s);
    return s->err;
}

/* A gzip file (first member) to sink, its CRC-32 and size checked. 0 = ok. The UpdInflate is large
 * (64 KB): heap-allocated here. */
static inline int UpdGunzip(FILE *in, UpdSink sink, void *ctx)
{
    int c[10], flg, err;
    uint32_t crc = 0, isize = 0;
    UpdInflate *s;
    for (int i = 0; i < 10; i++) c[i] = getc(in);
    if (c[9] == EOF || c[0] != 0x1f || c[1] != 0x8b || c[2] != 8) return 10;
    flg = c[3];
    if (flg & 4) {   /* FEXTRA */
        int a = getc(in), b = getc(in);
        if (b == EOF) return 10;
        for (int n = a | b << 8; n > 0; n--) if (getc(in) == EOF) return 10;
    }
    if (flg & 8) { int x; while ((x = getc(in)) != 0) if (x == EOF) return 10; }    /* FNAME */
    if (flg & 16) { int x; while ((x = getc(in)) != 0) if (x == EOF) return 10; }   /* FCOMMENT */
    if (flg & 2) { getc(in); if (getc(in) == EOF) return 10; }                       /* FHCRC */
    s = calloc(1, sizeof(*s));
    if (!s) return 11;
    s->in = in;
    s->sink = sink;
    s->ctx = ctx;
    err = UpdInflateRaw(s);
    if (!err) {   /* the trailer starts at the next byte */
        int b[8];
        for (int i = 0; i < 8; i++) b[i] = getc(in);
        if (b[7] == EOF) err = 12;
        crc = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
        isize = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
        if (!err && (crc != s->crc || isize != (uint32_t)s->total)) err = 13;
    }
    free(s);
    return err;
}

/* ---- tar extraction ---- */

typedef struct {
    char root[2048];
    uint8_t hdr[512];
    size_t hn;
    uint64_t left, pad;
    int fd, mode;            /* 0 header, 1 file data, 2 meta data, 3 skip data, 4 padding */
    unsigned fmode;
    char path[1024];         /* from the last pax "path" / GNU long name, for the next entry */
    char meta[16384];
    size_t metan;
    int metaType;
    int err;
    bool done;
    int files;
} UpdUntar;

/* A safe relative path (no absolute, no "..", no empty or overlong), "./" stripped into out. */
static inline bool UpdTar_SafePath(const char *in, char *out, size_t n)
{
    const char *p = in;
    size_t u = 0;
    if (!in || !in[0] || in[0] == '/') return false;
    while (*p) {
        const char *e = strchr(p, '/');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len == 2 && p[0] == '.' && p[1] == '.') return false;
        if (!(len == 0 || (len == 1 && p[0] == '.'))) {
            if (u && u + 1 < n) out[u++] = '/';
            if (u + len >= n) return false;
            memcpy(out + u, p, len);
            u += len;
        }
        p += len + (e ? 1 : 0);
    }
    out[u] = '\0';
    return u > 0;
}

static inline int UpdTar_MkdirP(const char *root, const char *rel, bool last)
{
    char buf[3200];
    size_t rl = strlen(root);
    if (snprintf(buf, sizeof(buf), "%s/%s", root, rel) >= (int)sizeof(buf)) return -1;
    for (char *q = buf + rl + 1; *q; q++) {
        if (*q == '/') {
            *q = '\0';
            if (mkdir(buf, 0755) != 0 && errno != EEXIST) return -1;
            *q = '/';
        }
    }
    if (last && mkdir(buf, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static inline uint64_t UpdTar_Num(const uint8_t *p, size_t n)
{
    uint64_t v = 0;
    if (p[0] & 0x80) {   /* base-256 */
        for (size_t i = 1; i < n; i++) v = v << 8 | p[i];
        return v;
    }
    for (size_t i = 0; i < n && p[i]; i++) {
        if (p[i] == ' ') continue;
        if (p[i] < '0' || p[i] > '7') break;
        v = v * 8 + (uint64_t)(p[i] - '0');
    }
    return v;
}

static inline void UpdTar_PaxPath(UpdUntar *t)
{
    size_t i = 0;
    while (i < t->metan) {   /* "<len> key=value\n" records */
        size_t len = 0, j = i;
        while (j < t->metan && t->meta[j] >= '0' && t->meta[j] <= '9') len = len * 10 + (size_t)(t->meta[j++] - '0');
        if (len == 0 || i + len > t->metan || j >= t->metan || t->meta[j] != ' ') return;
        if (!strncmp(t->meta + j + 1, "path=", 5)) {
            size_t vl = i + len - (j + 6) - 1;
            if (vl < sizeof(t->path)) { memcpy(t->path, t->meta + j + 6, vl); t->path[vl] = '\0'; }
        }
        i += len;
    }
}

static inline int UpdTar_Header(UpdUntar *t)
{
    const uint8_t *h = t->hdr;
    char name[1024], rel[1024];
    uint64_t size, sum = 0, want;
    int type = h[156];
    bool zero = true;
    for (int i = 0; i < 512; i++) if (h[i]) { zero = false; break; }
    if (zero) { t->done = true; return 0; }
    for (int i = 0; i < 512; i++) sum += (i >= 148 && i < 156) ? ' ' : h[i];
    want = UpdTar_Num(h + 148, 8);
    if (sum != want) return t->err = 20;
    size = UpdTar_Num(h + 124, 12);
    t->fmode = (unsigned)UpdTar_Num(h + 100, 8) & 0777u;
    if (t->path[0]) {
        snprintf(name, sizeof(name), "%s", t->path);
        t->path[0] = '\0';
    } else {
        char nm[101], pre[156];
        memcpy(nm, h, 100); nm[100] = '\0';
        memcpy(pre, h + 345, 155); pre[155] = '\0';
        if (!memcmp(h + 257, "ustar", 5) && pre[0]) snprintf(name, sizeof(name), "%s/%s", pre, nm);
        else snprintf(name, sizeof(name), "%s", nm);
    }
    t->left = size;
    t->pad = (512 - size % 512) % 512;
    if (type == 'x' || type == 'L') {   /* metadata for the next entry */
        if (size >= sizeof(t->meta)) return t->err = 21;
        t->metan = 0;
        t->metaType = type;
        t->mode = 2;
        return 0;
    }
    if (type == 'g' || type == '1' || type == '2' || type == '3' || type == '4' || type == '6') {
        t->mode = 3;   /* global headers, links and devices: skipped, never created */
        return 0;
    }
    if (!UpdTar_SafePath(name, rel, sizeof(rel))) return t->err = 22;
    if (type == '5') {
        if (UpdTar_MkdirP(t->root, rel, true) != 0) return t->err = 23;
        t->mode = 3;
        return 0;
    }
    if (type != '0' && type != '\0' && type != '7') { t->mode = 3; return 0; }
    {
        char full[3200];
        if (UpdTar_MkdirP(t->root, rel, false) != 0) return t->err = 23;
        snprintf(full, sizeof(full), "%s/%s", t->root, rel);
        t->fd = open(full, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (t->fd < 0) return t->err = 24;
        t->files++;
        t->mode = 1;
        if (size == 0) { fchmod(t->fd, t->fmode); close(t->fd); t->fd = -1; t->mode = t->pad ? 4 : 0; }
    }
    return 0;
}

static inline int UpdTar_Sink(void *ctx, const uint8_t *p, size_t n)
{
    UpdUntar *t = ctx;
    while (n > 0 && !t->err) {
        if (t->done) return 0;   /* the rest is end padding */
        if (t->mode == 0) {
            size_t k = 512 - t->hn < n ? 512 - t->hn : n;
            memcpy(t->hdr + t->hn, p, k);
            t->hn += k; p += k; n -= k;
            if (t->hn == 512) { t->hn = 0; UpdTar_Header(t); }
            continue;
        }
        if (t->mode == 4) {
            size_t k = t->pad < n ? (size_t)t->pad : n;
            t->pad -= k; p += k; n -= k;
            if (!t->pad) t->mode = 0;
            continue;
        }
        {
            size_t k = t->left < n ? (size_t)t->left : n;
            if (t->mode == 1) {
                size_t w = 0;
                while (w < k) {
                    ssize_t r = write(t->fd, p + w, k - w);
                    if (r <= 0) { if (r < 0 && errno == EINTR) continue; t->err = 25; return 1; }
                    w += (size_t)r;
                }
            } else if (t->mode == 2) {
                memcpy(t->meta + t->metan, p, k);
                t->metan += k;
            }
            t->left -= k; p += k; n -= k;
            if (t->left == 0) {
                if (t->mode == 1) { fchmod(t->fd, t->fmode); close(t->fd); t->fd = -1; }
                if (t->mode == 2) {
                    if (t->metaType == 'L') {
                        size_t l = t->metan < sizeof(t->path) - 1 ? t->metan : sizeof(t->path) - 1;
                        memcpy(t->path, t->meta, l); t->path[l] = '\0';
                    } else {
                        UpdTar_PaxPath(t);
                    }
                }
                t->mode = t->pad ? 4 : 0;
            }
        }
    }
    return t->err ? 1 : 0;
}

static inline void UpdTar_Init(UpdUntar *t, const char *root)
{
    memset(t, 0, sizeof(*t));
    snprintf(t->root, sizeof(t->root), "%.*s", (int)sizeof(t->root) - 1, root);
    t->fd = -1;
}

/* Extracts a .tar.gz into root (which must exist). 0 = ok. */
static inline int UpdExtractTarGz(const char *pkg, const char *root)
{
    FILE *f = fopen(pkg, "rb");
    UpdUntar *t;
    int err;
    if (!f) return 30;
    t = malloc(sizeof(*t));
    if (!t) { fclose(f); return 11; }
    UpdTar_Init(t, root);
    err = UpdGunzip(f, UpdTar_Sink, t);
    if (t->err) err = t->err;   /* the tar side's reason first (it stopped the inflate) */
    if (!err && (t->mode != 0 || t->hn != 0) && !t->done) err = 26;   /* cut off */
    if (t->fd >= 0) close(t->fd);
    if (!err && t->files == 0) err = 27;
    free(t);
    fclose(f);
    return err;
}

/* ---- removing a directory tree (no symlink is followed) ---- */

static inline void UpdRmTree(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *e;
        if (d) {
            while ((e = readdir(d)) != NULL) {
                char sub[4096];
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                if (snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name) < (int)sizeof(sub)) UpdRmTree(sub);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

/* ---- HTTP ---- */

typedef struct {
    UpdSink sink;
    void *ctx;
    atomic_llong *got, *total;
    atomic_bool *cancel;
} UpdFetch;

static inline int UpdFetch_Deliver(UpdFetch *f, const uint8_t *p, size_t n)
{
    if (f->cancel && atomic_load(f->cancel)) return 1;
    if (f->got) atomic_fetch_add(f->got, (long long)n);
    return f->sink ? f->sink(f->ctx, p, n) : 0;
}

static inline int UpdFetch_File(const char *path, UpdFetch *f)
{
    uint8_t buf[65536];
    FILE *in = fopen(path, "rb");
    size_t r;
    struct stat st;
    if (!in) return 40;
    if (f->total && fstat(fileno(in), &st) == 0) atomic_store(f->total, (long long)st.st_size);
    while ((r = fread(buf, 1, sizeof(buf), in)) > 0)
        if (UpdFetch_Deliver(f, buf, r) != 0) { fclose(in); return 41; }
    fclose(in);
    return 0;
}

/* One plain HTTP GET; *location gets a redirect's target (status 3xx). Returns 0 ok, 1 redirect, else error. */
static inline int UpdFetch_Http1(const char *url, UpdFetch *f, char *location, size_t ln, int timeoutSec)
{
    char host[256], port[8] = "80", path[2048], req[3000];
    const char *p = url + 7, *slash = strchr(p, '/'), *colon;
    size_t hl = slash ? (size_t)(slash - p) : strlen(p);
    struct addrinfo hints, *res = NULL, *ai;
    int fd = -1, status = 0, err = 0;
    bool chunked = false, headDone = false;
    long long clen = -1;
    char head[8192];
    size_t headN = 0;
    uint8_t buf[65536];
    if (hl == 0 || hl >= sizeof(host)) return 50;
    memcpy(host, p, hl); host[hl] = '\0';
    colon = strchr(host, ':');
    if (colon) { snprintf(port, sizeof(port), "%s", colon + 1); host[colon - host] = '\0'; }
    snprintf(path, sizeof(path), "%s", slash ? slash : "/");
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0) return 51;
    for (ai = res; ai; ai = ai->ai_next) {
        struct timeval tv = { timeoutSec, 0 };
        fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
        if (fd < 0) continue;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return 52;
    snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: nso-updater\r\n"
             "Accept: application/vnd.github+json, */*\r\nConnection: close\r\n\r\n", path, host);
    if (send(fd, req, strlen(req), MSG_NOSIGNAL) != (ssize_t)strlen(req)) { close(fd); return 53; }
    /* chunked state */
    long long chunkLeft = 0;
    int chunkState = 0;   /* 0 size line, 1 data, 2 CRLF after data, 3 done */
    char sizeLine[32];
    size_t sizeN = 0;
    for (;;) {
        ssize_t r = recv(fd, buf, sizeof(buf), 0);
        size_t off = 0;
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) { err = 54; break; }
        if (r == 0) {
            if (!headDone) err = 55;
            else if (chunked && chunkState != 3) err = 56;
            else if (!chunked && clen >= 0 && f->got && atomic_load(f->got) < clen) err = 56;
            break;
        }
        if (!headDone) {   /* gather the header block */
            size_t k = (size_t)r < sizeof(head) - 1 - headN ? (size_t)r : sizeof(head) - 1 - headN;
            char *end;
            memcpy(head + headN, buf, k);
            headN += k;
            head[headN] = '\0';
            end = strstr(head, "\r\n\r\n");
            if (!end) { if (headN >= sizeof(head) - 1) { err = 57; break; } continue; }
            headDone = true;
            off = (size_t)(end + 4 - head) - (headN - k);
            if (sscanf(head, "HTTP/%*s %d", &status) != 1) { err = 58; break; }
            for (char *line = strstr(head, "\r\n"); line && line < end; line = strstr(line + 2, "\r\n")) {
                char *l = line + 2;
                if (!strncasecmp(l, "Content-Length:", 15)) clen = atoll(l + 15);
                else if (!strncasecmp(l, "Transfer-Encoding:", 18) && strstr(l, "chunked") && strstr(l, "chunked") < strstr(l, "\r\n")) chunked = true;
                else if (!strncasecmp(l, "Location:", 9) && location) {
                    char *v = l + 9, *e = strstr(v, "\r\n");
                    while (*v == ' ') v++;
                    size_t vl = e ? (size_t)(e - v) : strlen(v);
                    if (vl >= ln) vl = ln - 1;
                    memcpy(location, v, vl);
                    location[vl] = '\0';
                }
            }
            if (status >= 300 && status < 400 && location && location[0]) { close(fd); return 1; }
            if (status != 200) { err = 59; break; }
            if (f->total && clen >= 0) atomic_store(f->total, clen);
            if (off >= (size_t)r) continue;
        }
        if (!chunked) {
            if (UpdFetch_Deliver(f, buf + off, (size_t)r - off) != 0) { err = 41; break; }
            continue;
        }
        while (off < (size_t)r && chunkState != 3) {   /* chunked body */
            if (chunkState == 0) {
                char c = (char)buf[off++];
                if (c == '\n') {
                    sizeLine[sizeN] = '\0';
                    chunkLeft = strtoll(sizeLine, NULL, 16);
                    sizeN = 0;
                    chunkState = chunkLeft > 0 ? 1 : 3;
                } else if (c != '\r' && sizeN + 1 < sizeof(sizeLine)) {
                    sizeLine[sizeN++] = c;
                }
            } else if (chunkState == 1) {
                size_t k = (size_t)r - off < (size_t)chunkLeft ? (size_t)r - off : (size_t)chunkLeft;
                if (UpdFetch_Deliver(f, buf + off, k) != 0) { err = 41; break; }
                off += k;
                chunkLeft -= (long long)k;
                if (chunkLeft == 0) chunkState = 2;
            } else {
                if (buf[off++] == '\n') chunkState = 0;
            }
        }
        if (err) break;
        if (chunkState == 3) break;
    }
    close(fd);
    return err;
}

/* https through libcurl (dlopen). */
typedef struct { UpdFetch *f; } UpdCurlCtx;
static size_t UpdCurl_Write(char *p, size_t sz, size_t n, void *ctx)
{
    UpdFetch *f = ((UpdCurlCtx *)ctx)->f;
    return UpdFetch_Deliver(f, (const uint8_t *)p, sz * n) == 0 ? sz * n : 0;
}
static int UpdCurl_Progress(void *ctx, long long dltotal, long long dlnow, long long ult, long long uln)
{
    UpdFetch *f = ((UpdCurlCtx *)ctx)->f;
    (void)dlnow; (void)ult; (void)uln;
    if (f->total && dltotal > 0) atomic_store(f->total, dltotal);
    return f->cancel && atomic_load(f->cancel) ? 1 : 0;
}

static void *updCurlLib;
static pthread_once_t updCurlOnce = PTHREAD_ONCE_INIT;
static void UpdCurl_Load(void)
{
    int (*global)(long);
    updCurlLib = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
    if (!updCurlLib) updCurlLib = dlopen("libcurl.so", RTLD_NOW | RTLD_LOCAL);
    if (!updCurlLib) return;
    global = (int (*)(long))dlsym(updCurlLib, "curl_global_init");
    if (global) global(3L);   /* CURL_GLOBAL_ALL */
}

static inline int UpdFetch_Https(const char *url, UpdFetch *f, int timeoutSec)
{
    void *(*init)(void);
    int (*setopt)(void *, int, ...);
    int (*perform)(void *);
    void (*cleanup)(void *);
    void *(*slistAppend)(void *, const char *);
    void (*slistFree)(void *);
    void *h, *hdrs = NULL;
    UpdCurlCtx cc = { f };
    int rc;
    pthread_once(&updCurlOnce, UpdCurl_Load);
    if (!updCurlLib) return 60;
    init = (void *(*)(void))dlsym(updCurlLib, "curl_easy_init");
    setopt = (int (*)(void *, int, ...))dlsym(updCurlLib, "curl_easy_setopt");
    perform = (int (*)(void *))dlsym(updCurlLib, "curl_easy_perform");
    cleanup = (void (*)(void *))dlsym(updCurlLib, "curl_easy_cleanup");
    slistAppend = (void *(*)(void *, const char *))dlsym(updCurlLib, "curl_slist_append");
    slistFree = (void (*)(void *))dlsym(updCurlLib, "curl_slist_free_all");
    if (!init || !setopt || !perform || !cleanup || !slistAppend || !slistFree) return 61;
    h = init();
    if (!h) return 62;
    hdrs = slistAppend(NULL, "Accept: application/vnd.github+json");
    setopt(h, 10002, url);                          /* CURLOPT_URL */
    setopt(h, 52, 1L);                              /* CURLOPT_FOLLOWLOCATION */
    setopt(h, 68, 8L);                              /* CURLOPT_MAXREDIRS */
    setopt(h, 45, 1L);                              /* CURLOPT_FAILONERROR */
    setopt(h, 10018, "nso-updater");                /* CURLOPT_USERAGENT */
    if (hdrs) setopt(h, 10023, hdrs);               /* CURLOPT_HTTPHEADER */
    setopt(h, 20011, UpdCurl_Write);                /* CURLOPT_WRITEFUNCTION */
    setopt(h, 10001, &cc);                          /* CURLOPT_WRITEDATA */
    setopt(h, 43, 0L);                              /* CURLOPT_NOPROGRESS */
    setopt(h, 20219, UpdCurl_Progress);             /* CURLOPT_XFERINFOFUNCTION */
    setopt(h, 10057, &cc);                          /* CURLOPT_XFERINFODATA */
    setopt(h, 78, (long)timeoutSec);                /* CURLOPT_CONNECTTIMEOUT */
    setopt(h, 19, 1L);                              /* CURLOPT_LOW_SPEED_LIMIT: 1 B/s ... */
    setopt(h, 20, (long)(timeoutSec * 3));          /* CURLOPT_LOW_SPEED_TIME: ... for this long = stalled */
    rc = perform(h);
    cleanup(h);
    if (hdrs) slistFree(hdrs);
    return rc == 0 ? 0 : 63;
}

/* GET url (file://, http://, https://) into sink; redirects followed. 0 = ok. */
static inline int UpdFetch_Get(const char *url, UpdFetch *f, int timeoutSec)
{
    char cur[2048], loc[2048];
    snprintf(cur, sizeof(cur), "%s", url);
    for (int hop = 0; hop < 8; hop++) {
        int r;
        if (!strncmp(cur, "file://", 7)) return UpdFetch_File(cur + 7, f);
        if (!strncmp(cur, "https://", 8)) return UpdFetch_Https(cur, f, timeoutSec);
        if (strncmp(cur, "http://", 7) != 0) return 70;
        loc[0] = '\0';
        r = UpdFetch_Http1(cur, f, loc, sizeof(loc), timeoutSec);
        if (r != 1) return r;
        if (loc[0] == '/') {   /* same host */
            const char *hs = cur + 7, *sl = strchr(hs, '/');
            size_t keep = sl ? (size_t)(sl - cur) : strlen(cur);
            char next[4200];
            snprintf(next, sizeof(next), "%.*s%s", (int)keep, cur, loc);
            if (strlen(next) >= sizeof(cur)) return 72;
            memcpy(cur, next, strlen(next) + 1);
        } else {
            memcpy(cur, loc, strlen(loc) + 1);
        }
    }
    return 71;
}

/* ---- the update itself ---- */

/* A file NSO ships as a program: present, not empty, an ELF. */
static inline bool UpdIsElf(const char *path)
{
    char m[4];
    FILE *f = fopen(path, "rb");
    bool ok = f && fread(m, 1, 4, f) == 4 && m[0] == 0x7f && m[1] == 'E' && m[2] == 'L' && m[3] == 'F';
    if (f) fclose(f);
    return ok;
}

/* Moves the package's programs from pkgDir into dest (each by rename, the old one kept as a hard link
 * in tmp until all are in); any failure puts every file back. 0 = ok. */
static inline int UpdSwapIn(const char *pkgDir, const char *dest, const char *tmp)
{
    static const char *files[] = { "mednafen", "nso-norumble.so", "nso" };
    bool moved[3] = { false, false, false }, hadOld[3] = { false, false, false };
    char src[3200], dst[3200], bak[3200];
    int err = 0, i;
    for (i = 0; i < 3; i++) {
        snprintf(src, sizeof(src), "%s/%s", pkgDir, files[i]);
        snprintf(dst, sizeof(dst), "%s/%s", dest, files[i]);
        snprintf(bak, sizeof(bak), "%s/bak.%s", tmp, files[i]);
        if (access(src, F_OK) != 0) continue;
        if (access(dst, F_OK) == 0) {
            if (link(dst, bak) != 0) { err = 80; break; }
            hadOld[i] = true;
        }
        if (rename(src, dst) != 0) { err = 81; break; }
        moved[i] = true;
    }
    if (err) {   /* roll back what moved */
        for (int j = 0; j < 3; j++) {
            snprintf(dst, sizeof(dst), "%s/%s", dest, files[j]);
            snprintf(bak, sizeof(bak), "%s/bak.%s", tmp, files[j]);
            if (moved[j]) {
                if (hadOld[j]) rename(bak, dst);
                else unlink(dst);
            } else if (hadOld[j]) {
                unlink(bak);
            }
        }
    }
    return err;
}

enum { UPDJ_CHECK = 0, UPDJ_INSTALL = 1 };
enum { UPDJ_STAGE_START = 0, UPDJ_STAGE_DOWNLOAD, UPDJ_STAGE_VERIFY, UPDJ_STAGE_EXTRACT, UPDJ_STAGE_INSTALL };

typedef struct {
    pthread_t th;
    atomic_bool running, finished, cancel;
    atomic_int stage;
    atomic_llong got, total;
    int kind, result;
    char url[2048], digest[80], dest[2300];
    long long size;              /* the package size the release reported (0 unknown) */
    char *body;                  /* CHECK: the fetched text (malloc'd, NUL-terminated) */
    size_t bodyN, bodyCap;
} UpdJob;

static inline int UpdJob_BodySink(void *ctx, const uint8_t *p, size_t n)
{
    UpdJob *j = ctx;
    if (j->bodyN + n + 1 > j->bodyCap) {
        size_t cap = j->bodyCap ? j->bodyCap * 2 : 65536;
        char *nb;
        while (cap < j->bodyN + n + 1) cap *= 2;
        if (cap > (8u << 20)) return 1;   /* a release JSON is far smaller */
        nb = realloc(j->body, cap);
        if (!nb) return 1;
        j->body = nb;
        j->bodyCap = cap;
    }
    memcpy(j->body + j->bodyN, p, n);
    j->bodyN += n;
    j->body[j->bodyN] = '\0';
    return 0;
}

typedef struct { int fd; UpdSha256 sha; } UpdFileSink;
static inline int UpdJob_FileSink(void *ctx, const uint8_t *p, size_t n)
{
    UpdFileSink *s = ctx;
    UpdSha256_Update(&s->sha, p, n);
    while (n > 0) {
        ssize_t w = write(s->fd, p, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return 1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

/* The install: download (sha256 on the way), verify, extract, check, swap. 0 = ok. */
static inline int UpdJob_Install(UpdJob *j)
{
    char tmp[2400], pkg[2600], x[2600], top[3000] = "";
    UpdFileSink fs;
    UpdFetch f;
    int err;
    char hex[65];
    if (snprintf(tmp, sizeof(tmp), "%s/.nso-update.XXXXXX", j->dest) >= (int)sizeof(tmp) || !mkdtemp(tmp)) return 90;
    snprintf(pkg, sizeof(pkg), "%s/pkg.tar.gz", tmp);
    snprintf(x, sizeof(x), "%s/x", tmp);
    atomic_store(&j->stage, UPDJ_STAGE_DOWNLOAD);
    if (j->size > 0) atomic_store(&j->total, j->size);
    fs.fd = open(pkg, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fs.fd < 0) { UpdRmTree(tmp); return 91; }
    UpdSha256_Init(&fs.sha);
    f = (UpdFetch){ UpdJob_FileSink, &fs, &j->got, &j->total, &j->cancel };
    err = UpdFetch_Get(j->url, &f, 20);
    if (close(fs.fd) != 0 && !err) err = 92;
    if (!err) {
        atomic_store(&j->stage, UPDJ_STAGE_VERIFY);
        UpdSha256_Hex(&fs.sha, hex);
        if (j->digest[0] && strcmp(hex, j->digest) != 0) err = 93;
    }
    if (!err) {
        atomic_store(&j->stage, UPDJ_STAGE_EXTRACT);
        if (mkdir(x, 0755) != 0) err = 94;
        else err = UpdExtractTarGz(pkg, x);
    }
    if (!err) {   /* the package's top folder, holding nso and mednafen */
        DIR *d = opendir(x);
        struct dirent *e;
        if (d) {
            while ((e = readdir(d)) != NULL) {
                struct stat st;
                char p[3000];
                if (e->d_name[0] == '.') continue;
                snprintf(p, sizeof(p), "%s/%s", x, e->d_name);
                if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode)) { snprintf(top, sizeof(top), "%s", p); break; }
            }
            closedir(d);
        }
        if (!top[0]) err = 95;
    }
    if (!err) {
        static const char *need[] = { "nso", "mednafen" };
        for (int i = 0; i < 2 && !err; i++) {
            char p[3200];
            snprintf(p, sizeof(p), "%s/%s", top, need[i]);
            if (!UpdIsElf(p) || chmod(p, 0755) != 0) err = 96;
        }
    }
    if (!err) {
        atomic_store(&j->stage, UPDJ_STAGE_INSTALL);
        err = UpdSwapIn(top, j->dest, tmp);
    }
    UpdRmTree(tmp);
    return err;
}

static void *UpdJob_Main(void *arg)
{
    UpdJob *j = arg;
    if (j->kind == UPDJ_CHECK) {
        UpdFetch f = { UpdJob_BodySink, j, &j->got, &j->total, &j->cancel };
        j->result = UpdFetch_Get(j->url, &f, 10);
        if (!j->result && !j->body) j->result = 100;
    } else {
        j->result = UpdJob_Install(j);
    }
    atomic_store(&j->finished, true);
    return NULL;
}

/* Starts the job (url, digest, dest, size and kind set by the caller). */
static inline bool UpdJob_Start(UpdJob *j)
{
    atomic_store(&j->finished, false);
    atomic_store(&j->cancel, false);
    atomic_store(&j->stage, UPDJ_STAGE_START);
    atomic_store(&j->got, 0);
    atomic_store(&j->total, 0);
    free(j->body);
    j->body = NULL;
    j->bodyN = j->bodyCap = 0;
    j->result = -1;
    if (pthread_create(&j->th, NULL, UpdJob_Main, j) != 0) return false;
    atomic_store(&j->running, true);
    return true;
}

/* True once when the running job has finished (joined; result in j->result). */
static inline bool UpdJob_Done(UpdJob *j)
{
    if (!atomic_load(&j->running) || !atomic_load(&j->finished)) return false;
    pthread_join(j->th, NULL);
    atomic_store(&j->running, false);
    return true;
}

#endif /* NSO_UPDCORE_H */

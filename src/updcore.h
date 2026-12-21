/* updcore.h - NSO's self-update in plain C23 + POSIX, no external programs and nothing compressed:
 * SHA-256 (FIPS 180-4), a small HTTP client (plain sockets; https through libcurl loaded at run
 * time), temp-dir removal, and the job runner the Updates screen drives. The release asset is the
 * plain nso binary: download, sha256 check, ELF check, swap by rename. Unit-tested in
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

typedef int (*UpdSink)(void *ctx, const uint8_t *p, size_t n);   /* 0 = go on */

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

/* Moves the new binary into place: the old one is kept as a hard link in tmp until the new one is
 * in; any failure puts the old one back. 0 = ok. */
static inline int UpdSwapBin(const char *src, const char *dest, const char *tmp)
{
    char dst[3200], bak[3200];
    bool hadOld;
    snprintf(dst, sizeof(dst), "%s/nso", dest);
    snprintf(bak, sizeof(bak), "%s/bak.nso", tmp);
    hadOld = access(dst, F_OK) == 0;
    if (hadOld && link(dst, bak) != 0) return 80;
    if (rename(src, dst) != 0) {
        if (hadOld) rename(bak, dst);
        return 81;
    }
    if (hadOld) unlink(bak);
    return 0;
}

enum { UPDJ_CHECK = 0, UPDJ_INSTALL = 1 };
enum { UPDJ_STAGE_START = 0, UPDJ_STAGE_DOWNLOAD, UPDJ_STAGE_VERIFY, UPDJ_STAGE_INSTALL };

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

/* The install: download the plain binary (sha256 on the way), verify, check, swap. 0 = ok. */
static inline int UpdJob_Install(UpdJob *j)
{
    char tmp[2400], pkg[2600];
    UpdFileSink fs;
    UpdFetch f;
    int err;
    char hex[65];
    if (snprintf(tmp, sizeof(tmp), "%s/.nso-update.XXXXXX", j->dest) >= (int)sizeof(tmp) || !mkdtemp(tmp)) return 90;
    snprintf(pkg, sizeof(pkg), "%s/nso.new", tmp);
    atomic_store(&j->stage, UPDJ_STAGE_DOWNLOAD);
    if (j->size > 0) atomic_store(&j->total, (long long)j->size);
    fs.fd = open(pkg, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0755);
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
        atomic_store(&j->stage, UPDJ_STAGE_INSTALL);
        if (!UpdIsElf(pkg) || chmod(pkg, 0755) != 0) err = 96;
        else err = UpdSwapBin(pkg, j->dest, tmp);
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

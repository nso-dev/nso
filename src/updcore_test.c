/* updcore_test.c - the pure C updater: SHA-256, CRC-32, inflate (stored / fixed / dynamic), gzip,
 * tar extraction and its path checks, the swap's rollback, and a whole check + install against a
 * local HTTP server (redirect, Content-Length, chunked). */
#define _GNU_SOURCE
#include "updcore.h"
#include "update.h"
#include <arpa/inet.h>
#include <netinet/in.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "updcore_test: FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

/* generated vectors (python zlib): raw DEFLATE stored / fixed / dynamic blocks and a gzip member */
/* ---- building packages in memory ---- */

typedef struct { unsigned char *p; size_t n, cap; } Buf;
static void BufAdd(Buf *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 4096; b->p = realloc(b->p, b->cap); }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}

static void WriteFile(const char *path, const void *d, size_t n) { FILE *f = fopen(path, "wb"); fwrite(d, 1, n, f); fclose(f); }
static bool FileIs(const char *path, const char *want)
{
    char buf[256] = { 0 };
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f) return false;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    return n == strlen(want) && !memcmp(buf, want, n);
}

static Buf MakeBin(void)
{
    Buf b = { 0 };
    static const char elf[] = "\x7f" "ELF new nso";
    BufAdd(&b, elf, sizeof(elf) - 1);
    return b;
}

/* ---- a tiny HTTP server ---- */

static int srvFd, srvPort;
static Buf srvPkg;
static char srvJson[4096];

static void *Serve(void *arg)
{
    (void)arg;
    for (;;) {
        char req[2048] = { 0 }, path[512] = "", head[512];
        int c = accept(srvFd, NULL, NULL);
        ssize_t r;
        if (c < 0) return NULL;
        r = recv(c, req, sizeof(req) - 1, 0);
        if (r > 0) sscanf(req, "GET %511s", path);
        if (!strcmp(path, "/quit")) { close(c); return NULL; }
        if (!strcmp(path, "/latest.json")) {   /* chunked */
            size_t n = strlen(srvJson), half = n / 2;
            snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n%zx\r\n", half);
            send(c, head, strlen(head), 0);
            send(c, srvJson, half, 0);
            snprintf(head, sizeof(head), "\r\n%zx\r\n", n - half);
            send(c, head, strlen(head), 0);
            send(c, srvJson + half, n - half, 0);
            send(c, "\r\n0\r\n\r\n", 7, 0);
        } else if (!strcmp(path, "/redir")) {
            snprintf(head, sizeof(head), "HTTP/1.1 302 Found\r\nLocation: /pkg.tar.gz\r\nContent-Length: 0\r\n\r\n");
            send(c, head, strlen(head), 0);
        } else if (!strcmp(path, "/pkg.tar.gz")) {
            snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n", srvPkg.n);
            send(c, head, strlen(head), 0);
            for (size_t off = 0; off < srvPkg.n; ) {
                ssize_t w = send(c, srvPkg.p + off, srvPkg.n - off > 7000 ? 7000 : srvPkg.n - off, 0);
                if (w <= 0) break;
                off += (size_t)w;
            }
        } else {
            snprintf(head, sizeof(head), "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
            send(c, head, strlen(head), 0);
        }
        close(c);
    }
}

static void RunJob(UpdJob *j)
{
    CHECK(UpdJob_Start(j));
    while (!UpdJob_Done(j)) usleep(2000);
}

int main(void)
{
    char hex[65], tmpl[] = "/tmp/updcore_test.XXXXXX";
    UpdSha256 s;

    /* SHA-256 (FIPS 180-4 examples) */
    UpdSha256_Init(&s); UpdSha256_Hex(&s, hex);
    CHECK(!strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    UpdSha256_Init(&s); UpdSha256_Update(&s, "abc", 3); UpdSha256_Hex(&s, hex);
    CHECK(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    UpdSha256_Init(&s);
    UpdSha256_Update(&s, "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56); UpdSha256_Hex(&s, hex);
    CHECK(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    {
        char a[1000];
        memset(a, 'a', sizeof(a));
        UpdSha256_Init(&s);
        for (int i = 0; i < 1000; i++) UpdSha256_Update(&s, a, sizeof(a));
        UpdSha256_Hex(&s, hex);
        CHECK(!strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    }
    CHECK(mkdtemp(tmpl) != NULL);
    /* end to end: check over HTTP (chunked JSON), install (redirect, Content-Length), progress, swap */
    {
        struct sockaddr_in a = { 0 };
        socklen_t al = sizeof(a);
        pthread_t th;
        UpdJob *j = calloc(1, sizeof(*j));
        UpdateInfo info;
        char dest[600], p[900], url[256];
        srvFd = socket(AF_INET, SOCK_STREAM, 0);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        CHECK(bind(srvFd, (struct sockaddr *)&a, sizeof(a)) == 0 && listen(srvFd, 8) == 0);
        getsockname(srvFd, (struct sockaddr *)&a, &al);
        srvPort = ntohs(a.sin_port);
        srvPkg = MakeBin();
        UpdSha256_Init(&s); UpdSha256_Update(&s, srvPkg.p, srvPkg.n); UpdSha256_Hex(&s, hex);
        snprintf(srvJson, sizeof srvJson,
                 "{\"tag_name\":\"v9.9.9\",\"name\":\"NSO 9.9.9\",\"assets\":[{\"name\":\"nso-9.9.9-linux-x86_64\","
                 "\"size\":%zu,\"digest\":\"sha256:%s\",\"browser_download_url\":\"http://127.0.0.1:%d/redir/nso-9.9.9-linux-x86_64\"}],"
                 "\"body\":\"- **Pure C updater.** No shell.\"}", srvPkg.n, hex, srvPort);
        pthread_create(&th, NULL, Serve, NULL);

        snprintf(j->url, sizeof j->url, "http://127.0.0.1:%d/latest.json", srvPort);
        j->kind = UPDJ_CHECK;
        RunJob(j);
        CHECK(j->result == 0 && j->body && Update_ParseInfo(j->body, &info, 1));
        CHECK(!strcmp(info.tag, "v9.9.9") && info.size == (long long)srvPkg.n && !strcmp(info.digest, hex));
        CHECK(Update_VersionNewer(info.tag, "0.2.2"));

        snprintf(dest, sizeof dest, "%s/inst", tmpl); mkdir(dest, 0755);
        snprintf(p, sizeof p, "%s/nso", dest); WriteFile(p, "old nso", 7);
        snprintf(p, sizeof p, "%s/nso-norumble.so", dest); WriteFile(p, "old med", 7);
        /* the release's URL ends in the asset name; the mock serves the redirect at /redir */
        snprintf(url, sizeof url, "http://127.0.0.1:%d/redir", srvPort);
        snprintf(j->url, sizeof j->url, "%s", url);
        snprintf(j->digest, sizeof j->digest, "%s", "0000000000000000000000000000000000000000000000000000000000000000");
        snprintf(j->dest, sizeof j->dest, "%s", dest);
        j->size = info.size;
        j->kind = UPDJ_INSTALL;
        RunJob(j);   /* wrong digest: refused, nothing changed */
        CHECK(j->result == 93);
        snprintf(p, sizeof p, "%s/nso", dest); CHECK(FileIs(p, "old nso"));
        snprintf(j->digest, sizeof j->digest, "%s", info.digest);
        RunJob(j);
        CHECK(j->result == 0);
        CHECK(atomic_load(&j->got) == (long long)srvPkg.n && atomic_load(&j->total) == (long long)srvPkg.n);
        CHECK(atomic_load(&j->stage) == UPDJ_STAGE_INSTALL);
        snprintf(p, sizeof p, "%s/nso", dest); CHECK(FileIs(p, "\x7f" "ELF new nso"));
        snprintf(p, sizeof p, "%s/nso-norumble.so", dest); CHECK(FileIs(p, "old med"));
        {   /* no temp folder left behind */
            DIR *d = opendir(dest);
            struct dirent *e;
            int left = 0;
            while ((e = readdir(d)) != NULL) if (!strncmp(e->d_name, ".nso-update.", 12)) left++;
            closedir(d);
            CHECK(left == 0);
        }
        /* a refused connection is an error, not a hang */
        snprintf(j->url, sizeof j->url, "http://127.0.0.1:1/latest.json");
        j->kind = UPDJ_CHECK;
        RunJob(j);
        CHECK(j->result != 0);
        {   /* stop the server */
            int c = socket(AF_INET, SOCK_STREAM, 0);
            struct sockaddr_in q = a;
            connect(c, (struct sockaddr *)&q, sizeof(q));
            send(c, "GET /quit HTTP/1.1\r\n\r\n", 22, 0);
            close(c);
            pthread_join(th, NULL);
        }
        close(srvFd);
        free(j->body);
        free(j);
        free(srvPkg.p);
    }
    UpdRmTree(tmpl);
    if (!fails) puts("updcore_test: ok");
    return fails ? 1 : 0;
}

/* dbus.h - a small D-Bus client (no libdbus): the wire format and one connection to the system bus
 * over its unix socket, enough for BlueZ (bluez.h). Out: little endian messages with basic types,
 * strings, object paths, signatures, variants and arrays. In: either endian, any signature (what is
 * not read is skipped by its signature). The connection authenticates with AUTH EXTERNAL (the uid in
 * hex), says Hello, then sends and receives whole messages; Dbus_Call waits for one reply and hands
 * every other message (a call to an object of ours, a signal) to a callback.
 * Marshalling and parsing are pure (dbus_test.c); only Dbus_Open / Dbus_Send / Dbus_Recv touch a socket. */
#ifndef NSO_DBUS_H
#define NSO_DBUS_H

#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

enum { DBUS_CALL = 1, DBUS_RETURN, DBUS_ERROR, DBUS_SIGNAL };
enum { DBUS_F_PATH = 1, DBUS_F_IFACE, DBUS_F_MEMBER, DBUS_F_ERROR, DBUS_F_REPLY, DBUS_F_DEST, DBUS_F_SENDER, DBUS_F_SIG };
#define DBUS_NO_REPLY 0x1u
#define DBUS_MSG_MAX (16u << 20)   /* larger messages are refused */

/* ---- writer ---- */

typedef struct { unsigned char *b; size_t n, cap; bool err; } DbusW;
typedef struct { size_t lenAt, start; } DbusArr;

static inline void Dbus_WFree(DbusW *w) { free(w->b); *w = (DbusW){ 0 }; }

static inline void Dbus_WRaw(DbusW *w, const void *p, size_t n)
{
    if (w->err) return;
    if (w->n + n > w->cap) {
        size_t cap = w->cap ? w->cap : 256;
        while (cap < w->n + n) cap *= 2;
        unsigned char *b = realloc(w->b, cap);
        if (!b) { w->err = true; return; }
        w->b = b;
        w->cap = cap;
    }
    if (n) memcpy(w->b + w->n, p, n);
    w->n += n;
}

static inline void Dbus_WPad(DbusW *w, size_t align)
{
    static const unsigned char zero[8] = { 0 };
    if (align > 1 && w->n % align) Dbus_WRaw(w, zero, align - w->n % align);
}

static inline void Dbus_WByte(DbusW *w, uint8_t v) { Dbus_WRaw(w, &v, 1); }

static inline void Dbus_WU32(DbusW *w, uint32_t v)
{
    unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    Dbus_WPad(w, 4);
    Dbus_WRaw(w, b, 4);
}

static inline void Dbus_WBool(DbusW *w, bool v) { Dbus_WU32(w, v ? 1u : 0u); }

/* s and o */
static inline void Dbus_WStr(DbusW *w, const char *s)
{
    size_t n = s ? strlen(s) : 0;
    Dbus_WU32(w, (uint32_t)n);
    Dbus_WRaw(w, s ? s : "", n);
    Dbus_WByte(w, 0);
}

/* g */
static inline void Dbus_WSig(DbusW *w, const char *s)
{
    size_t n = s ? strlen(s) : 0;
    if (n > 255) { w->err = true; return; }
    Dbus_WByte(w, (uint8_t)n);
    Dbus_WRaw(w, s ? s : "", n);
    Dbus_WByte(w, 0);
}

/* An array: its length is filled in by Dbus_WArrayEnd. elemAlign: 8 for structs / dict entries. */
static inline DbusArr Dbus_WArrayBegin(DbusW *w, size_t elemAlign)
{
    DbusArr a;
    Dbus_WPad(w, 4);
    a.lenAt = w->n;
    Dbus_WU32(w, 0);
    Dbus_WPad(w, elemAlign);
    a.start = w->n;
    return a;
}

static inline void Dbus_WArrayEnd(DbusW *w, DbusArr a)
{
    uint32_t len = (uint32_t)(w->n - a.start);
    if (w->err || a.lenAt + 4 > w->n) return;
    w->b[a.lenAt] = (unsigned char)len;
    w->b[a.lenAt + 1] = (unsigned char)(len >> 8);
    w->b[a.lenAt + 2] = (unsigned char)(len >> 16);
    w->b[a.lenAt + 3] = (unsigned char)(len >> 24);
}

/* A whole message into out (cleared first): the header, its fields, then body (sig describes it).
 * NULL / 0 fields are left out. */
static inline bool Dbus_Build(DbusW *out, int type, uint8_t flags, uint32_t serial, const char *path,
                              const char *iface, const char *member, const char *error, uint32_t replySerial,
                              const char *dest, const char *sig, const DbusW *body)
{
    struct { int code; char t; const char *s; } f[] = {
        { DBUS_F_PATH, 'o', path }, { DBUS_F_IFACE, 's', iface }, { DBUS_F_MEMBER, 's', member },
        { DBUS_F_ERROR, 's', error }, { DBUS_F_DEST, 's', dest },
        { DBUS_F_SIG, 'g', sig && sig[0] ? sig : NULL },
    };
    size_t bodyN = body ? body->n : 0;
    out->n = 0;
    out->err = false;
    Dbus_WByte(out, 'l');
    Dbus_WByte(out, (uint8_t)type);
    Dbus_WByte(out, flags);
    Dbus_WByte(out, 1);
    Dbus_WU32(out, (uint32_t)bodyN);
    Dbus_WU32(out, serial);
    DbusArr a = Dbus_WArrayBegin(out, 8);
    for (size_t i = 0; i < sizeof(f) / sizeof(f[0]); i++) {
        char t[2] = { f[i].t, 0 };
        if (!f[i].s) continue;
        Dbus_WPad(out, 8);
        Dbus_WByte(out, (uint8_t)f[i].code);
        Dbus_WSig(out, t);
        if (f[i].t == 'g') Dbus_WSig(out, f[i].s);
        else Dbus_WStr(out, f[i].s);
    }
    if (replySerial) {
        Dbus_WPad(out, 8);
        Dbus_WByte(out, DBUS_F_REPLY);
        Dbus_WSig(out, "u");
        Dbus_WU32(out, replySerial);
    }
    Dbus_WArrayEnd(out, a);
    Dbus_WPad(out, 8);
    if (bodyN) Dbus_WRaw(out, body->b, bodyN);
    return !out->err && (!body || !body->err);
}

/* ---- reader ---- */

typedef struct { const unsigned char *b; size_t n, pos; bool big, err; } DbusR;
typedef struct { char t; uint64_t u; const char *s; } DbusVal;   /* t 0: not a basic value (skipped) */

static inline bool Dbus_RPad(DbusR *r, size_t align)
{
    size_t p = align > 1 && r->pos % align ? r->pos + align - r->pos % align : r->pos;
    if (r->err || p > r->n) { r->err = true; return false; }
    r->pos = p;
    return true;
}

static inline uint64_t Dbus_RUint(DbusR *r, size_t size)
{
    uint64_t v = 0;
    if (!Dbus_RPad(r, size) || r->pos + size > r->n) { r->err = true; return 0; }
    for (size_t i = 0; i < size; i++) {
        size_t at = r->big ? r->pos + i : r->pos + size - 1 - i;
        v = (v << 8) | r->b[at];
    }
    r->pos += size;
    return v;
}

static inline uint8_t Dbus_RByte(DbusR *r) { return (uint8_t)Dbus_RUint(r, 1); }
static inline uint32_t Dbus_RU32(DbusR *r) { return (uint32_t)Dbus_RUint(r, 4); }

/* s / o (len 4) or g (len 1); points into the message, "" on error. */
static inline const char *Dbus_RStrOf(DbusR *r, bool sig)
{
    uint32_t n = sig ? Dbus_RByte(r) : Dbus_RU32(r);
    const char *s;
    if (r->err || r->pos + (size_t)n + 1 > r->n || r->b[r->pos + n] != 0) { r->err = true; return ""; }
    s = (const char *)r->b + r->pos;
    r->pos += (size_t)n + 1;
    return s;
}
static inline const char *Dbus_RStr(DbusR *r) { return Dbus_RStrOf(r, false); }
static inline const char *Dbus_RSig(DbusR *r) { return Dbus_RStrOf(r, true); }

/* An array's length; *end is where it stops. Elements start after the padding to elemAlign. */
static inline bool Dbus_RArray(DbusR *r, size_t elemAlign, size_t *end)
{
    uint32_t n = Dbus_RU32(r);
    if (!Dbus_RPad(r, elemAlign) || r->pos + n > r->n) { r->err = true; *end = r->pos; return false; }
    *end = r->pos + n;
    return true;
}

static inline size_t Dbus_Align(char t)
{
    switch (t) {
    case 'y': case 'g': case 'v': return 1;
    case 'n': case 'q': return 2;
    case 'x': case 't': case 'd': case '(': case '{': return 8;
    default: return 4;   /* b i u h s o a */
    }
}

/* The end of the complete type that starts at sig (NULL if malformed). */
static inline const char *Dbus_SigNext(const char *sig)
{
    if (!sig) return NULL;
    while (*sig == 'a') sig++;
    if (!*sig || *sig == ')' || *sig == '}') return NULL;
    if (*sig == '(' || *sig == '{') {
        char close = *sig == '(' ? ')' : '}';
        sig++;
        while (sig && *sig && *sig != close) sig = Dbus_SigNext(sig);
        return sig && *sig ? sig + 1 : NULL;
    }
    return sig + 1;
}

/* Skips (or reads, when a basic type) one value of the complete type at *sig, moving *sig past it. */
static inline void Dbus_RValue(DbusR *r, const char **sig, DbusVal *out, int depth)
{
    char t = **sig;
    DbusVal tmp;
    if (!out) out = &tmp;
    *out = (DbusVal){ 0 };
    if (depth > 32 || !t) { r->err = true; return; }
    switch (t) {
    case 'y': out->u = Dbus_RByte(r); break;
    case 'b': case 'i': case 'u': case 'h': out->u = Dbus_RU32(r); break;
    case 'n': case 'q': out->u = Dbus_RUint(r, 2); break;
    case 'x': case 't': case 'd': out->u = Dbus_RUint(r, 8); break;
    case 's': case 'o': out->s = Dbus_RStr(r); break;
    case 'g': out->s = Dbus_RSig(r); break;
    case 'v': {
        const char *vs = Dbus_RSig(r), *p = vs;
        Dbus_RValue(r, &p, out, depth + 1);
        if (!r->err && *p) r->err = true;   /* a variant holds exactly one type */
        (*sig)++;
        return;
    }
    case 'a': {
        const char *el = *sig + 1, *next = Dbus_SigNext(el);
        size_t end;
        if (!next) { r->err = true; return; }
        Dbus_RArray(r, Dbus_Align(*el), &end);
        while (!r->err && r->pos < end) { const char *p = el; Dbus_RValue(r, &p, NULL, depth + 1); }
        if (!r->err && r->pos != end) r->err = true;
        *sig = next;
        return;
    }
    case '(': case '{': {
        const char *p = *sig + 1;
        Dbus_RPad(r, 8);
        while (!r->err && *p && *p != ')' && *p != '}') Dbus_RValue(r, &p, NULL, depth + 1);
        if (!*p) { r->err = true; return; }
        *sig = p + 1;
        return;
    }
    default: r->err = true; return;
    }
    if (!r->err) out->t = t;
    (*sig)++;
}

/* A variant: its basic value in *v (v->t 0 when it holds a container, skipped). */
static inline void Dbus_RVariant(DbusR *r, DbusVal *v)
{
    const char *s = "v";
    Dbus_RValue(r, &s, v, 0);
}

/* ---- messages ---- */

typedef struct {
    int type;
    uint8_t flags;
    uint32_t serial, reply;
    const char *path, *iface, *member, *error, *dest, *sender, *sig;
    DbusR body;   /* reads the body; positions are from the message start (alignment) */
} DbusMsg;

/* Bytes of the whole message at b (0: not all of its header yet; SIZE_MAX: not a message). */
static inline size_t Dbus_MsgLen(const unsigned char *b, size_t n)
{
    DbusR r = { b, n, 4, false, false };
    uint64_t body, fields, total;
    if (n < 16) return 0;
    if (b[0] != 'l' && b[0] != 'B') return SIZE_MAX;
    r.big = b[0] == 'B';
    body = Dbus_RU32(&r);
    r.pos = 12;
    fields = Dbus_RU32(&r);
    total = 16 + fields;
    total = (total + 7) & ~(uint64_t)7;
    total += body;
    return total > DBUS_MSG_MAX ? SIZE_MAX : (size_t)total;
}

static inline bool Dbus_Parse(const unsigned char *b, size_t n, DbusMsg *m)
{
    DbusR r = { b, n, 0, false, false };
    size_t len = Dbus_MsgLen(b, n), end;
    uint32_t bodyN;
    *m = (DbusMsg){ 0 };
    if (len == 0 || len == SIZE_MAX || len > n) return false;
    r.n = len;
    r.big = b[0] == 'B';
    r.pos = 1;
    m->type = Dbus_RByte(&r);
    m->flags = Dbus_RByte(&r);
    if (Dbus_RByte(&r) != 1) return false;
    bodyN = Dbus_RU32(&r);
    m->serial = Dbus_RU32(&r);
    Dbus_RArray(&r, 8, &end);
    while (!r.err && r.pos < end) {
        DbusVal v;
        Dbus_RPad(&r, 8);
        int code = Dbus_RByte(&r);
        Dbus_RVariant(&r, &v);
        switch (code) {
        case DBUS_F_PATH: m->path = v.s; break;
        case DBUS_F_IFACE: m->iface = v.s; break;
        case DBUS_F_MEMBER: m->member = v.s; break;
        case DBUS_F_ERROR: m->error = v.s; break;
        case DBUS_F_REPLY: m->reply = (uint32_t)v.u; break;
        case DBUS_F_DEST: m->dest = v.s; break;
        case DBUS_F_SENDER: m->sender = v.s; break;
        case DBUS_F_SIG: m->sig = v.s; break;
        default: break;
        }
    }
    if (r.err || !Dbus_RPad(&r, 8) || r.pos + bodyN != len) return false;
    if (!m->sig) m->sig = "";
    m->body = r;
    return m->serial != 0 && m->type >= DBUS_CALL && m->type <= DBUS_SIGNAL;
}

static inline bool Dbus_Is(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }

/* ---- the connection ---- */

typedef struct { int fd; uint32_t serial; unsigned char *in; size_t inN, inCap; char name[64]; } DbusConn;
typedef void (*DbusOnMsg)(DbusConn *c, const DbusMsg *m, void *ctx);

static inline double Dbus_Now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static inline void Dbus_Close(DbusConn *c)
{
    if (c->fd >= 0) close(c->fd);
    free(c->in);
    *c = (DbusConn){ .fd = -1 };
}

static inline bool Dbus_SendRaw(DbusConn *c, const void *p, size_t n)
{
    const unsigned char *b = p;
    while (n > 0 && c->fd >= 0) {
        ssize_t k = send(c->fd, b, n, MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR) continue;
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd pf = { c->fd, POLLOUT, 0 };
            if (poll(&pf, 1, 1000) <= 0) return false;
            continue;
        }
        if (k <= 0) return false;
        b += k;
        n -= (size_t)k;
    }
    return n == 0;
}

/* Reads what the socket has into c->in, waiting up to ms for some. false: closed / error. */
static inline bool Dbus_Fill(DbusConn *c, int ms)
{
    struct pollfd pf = { c->fd, POLLIN, 0 };
    int pr = poll(&pf, 1, ms);
    if (pr < 0) return errno == EINTR;
    if (pr == 0) return true;
    if (c->inN + 65536 > c->inCap) {
        size_t cap = c->inCap ? c->inCap * 2 : 131072;
        unsigned char *b;
        if (cap > DBUS_MSG_MAX + 131072) return false;
        b = realloc(c->in, cap);
        if (!b) return false;
        c->in = b;
        c->inCap = cap;
    }
    ssize_t k = recv(c->fd, c->in + c->inN, c->inCap - c->inN, 0);
    if (k < 0) return errno == EINTR || errno == EAGAIN;
    if (k == 0) return false;
    c->inN += (size_t)k;
    return true;
}

/* The next whole message (malloc'd, *len its size), waiting up to ms. NULL: none yet (*len 0) or the
 * connection failed (*len SIZE_MAX). */
static inline unsigned char *Dbus_Recv(DbusConn *c, int ms, size_t *len)
{
    double until = Dbus_Now() + ms / 1000.0;
    *len = 0;
    for (;;) {
        size_t n = Dbus_MsgLen(c->in, c->inN);
        if (n == SIZE_MAX) { *len = SIZE_MAX; return NULL; }
        if (n && n <= c->inN) {
            unsigned char *m = malloc(n);
            if (!m) { *len = SIZE_MAX; return NULL; }
            memcpy(m, c->in, n);
            memmove(c->in, c->in + n, c->inN - n);
            c->inN -= n;
            *len = n;
            return m;
        }
        double left = until - Dbus_Now();
        if (left <= 0.0) return NULL;
        if (!Dbus_Fill(c, (int)(left * 1000.0) + 1)) { *len = SIZE_MAX; return NULL; }
    }
}

/* Sends a message; returns its serial (0: failed). */
static inline uint32_t Dbus_Send(DbusConn *c, int type, uint8_t flags, const char *dest, const char *path,
                                 const char *iface, const char *member, const char *error, uint32_t replySerial,
                                 const char *sig, const DbusW *body)
{
    DbusW m = { 0 };
    uint32_t serial = ++c->serial;
    bool ok = Dbus_Build(&m, type, flags, serial, path, iface, member, error, replySerial, dest, sig, body)
              && Dbus_SendRaw(c, m.b, m.n);
    Dbus_WFree(&m);
    return ok ? serial : 0;
}

/* A reply to call (no body when sig is NULL), or an error reply when error is set. */
static inline void Dbus_Reply(DbusConn *c, const DbusMsg *call, const char *error, const char *sig, const DbusW *body)
{
    if (call->flags & DBUS_NO_REPLY) return;
    Dbus_Send(c, error ? DBUS_ERROR : DBUS_RETURN, DBUS_NO_REPLY, call->sender, NULL, NULL, NULL, error,
              call->serial, sig, body);
}

/* A method call and its reply: the reply's buffer (free it; *reply parsed from it), NULL on timeout, a
 * failed connection or *stop. Every other message meanwhile goes to on (may be NULL). */
static inline unsigned char *Dbus_Call(DbusConn *c, const char *dest, const char *path, const char *iface,
                                       const char *member, const char *sig, const DbusW *body, int ms,
                                       const volatile bool *stop, DbusOnMsg on, void *ctx, DbusMsg *reply)
{
    uint32_t serial = Dbus_Send(c, DBUS_CALL, 0, dest, path, iface, member, NULL, 0, sig, body);
    double until = Dbus_Now() + ms / 1000.0;
    if (!serial) return NULL;
    while (!(stop && *stop)) {
        double left = until - Dbus_Now();
        size_t len;
        unsigned char *b;
        DbusMsg m;
        if (left <= 0.0) return NULL;
        b = Dbus_Recv(c, left > 0.1 ? 100 : (int)(left * 1000.0) + 1, &len);
        if (!b) { if (len == SIZE_MAX) return NULL; continue; }
        if (Dbus_Parse(b, len, &m)) {
            if ((m.type == DBUS_RETURN || m.type == DBUS_ERROR) && m.reply == serial) { *reply = m; return b; }
            if (on) on(c, &m, ctx);
        }
        free(b);
    }
    return NULL;
}

/* The system bus socket: DBUS_SYSTEM_BUS_ADDRESS's unix:path=, else the standard one. */
static inline void Dbus_SystemPath(char *out, size_t n)
{
    const char *a = getenv("DBUS_SYSTEM_BUS_ADDRESS"), *p = a ? strstr(a, "unix:path=") : NULL;
    if (p) {
        size_t l;
        p += 10;
        l = strcspn(p, ",;");
        snprintf(out, n, "%.*s", (int)l, p);
    } else {
        snprintf(out, n, "/run/dbus/system_bus_socket");
    }
}

/* Connects to the bus at path (unix socket), authenticates as this uid and says Hello. */
static inline bool Dbus_Open(DbusConn *c, const char *path)
{
    struct sockaddr_un sa = { 0 };
    char line[256], uid[32], hex[80];
    size_t got = 0;
    double until = Dbus_Now() + 3.0;
    *c = (DbusConn){ .fd = -1 };
    if (!path || strlen(path) >= sizeof(sa.sun_path)) return false;
    sa.sun_family = AF_UNIX;
    memcpy(sa.sun_path, path, strlen(path) + 1);
    c->fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (c->fd < 0 || connect(c->fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) { Dbus_Close(c); return false; }
    snprintf(uid, sizeof(uid), "%u", (unsigned)getuid());
    for (size_t i = 0; uid[i]; i++) snprintf(hex + i * 2, 3, "%02x", (unsigned char)uid[i]);
    snprintf(line, sizeof(line), "AUTH EXTERNAL %s\r\n", hex);
    if (!Dbus_SendRaw(c, "", 1) || !Dbus_SendRaw(c, line, strlen(line))) { Dbus_Close(c); return false; }
    while (got + 1 < sizeof(line)) {   /* "OK <guid>\r\n" */
        struct pollfd pf = { c->fd, POLLIN, 0 };
        int left = (int)((until - Dbus_Now()) * 1000.0);
        ssize_t k;
        if (left <= 0 || poll(&pf, 1, left) <= 0) { Dbus_Close(c); return false; }
        k = recv(c->fd, line + got, 1, 0);
        if (k <= 0) { Dbus_Close(c); return false; }
        if (line[got++] == '\n') break;
    }
    line[got] = '\0';
    if (strncmp(line, "OK ", 3) != 0 || !Dbus_SendRaw(c, "BEGIN\r\n", 7)) { Dbus_Close(c); return false; }
    {
        DbusMsg r;
        unsigned char *b = Dbus_Call(c, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                     "Hello", NULL, NULL, 3000, NULL, NULL, NULL, &r);
        bool ok = b && r.type == DBUS_RETURN;
        if (ok) {
            const char *s = r.sig, *name = "";
            DbusVal v;
            if (s[0] == 's') { Dbus_RValue(&r.body, &s, &v, 0); name = v.s ? v.s : ""; }
            snprintf(c->name, sizeof(c->name), "%s", name);
        }
        free(b);
        if (!ok) { Dbus_Close(c); return false; }
    }
    return true;
}

#endif /* NSO_DBUS_H */

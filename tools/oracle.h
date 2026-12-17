/* oracle.h - the pure parts of tools/oracle.c (no raylib, no I/O): input lines, TASVideos .fm2 rows,
 * and the NES sound registers decoded into per-channel parameters. Tested by src/oracle_test.c. */
#ifndef NSO_ORACLE_H
#define NSO_ORACLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* NES pad bits in FM2 / input-log order: "RLDUTSBA" (T = Start, S = Select). */
enum { ORA_R = 0x80, ORA_L = 0x40, ORA_D = 0x20, ORA_U = 0x10, ORA_T = 0x08, ORA_S = 0x04, ORA_B = 0x02, ORA_A = 0x01 };
#define ORA_CPU_HZ 1789772.7272727   /* NTSC 2A03: 236.25 MHz / 11 / 12 */

/* Eight pad characters "RLDUTSBA", '.' or ' ' = released, any other = pressed; -1 if not 8 long. */
static inline int Ora_PadBits(const char *s, size_t n)
{
    static const uint8_t bit[8] = { ORA_R, ORA_L, ORA_D, ORA_U, ORA_T, ORA_S, ORA_B, ORA_A };
    int v = 0;
    if (!s || n != 8) return -1;
    for (int i = 0; i < 8; i++)
        if (s[i] != '.' && s[i] != ' ') v |= bit[i];
    return v;
}

/* One input-log line (one frame): "RLDUTSBA" for player 1, optionally "|RLDUTSBA" for player 2.
 * '#' starts a comment line. Returns 1 for a frame, 0 for a comment or empty line, -1 when malformed. */
static inline int Ora_InputLine(const char *line, uint8_t *p1, uint8_t *p2)
{
    size_t n = strcspn(line, "\r\n");
    if (n == 0 || line[0] == '#') return 0;
    const char *bar = memchr(line, '|', n);
    int a = Ora_PadBits(line, bar ? (size_t)(bar - line) : n), b = 0;
    if (bar) b = Ora_PadBits(bar + 1, n - (size_t)(bar + 1 - line));
    if (a < 0 || b < 0) return -1;
    *p1 = (uint8_t)a;
    *p2 = (uint8_t)b;
    return 1;
}

/* One .fm2 input row: "|commands|port0|port1|port2|". Returns 1 for a frame, 0 for a header line,
 * -1 when malformed. A soft or hard reset command is reported through *reset. */
static inline int Ora_Fm2Line(const char *line, uint8_t *p1, uint8_t *p2, bool *reset)
{
    size_t n = strcspn(line, "\r\n");
    if (n == 0 || line[0] != '|') return 0;
    const char *f[4] = { 0 };
    size_t len[4] = { 0 };
    const char *s = line + 1, *end = line + n;
    for (int i = 0; i < 4 && s <= end; i++) {
        const char *bar = memchr(s, '|', (size_t)(end - s));
        if (!bar) return -1;
        f[i] = s;
        len[i] = (size_t)(bar - s);
        s = bar + 1;
    }
    if (!f[2]) return -1;
    int cmd = 0;
    for (size_t i = 0; i < len[0]; i++) {
        if (f[0][i] < '0' || f[0][i] > '9') return -1;
        cmd = cmd * 10 + (f[0][i] - '0');
    }
    int a = len[1] ? Ora_PadBits(f[1], len[1]) : 0, b = len[2] ? Ora_PadBits(f[2], len[2]) : 0;
    if (a < 0 || b < 0) return -1;
    *p1 = (uint8_t)a;
    *p2 = (uint8_t)b;
    *reset = (cmd & 3) != 0;
    return 1;
}

/* The sound registers as the CPU last wrote them, and what they set. */
typedef struct { uint8_t reg[0x18]; bool written[0x18]; } OraApuRegs;

static inline bool Ora_IsSoundReg(uint16_t addr)
{
    return addr >= 0x4000 && addr <= 0x4017 && addr != 0x4014 && addr != 0x4016;
}

static inline void Ora_ApuWrite(OraApuRegs *r, uint16_t addr, uint8_t value)
{
    if (!Ora_IsSoundReg(addr)) return;
    r->reg[addr - 0x4000] = value;
    r->written[addr - 0x4000] = true;
}

/* Channel parameters (NESdev APU reference). freq_hz is derived from the period with the same
 * formula on both sides, so equal periods give equal frequencies to the last bit. */
typedef struct {
    int enabled;        /* $4015 bit */
    int period;         /* raw timer period (noise: table entry, DMC: rate in CPU cycles) */
    double freq_hz;     /* pulse: CPU/(16(p+1)); triangle: CPU/(32(p+1)); noise: CPU/p; DMC: CPU/rate */
    int duty;           /* pulse 0-3 */
    int volume;         /* constant volume / envelope period 0-15 (DMC: $4011 load) */
    int constant;       /* 1 = constant volume, 0 = envelope */
    int halt;           /* length counter halt / envelope loop (triangle: control flag) */
    int length_index;   /* the 5-bit length load index of the last length write */
    int sweep;          /* pulse $4001 raw (enable, period, negate, shift) */
    int linear;         /* triangle linear counter reload */
    int mode;           /* noise short mode, DMC loop */
    int addr, len;      /* DMC sample address and length in bytes */
} OraChannel;

enum { ORA_PULSE1, ORA_PULSE2, ORA_TRIANGLE, ORA_NOISE, ORA_DMC, ORA_CHANNELS };
static const char *const ora_channel_name[ORA_CHANNELS] = { "pulse 1", "pulse 2", "triangle", "noise", "DMC" };

static inline void Ora_Decode(const OraApuRegs *r, OraChannel ch[ORA_CHANNELS], int *frame_mode)
{
    static const int noise_period[16] = { 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 };
    static const int dmc_rate[16] = { 428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54 };
    const uint8_t *g = r->reg;
    memset(ch, 0, sizeof(OraChannel) * ORA_CHANNELS);
    for (int i = 0; i < 2; i++) {
        const uint8_t *p = g + 4 * i;
        OraChannel *c = &ch[i];
        c->enabled = (g[0x15] >> i) & 1;
        c->period = p[2] | ((p[3] & 7) << 8);
        c->freq_hz = ORA_CPU_HZ / (16.0 * (c->period + 1));
        c->duty = p[0] >> 6;
        c->halt = (p[0] >> 5) & 1;
        c->constant = (p[0] >> 4) & 1;
        c->volume = p[0] & 15;
        c->sweep = p[1];
        c->length_index = p[3] >> 3;
    }
    OraChannel *t = &ch[ORA_TRIANGLE];
    t->enabled = (g[0x15] >> 2) & 1;
    t->period = g[0x0a] | ((g[0x0b] & 7) << 8);
    t->freq_hz = ORA_CPU_HZ / (32.0 * (t->period + 1));
    t->halt = g[0x08] >> 7;
    t->linear = g[0x08] & 0x7f;
    t->length_index = g[0x0b] >> 3;
    OraChannel *n = &ch[ORA_NOISE];
    n->enabled = (g[0x15] >> 3) & 1;
    n->period = noise_period[g[0x0e] & 15];
    n->freq_hz = ORA_CPU_HZ / n->period;
    n->mode = g[0x0e] >> 7;
    n->halt = (g[0x0c] >> 5) & 1;
    n->constant = (g[0x0c] >> 4) & 1;
    n->volume = g[0x0c] & 15;
    n->length_index = g[0x0f] >> 3;
    OraChannel *d = &ch[ORA_DMC];
    d->enabled = (g[0x15] >> 4) & 1;
    d->period = dmc_rate[g[0x10] & 15];
    d->freq_hz = ORA_CPU_HZ / d->period;
    d->mode = (g[0x10] >> 6) & 1;
    d->volume = g[0x11] & 0x7f;
    d->addr = 0xC000 + g[0x12] * 64;
    d->len = g[0x13] * 16 + 1;
    *frame_mode = g[0x17] >> 7;
}

/* The first parameter where two decoded channels differ: its name, or NULL when equal. */
static inline const char *Ora_ChannelDiff(const OraChannel *a, const OraChannel *b, double *va, double *vb)
{
#define ORA_CMP(f) if (a->f != b->f) { *va = (double)a->f; *vb = (double)b->f; return #f; }
    ORA_CMP(enabled) ORA_CMP(period) ORA_CMP(freq_hz) ORA_CMP(duty) ORA_CMP(volume) ORA_CMP(constant)
    ORA_CMP(halt) ORA_CMP(length_index) ORA_CMP(sweep) ORA_CMP(linear) ORA_CMP(mode) ORA_CMP(addr) ORA_CMP(len)
#undef ORA_CMP
    return NULL;
}

/* Mesen trace pixels: two characters per pixel from this alphabet, value = hi * 64 + lo (0-511:
 * NES colour 0-63 plus the emphasis bits << 6). -1 for a character outside it. */
static const char ora_b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static inline int Ora_B64(char c)
{
    const char *p = c ? strchr(ora_b64, c) : NULL;
    return p ? (int)(p - ora_b64) : -1;
}

#endif

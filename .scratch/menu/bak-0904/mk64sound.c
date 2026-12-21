/* NSO glue for the game's own audio driver (C23).
 *
 * The driver itself (sequence player, notes, envelopes, synthesis, the RSP
 * audio mixer) is the game's src/audio code, compiled from the user's own
 * SpaghettiKart checkout by mk64intro's build; nothing of it is copied here.
 * This file gives it what the platform used to give it: resources out of
 * mk64.o2r, single-thread message queues, and the game-side sound request
 * layer (which sound goes to which sound-player channel). No libultraship,
 * no SDL, no OpenGL. */
#include "libultraship.h"
#include "macros.h"
#include "audio/internal.h"
#include "audio/load.h"
#include "audio/port_eu.h"
#include "audio/data.h"
#include "mk64sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- OS layer, single threaded ------------------------------------------------------------ */

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, int32_t count) {
    mq->validCount = 0;
    mq->first = 0;
    mq->msgCount = count;
    mq->msg = msg;
}

int32_t osSendMesg(OSMesgQueue *mq, OSMesg msg, [[maybe_unused]] int32_t flag) {
    if (mq->msgCount <= 0 || mq->validCount >= mq->msgCount) {
        return -1;
    }
    mq->msg[(mq->first + mq->validCount) % mq->msgCount] = msg;
    mq->validCount++;
    return 0;
}

int32_t osRecvMesg(OSMesgQueue *mq, OSMesg *msg, [[maybe_unused]] int32_t flag) {
    if (mq->validCount == 0) {
        return -1; /* nothing else runs, so blocking would never end */
    }
    if (msg != nullptr) {
        *msg = mq->msg[mq->first];
    }
    mq->first = (mq->first + 1) % mq->msgCount;
    mq->validCount--;
    return 0;
}

static uint32_t os_count;
uint32_t osGetCount(void) { return os_count += 0x9C40; }
uint32_t osAiGetLength(void) { return 0; }
int32_t osAiSetFrequency(uint32_t f) { return (int32_t)f; }
int32_t osAiSetNextBuffer([[maybe_unused]] void *buf, [[maybe_unused]] uint32_t size) { return 0; }
void osInvalDCache([[maybe_unused]] void *p, [[maybe_unused]] int32_t n) {}
void osWritebackDCacheAll(void) {}
int32_t osPiStartDma([[maybe_unused]] OSIoMesg *m, [[maybe_unused]] int32_t pri, [[maybe_unused]] int32_t dir,
                     uintptr_t devAddr, void *vAddr, size_t n, OSMesgQueue *mq) {
    memcpy(vAddr, (const void *)devAddr, n);
    if (mq != nullptr) {
        osSendMesg(mq, OS_MESG_32(0), OS_MESG_NOBLOCK);
    }
    return 0;
}

float CVarGetFloat([[maybe_unused]] const char *name, float def) { return def; }
int32_t CVarGetInteger([[maybe_unused]] const char *name, int32_t def) { return def; }

/* Player volumes are 127 everywhere this program goes (func_800C36C4 with 0x7F). */
void audio_set_player_volume([[maybe_unused]] u8 player, [[maybe_unused]] f32 volume) {}

/* ---- resources out of mk64.o2r ------------------------------------------------------------ */

enum { OTR_HEADER = 64, MAX_SEQS = 512, MAX_BANKS = 256, MAX_SAMPLES = 512 };

typedef struct {
    const unsigned char *p, *end;
    bool bad;
} Reader;

static uint32_t rd_u32(Reader *r) {
    if (r->end - r->p < 4) { r->bad = true; r->p = r->end; return 0; }
    uint32_t v = (uint32_t)r->p[0] | ((uint32_t)r->p[1] << 8) | ((uint32_t)r->p[2] << 16) | ((uint32_t)r->p[3] << 24);
    r->p += 4;
    return v;
}
static uint8_t rd_u8(Reader *r) {
    if (r->p >= r->end) { r->bad = true; return 0; }
    return *r->p++;
}
static int16_t rd_s16(Reader *r) {
    if (r->end - r->p < 2) { r->bad = true; r->p = r->end; return 0; }
    int16_t v = (int16_t)((uint16_t)r->p[0] | ((uint16_t)r->p[1] << 8));
    r->p += 2;
    return v;
}
static float rd_f32(Reader *r) {
    uint32_t u = rd_u32(r);
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}
/* Length-prefixed string into buf ("__OTR__" prefixes are dropped). */
static void rd_str(Reader *r, char *buf, size_t cap) {
    uint32_t n = rd_u32(r);
    if ((size_t)(r->end - r->p) < n) { r->bad = true; n = (uint32_t)(r->end - r->p); }
    size_t k = n < cap - 1 ? n : cap - 1;
    memcpy(buf, r->p, k);
    buf[k] = 0;
    r->p += n;
    if (strncmp(buf, "__OTR__", 7) == 0) {
        memmove(buf, buf + 7, strlen(buf + 7) + 1);
    }
}

static SoundFiles files;
static char *seq_names[MAX_SEQS];
static struct AudioSequenceData *seqs[MAX_SEQS];
static char *bank_names[MAX_BANKS];
static struct CtlEntry *banks[MAX_BANKS];
static struct { char *name; struct AudioBankSample *s; } samples[MAX_SAMPLES];
static int sample_count;

static bool open_resource(const char *name, unsigned char **data, Reader *r) {
    size_t size = 0;
    *data = files.read(files.ctx, name, &size);
    if (*data == nullptr || size < OTR_HEADER) {
        free(*data);
        *data = nullptr;
        return false;
    }
    r->p = *data + OTR_HEADER;
    r->end = *data + size;
    r->bad = false;
    return true;
}

static struct AudioBankSample *load_sample(const char *name) {
    for (int i = 0; i < sample_count; i++) {
        if (strcmp(samples[i].name, name) == 0) {
            return samples[i].s;
        }
    }
    unsigned char *data;
    Reader r;
    if (sample_count >= MAX_SAMPLES || !open_resource(name, &data, &r)) {
        fprintf(stderr, "mk64 sound: sample %s missing\n", name);
        return nullptr;
    }
    struct AudioBankSample *s = calloc(1, sizeof *s);
    struct AdpcmLoop *loop = calloc(1, sizeof *loop);
    struct AdpcmBook *book = calloc(1, sizeof *book);
    loop->start = rd_u32(&r);
    loop->end = rd_u32(&r);
    loop->count = rd_u32(&r);
    loop->pad = rd_u32(&r);
    uint32_t n = rd_u32(&r);
    if (n > 0) {
        loop->state = calloc(n < 16 ? 16 : n, sizeof(s16));
        for (uint32_t i = 0; i < n; i++) loop->state[i] = rd_s16(&r);
    }
    book->order = (s32)rd_u32(&r);
    book->npredictors = (s32)rd_u32(&r);
    n = rd_u32(&r);
    book->book = calloc(n ? n : 1, sizeof(s16));
    for (uint32_t i = 0; i < n; i++) book->book[i] = rd_s16(&r);
    uint32_t bytes = rd_u32(&r);
    if ((size_t)(r.end - r.p) < bytes) { r.bad = true; bytes = (uint32_t)(r.end - r.p); }
    s->sampleAddr = malloc(bytes + 32);
    memcpy(s->sampleAddr, r.p, bytes);
    memset(s->sampleAddr + bytes, 0, 32);
    s->sampleSize = bytes;
    s->loop = loop;
    s->book = book;
    s->loaded = 1;
    if (r.bad) fprintf(stderr, "mk64 sound: sample %s is short\n", name);
    free(data);
    samples[sample_count].name = strdup(name);
    samples[sample_count].s = s;
    sample_count++;
    return s;
}

/* Envelopes in banks are kept byte swapped, the way the driver reads them (BSWAP16 in adsr_update). */
static struct AdsrEnvelope *read_envelope(Reader *r) {
    uint32_t n = rd_u32(r);
    if (n == 0) return nullptr;
    struct AdsrEnvelope *e = calloc(n, sizeof *e);
    for (uint32_t i = 0; i < n; i++) {
        u16 delay = (u16)rd_s16(r); /* BSWAP16 reads its argument twice */
        u16 arg = (u16)rd_s16(r);
        e[i].delay = (s16)BSWAP16(delay);
        e[i].arg = (s16)BSWAP16(arg);
    }
    return e;
}

static void read_sound(Reader *r, struct AudioBankSound *snd) {
    char name[256];
    rd_str(r, name, sizeof name);
    snd->sample = name[0] ? load_sample(name) : nullptr;
    snd->tuning = rd_f32(r);
}

static struct CtlEntry *parse_bank(const char *name) {
    unsigned char *data;
    Reader r;
    if (!open_resource(name, &data, &r)) return nullptr;
    struct CtlEntry *c = calloc(1, sizeof *c);
    c->bankId = (u8)rd_u32(&r);
    uint32_t ni = rd_u32(&r);
    c->instruments = calloc(ni ? ni : 1, sizeof *c->instruments);
    for (uint32_t i = 0; i < ni && !r.bad; i++) {
        if (!rd_u8(&r)) continue;
        struct Instrument *in = calloc(1, sizeof *in);
        in->loaded = 1;
        in->releaseRate = rd_u8(&r);
        in->normalRangeLo = rd_u8(&r);
        in->normalRangeHi = rd_u8(&r);
        in->envelope = read_envelope(&r);
        uint32_t flags = rd_u32(&r);
        if (flags & 1) read_sound(&r, &in->lowNotesSound);
        if (flags & 2) read_sound(&r, &in->normalNotesSound);
        if (flags & 4) read_sound(&r, &in->highNotesSound);
        c->instruments[i] = in;
    }
    uint32_t nd = rd_u32(&r);
    c->drums = calloc(nd ? nd : 1, sizeof *c->drums);
    for (uint32_t i = 0; i < nd && !r.bad; i++) {
        struct Drum *d = calloc(1, sizeof *d);
        d->releaseRate = rd_u8(&r);
        d->pan = rd_u8(&r);
        d->loaded = 1;
        d->envelope = read_envelope(&r);
        read_sound(&r, &d->sound);
        c->drums[i] = d;
    }
    c->numInstruments = (u8)ni;
    c->numDrums = (u8)nd;
    if (r.bad) fprintf(stderr, "mk64 sound: bank %s is short\n", name);
    free(data);
    return c;
}

static int bank_id_by_name(const char *name) {
    for (int i = 0; i < MAX_BANKS; i++) {
        if (bank_names[i] != nullptr && strcmp(bank_names[i], name) == 0) return i;
    }
    return 0;
}

struct CtlEntry *GameEngine_LoadBank(uint8_t bankId) {
    if (banks[bankId] == nullptr && bank_names[bankId] != nullptr) {
        banks[bankId] = parse_bank(bank_names[bankId]);
    }
    return banks[bankId];
}
uint8_t GameEngine_IsBankLoaded(uint8_t bankId) { return GameEngine_LoadBank(bankId) != nullptr; }
void GameEngine_UnloadBank([[maybe_unused]] uint8_t bankId) {} /* parsed banks stay cached */

struct AudioSequenceData *GameEngine_LoadSequence(uint8_t seqId) {
    if (seqs[seqId] != nullptr || seq_names[seqId] == nullptr) return seqs[seqId];
    unsigned char *data;
    Reader r;
    if (!open_resource(seq_names[seqId], &data, &r)) return nullptr;
    struct AudioSequenceData *s = calloc(1, sizeof *s);
    s->id = (u8)rd_u32(&r);
    s->bankCount = rd_u32(&r);
    s->banks = calloc(s->bankCount ? s->bankCount : 1, 1);
    for (uint32_t i = 0; i < s->bankCount; i++) {
        char name[256];
        rd_str(&r, name, sizeof name);
        s->banks[i] = (u8)bank_id_by_name(name);
    }
    uint32_t n = rd_u32(&r);
    if ((size_t)(r.end - r.p) < n) { r.bad = true; n = (uint32_t)(r.end - r.p); }
    s->data = calloc(n + 16, 1);
    memcpy(s->data, r.p, n);
    if (r.bad) fprintf(stderr, "mk64 sound: sequence %s is short\n", seq_names[seqId]);
    free(data);
    seqs[seqId] = s;
    return s;
}
uint32_t GameEngine_GetSequenceCount(void) { return MAX_SEQS; }
uint8_t GameEngine_IsSequenceLoaded(uint8_t seqId) { return GameEngine_LoadSequence(seqId) != nullptr; }
void GameEngine_UnloadSequence([[maybe_unused]] uint8_t seqId) {}

/* Index every bank and sequence by the id inside its header. */
static void index_resources(void) {
    for (int i = 0; i < files.count; i++) {
        const char *n = files.name(files.ctx, i);
        bool is_bank = strncmp(n, "sound/banks/", 12) == 0;
        bool is_seq = strncmp(n, "sound/sequences/", 16) == 0;
        if (!is_bank && !is_seq) continue;
        unsigned char *data;
        Reader r;
        if (!open_resource(n, &data, &r)) continue;
        uint32_t id = rd_u32(&r);
        free(data);
        if (is_bank && id < MAX_BANKS && bank_names[id] == nullptr) bank_names[id] = strdup(n);
        if (is_seq && id < MAX_SEQS && seq_names[id] == nullptr) seq_names[id] = strdup(n);
    }
}

/* ---- game side: sound requests to sound-player channels (external.c's job) ------------------ */

enum { BANKS = 6, SFX_PLAYER = 2, REQUESTS = 32 };
/* Channels of the sound player per bank, two-player-or-less layout (D_800EA1C0 == 0). */
static const int bank_channels[BANKS] = { 4, 2, 2, 2, 2, 1 };

typedef struct {
    uint32_t bits;
    bool active;
    bool started;
} Slot;

static Slot slots[BANKS][4];
static uint32_t requests[REQUESTS];
static int request_count;
static struct { float cur, target, step; int left; } bank_fade[BANKS];
static struct { float vol, freq; int8_t reverb, pan; } chan_sent[16]; /* last values sent per channel */

static int first_channel(int bank) {
    int c = 0;
    for (int b = 0; b < bank; b++) c += bank_channels[b];
    return c;
}

static uint32_t priority_of(uint32_t bits) {
    uint32_t p = 0xFF - ((bits >> 8) & 0xFF);
    return p * p * 1444;
}

static void chan_io(int ch, int io, int8_t v) {
    func_800CBBE8(0x06000000u | (SFX_PLAYER << 16) | ((uint32_t)ch << 8) | (uint32_t)io, v);
}

/* Volume, reverb, frequency and pan for a sound with no position (menus). */
static void send_channel_params(int bank, int ch) {
    float vol = bank_fade[bank].cur;
    if (vol != chan_sent[ch].vol) {
        chan_io(ch, 3, (int8_t)(uint8_t)(uint32_t)(vol * 127.0f));
        chan_sent[ch].vol = vol;
    }
    if (chan_sent[ch].reverb != 0) {
        func_800CBBE8(0x05000000u | (SFX_PLAYER << 16) | ((uint32_t)ch << 8), 0);
        chan_sent[ch].reverb = 0;
    }
    if (chan_sent[ch].freq != 1.0f) {
        func_800CBB88(0x04000000u | (SFX_PLAYER << 16) | ((uint32_t)ch << 8), 1.0f);
        chan_sent[ch].freq = 1.0f;
    }
    if (chan_sent[ch].pan != 0x40) {
        func_800CBBE8(0x03000000u | (SFX_PLAYER << 16) | ((uint32_t)ch << 8), 0x40);
        chan_sent[ch].pan = 0x40;
    }
}

static void clear_sound_state(void) {
    memset(slots, 0, sizeof slots);
    request_count = 0;
    for (int b = 0; b < BANKS; b++) {
        bank_fade[b].cur = bank_fade[b].target = 1.0f;
        bank_fade[b].left = 0;
    }
}

void sound_request_sfx(uint32_t bits) {
    if (request_count < REQUESTS) requests[request_count++] = bits;
}

void sound_request_sequence(int player, int seq, int fade_updates) {
    func_800CBBB8(0x82000000u | ((uint32_t)player << 16) | ((uint32_t)seq << 8), (u32)fade_updates);
}

void sound_request_fade_out(int player, int updates) {
    func_800CBBB8(0x83000000u | ((uint32_t)player << 16), (u32)updates);
}

void sound_fade_banks(int frames) {
    for (int b = 0; b < BANKS; b++) {
        if (b == 4) continue; /* the menu voice/sound bank keeps its level */
        bank_fade[b].target = 0.0f;
        bank_fade[b].left = frames * 2;
        bank_fade[b].step = (bank_fade[b].target - bank_fade[b].cur) / (float)bank_fade[b].left;
    }
}

void sound_reset(void) {
    func_800CBBB8(0xF2000000u, 0);                 /* unmute */
    func_800CBBE8(0x46020000u, 0);                 /* sound player variation 0 */
    clear_sound_state();
    sound_request_sequence(SFX_PLAYER, 0, 1);      /* the sound player sequence */
}

void sound_game_frame(void) {
    for (int b = 0; b < BANKS; b++) {
        if (bank_fade[b].left > 0) {
            bank_fade[b].cur += bank_fade[b].step;
            if (--bank_fade[b].left == 0) bank_fade[b].cur = bank_fade[b].target;
        }
    }
    /* new requests take a free channel of their bank, or the lowest priority one */
    for (int i = 0; i < request_count; i++) {
        uint32_t bits = requests[i];
        int bank = (int)(bits >> 28);
        if (bank >= BANKS) continue;
        int best = -1;
        for (int k = 0; k < bank_channels[bank]; k++) {
            if (!slots[bank][k].active) { best = k; break; }
        }
        if (best < 0) {
            uint32_t worst = 0;
            for (int k = 0; k < bank_channels[bank]; k++) {
                uint32_t p = priority_of(slots[bank][k].bits);
                if (p >= worst) { worst = p; best = k; }
            }
            if (priority_of(bits) > worst) continue;
            chan_io(first_channel(bank) + best, 0, 0);
        }
        slots[bank][best] = (Slot){ .bits = bits, .active = true, .started = false };
    }
    request_count = 0;

    for (int b = 0; b < BANKS; b++) {
        for (int k = 0; k < bank_channels[b]; k++) {
            Slot *s = &slots[b][k];
            int ch = first_channel(b) + k;
            if (!s->active) continue;
            struct SequenceChannel *c = gSequencePlayers[SFX_PLAYER].channels[ch];
            if (!s->started) {
                send_channel_params(b, ch);
                chan_io(ch, 0, 1);
                chan_io(ch, 4, (int8_t)(s->bits & 0xFF));
                s->started = true;
            } else if (IS_SEQUENCE_CHANNEL_VALID(c) && (uint8_t)c->soundScriptIO[7] == 0x80) {
                chan_io(ch, 7, 0);
                s->active = false;
            } else {
                send_channel_params(b, ch);
            }
        }
    }
    func_800CBC24();
}

int sound_render(int16_t *out, int frames) {
    create_next_audio_buffer(out, (u32)frames);
    return frames;
}

bool sound_start(const SoundFiles *f) {
    files = *f;
    index_resources();
    int nb = 0, ns = 0;
    for (int i = 0; i < MAX_BANKS; i++) nb += bank_names[i] != nullptr;
    for (int i = 0; i < MAX_SEQS; i++) ns += seq_names[i] != nullptr;
    if (nb == 0 || ns == 0) {
        fprintf(stderr, "mk64 sound: no banks or sequences in the archive\n");
        return false;
    }
    audio_init();
    clear_sound_state();
    memset(chan_sent, 0, sizeof chan_sent);
    /* let the driver finish its session reset before the game talks to it */
    int16_t scratch[448 * 2];
    for (int i = 0; i < 8; i++) sound_render(scratch, 448);
    return true;
}

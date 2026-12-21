/* Sound out through raylib (C23): the game's audio driver (mk64sound.c) makes
 * 26.8 kHz stereo frames on the 30 Hz game clock, a ring buffer carries them
 * to a raylib AudioStream. */
#include "mk64.h"
#include "mk64sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    RING_FRAMES = SOUND_RATE,  /* one second of slack */
    STREAM_CHUNK = 896,        /* frames per raylib stream buffer, about two audio frames */
};

static struct {
    bool on;          /* the driver is running */
    bool device;      /* a raylib audio device is open */
    AudioStream stream;
    int16_t ring[RING_FRAMES * 2];
    int head, fill;   /* in frames */
    double owed;      /* fractional samples owed to the 26800 Hz clock */
    FILE *dump;
    uint32_t dumped;
    const char *dump_path;
} A;

static const char *files_name(void *ctx, int i) { return ((Archive *)ctx)->names[i].name; }
static unsigned char *files_read(void *ctx, const char *name, size_t *size) {
    return archive_read((Archive *)ctx, name, size);
}

static void dump_header(uint32_t frames) {
    uint32_t bytes = frames * 4;
    unsigned char h[44] = "RIFF....WAVEfmt ";
    uint32_t v[] = { 36 + bytes, 16, 0x00020001, SOUND_RATE, SOUND_RATE * 4, 0x00100004 };
    memcpy(h + 4, &v[0], 4);
    memcpy(h + 16, &v[1], 4);
    memcpy(h + 20, &v[2], 4);
    memcpy(h + 24, &v[3], 4);
    memcpy(h + 28, &v[4], 4);
    memcpy(h + 32, &v[5], 4);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &bytes, 4);
    fseek(A.dump, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, A.dump);
    fseek(A.dump, 0, SEEK_END);
}

void game_audio_dump_to(const char *path) { A.dump_path = path; }

bool game_audio_init(Archive *a) {
    SoundFiles f = { .ctx = a, .count = a->name_count, .name = files_name, .read = files_read };
    if (!sound_start(&f)) return false;
    A.on = true;
    if (A.dump_path != nullptr) {
        A.dump = fopen(A.dump_path, "wb");
        if (A.dump) dump_header(0);
    }
    /* --audio-dump is the test mode: the sound goes to the WAV file only, no device is opened */
    if (A.dump_path == nullptr) InitAudioDevice();
    if (A.dump_path == nullptr && IsAudioDeviceReady()) {
        SetAudioStreamBufferSizeDefault(STREAM_CHUNK);
        A.stream = LoadAudioStream(SOUND_RATE, 16, 2);
        A.device = IsAudioStreamValid(A.stream);
        if (A.device) PlayAudioStream(A.stream);
    }
    if (!A.device && A.dump_path == nullptr) fprintf(stderr, "mk64 sound: no audio device, sound is made but not played\n");
    sound_reset(); /* LOGO_INTRO_MENU: func_800CA008(0, 0) */
    return true;
}

void game_audio_shutdown(void) {
    if (A.device) {
        StopAudioStream(A.stream);
        UnloadAudioStream(A.stream);
    }
    if (A.dump_path == nullptr && IsAudioDeviceReady()) CloseAudioDevice();
    if (A.dump) {
        dump_header(A.dumped);
        fclose(A.dump);
        A.dump = nullptr;
    }
    A.on = A.device = false;
}

static void ring_push(const int16_t *s, int frames) {
    for (int i = 0; i < frames; i++) {
        if (A.fill == RING_FRAMES) { /* the device fell behind: drop the oldest frame */
            A.head = (A.head + 1) % RING_FRAMES;
            A.fill--;
        }
        int at = (A.head + A.fill) % RING_FRAMES;
        A.ring[at * 2] = s[i * 2];
        A.ring[at * 2 + 1] = s[i * 2 + 1];
        A.fill++;
    }
}

void game_audio_tick(void) {
    if (!A.on) return;
    sound_game_frame();
    /* two driver frames per game frame, 448 or 432 samples each, averaging 26800 / 60 */
    int16_t buf[448 * 2];
    for (int k = 0; k < 2; k++) {
        A.owed += SOUND_RATE / 60.0;
        int n = A.owed >= 448.0 ? 448 : 432;
        A.owed -= n;
        memset(buf, 0, sizeof buf);
        sound_render(buf, n);
        if (A.dump) {
            fwrite(buf, 4, (size_t)n, A.dump);
            A.dumped += (uint32_t)n;
        }
        if (A.device) ring_push(buf, n);
    }
}

void game_audio_update(void) {
    if (!A.device) return;
    while (IsAudioStreamProcessed(A.stream)) {
        static int16_t chunk[STREAM_CHUNK * 2];
        for (int i = 0; i < STREAM_CHUNK; i++) {
            if (A.fill > 0) {
                chunk[i * 2] = A.ring[A.head * 2];
                chunk[i * 2 + 1] = A.ring[A.head * 2 + 1];
                A.head = (A.head + 1) % RING_FRAMES;
                A.fill--;
            } else {
                chunk[i * 2] = chunk[i * 2 + 1] = 0;
            }
        }
        UpdateAudioStream(A.stream, chunk, STREAM_CHUNK);
    }
}

void game_audio_reset(void) { if (A.on) sound_reset(); }
void game_audio_play_sfx(uint32_t sound_id) { if (A.on) sound_request_sfx(sound_id); }
/* play_sequence: seq player 0, fade in over 8 updates */
void game_audio_play_sequence(int seq_id) { if (A.on) sound_request_sequence(0, seq_id, 8); }
/* func_800CA330: players 0 and 1 fade out over frames << 3 updates */
void game_audio_fade_out_sequence(int frames) {
    if (!A.on) return;
    sound_request_fade_out(0, frames << 3);
    sound_request_fade_out(1, frames << 3);
}
void game_audio_fade_out_all(int frames) { if (A.on) sound_fade_banks(frames); }

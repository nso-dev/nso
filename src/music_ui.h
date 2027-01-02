/* music_ui.h - live native game music player with 32-band FFT visualizer (raylib only).
 * Plays each installed game's own music live by loading its native recompiled .so module
 * headless (dlopen + nsomod_get_api), booting its sound driver, injecting the track trigger
 * into RAM (NES: cyc_cpu_ram) or SPC700 ports (SNES: apu_writePortNow), and streaming
 * audio_pull() to a raylib AudioStream. Organized by System -> Game -> Track.
 * Also supports optional audio files in music/ when present.
 * Part of main.c's single translation unit. */
#ifndef NSO_MUSIC_UI_H
#define NSO_MUSIC_UI_H

#include <dlfcn.h>
#include "audio_queue.h"
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MUSIC_MAX_FILES 256
#define MUSIC_MAX_GAMES 128
#define MUSIC_MAX_TRACKS 32
#define MUSIC_FFT 1024
#define MUSIC_BANDS 32
#define MUSIC_SAMPLE_RATE 48000
#define MUSIC_STREAM_CHUNK 1024

/* Register layout used by the NES runtime's native routine calls. */
typedef struct { uint8_t a, x, y, s, p; uint16_t pc; } MusicNesRegs;



/* The track lists and catalog entries of each system come from that system's module descriptor (src/sysmod.h). */

/* Every system's catalog, in menu order (NES, then SNES), gathered once by Music_CatalogInit(). */
static MusicGameDef musicCatalog[MUSIC_MAX_GAMES];
static int musicCatalogCount;

static void Music_CatalogAdd(const MusicGameDef *games, int count)
{
    for (int i = 0; i < count && musicCatalogCount < MUSIC_MAX_GAMES; i++)
        musicCatalog[musicCatalogCount++] = games[i];
}

static void Music_CatalogInit(void)
{
    if (musicCatalogCount > 0) return;
    static const char *const order[] = { "nes", "snes" };   /* menu order */
    for (size_t k = 0; k < sizeof order / sizeof order[0]; k++) {
        const NsomodSystemDesc *d = SysMod_Find(order[k]);
        if (d && d->music) Music_CatalogAdd(d->music, d->music_count);
    }
}

enum { MUS_COL_SYS = 0, MUS_COL_GAME = 1, MUS_COL_TRACK = 2, MUS_COL_PLAYER = 3 };

typedef struct {
    const char *id;
    const char *name;
    int games[MUSIC_MAX_GAMES]; /* indices into musicCatalog; unused for "files" */
    int gameCount;
    bool isFolder;
} MusicSysGroup;

static struct {
    bool open;
    int col;               /* MUS_COL_SYS / MUS_COL_GAME / MUS_COL_TRACK */
    MusicSysGroup sys[8];
    int sysCount;
    int selSys, selGame, selTrack;
    int topGame, topTrack;

    /* Optional music/ folder files */
    char filePath[MUSIC_MAX_FILES][1024];
    char fileName[MUSIC_MAX_FILES][256];
    int fileCount;

    /* Active playback state */
    bool playing;
    bool paused;
    bool playingFile;
    int playSys, playGame, playTrack; /* indices into sys[] / game / track (or file index) */
    char nowTitle[256];
    char nowSub[256];

    /* File music stream */
    Music fileMusic;
    bool fileAttached;

    /* Live native game module playback */
    int loadedCatIdx;                 /* index into musicCatalog, -1 none */
    void *so;
    const NsomodApi *api;
    const NsomodSnapshot *snap;
    void *bootSnap;
    const uint8_t *(*nesRamFn)(void);
    bool (*nesBegin)(void);
    void (*nesEnd)(void);
    bool (*nesCall)(uint16_t, MusicNesRegs *);
    void (*nesGetRegs)(MusicNesRegs *);
    uint8_t *snesRam;
    void **snesPtr;
    void (*snesApuWrite)(void *, uint8_t, uint8_t);
    AudioStream stream;
    bool streamReady;
    int channels;
} musicUi = { .playSys = -1, .playGame = -1, .playTrack = -1, .loadedCatIdx = -1 };

static AudioQueue musicAudio = AUDIO_QUEUE_INIT;
static AudioAdapter musicAudioAdapter;
static void Music_AudioCallback(void *buffer, unsigned int frames) { AudioQueue_Read(&musicAudio, buffer, frames); }
static size_t Music_AudioPull(int16_t *out, size_t max) { return AudioAdapter_Read(&musicAudioAdapter, out, max); }

/* Ring buffer for the 32-band FFT visualizer. */
static float musicRing[MUSIC_FFT];
static atomic_uint musicRingPos;
static float musicBand[MUSIC_BANDS];

static void Music_PushRingFloat(const float *s, unsigned int frames)
{
    unsigned p = atomic_load_explicit(&musicRingPos, memory_order_relaxed);
    for (unsigned i = 0; i < frames; i++) {
        musicRing[p % MUSIC_FFT] = 0.5f * (s[i * 2] + s[i * 2 + 1]);
        p++;
    }
    atomic_store_explicit(&musicRingPos, p, memory_order_relaxed);
}

static void Music_PushRingI16(const int16_t *s, size_t frames, int ch)
{
    unsigned p = atomic_load_explicit(&musicRingPos, memory_order_relaxed);
    for (size_t i = 0; i < frames; i++) {
        float v = (ch >= 2)
            ? (0.5f * ((float)s[i * (size_t)ch] + (float)s[i * (size_t)ch + 1]) / 32768.0f)
            : ((float)s[i] / 32768.0f);
        musicRing[p % MUSIC_FFT] = v;
        p++;
    }
    atomic_store_explicit(&musicRingPos, p, memory_order_relaxed);
}

static void Music_Processor(void *buffer, unsigned int frames)
{
    Music_PushRingFloat((const float *)buffer, frames);
}

static bool Music_IsAudio(const char *path)
{
    const char *e = GetFileExtension(path);
    static const char *const ext[] = { ".ogg", ".mp3", ".wav", ".flac", ".qoa", ".xm", ".mod" };
    if (!e) return false;
    for (size_t i = 0; i < sizeof ext / sizeof ext[0]; i++)
        if (TextIsEqual(TextToLower(e), ext[i])) return true;
    return false;
}

static void Music_UnloadModule(void)
{
    if (musicUi.streamReady) {
        StopAudioStream(musicUi.stream);
        UnloadAudioStream(musicUi.stream);
        musicUi.stream = (AudioStream){ 0 };
        musicUi.streamReady = false;
    }
    if (musicUi.bootSnap) { free(musicUi.bootSnap); musicUi.bootSnap = NULL; }
    if (musicUi.api && musicUi.api->shutdown) musicUi.api->shutdown();
    if (musicUi.so) SysMod_CloseModule(musicUi.so);
    musicUi.so = NULL;
    musicUi.api = NULL;
    musicUi.snap = NULL;
    musicUi.nesRamFn = NULL;
    musicUi.snesRam = NULL;
    musicUi.snesPtr = NULL;
    musicUi.snesApuWrite = NULL;
    musicUi.loadedCatIdx = -1;
    musicUi.channels = 0;
    AudioQueue_Reset(&musicAudio, musicUi.channels);
}

static void Music_StopFile(void)
{
    if (!musicUi.playingFile) return;
    if (musicUi.fileAttached) DetachAudioStreamProcessor(musicUi.fileMusic.stream, Music_Processor);
    StopMusicStream(musicUi.fileMusic);
    UnloadMusicStream(musicUi.fileMusic);
    musicUi.fileMusic = (Music){ 0 };
    musicUi.fileAttached = false;
    musicUi.playingFile = false;
}

static bool musicDark, musicShuffle, musicInternal;
static int musicRepeat;                 /* 0 off, 1 all tracks of the game, 2 current track */
static uint64_t musicFrames, musicSilent;
static bool musicHeard, musicVisited[MUSIC_MAX_FILES];
static int musicHistory[MUSIC_MAX_FILES], musicHistN, musicHistPos;
static int musicControl = 2;
static int musicFocus;                  /* 0 main content, 1 theme toggle, 2 mini player */
static struct { Texture2D tex; int cat; } musicCovers[2] = { { .cat = -1 }, { .cat = -1 } };

enum { MA_BACK, MA_THEME, MA_SYS, MA_GAME, MA_TRACK, MA_PLAYER, MA_CONTROL, MA_PROGRESS };
static struct { Rectangle r; int action, value; } musicHits[64];
static int musicHitN;

static void Music_TrackStarted(void)
{
    musicFrames = musicSilent = 0;
    musicHeard = false;
    if (!musicInternal) {
        memset(musicVisited, 0, sizeof musicVisited);
        musicHistory[0] = musicUi.playTrack;
        musicHistN = 1;
        musicHistPos = 0;
    }
    if (musicUi.playTrack >= 0 && musicUi.playTrack < MUSIC_MAX_FILES) musicVisited[musicUi.playTrack] = true;
}



#include <signal.h>
#include <setjmp.h>

/* Rendered live-track PCM. One track in memory, freed on change. */
#define MUSIC_PCM_MAX ((size_t)(360 * MUSIC_SAMPLE_RATE))
#define MUSIC_CAP_SEC 180
#define MUSIC_FADE_SEC 8
#define MUSIC_STATE_BYTES 0x800
#define MUSIC_STATE_MAX 4096
#define MUSIC_SILENCE_END_SEC 20

static int16_t *musicPcm;
static size_t musicPcmLen, musicPcmCap, musicPcmPos, musicPcmWritten;
static bool musicRenderDone, musicRenderActive, musicCapped;
static size_t musicLoopStart, musicLoopLen;
static bool musicLooped;
static int musicSilentFrames;
static bool musicHeardAudio;
static size_t musicSilenceStart;

static uint8_t *musicStateHist;
static size_t *musicStatePcm;
static int musicStateN;
static int musicStateStride;
static int musicStateTick;
static uint16_t musicStateChg[MUSIC_STATE_BYTES];
static uint8_t musicStatePrev[MUSIC_STATE_BYTES];
static bool musicStateHavePrev;
static bool musicModuleDead;
static sigjmp_buf musicAbortJmp;
static volatile sig_atomic_t musicAbortArmed;
static struct sigaction musicPrevAbrt;
static bool musicAbrtHooked;

static void Music_OnAbort(int sig)
{
    if (musicAbortArmed) siglongjmp(musicAbortJmp, 1);
    if (musicPrevAbrt.sa_handler != SIG_DFL && musicPrevAbrt.sa_handler != SIG_IGN && musicPrevAbrt.sa_handler)
        musicPrevAbrt.sa_handler(sig);
    else {
        signal(SIGABRT, SIG_DFL);
        raise(SIGABRT);
    }
}

static void Music_HookAbort(void)
{
    if (musicAbrtHooked) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = Music_OnAbort;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGABRT, &sa, &musicPrevAbrt);
    musicAbrtHooked = true;
}

static void Music_StateFree(void)
{
    free(musicStateHist);
    free(musicStatePcm);
    musicStateHist = NULL;
    musicStatePcm = NULL;
    musicStateN = 0;
    musicStateTick = 0;
    musicStateHavePrev = false;
    memset(musicStateChg, 0, sizeof musicStateChg);
}

static void Music_PcmFree(void)
{
    free(musicPcm);
    musicPcm = NULL;
    musicPcmLen = musicPcmCap = musicPcmPos = musicPcmWritten = 0;
    musicRenderDone = musicRenderActive = musicCapped = musicLooped = false;
    musicLoopStart = musicLoopLen = 0;
    musicSilentFrames = 0;
    musicHeardAudio = false;
    musicSilenceStart = 0;
    musicModuleDead = false;
    Music_StateFree();
}

static bool Music_PcmReserve(size_t need)
{
    if (need <= musicPcmCap) return true;
    size_t cap = musicPcmCap ? musicPcmCap : (size_t)MUSIC_SAMPLE_RATE * 4;
    while (cap < need) cap *= 2;
    if (cap > MUSIC_PCM_MAX) cap = MUSIC_PCM_MAX;
    if (need > cap) return false;
    int16_t *p = realloc(musicPcm, cap * 2 * sizeof(int16_t));
    if (!p) return false;
    musicPcm = p;
    musicPcmCap = cap;
    return true;
}

static void Music_FadeOut(void)
{
    size_t fade = (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE;
    if (fade > musicPcmLen) fade = musicPcmLen;
    size_t from = musicPcmLen - fade;
    for (size_t i = 0; i < fade; i++) {
        float g = 1.0f - (float)i / (float)fade;
        musicPcm[(from + i) * 2] = (int16_t)(musicPcm[(from + i) * 2] * g);
        musicPcm[(from + i) * 2 + 1] = (int16_t)(musicPcm[(from + i) * 2 + 1] * g);
    }
}

static void Music_FinishRender(void)
{
    musicRenderDone = true;
    musicRenderActive = false;
    Music_StateFree();
}

static const uint8_t *Music_DriverState(bool *snes)
{
    *snes = false;
    if (musicUi.snesPtr && *musicUi.snesPtr) {
        void *apu = ((void **)(*musicUi.snesPtr))[1];
        if (!apu) return NULL;
        *snes = true;
        return (const uint8_t *)apu + 2 * sizeof(void *);
    }
    if (musicUi.nesRamFn) return musicUi.nesRamFn();
    return NULL;
}

static int musicUsedIdx[MUSIC_STATE_BYTES];
static int musicUsedN;

static void Music_BuildUsed(void)
{
    int samples = musicStateN > 1 ? musicStateN - 1 : 1;
    musicUsedN = 0;
    for (int i = 0; i < MUSIC_STATE_BYTES; i++) {
        if (!musicStateChg[i]) continue;
        if (musicStateChg[i] > samples / 8) continue;
        musicUsedIdx[musicUsedN++] = i;
    }
}

static int Music_StateMismatch(int a, int b)
{
    const uint8_t *x = musicStateHist + (size_t)a * MUSIC_STATE_BYTES;
    const uint8_t *y = musicStateHist + (size_t)b * MUSIC_STATE_BYTES;
    int mis = 0;
    for (int k = 0; k < musicUsedN; k++) {
        int i = musicUsedIdx[k];
        if (x[i] != y[i] && ++mis > 3) return mis;
    }
    return mis;
}

static void Music_DetectLoop(void)
{
    if (musicLooped || musicStateN < 8) return;
    if ((musicStateN % 8) != 0) return;
    int rate = 60 / musicStateStride;
    int confirm = 14 * rate;
    int minPeriod = 2 * rate;
    if (musicStateN < confirm + minPeriod) return;
    Music_BuildUsed();
    int b = musicStateN - confirm;
    for (int a = 0; a + minPeriod <= b; a++) {
        if (Music_StateMismatch(a, b) > 3) continue;
        bool ok = true;
        for (int k = 2; k < confirm; k += 2) {
            if (Music_StateMismatch(a + k, b + k) > 3) { ok = false; break; }
        }
        if (!ok) continue;
        musicLooped = true;
        musicLoopStart = musicStatePcm[a];
        size_t loopEnd = musicStatePcm[b];
        musicLoopLen = loopEnd > musicLoopStart ? loopEnd - musicLoopStart : 0;
        if (musicLoopLen < (size_t)MUSIC_SAMPLE_RATE * 2) {
            musicLooped = false;
            musicLoopLen = 0;
            continue;
        }
        return;
    }
}

static void Music_BuildLoopedTrack(void)
{
    size_t fade = (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE;
    size_t need = musicLoopStart + musicLoopLen * 2 + fade;
    if (need > MUSIC_PCM_MAX) need = MUSIC_PCM_MAX;
    if (musicLoopLen == 0 || musicLoopStart + musicLoopLen > musicPcmLen) {
        Music_FinishRender();
        return;
    }
    if (!Music_PcmReserve(need)) {
        Music_FinishRender();
        return;
    }
    size_t srcBase = musicLoopStart;
    for (size_t i = musicPcmLen; i < need; i++) {
        size_t src = srcBase + (i - musicLoopStart) % musicLoopLen;
        if (src >= musicPcmLen) src = musicLoopStart + (src - musicLoopStart) % musicLoopLen;
        musicPcm[i * 2] = musicPcm[src * 2];
        musicPcm[i * 2 + 1] = musicPcm[src * 2 + 1];
    }
    if (need > musicPcmLen) musicPcmLen = need;
    else musicPcmLen = need;
    Music_FadeOut();
    Music_FinishRender();
}

static void Music_EndSilence(void)
{
    size_t end = musicSilenceStart;
    if (end < (size_t)MUSIC_SAMPLE_RATE / 4) end = musicPcmLen;
    if (end > musicPcmLen) end = musicPcmLen;
    musicPcmLen = end;
    Music_FinishRender();
}

static void Music_NoteState(void)
{
    bool snes = false;
    const uint8_t *st = Music_DriverState(&snes);
    if (!st) return;
    musicStateStride = snes ? 6 : 3;
    musicStateTick++;
    if ((musicStateTick % musicStateStride) != 0) return;
    if (!musicStateHist) {
        musicStateHist = malloc((size_t)MUSIC_STATE_MAX * MUSIC_STATE_BYTES);
        musicStatePcm = malloc((size_t)MUSIC_STATE_MAX * sizeof(size_t));
        if (!musicStateHist || !musicStatePcm) { Music_StateFree(); return; }
    }
    if (musicStateN >= MUSIC_STATE_MAX) return;
    uint8_t *dst = musicStateHist + (size_t)musicStateN * MUSIC_STATE_BYTES;
    memcpy(dst, st, MUSIC_STATE_BYTES);
    if (musicStateHavePrev) {
        for (int i = 0; i < MUSIC_STATE_BYTES; i++)
            if (dst[i] != musicStatePrev[i] && musicStateChg[i] < 65535) musicStateChg[i]++;
    }
    memcpy(musicStatePrev, dst, MUSIC_STATE_BYTES);
    musicStateHavePrev = true;
    musicStatePcm[musicStateN] = musicPcmLen;
    musicStateN++;
    Music_DetectLoop();
    if (musicLooped) Music_BuildLoopedTrack();
}

static void Music_AppendFrames(const int16_t *src, size_t frames, int ch)
{
    if (!frames || musicRenderDone) return;
    if (!Music_PcmReserve(musicPcmLen + frames)) { Music_FinishRender(); return; }
    for (size_t i = 0; i < frames; i++) {
        int16_t l = src[i * (size_t)(ch >= 2 ? 2 : 1)];
        int16_t r = ch >= 2 ? src[i * 2 + 1] : l;
        musicPcm[musicPcmLen * 2] = l;
        musicPcm[musicPcmLen * 2 + 1] = r;
        musicPcmLen++;
    }

    int peak = 0;
    for (size_t i = 0; i < frames * (size_t)(ch >= 2 ? 2 : 1); i++) {
        int v = src[i]; if (v < 0) v = -v;
        if (v > peak) peak = v;
    }
    if (peak > 40) {
        musicHeardAudio = true;
        musicSilentFrames = 0;
    } else if (musicHeardAudio) {
        if (musicSilentFrames == 0) musicSilenceStart = musicPcmLen - frames;
        musicSilentFrames += (int)frames;
    }

    if (musicHeardAudio && musicSilentFrames >= (int)(MUSIC_SILENCE_END_SEC * MUSIC_SAMPLE_RATE) && !musicLooped) {
        Music_EndSilence();
        return;
    }

    size_t cap = (size_t)MUSIC_CAP_SEC * MUSIC_SAMPLE_RATE;
    if (musicPcmLen >= cap + (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE) {
        musicPcmLen = cap + (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE;
        Music_FadeOut();
        musicCapped = true;
        Music_FinishRender();
    }
}

static void Music_RenderChunk(void)
{
    if (!musicRenderActive || musicRenderDone || !musicUi.api || musicModuleDead) return;
    Music_HookAbort();
    double t0 = GetTime();
    NsomodInput blank = { 0 };
    int16_t buf[MUSIC_STREAM_CHUNK * 2];
    int ch = musicUi.channels == 1 ? 1 : 2;
    if (sigsetjmp(musicAbortJmp, 1) != 0) {
        musicAbortArmed = 0;
        musicModuleDead = true;
        if (musicHeardAudio && musicSilentFrames > 0) Music_EndSilence();
        else {
            if (musicPcmLen > (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE) Music_FadeOut();
            Music_FinishRender();
        }
    } else {
        musicAbortArmed = 1;
        while (!musicRenderDone && GetTime() - t0 < 0.010) {
            musicUi.api->frame(&blank);
            for (;;) {
                size_t got = musicUi.api->audio_pull(buf, MUSIC_STREAM_CHUNK);
                if (!got) break;
                Music_AppendFrames(buf, got, ch);
                if (musicRenderDone) break;
            }
            if (!musicRenderDone) Music_NoteState();
        }
        musicAbortArmed = 0;
    }
}

static double Music_LiveElapsed(void)
{
    size_t queued = AudioQueue_Count(&musicAudio);
    size_t played = musicPcmWritten > queued ? musicPcmWritten - queued : 0;
    if (played > musicPcmLen) played = musicPcmLen;
    return (double)played / MUSIC_SAMPLE_RATE;
}

static void Music_SeekFrames(size_t frame)
{
    if (musicUi.playingFile) return;
    if (frame > musicPcmLen) frame = musicPcmLen;
    if (musicRenderDone && frame >= musicPcmLen && musicPcmLen > 0) frame = musicPcmLen - 1;
    musicPcmPos = frame;
    musicPcmWritten = frame;
    AudioQueue_Reset(&musicAudio, musicUi.channels);
    if (musicUi.streamReady) {
        if (musicUi.paused) PauseAudioStream(musicUi.stream);
        else ResumeAudioStream(musicUi.stream);
    }
}

static void Music_SeekSeconds(double sec)
{
    if (musicUi.playingFile) {
        double len = GetMusicTimeLength(musicUi.fileMusic);
        if (sec < 0) sec = 0;
        if (len > 0 && sec > len - 0.05) sec = len - 0.05;
        SeekMusicStream(musicUi.fileMusic, (float)sec);
        return;
    }
    if (sec < 0) sec = 0;
    size_t frame = (size_t)(sec * MUSIC_SAMPLE_RATE);
    if (!musicRenderDone && frame > musicPcmLen) frame = musicPcmLen;
    Music_SeekFrames(frame);
}

static void Music_FeedPcm(void)
{
    if (!musicPcm || !musicUi.streamReady) return;
    int16_t buf[MUSIC_STREAM_CHUNK * 2];
    while (AudioQueue_Count(&musicAudio) < AQ_PREBUFFER) {
        if (musicPcmPos >= musicPcmLen) break;
        size_t n = musicPcmLen - musicPcmPos;
        if (n > MUSIC_STREAM_CHUNK) n = MUSIC_STREAM_CHUNK;
        memcpy(buf, musicPcm + musicPcmPos * 2, n * 2 * sizeof(int16_t));
        Music_PushRingI16(buf, n, 2);
        AudioQueue_Write(&musicAudio, buf, n);
        musicPcmPos += n;
        musicPcmWritten += n;
    }
}

static void Music_BeginRender(void)
{
    Music_PcmFree();
    musicRenderActive = true;
    musicPcmPos = 0;
    musicPcmWritten = 0;
    AudioQueue_Reset(&musicAudio, musicUi.channels);
}

static void Music_Stop(void)
{
    Music_StopFile();
    Music_UnloadModule();
    Music_PcmFree();
    musicUi.playing = false;
    musicUi.paused = false;
    musicUi.playSys = -1;
    musicUi.playGame = -1;
    musicUi.playTrack = -1;
    musicUi.nowTitle[0] = '\0';
    musicUi.nowSub[0] = '\0';
}

static void Music_BootModuleFrames(const NsomodApi *api, int bootFrames, bool pressStart)
{
    int16_t drain[4096];
    NsomodInput blank = { 0 };
    for (int f = 0; f < bootFrames; f++) {
        NsomodInput in = blank;
        if (pressStart && f >= 60 && f < 66) in.start = true;
        api->frame(&in);
        while (api->audio_pull(drain, 1024) > 0) {}
    }
}

static bool Music_LoadCatalogModule(int catIdx)
{
    Music_CatalogInit();
    if (catIdx < 0 || catIdx >= musicCatalogCount) return false;
    if (musicUi.loadedCatIdx == catIdx && musicUi.so && musicUi.api) return true;

    Music_UnloadModule();
    const MusicGameDef *gd = &musicCatalog[catIdx];
    char soPath[2304];
    snprintf(soPath, sizeof soPath, "%s/%s/%s", GetBaseDirectory(), gd->dir, gd->binary);
    if (!FileExists(soPath)) return false;

    void *dl = dlopen(soPath, RTLD_NOW | RTLD_LOCAL);
    if (!dl) { TraceLog(LOG_WARNING, "NSO music: dlopen %s: %s", soPath, dlerror()); return false; }
    nsomod_get_api_fn getApi = (nsomod_get_api_fn)dlsym(dl, NSOMOD_ENTRY);
    if (!getApi) { SysMod_CloseModule(dl); return false; }
    const NsomodApi *api = AudioAdapter_Bind(&musicAudioAdapter, dl, getApi(), Music_AudioPull);
    if (!api || !api->init || !api->frame || !api->audio_pull) { SysMod_CloseModule(dl); return false; }

    char saveDir[2304];
    snprintf(saveDir, sizeof saveDir, "%s/%s/saves", GetBaseDirectory(), gd->dir);
    NsomodConfig cfg = { .data_path = saveDir, .sample_rate = MUSIC_SAMPLE_RATE };
    if (!api->init(&cfg)) { SysMod_CloseModule(dl); return false; }

    nsomod_snapshot_fn getSnap = (nsomod_snapshot_fn)dlsym(dl, NSOMOD_SNAPSHOT_ENTRY);
    const NsomodSnapshot *snap = getSnap ? getSnap() : NULL;

    Music_BootModuleFrames(api, gd->bootFrames, gd->pressStart);

    void *bootSnap = NULL;
    if (snap && snap->size > 0 && snap->size <= (4u << 20) && snap->save && snap->load) {
        bootSnap = malloc(snap->size);
        if (bootSnap && !snap->save(bootSnap)) { free(bootSnap); bootSnap = NULL; }
    }

    int ch = api->channels > 0 ? api->channels : 2;
    AudioStream st = LoadAudioStream(MUSIC_SAMPLE_RATE, 16, (unsigned int)ch);
    if (!IsAudioStreamValid(st)) {
        free(bootSnap);
        if (api->shutdown) api->shutdown();
        SysMod_CloseModule(dl);
        return false;
    }

    musicUi.so = dl;
    musicUi.api = api;
    musicUi.snap = snap;
    musicUi.bootSnap = bootSnap;
    if (gd->kind == MUS_TRIG_NES_CALL) {
        musicUi.nesBegin = (bool (*)(void))dlsym(dl, "cyc_mod_isolate_begin");
        musicUi.nesEnd = (void (*)(void))dlsym(dl, "cyc_mod_isolate_end");
        musicUi.nesCall = (bool (*)(uint16_t, MusicNesRegs *))dlsym(dl, "cyc_mod_call");
        musicUi.nesGetRegs = (void (*)(MusicNesRegs *))dlsym(dl, "cyc_mod_regs");
    }
    musicUi.nesRamFn = (gd->kind == MUS_TRIG_NES_RAM || gd->kind == MUS_TRIG_NES_CALL)
        ? (const uint8_t *(*)(void))dlsym(dl, "cyc_cpu_ram") : NULL;
    musicUi.snesRam = (gd->kind == MUS_TRIG_SNES_RAM)
        ? (uint8_t *)dlsym(dl, "g_ram") : NULL;
    musicUi.snesPtr = (gd->kind == MUS_TRIG_SNES_SPC)
        ? (void **)dlsym(dl, "g_snes") : NULL;
    musicUi.snesApuWrite = (gd->kind == MUS_TRIG_SNES_SPC)
        ? (void (*)(void *, uint8_t, uint8_t))dlsym(dl, "apu_writePortNow") : NULL;
    musicUi.stream = st;
    musicUi.streamReady = true;
    musicUi.channels = ch;
    musicUi.loadedCatIdx = catIdx;
    AudioQueue_Reset(&musicAudio, ch);
    SetAudioStreamCallback(st, Music_AudioCallback);
    PlayAudioStream(musicUi.stream);
    return true;
}

static void Music_PlayGameTrack(int sysIdx, int gameIdx, int trackIdx)
{
    if (!IsAudioDeviceReady()) return;
    if (sysIdx < 0 || sysIdx >= musicUi.sysCount) return;
    const MusicSysGroup *sg = &musicUi.sys[sysIdx];
    if (sg->isFolder) {
        if (trackIdx < 0 || trackIdx >= musicUi.fileCount) return;
        Music_Stop();
        musicUi.fileMusic = LoadMusicStream(musicUi.filePath[trackIdx]);
        if (!IsMusicValid(musicUi.fileMusic)) {
            Notify_Show("Cannot play this file", (Texture2D){ 0 }, false);
            return;
        }
        musicUi.fileMusic.looping = false;
        AttachAudioStreamProcessor(musicUi.fileMusic.stream, Music_Processor);
        musicUi.fileAttached = true;
        PlayMusicStream(musicUi.fileMusic);
        musicUi.playing = true;
        musicUi.paused = false;
        musicUi.playingFile = true;
        musicUi.playSys = sysIdx;
        musicUi.playGame = 0;
        musicUi.playTrack = trackIdx;
        snprintf(musicUi.nowTitle, sizeof musicUi.nowTitle, "%s", musicUi.fileName[trackIdx]);
        snprintf(musicUi.nowSub, sizeof musicUi.nowSub, "Music Folder");
        Music_TrackStarted();
        return;
    }

    if (gameIdx < 0 || gameIdx >= sg->gameCount) return;
    int catIdx = sg->games[gameIdx];
    const MusicGameDef *gd = &musicCatalog[catIdx];
    if (trackIdx < 0 || trackIdx >= gd->trackCount) return;

    Music_StopFile();
    bool sameGame = (musicUi.loadedCatIdx == catIdx && musicUi.so && musicUi.api);
    if (!sameGame) {
        if (!Music_LoadCatalogModule(catIdx)) {
            Notify_Show("Cannot load game sound module", (Texture2D){ 0 }, false);
            return;
        }
    } else if (musicUi.bootSnap && musicUi.snap) {
        musicUi.snap->load(musicUi.bootSnap);
    } else {
        /* Fallback when module has no snapshot: clean re-init + boot */
        char saveDir[2304];
        snprintf(saveDir, sizeof saveDir, "%s/%s/saves", GetBaseDirectory(), gd->dir);
        NsomodConfig cfg = { .data_path = saveDir, .sample_rate = MUSIC_SAMPLE_RATE };
        if (musicUi.api->shutdown) musicUi.api->shutdown();
        if (!musicUi.api->init(&cfg)) { Music_Stop(); return; }
        Music_BootModuleFrames(musicUi.api, gd->bootFrames, gd->pressStart);
    }

    /* Inject the track trigger into the game's live native sound driver */
    const MusicTrackDef *td = &gd->tracks[trackIdx];
    if (gd->kind == MUS_TRIG_NES_RAM && musicUi.nesRamFn) {
        uint8_t *ram = (uint8_t *)musicUi.nesRamFn();
        if (ram && td->addr < 0x800u) ram[td->addr] = td->val;
    } else if (gd->kind == MUS_TRIG_NES_CALL) {
        /* Run the game's sound routine without interrupting its main loop, then
           keep the resulting RAM changes. High bits of addr select A, X or Y. */
        bool ok = false;
        uint8_t *ram = musicUi.nesRamFn ? (uint8_t *)musicUi.nesRamFn() : NULL;
        if (ram && musicUi.nesBegin && musicUi.nesEnd && musicUi.nesCall && musicUi.nesGetRegs && musicUi.nesBegin()) {
            uint8_t before[0x800], after[0x800];
            MusicNesRegs regs = { 0 };
            musicUi.nesGetRegs(&regs);
            unsigned arg = td->addr >> 16;
            if (arg == 1) regs.x = td->val;
            else if (arg == 2) regs.y = td->val;
            else regs.a = td->val;
            memcpy(before, ram, sizeof before);
            ok = musicUi.nesCall((uint16_t)td->addr, &regs);
            memcpy(after, ram, sizeof after);
            musicUi.nesEnd();
            if (ok)
                for (unsigned i = 0; i < sizeof before; i++)
                    if (before[i] != after[i]) ram[i] = after[i];
        }
        if (!ok) {
            Music_Stop();
            Notify_Show("Cannot start game music", (Texture2D){ 0 }, false);
            return;
        }
    } else if (gd->kind == MUS_TRIG_SNES_RAM && musicUi.snesRam) {
        if (td->addr < 0x20000u) musicUi.snesRam[td->addr] = td->val;
    } else if (gd->kind == MUS_TRIG_SNES_SPC && musicUi.snesPtr && *musicUi.snesPtr && musicUi.snesApuWrite) {
        void *apu = ((void **)(*musicUi.snesPtr))[1];
        if (apu) musicUi.snesApuWrite(apu, (uint8_t)(td->addr & 3u), td->val);
    }

    /* Drain stale audio and resume stream */
    int16_t drain[4096];
    while (musicUi.api->audio_pull(drain, 1024) > 0) {}
    AudioQueue_Reset(&musicAudio, musicUi.channels);
    if (musicUi.streamReady) ResumeAudioStream(musicUi.stream);
    Music_BeginRender();

    musicUi.playing = true;
    musicUi.paused = false;
    musicUi.playingFile = false;
    musicUi.playSys = sysIdx;
    musicUi.playGame = gameIdx;
    musicUi.playTrack = trackIdx;
    snprintf(musicUi.nowTitle, sizeof musicUi.nowTitle, "%s - %s", gd->title, td->name);
    snprintf(musicUi.nowSub, sizeof musicUi.nowSub, "%s  (live native audio)", gd->sysName);
    Music_TrackStarted();
}

static void Music_Scan(void)
{
    Music_CatalogInit();
    musicUi.sysCount = 0;
    musicUi.fileCount = 0;

    /* Group installed games by system */
    for (int i = 0; i < musicCatalogCount; i++) {
        const MusicGameDef *gd = &musicCatalog[i];
        char soPath[2304];
        snprintf(soPath, sizeof soPath, "%s/%s/%s", GetBaseDirectory(), gd->dir, gd->binary);
        if (!FileExists(soPath)) continue;
        int si = -1;
        for (int s = 0; s < musicUi.sysCount; s++)
            if (!musicUi.sys[s].isFolder && strcmp(musicUi.sys[s].id, gd->sysId) == 0) { si = s; break; }
        if (si < 0 && musicUi.sysCount < 7) {
            si = musicUi.sysCount++;
            musicUi.sys[si] = (MusicSysGroup){ .id = gd->sysId, .name = gd->sysName, .gameCount = 0, .isFolder = false };
        }
        if (si >= 0 && musicUi.sys[si].gameCount < MUSIC_MAX_GAMES)
            musicUi.sys[si].games[musicUi.sys[si].gameCount++] = i;
    }

    /* Optional music/ folder support if files exist */
    char dir[2112];
    snprintf(dir, sizeof dir, "%s/music", GetBaseDirectory());
    if (DirectoryExists(dir)) {
        FilePathList list = LoadDirectoryFiles(dir);
        for (unsigned i = 0; i < list.count && musicUi.fileCount < MUSIC_MAX_FILES; i++) {
            if (DirectoryExists(list.paths[i]) || !Music_IsAudio(list.paths[i])) continue;
            snprintf(musicUi.filePath[musicUi.fileCount], sizeof musicUi.filePath[0], "%s", list.paths[i]);
            snprintf(musicUi.fileName[musicUi.fileCount], sizeof musicUi.fileName[0], "%s", GetFileNameWithoutExt(list.paths[i]));
            musicUi.fileCount++;
        }
        UnloadDirectoryFiles(list);
        for (int i = 1; i < musicUi.fileCount; i++)
            for (int j = i; j > 0 && strcmp(musicUi.fileName[j - 1], musicUi.fileName[j]) > 0; j--) {
                char t[1024];
                snprintf(t, sizeof t, "%s", musicUi.fileName[j]);
                snprintf(musicUi.fileName[j], sizeof musicUi.fileName[0], "%s", musicUi.fileName[j - 1]);
                snprintf(musicUi.fileName[j - 1], sizeof musicUi.fileName[0], "%s", t);
                snprintf(t, sizeof t, "%s", musicUi.filePath[j]);
                snprintf(musicUi.filePath[j], sizeof musicUi.filePath[0], "%s", musicUi.filePath[j - 1]);
                snprintf(musicUi.filePath[j - 1], sizeof musicUi.filePath[0], "%s", t);
            }
        if (musicUi.fileCount > 0 && musicUi.sysCount < 8) {
            int si = musicUi.sysCount++;
            musicUi.sys[si] = (MusicSysGroup){ .id = "files", .name = "Music Folder", .gameCount = 1, .isFolder = true };
        }
    }

    if (musicUi.selSys >= musicUi.sysCount) musicUi.selSys = 0;
    musicUi.selGame = 0;
    musicUi.selTrack = 0;
    musicUi.topGame = 0;
    musicUi.topTrack = 0;
    musicUi.col = MUS_COL_SYS;
}

static int Music_CurrentTrackCount(void)
{
    if (musicUi.selSys < 0 || musicUi.selSys >= musicUi.sysCount) return 0;
    const MusicSysGroup *sg = &musicUi.sys[musicUi.selSys];
    if (sg->isFolder) return musicUi.fileCount;
    if (musicUi.selGame < 0 || musicUi.selGame >= sg->gameCount) return 0;
    return musicCatalog[sg->games[musicUi.selGame]].trackCount;
}

static void Music_UnloadCovers(void)
{
    for (int i = 0; i < 2; i++) {
        if (musicCovers[i].tex.id) UnloadTexture(musicCovers[i].tex);
        musicCovers[i].tex = (Texture2D){ 0 };
        musicCovers[i].cat = -1;
    }
}

static void Music_Open(void)
{
    Music_Scan();
    Music_UnloadCovers();
    char path[2200], value[16] = "";
    Lang_ConfigPath(path, sizeof path);
    char *text = Cfg_ReadAll(path);
    if (text) Cfg_Get(text, "music_theme", value, sizeof value);
    free(text);
    musicDark = strcmp(value, "black") == 0;
    musicFocus = 0;
    musicControl = 2;
    musicHitN = 0;
    musicUi.open = true;
}

static void Music_Close(void)
{
    Music_Stop();
    Music_UnloadCovers();
    musicHitN = 0;
    musicUi.open = false;
}

static void Music_ToggleTheme(void)
{
    char path[2200];
    Lang_ConfigPath(path, sizeof path);
    if (!Cfg_SaveKey(path, "music_theme", musicDark ? "white" : "black")) {
        Notify_Show("Cannot save music theme", (Texture2D){ 0 }, false);
        return;
    }
    musicDark = !musicDark;
    Sfx_Play(SFX_CLICK);
}

static void Music_TogglePause(void)
{
    if (!musicUi.playing) return;
    musicUi.paused = !musicUi.paused;
    if (musicUi.playingFile) {
        if (musicUi.paused) PauseMusicStream(musicUi.fileMusic);
        else ResumeMusicStream(musicUi.fileMusic);
    } else if (musicUi.streamReady) {
        if (musicUi.paused) PauseAudioStream(musicUi.stream);
        else ResumeAudioStream(musicUi.stream);
    }
}

static int Music_PlayCount(void)
{
    if (!musicUi.playing || musicUi.playSys < 0 || musicUi.playSys >= musicUi.sysCount) return 0;
    const MusicSysGroup *sg = &musicUi.sys[musicUi.playSys];
    if (sg->isFolder) return musicUi.fileCount;
    if (musicUi.playGame < 0 || musicUi.playGame >= sg->gameCount) return 0;
    return musicCatalog[sg->games[musicUi.playGame]].trackCount;
}

static void Music_ResetShuffle(void)
{
    memset(musicVisited, 0, sizeof musicVisited);
    if (musicUi.playing && musicUi.playTrack >= 0 && musicUi.playTrack < MUSIC_MAX_FILES) {
        musicVisited[musicUi.playTrack] = true;
        musicHistory[0] = musicUi.playTrack;
        musicHistN = 1;
        musicHistPos = 0;
    } else musicHistN = musicHistPos = 0;
}

static void Music_BrowsePlaying(void)
{
    if (!musicUi.playing) return;
    if (musicUi.selSys != musicUi.playSys || musicUi.selGame != musicUi.playGame) {
        musicUi.topGame = 0;
        musicUi.topTrack = 0;
    }
    musicUi.selSys = musicUi.playSys;
    musicUi.selGame = musicUi.playGame;
    musicUi.selTrack = musicUi.playTrack;
}

/* dir: -1 previous, +1 next. Automatic changes happen when a track ends. */
static void Music_ChangeTrack(int dir, bool automatic)
{
    int n = Music_PlayCount();
    if (n <= 0) return;
    int cur = musicUi.playTrack, next = -1, hist = -1;
    bool newCycle = false;
    bool again = automatic && musicRepeat == 2;
    if (again) next = cur;
    else if (musicShuffle) {
        if (dir < 0 && musicHistPos > 0) hist = musicHistPos - 1;
        else if (dir > 0 && !automatic && musicHistPos + 1 < musicHistN) hist = musicHistPos + 1;
        if (hist >= 0) next = musicHistory[hist];
        else if (dir > 0 || musicRepeat == 1) {
            int candidates[MUSIC_MAX_FILES], c = 0;
            if (dir > 0)
                for (int i = 0; i < n && i < MUSIC_MAX_FILES; i++)
                    if (!musicVisited[i] && i != cur) candidates[c++] = i;
            if (!c && (!automatic || musicRepeat == 1)) {
                newCycle = true;
                for (int i = 0; i < n && i < MUSIC_MAX_FILES; i++)
                    if (i != cur || n == 1) candidates[c++] = i;
            }
            if (c) next = candidates[GetRandomValue(0, c - 1)];
        }
    } else {
        next = cur + dir;
        if (next < 0 || next >= n) next = musicRepeat == 1 ? (next + n) % n : -1;
    }

    if (next < 0) {
        if (automatic) {
            Music_BrowsePlaying();
            if (musicUi.col == MUS_COL_PLAYER) musicUi.col = MUS_COL_TRACK;
            Music_Stop();
            musicFocus = 0;
            musicHitN = 0;
        }
        return;
    }

    bool sameBrowse = musicUi.col == MUS_COL_PLAYER ||
        (musicUi.selSys == musicUi.playSys && musicUi.selGame == musicUi.playGame);
    if (newCycle) memset(musicVisited, 0, sizeof musicVisited);
    musicInternal = true;
    Music_PlayGameTrack(musicUi.playSys, musicUi.playGame, next);
    musicInternal = false;
    if (!musicUi.playing) {
        if (musicUi.col == MUS_COL_PLAYER) musicUi.col = MUS_COL_TRACK;
        musicHitN = 0;
        return;
    }
    if (musicShuffle && !again) {
        if (hist >= 0) musicHistPos = hist;
        else {
            musicHistN = musicHistPos + 1;
            if (musicHistN >= MUSIC_MAX_FILES) {
                memmove(musicHistory, musicHistory + 1, (MUSIC_MAX_FILES - 1) * sizeof musicHistory[0]);
                musicHistN = MUSIC_MAX_FILES - 1;
            }
            musicHistory[musicHistN++] = next;
            musicHistPos = musicHistN - 1;
        }
    }
    if (sameBrowse) musicUi.selTrack = next;
    if (!automatic) Sfx_Play(SFX_NAVIGATE);
}

static void Music_Activate(int control)
{
    switch (control) {
    case 0: musicShuffle = !musicShuffle; Music_ResetShuffle(); break;
    case 1: Music_ChangeTrack(-1, false); return;
    case 2: Music_TogglePause(); break;
    case 3: Music_ChangeTrack(1, false); return;
    case 4: musicRepeat = (musicRepeat + 1) % 3; break;
    default: return;
    }
    Sfx_Play(SFX_CLICK);
}

static void Music_ShowPlayer(void)
{
    if (!musicUi.playing) return;
    Music_BrowsePlaying();
    musicUi.col = MUS_COL_PLAYER;
    musicFocus = 0;
    musicControl = 2;
    musicHitN = 0;
}

static void Music_SelectTrack(int track)
{
    bool same = musicUi.playing && musicUi.playSys == musicUi.selSys &&
                musicUi.playGame == musicUi.selGame && musicUi.playTrack == track;
    if (!same) Music_PlayGameTrack(musicUi.selSys, musicUi.selGame, track);
    if (musicUi.playing && musicUi.playSys == musicUi.selSys &&
        musicUi.playGame == musicUi.selGame && musicUi.playTrack == track) Music_ShowPlayer();
    Sfx_Play(SFX_CLICK);
}

static void Music_SelectSystem(int i)
{
    if (i != musicUi.selSys) {
        musicUi.selSys = i;
        musicUi.selGame = musicUi.selTrack = 0;
        musicUi.topGame = musicUi.topTrack = 0;
    }
}

static void Music_Forward(void)
{
    if (musicUi.sysCount == 0) return;
    const MusicSysGroup *sg = &musicUi.sys[musicUi.selSys];
    if (musicUi.col == MUS_COL_SYS)
        musicUi.col = sg->isFolder ? MUS_COL_TRACK : MUS_COL_GAME;
    else if (musicUi.col == MUS_COL_GAME && Music_CurrentTrackCount() > 0)
        musicUi.col = MUS_COL_TRACK;
    else if (musicUi.col == MUS_COL_TRACK && musicUi.playing)
        Music_ShowPlayer();
    else return;
    musicFocus = 0;
    musicHitN = 0;
    Sfx_Play(SFX_CLICK);
}

static void Music_Back(void)
{
    musicHitN = 0;
    Sfx_Play(SFX_SIDE_BACK);
    if (musicFocus) { musicFocus = 0; return; }
    if (musicUi.sysCount == 0 || musicUi.col == MUS_COL_SYS) { Music_Close(); return; }
    if (musicUi.col == MUS_COL_PLAYER) {
        Music_BrowsePlaying();
        musicUi.col = MUS_COL_TRACK;
        return;
    }
    if (musicUi.col == MUS_COL_TRACK && !musicUi.sys[musicUi.selSys].isFolder)
        musicUi.col = MUS_COL_GAME;
    else musicUi.col = MUS_COL_SYS;
}

static void Music_Click(void)
{
    Vector2 m = GetMousePosition();
    for (int i = 0; i < musicHitN; i++) {
        if (!CheckCollisionPointRec(m, musicHits[i].r)) continue;
        int action = musicHits[i].action, v = musicHits[i].value;
        Rectangle r = musicHits[i].r;
        musicFocus = 0;
        switch (action) {
        case MA_BACK: Music_Back(); break;
        case MA_THEME: Music_ToggleTheme(); break;
        case MA_SYS:
            Music_SelectSystem(v);
            musicUi.col = MUS_COL_SYS;
            Music_Forward();
            break;
        case MA_GAME:
            if (musicUi.selGame != v) { musicUi.selTrack = 0; musicUi.topTrack = 0; }
            musicUi.selGame = v;
            musicUi.col = MUS_COL_GAME;
            Music_Forward();
            break;
        case MA_TRACK:
            musicUi.selTrack = v;
            Music_SelectTrack(v);
            break;
        case MA_PLAYER: Music_ShowPlayer(); Sfx_Play(SFX_CLICK); break;
        case MA_CONTROL: musicControl = v; Music_Activate(v); break;
        case MA_PROGRESS: {
            float frac = Clamp((m.x - r.x) / r.width, 0.0f, 0.999f);
            if (musicUi.playingFile)
                SeekMusicStream(musicUi.fileMusic, frac * GetMusicTimeLength(musicUi.fileMusic));
            else if (musicPcmLen)
                Music_SeekFrames((size_t)(frac * (float)musicPcmLen));
            musicFocus = 3;
            break;
        }
        }
        return;
    }
}

static void Music_Input(bool up, bool down, bool left, bool right, bool ok, bool back)
{
    bool prevTr = IsKeyPressed(KEY_PAGE_UP) || IsKeyPressed(KEY_COMMA)
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_TRIGGER_1));
    bool nextTr = IsKeyPressed(KEY_PAGE_DOWN) || IsKeyPressed(KEY_PERIOD)
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_RIGHT_TRIGGER_1));
    if (prevTr) { Music_ChangeTrack(-1, false); return; }
    if (nextTr) { Music_ChangeTrack(1, false); return; }
    if (IsKeyPressed(KEY_T)) { Music_ToggleTheme(); return; }
    if (IsKeyPressed(KEY_SPACE) && musicUi.playing) { Music_Activate(2); return; }
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { Music_Click(); return; }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && musicUi.col == MUS_COL_PLAYER && musicUi.playing) {
        Vector2 m = GetMousePosition();
        for (int i = 0; i < musicHitN; i++) {
            if (musicHits[i].action != MA_PROGRESS) continue;
            Rectangle r = musicHits[i].r;
            if (m.x < r.x - 8 || m.x > r.x + r.width + 8) continue;
            float frac = Clamp((m.x - r.x) / r.width, 0.0f, 0.999f);
            if (musicUi.playingFile)
                SeekMusicStream(musicUi.fileMusic, frac * GetMusicTimeLength(musicUi.fileMusic));
            else if (musicPcmLen)
                Music_SeekFrames((size_t)(frac * (float)musicPcmLen));
            break;
        }
    }

    ok = ok || IsKeyPressed(KEY_ENTER);
    back = back || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);
    if (back) { Music_Back(); return; }

    if (musicFocus == 1) {
        if (ok) Music_ToggleTheme();
        else if (down) { musicFocus = (musicUi.col == MUS_COL_PLAYER && musicUi.playing) ? 3 : 0; Sfx_Play(SFX_NAVIGATE); }
        return;
    }
    if (musicFocus == 3) {
        double now = musicUi.playingFile ? GetMusicTimePlayed(musicUi.fileMusic) : Music_LiveElapsed();
        if (left) Music_SeekSeconds(now - 5.0);
        else if (right) Music_SeekSeconds(now + 5.0);
        else if (down) { musicFocus = 0; Sfx_Play(SFX_NAVIGATE); }
        else if (up) { musicFocus = 1; Sfx_Play(SFX_NAVIGATE); }
        return;
    }
    if (musicFocus == 2) {
        if (ok && musicUi.playing) { Music_ShowPlayer(); Sfx_Play(SFX_CLICK); }
        else if (up || !musicUi.playing) { musicFocus = 0; Sfx_Play(SFX_NAVIGATE); }
        return;
    }

    if (musicUi.col == MUS_COL_PLAYER && musicUi.playing) {
        if (left && musicControl > 0) { musicControl--; Sfx_Play(SFX_NAVIGATE); }
        if (right && musicControl < 4) { musicControl++; Sfx_Play(SFX_NAVIGATE); }
        if (up) { musicFocus = 3; Sfx_Play(SFX_NAVIGATE); }
        else if (ok) Music_Activate(musicControl);
        return;
    }
    if (musicUi.sysCount == 0) {
        if (up) { musicFocus = 1; Sfx_Play(SFX_NAVIGATE); }
        return;
    }

    const MusicSysGroup *sg = &musicUi.sys[musicUi.selSys];
    if (musicUi.col != MUS_COL_SYS) {
        if (left) {
            musicUi.col = musicUi.col == MUS_COL_TRACK && !sg->isFolder ? MUS_COL_GAME : MUS_COL_SYS;
            musicHitN = 0;
            Sfx_Play(SFX_NAVIGATE);
            return;
        }
        if (right) { Music_Forward(); return; }
    }
    if (ok) {
        if (musicUi.col == MUS_COL_TRACK) {
            if (Music_CurrentTrackCount() > 0) Music_SelectTrack(musicUi.selTrack);
        } else Music_Forward();
        return;
    }

    int move = down ? 1 : up ? -1 : 0;
    if (musicUi.col == MUS_COL_SYS && (left || right)) move = right ? 1 : -1;
    float wheel = GetMouseWheelMove();
    if (!move && wheel != 0.0f) move = wheel < 0.0f ? 1 : -1;
    if (!move) return;

    int *sel = musicUi.col == MUS_COL_SYS ? &musicUi.selSys :
               musicUi.col == MUS_COL_GAME ? &musicUi.selGame : &musicUi.selTrack;
    int n = musicUi.col == MUS_COL_SYS ? musicUi.sysCount :
            musicUi.col == MUS_COL_GAME ? sg->gameCount : Music_CurrentTrackCount();
    int next = *sel + move;
    if (next < 0 || next >= n) {
        if (wheel != 0.0f) return;
        if (up) { musicFocus = 1; Sfx_Play(SFX_NAVIGATE); }
        else if (down && musicUi.playing) { musicFocus = 2; Sfx_Play(SFX_NAVIGATE); }
        return;
    }
    if (musicUi.col == MUS_COL_SYS) Music_SelectSystem(next);
    else {
        *sel = next;
        if (musicUi.col == MUS_COL_GAME) { musicUi.selTrack = 0; musicUi.topTrack = 0; }
    }
    Sfx_Play(SFX_NAVIGATE);
}

/* Once a frame: step live game module and feed its AudioStream (or update file Music stream). */
static void Music_Update(void)
{
    if (!musicUi.playing) return;
    if (musicUi.playingFile) {
        UpdateMusicStream(musicUi.fileMusic);
        if (!musicUi.paused && GetMusicTimePlayed(musicUi.fileMusic) >= GetMusicTimeLength(musicUi.fileMusic) - 0.05f)
            Music_ChangeTrack(1, true);
        return;
    }

    if (!musicUi.streamReady) return;
    Music_RenderChunk();
    if (musicUi.paused) return;
    Music_FeedPcm();
    if (musicRenderDone && musicPcmLen > 0) {
        size_t queued = AudioQueue_Count(&musicAudio);
        size_t played = musicPcmWritten > queued ? musicPcmWritten - queued : 0;
        if (played + (size_t)(0.05 * MUSIC_SAMPLE_RATE) >= musicPcmLen && musicPcmPos >= musicPcmLen) {
            if (musicRepeat == 2) Music_SeekFrames(0);
            else Music_ChangeTrack(1, true);
        }
    }
}

static void Music_Spectrum(void)
{
    static float re[MUSIC_FFT], im[MUSIC_FFT];
    unsigned p = atomic_load_explicit(&musicRingPos, memory_order_relaxed);
    for (int i = 0; i < MUSIC_FFT; i++) {
        float w = 0.5f - 0.5f * cosf(2.0f * PI * (float)i / (float)(MUSIC_FFT - 1));
        re[i] = musicRing[(p + (unsigned)i) % MUSIC_FFT] * w;
        im[i] = 0.0f;
    }
    for (int i = 1, j = 0; i < MUSIC_FFT; i++) {
        int bit = MUSIC_FFT >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= MUSIC_FFT; len <<= 1) {
        float ang = -2.0f * PI / (float)len;
        for (int i = 0; i < MUSIC_FFT; i += len)
            for (int k = 0; k < len / 2; k++) {
                float c = cosf(ang * (float)k), s = sinf(ang * (float)k);
                float xr = re[i + k + len / 2] * c - im[i + k + len / 2] * s;
                float xi = re[i + k + len / 2] * s + im[i + k + len / 2] * c;
                re[i + k + len / 2] = re[i + k] - xr;
                im[i + k + len / 2] = im[i + k] - xi;
                re[i + k] += xr;
                im[i + k] += xi;
            }
    }
    for (int b = 0; b < MUSIC_BANDS; b++) {
        int lo = (int)powf((float)(MUSIC_FFT / 2), (float)b / MUSIC_BANDS);
        int hi = (int)powf((float)(MUSIC_FFT / 2), (float)(b + 1) / MUSIC_BANDS);
        if (hi <= lo) hi = lo + 1;
        float sum = 0.0f, peak = 0.0f;
        for (int k = lo; k < hi && k < MUSIC_FFT / 2; k++) {
            float m = sqrtf(re[k] * re[k] + im[k] * im[k]);
            sum += m;
            peak = fmaxf(peak, m);
        }
        float amp = fmaxf(sum / (float)(hi - lo), peak * 0.65f);
        float v = (musicUi.playing && !musicUi.paused) ? sqrtf(Clamp(amp / 12.0f, 0.0f, 1.0f)) : 0.0f;
        v = Clamp(v, 0.0f, 1.0f);
        musicBand[b] = v > musicBand[b] ? v : musicBand[b] * 0.85f;
    }
}

static Color Music_Gray(int v)
{
    unsigned char c = (unsigned char)(musicDark ? 255 - v : v);
    return (Color){ c, c, c, 255 };
}

static void Music_Hit(Rectangle r, int action, int value)
{
    if (musicHitN < (int)(sizeof musicHits / sizeof musicHits[0])) {
        musicHits[musicHitN].r = r;
        musicHits[musicHitN].action = action;
        musicHits[musicHitN].value = value;
        musicHitN++;
    }
}

/* align: 0 left, 1 center, 2 right. y is the vertical center. */
static void Music_Text(Font f, const char *s, float x, float y, float size, float maxW, int align, Color c)
{
    float w = MeasureTextEx(f, s, size, 0.0f).x;
    if (maxW > 0.0f && w > maxW) {
        size *= maxW / w;
        w = maxW;
    }
    if (align == 1) x -= w * 0.5f;
    else if (align == 2) x -= w;
    DrawTextEx(f, s, (Vector2){ x, y - size * 0.5f }, size, 0.0f, c);
}

static void Music_Line(Vector2 a, Vector2 b, float thick, Color c)
{
    DrawLineEx(a, b, thick, c);
    DrawCircleV(a, thick * 0.5f, c);
    DrawCircleV(b, thick * 0.5f, c);
}

static void Music_Triangle(Vector2 a, Vector2 b, Vector2 c, Color color)
{
    float cross = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (cross > 0.0f) { Vector2 t = b; b = c; c = t; }
    DrawTriangle(a, b, c, color);
}

static const MusicGameDef *Music_GameAt(int sys, int game)
{
    if (sys < 0 || sys >= musicUi.sysCount) return nullptr;
    const MusicSysGroup *sg = &musicUi.sys[sys];
    if (sg->isFolder || game < 0 || game >= sg->gameCount) return nullptr;
    return &musicCatalog[sg->games[game]];
}

static Texture2D Music_Cover(int slot, const MusicGameDef *gd)
{
    int cat = gd ? (int)(gd - musicCatalog) : -1;
    if (musicCovers[slot].cat != cat) {
        if (musicCovers[slot].tex.id) UnloadTexture(musicCovers[slot].tex);
        musicCovers[slot].tex = (Texture2D){ 0 };
        musicCovers[slot].cat = cat;
        if (gd) {
            const char *rel = nullptr;
            for (int s = 0; s < systemCount && !rel; s++) {
                if (!systems[s].platform || !systems[s].platform->id ||
                    strcmp(systems[s].platform->id, gd->sysId) != 0) continue;
                for (int i = 0; i < *systems[s].gameCount; i++) {
                    const GameEntry *g = &systems[s].games[i];
                    if (g->dir && strcmp(g->dir, gd->dir) == 0 && g->boxartPath && g->boxartPath[0]) {
                        rel = g->boxartPath;
                        break;
                    }
                }
            }
            char path[2304];
            if (rel) snprintf(path, sizeof path, "%s/%s", GetBaseDirectory(), rel);
            else snprintf(path, sizeof path, "%s/%s/%s.png", GetBaseDirectory(), gd->dir, GetFileName(gd->dir));
            Image img = LoadBoxartImage(path);
            if (img.data) {
                musicCovers[slot].tex = LoadTextureFromImage(img);
                UnloadImage(img);
                if (musicCovers[slot].tex.id) SetTextureFilter(musicCovers[slot].tex, TEXTURE_FILTER_BILINEAR);
            }
        }
    }
    return musicCovers[slot].tex;
}

static Rectangle Music_DrawCover(int slot, const MusicGameDef *gd, Rectangle box, int align)
{
    Texture2D t = Music_Cover(slot, gd);
    if (!t.id || t.width <= 0 || t.height <= 0) return (Rectangle){ box.x, box.y, 0, 0 };
    float scale = fminf(box.width / (float)t.width, box.height / (float)t.height);
    float w = (float)t.width * scale, h = (float)t.height * scale;
    Rectangle dst = { box.x + (box.width - w) * (float)align * 0.5f, box.y + (box.height - h) * 0.5f, w, h };
    DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, (float)t.height }, dst, (Vector2){ 0 }, 0.0f, WHITE);
    return dst;
}

static void Music_Icon(int control, Vector2 p, float k)
{
    Color fg = Music_Gray(0), bg = Music_Gray(255);
    float t = fmaxf(2.0f, k * 0.20f);
#define MP(a, b) ((Vector2){ p.x + (a) * k, p.y + (b) * k })
    if (control == 1 || control == 3) {
        float d = control == 1 ? -1.0f : 1.0f;
        Music_Triangle(MP(-1.35f * d, -0.85f), MP(-1.35f * d, 0.85f), MP(0.0f, 0.0f), fg);
        Music_Triangle(MP(0.0f, -0.85f), MP(0.0f, 0.85f), MP(1.35f * d, 0.0f), fg);
    } else if (control == 2) {
        DrawCircleV(p, k * 3.25f, fg);
        if (musicUi.paused || !musicUi.playing) {
            Music_Triangle(MP(-0.65f, -1.15f), MP(-0.65f, 1.15f), MP(1.25f, 0.0f), bg);
        } else {
            DrawRectangleRec((Rectangle){ p.x - k * 0.85f, p.y - k, k * 0.55f, k * 2.0f }, bg);
            DrawRectangleRec((Rectangle){ p.x + k * 0.30f, p.y - k, k * 0.55f, k * 2.0f }, bg);
        }
    } else if (control == 0) {
        Color c = musicShuffle ? fg : Music_Gray(155);
        Music_Line(MP(-1.35f, -0.65f), MP(-0.65f, -0.65f), t, c);
        Music_Line(MP(-0.65f, -0.65f), MP(0.45f, 0.65f), t, c);
        Music_Line(MP(0.45f, 0.65f), MP(1.0f, 0.65f), t, c);
        Music_Line(MP(-1.35f, 0.65f), MP(-0.65f, 0.65f), t, c);
        Music_Line(MP(-0.65f, 0.65f), MP(0.45f, -0.65f), t, c);
        Music_Line(MP(0.45f, -0.65f), MP(1.0f, -0.65f), t, c);
        Music_Triangle(MP(0.85f, -1.10f), MP(0.85f, -0.20f), MP(1.50f, -0.65f), c);
        Music_Triangle(MP(0.85f, 0.20f), MP(0.85f, 1.10f), MP(1.50f, 0.65f), c);
        if (musicShuffle) DrawCircleV(MP(0, 1.65f), fmaxf(2.0f, k * 0.14f), fg);
    } else if (control == 4) {
        Color c = musicRepeat ? fg : Music_Gray(155);
        Music_Line(MP(-1.15f, -0.10f), MP(-1.15f, -0.65f), t, c);
        Music_Line(MP(-1.15f, -0.65f), MP(0.85f, -0.65f), t, c);
        Music_Triangle(MP(0.70f, -1.10f), MP(0.70f, -0.20f), MP(1.35f, -0.65f), c);
        Music_Line(MP(1.15f, 0.10f), MP(1.15f, 0.65f), t, c);
        Music_Line(MP(1.15f, 0.65f), MP(-0.85f, 0.65f), t, c);
        Music_Triangle(MP(-0.70f, 0.20f), MP(-0.70f, 1.10f), MP(-1.35f, 0.65f), c);
        if (musicRepeat) DrawCircleV(MP(0, 1.65f), fmaxf(2.0f, k * 0.14f), fg);
    }
#undef MP
}

static const char *Music_Time(double seconds)
{
    int s = seconds > 0 ? (int)seconds : 0;
    return TextFormat("%d:%02d", s / 60, s % 60);
}

static void Music_DrawPlayer(Font f, float x, float w, float sh)
{
    Color fg = Music_Gray(0), bg = Music_Gray(255), mid = Music_Gray(95);
    const MusicGameDef *gd = Music_GameAt(musicUi.playSys, musicUi.playGame);
    const char *song = gd ? gd->tracks[musicUi.playTrack].name : musicUi.nowTitle;
    const char *game = gd ? gd->title : "Music Folder";
    const char *sub = gd ? TextFormat("%s  /  %s", gd->title, gd->sysName) : game;

    Texture2D cover = Music_Cover(0, gd);
    float coverH = sh * 0.25f;
    float coverW = 0.0f;
    if (cover.id && cover.height > 0) {
        coverW = coverH * (float)cover.width / (float)cover.height;
        if (coverW > w * 0.36f) coverW = w * 0.36f;
    }
    float gap = coverW > 0.0f ? sh * 0.045f : 0.0f;
    float maxText = w - coverW - gap;
    float titleSize = sh * 0.060f, subSize = sh * 0.028f;
    float textW = fmaxf(MeasureTextEx(f, song, titleSize, 0).x, MeasureTextEx(f, sub, subSize, 0).x);
    textW = fminf(textW, maxText);
    float start = x + (w - coverW - gap - textW) * 0.5f;
    float cy = sh * 0.265f;
    if (coverW > 0.0f)
        Music_DrawCover(0, gd, (Rectangle){ start, cy - coverH * 0.5f, coverW, coverH }, 1);
    Music_Text(f, song, start + coverW + gap, cy - sh * 0.025f, titleSize, textW, 0, fg);
    Music_Text(f, sub, start + coverW + gap, cy + sh * 0.040f, subSize, textW, 0, mid);

    Music_Spectrum();
    float bottom = sh * 0.575f, maxH = sh * 0.155f;
    float step = w / (float)MUSIC_BANDS;
    float bw = fminf(step * 0.52f, sh * 0.018f);
    bw = fmaxf(2.0f, bw);
    for (int b = 0; b < MUSIC_BANDS; b++) {
        float h = fmaxf(bw, musicBand[b] * maxH);
        DrawRectangleRounded((Rectangle){ x + ((float)b + 0.5f) * step - bw * 0.5f,
                                          bottom - h, bw, h }, 1.0f, 12, fg);
    }

    double elapsed;
    double length = 0;
    if (musicUi.playingFile) {
        elapsed = GetMusicTimePlayed(musicUi.fileMusic);
        length = GetMusicTimeLength(musicUi.fileMusic);
    } else {
        elapsed = Music_LiveElapsed();
        if (musicRenderDone) length = (double)musicPcmLen / MUSIC_SAMPLE_RATE;
    }
    float frac = length > 0 ? Clamp((float)(elapsed / length), 0.0f, 1.0f) : 0.0f;
    float py = sh * 0.640f, ph = fmaxf(3.0f, sh * 0.008f);
    DrawRectangleRounded((Rectangle){ x, py - ph * 0.5f, w, ph }, 1.0f, 8, Music_Gray(190));
    if (frac > 0.0f)
        DrawRectangleRounded((Rectangle){ x, py - ph * 0.5f, fmaxf(ph, w * frac), ph }, 1.0f, 8, fg);
    DrawCircleV((Vector2){ x + w * frac, py }, sh * 0.017f, fg);
    Music_Hit((Rectangle){ x, py - sh * 0.025f, w, sh * 0.05f }, MA_PROGRESS, 0);
    if (musicFocus == 3)
        DrawCircleLinesV((Vector2){ x + w * frac, py }, sh * 0.024f, fg);
    Music_Text(f, Music_Time(elapsed), x, sh * 0.680f, sh * 0.022f, w * 0.3f, 0, mid);
    if (length > 0)
        Music_Text(f, Music_Time(length), x + w, sh * 0.680f, sh * 0.022f, w * 0.3f, 2, mid);

    float k = fminf(sh * 0.026f, w * 0.019f);
    float controlY = sh * 0.795f;
    for (int i = 0; i < 5; i++) {
        Vector2 p = { x + w * (0.5f + (float)(i - 2) * 0.17f), controlY };
        float radius = i == 2 ? k * 3.25f : k * 1.9f;
        if (musicFocus == 0 && musicControl == i) {
            float ring = fmaxf(2.0f, sh * 0.0028f);
            DrawCircleV(p, radius + sh * 0.012f + ring, fg);
            DrawCircleV(p, radius + sh * 0.012f, bg);
        }
        Music_Icon(i, p, k);
        if (i == 4 && musicRepeat == 2)
            Music_Text(f, "1", p.x, p.y, k * 0.85f, k, 1, fg);
        Music_Hit((Rectangle){ p.x - radius, p.y - radius, radius * 2, radius * 2 }, MA_CONTROL, i);
    }
    const char *state = musicRepeat == 2 ? "Repeat one" : musicRepeat == 1 ? "Repeat all" : "";
    if (musicShuffle)
        Music_Text(f, musicRepeat ? TextFormat("Shuffle  /  %s", state) : "Shuffle",
                   x + w * 0.5f, sh * 0.905f, sh * 0.021f, w, 1, mid);
    else if (musicRepeat)
        Music_Text(f, state, x + w * 0.5f, sh * 0.905f, sh * 0.021f, w, 1, mid);
}

static void Music_Draw(Font f, float sw, float sh)
{
    musicHitN = 0;
    Color fg = Music_Gray(0), bg = Music_Gray(255), mid = Music_Gray(95);
    DrawRectangle(0, 0, (int)sw, (int)sh, bg);
    float w = fminf(sw * 0.86f, sh * 1.52f);
    float x = (sw - w) * 0.5f;

    const char *heading = "Music";
    Music_Text(f, heading, x, sh * 0.065f, sh * 0.040f, w * 0.4f, 0, fg);
    if (musicUi.col != MUS_COL_SYS && musicUi.sysCount > 0) {
        float hw = MeasureTextEx(f, heading, sh * 0.040f, 0).x;
        const MusicSysGroup *cur = &musicUi.sys[musicUi.selSys];
        const MusicGameDef *g = Music_GameAt(musicUi.selSys, musicUi.selGame);
        char crumb[320];
        if (g && musicUi.col == MUS_COL_TRACK) snprintf(crumb, sizeof crumb, "/  %s  /  %s", cur->name, g->title);
        else if (musicUi.col == MUS_COL_PLAYER) snprintf(crumb, sizeof crumb, "/  Now playing");
        else snprintf(crumb, sizeof crumb, "/  %s", cur->name);
        Music_Text(f, crumb, x + hw + sh * 0.018f, sh * 0.068f, sh * 0.026f, w * 0.62f - hw, 0, mid);
    }
    Music_Hit((Rectangle){ x, sh * 0.035f, w * 0.6f, sh * 0.06f }, MA_BACK, 0);

    float th = sh * 0.032f, tw = th * 1.85f;
    Rectangle toggle = { x + w - tw, sh * 0.065f - th * 0.5f, tw, th };
    DrawRectangleRounded(toggle, 1.0f, 16, fg);
    DrawRectangleRounded((Rectangle){ toggle.x + 2, toggle.y + 2, tw - 4, th - 4 }, 1.0f, 16, bg);
    float knob = th * 0.5f - fmaxf(3.0f, th * 0.18f);
    DrawCircleV((Vector2){ musicDark ? toggle.x + tw - th * 0.5f : toggle.x + th * 0.5f,
                           sh * 0.065f }, knob, fg);
    const char *theme = musicDark ? "Black theme" : "White theme";
    float themeSize = sh * 0.023f;
    float themeW = MeasureTextEx(f, theme, themeSize, 0).x;
    Music_Text(f, theme, toggle.x - sh * 0.015f, sh * 0.065f, themeSize, 0, 2, fg);
    Rectangle themeHit = { toggle.x - themeW - sh * 0.030f, sh * 0.035f,
                           tw + themeW + sh * 0.045f, sh * 0.060f };
    if (musicFocus == 1)
        DrawRectangleRoundedLinesEx(themeHit, 0.5f, 12, fmaxf(2.0f, sh * 0.0025f), fg);
    Music_Hit(themeHit, MA_THEME, 0);
    DrawLineEx((Vector2){ x, sh * 0.115f }, (Vector2){ x + w, sh * 0.115f }, 1.0f, Music_Gray(215));

    const char *hint = "Left/Right choose    A open    B back";
    if (musicUi.sysCount == 0) {
        Music_Text(f, "No installed games with music tracks found.", sw * 0.5f, sh * 0.45f, sh * 0.03f, w, 1, mid);
        Music_Text(f, "B back", sw * 0.5f, sh * 0.955f, sh * 0.021f, w, 1, mid);
        return;
    }

    if (musicUi.col == MUS_COL_PLAYER && musicUi.playing) {
        Music_DrawPlayer(f, x, w, sh);
        hint = "Left/Right choose    A select    L/R prev / next track    Up theme    B back";
    } else {
        if (musicUi.col == MUS_COL_SYS) {
            float centerY = musicUi.playing ? sh * 0.46f : sh * 0.50f;
            Music_Text(f, "Choose a system", sw * 0.5f, centerY - sh * 0.25f, sh * 0.050f, w, 1, fg);
            int perRow = musicUi.sysCount < 4 ? musicUi.sysCount : 4;
            int rows = (musicUi.sysCount + perRow - 1) / perRow;
            float gap = sh * 0.028f;
            float tileW = fminf(sh * 0.34f, (w - gap * (float)(perRow - 1)) / (float)perRow);
            float tileH = rows == 1 ? fminf(sh * 0.30f, tileW * 0.95f) : sh * 0.23f;
            float top = centerY + sh * 0.04f - ((float)rows * tileH + (float)(rows - 1) * gap) * 0.5f;
            for (int i = 0; i < musicUi.sysCount; i++) {
                int row = i / perRow, col = i % perRow;
                int inRow = musicUi.sysCount - row * perRow;
                if (inRow > perRow) inRow = perRow;
                float rowW = (float)inRow * tileW + (float)(inRow - 1) * gap;
                Rectangle r = { (sw - rowW) * 0.5f + (float)col * (tileW + gap),
                                top + (float)row * (tileH + gap), tileW, tileH };
                bool active = i == musicUi.selSys;
                if (active) {
                    DrawRectangleRounded(r, 0.10f, 12, fg);
                    if (musicFocus != 0) {
                        float e = fmaxf(2.0f, sh * 0.003f);
                        DrawRectangleRounded((Rectangle){ r.x + e, r.y + e, r.width - 2*e, r.height - 2*e },
                                             0.10f, 12, bg);
                    }
                }
                Color ink = active && musicFocus == 0 ? bg : fg;
                const MusicSysGroup *s = &musicUi.sys[i];
                Music_Text(f, s->name, r.x + r.width * 0.5f, r.y + r.height * 0.43f,
                           fminf(sh * 0.075f, tileW * 0.24f), r.width * 0.85f, 1, ink);
                const char *count = s->isFolder ? TextFormat("%d tracks", musicUi.fileCount)
                                                : TextFormat("%d games", s->gameCount);
                Music_Text(f, count, r.x + r.width * 0.5f, r.y + r.height * 0.65f,
                           sh * 0.024f, r.width * 0.85f, 1,
                           active && musicFocus == 0 ? Music_Gray(255) : mid);
                Music_Hit(r, MA_SYS, i);
            }
        } else {
            bool tracks = musicUi.col == MUS_COL_TRACK;
            const MusicSysGroup *sg = &musicUi.sys[musicUi.selSys];
            const MusicGameDef *gd = Music_GameAt(musicUi.selSys, musicUi.selGame);
            float listW = w * 0.56f;
            float rightX = x + w * 0.62f, rightW = w * 0.38f;
            Music_Text(f, tracks ? "Tracks" : "Games", x, sh * 0.165f, sh * 0.040f, listW, 0, fg);

            int n = tracks ? Music_CurrentTrackCount() : sg->gameCount;
            int sel = tracks ? musicUi.selTrack : musicUi.selGame;
            int *top = tracks ? &musicUi.topTrack : &musicUi.topGame;
            float listY = sh * 0.215f;
            float listH = (musicUi.playing ? sh * 0.625f : sh * 0.705f);
            float rowH = sh * 0.070f;
            int visible = (int)(listH / rowH);
            if (visible < 1) visible = 1;
            if (sel < *top) *top = sel;
            if (sel >= *top + visible) *top = sel - visible + 1;
            if (*top < 0) *top = 0;

            for (int i = *top; i < n && i < *top + visible; i++) {
                Rectangle r = { x, listY + (float)(i - *top) * rowH, listW, rowH - sh * 0.008f };
                bool active = i == sel;
                bool inverse = active && musicFocus == 0;
                if (inverse) DrawRectangleRounded(r, 0.22f, 12, fg);
                else if (active) DrawRectangleRoundedLinesEx(r, 0.22f, 12, fmaxf(1.0f, sh * 0.002f), fg);
                bool isPlay = musicUi.playing && musicUi.playSys == musicUi.selSys &&
                    (tracks ? musicUi.playTrack == i && (sg->isFolder || musicUi.playGame == musicUi.selGame)
                            : musicUi.playGame == i);
                const char *name;
                const char *extra = "";
                if (tracks) name = sg->isFolder ? musicUi.fileName[i] : gd ? gd->tracks[i].name : "";
                else {
                    const MusicGameDef *g = &musicCatalog[sg->games[i]];
                    name = g->title;
                    extra = TextFormat("%d", g->trackCount);
                }
                Color ink = inverse ? bg : fg;
                float pad = sh * 0.022f, numW = sh * 0.055f;
                float y = r.y + r.height * 0.5f, fs = sh * 0.028f;
                if (isPlay) {
                    float k = sh * 0.009f;
                    Music_Triangle((Vector2){ r.x + pad, y - k }, (Vector2){ r.x + pad, y + k },
                                   (Vector2){ r.x + pad + k * 1.6f, y }, ink);
                } else {
                    char num[16];
                    snprintf(num, sizeof num, "%02d", i + 1);
                    Music_Text(f, num, r.x + pad, y, sh * 0.022f, numW, 0, inverse ? bg : mid);
                }
                Music_Text(f, name, r.x + pad + numW, y, fs, r.width - numW - pad * 2 - sh * 0.055f, 0, ink);
                if (extra[0])
                    Music_Text(f, extra, r.x + r.width - pad, y, sh * 0.022f, sh * 0.05f, 2, inverse ? bg : mid);
                Music_Hit(r, tracks ? MA_TRACK : MA_GAME, i);
            }

            DrawLineEx((Vector2){ x + w * 0.59f, sh * 0.16f },
                       (Vector2){ x + w * 0.59f, listY + listH }, 1.0f, Music_Gray(215));
            float artY = sh * 0.18f;
            float artH = musicUi.playing ? sh * 0.43f : sh * 0.49f;
            Music_DrawCover(0, gd, (Rectangle){ rightX + sh * 0.02f, artY, rightW - sh * 0.04f, artH }, 1);
            float titleY = artY + artH + sh * 0.055f;
            Music_Text(f, gd ? gd->title : "Music Folder", rightX + rightW * 0.5f, titleY,
                       sh * 0.036f, rightW, 1, fg);
            Music_Text(f, TextFormat("%d tracks", Music_CurrentTrackCount()), rightX + rightW * 0.5f,
                       titleY + sh * 0.045f, sh * 0.023f, rightW, 1, mid);
            hint = tracks ? (musicUi.playing ? "Up/Down choose    Left games    Right now playing    A play    B back"
                                            : "Up/Down choose    Left back    A play    B back")
                          : "Up/Down choose    Left systems    Right / A tracks    B back";
        }

        if (musicUi.playing) {
            Rectangle r = { x, sh * 0.855f, w, sh * 0.070f };
            bool active = musicFocus == 2;
            if (active) DrawRectangleRounded(r, 0.25f, 12, fg);
            else DrawLineEx((Vector2){ x, r.y }, (Vector2){ x + w, r.y }, 1.0f, Music_Gray(215));
            Color ink = active ? bg : fg;
            const MusicGameDef *gd = Music_GameAt(musicUi.playSys, musicUi.playGame);
            float pad = sh * 0.012f;
            float art = 0;
            if (gd) {
                Music_DrawCover(1, gd, (Rectangle){ r.x + pad, r.y + pad, r.height * 1.4f, r.height - 2 * pad }, 1);
                art = r.height * 1.4f + pad;
            }
            const char *song = gd ? gd->tracks[musicUi.playTrack].name : musicUi.nowTitle;
            char line[600];
            snprintf(line, sizeof line, "%s   /   %s", song, gd ? gd->title : "Music Folder");
            Music_Text(f, line, r.x + pad + art, r.y + r.height * 0.5f, sh * 0.025f, w * 0.72f - art, 0, ink);
            Music_Text(f, musicUi.paused ? "Paused" : "Now playing", r.x + w - pad, r.y + r.height * 0.5f,
                       sh * 0.023f, w * 0.2f, 2, ink);
            Music_Hit(r, MA_PLAYER, 0);
        }
    }

    if (musicFocus == 1) hint = "A switch black / white theme    Down / B back";
    else if (musicFocus == 2) hint = "A open now playing    Up / B back";
    else if (musicUi.col != MUS_COL_PLAYER) {
        char full[256];
        snprintf(full, sizeof full, "%s    T theme", hint);
        Music_Text(f, full, sw * 0.5f, sh * 0.955f, sh * 0.020f, w, 1, mid);
        return;
    }
    Music_Text(f, hint, sw * 0.5f, sh * 0.955f, sh * 0.020f, w, 1, mid);
}

#endif /* NSO_MUSIC_UI_H */

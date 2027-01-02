/* nsomod.h - the one API every in-process game module exports to NSO
 * (src/embed.h dlopen()s systems/<system>/<game>/build/lib<game>mod.so and calls
 * nsomod_get_api()). Each module wraps one native port, untouched:
 *  - no user-facing window or menu; NSO owns the controller overlay and pause UI;
 *  - the host calls frame() at fps and audio_pull() on its audio path;
 *  - API calls are serialized by NSO. A port may own worker threads internally,
 *    but shutdown() must stop/join work that can access the module. */
#ifndef NSOMOD_H
#define NSOMOD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NSOMOD_API_VERSION 3
/* NSO still loads version 2 modules (built before NsomodFrame had a display
 * aspect): their frame() returns NsomodFrameV2 and NSO reads it that way. */
#define NSOMOD_API_VERSION_MIN 2

typedef struct NsomodInput {        /* SNES pad; NES games ignore x, y, l, r */
    bool up, down, left, right;
    bool a, b, x, y, l, r, select, start;
    float lx, ly, rx, ry;           /* N64: sticks, -1..1, y down; right = C buttons */
    bool z;                         /* N64 Z trigger */
} NsomodInput;

typedef struct NsomodConfig {
    const char *data_path;          /* runtime game data, or the module's save directory
                                       when game data is embedded in the module */
    int sample_rate;                /* e.g. 48000; 0 = no audio */
} NsomodConfig;

typedef struct NsomodFrame {
    const uint8_t *rgb24;           /* width*height*3, RGB24, rows packed */
    int width, height;
    /* Display aspect of the picture, e.g. 4:3 or 16:9 (any pair with the same
     * ratio, so 1920:1080 works). 0:0 = width:height. Internal resolution
     * changes width/height, never the aspect. NSO places and scales the
     * picture; the module never draws bars (docs/PORT_CONTRACT.md). */
    int aspect_x, aspect_y;
} NsomodFrame;

/* What frame() returned up to version 2 (no aspect). */
typedef struct NsomodFrameV2 {
    const uint8_t *rgb24;
    int width, height;
} NsomodFrameV2;

typedef struct NsomodApi {
    int version;
    int fb_w, fb_h;                 /* native frame size (fixed per module): the unenhanced picture
                                       NSO scales by whole numbers (N64: 320x240) */
    double fps;                     /* console frame rate */
    int channels;                   /* audio_pull: 1 = mono, 2 = interleaved stereo */
    bool (*init)(const NsomodConfig *cfg);
    NsomodFrame (*frame)(const NsomodInput *p1);
    /* Copies up to max sample frames (channels int16 each) made since the last call. */
    size_t (*audio_pull)(int16_t *out, size_t max);
    /* The port's own save-state files; NULL = not offered. */
    bool (*state_save)(const char *path);
    bool (*state_load)(const char *path);
    void (*shutdown)(void);
    /* Preserve a live session at Game Selection. NSO does not call shutdown
       on exit and invokes init again on re-entry; explicit Restart still
       calls shutdown/init. */
    bool keep_loaded;
} NsomodApi;

#define NSOMOD_ENTRY "nsomod_get_api"
typedef const NsomodApi *(*nsomod_get_api_fn)(void);
const NsomodApi *nsomod_get_api(void);

/* Optional export (looked up with dlsym, so the API above is unchanged): the
 * Rumble Pak motor after the last frame(), 0 = off .. 1 = full. NSO plays it on
 * the pad (src/pad.h) when the system's Rumble setting is on. */
#define NSOMOD_RUMBLE_ENTRY "nsomod_rumble"
typedef float (*nsomod_rumble_fn)(void);
/* ABI 3 optional export: the same for each of 4 pads (0 = player 1), for local multiplayer. */
#define NSOMOD_RUMBLE_PAD_ENTRY "nsomod_rumble_pad"
typedef float (*nsomod_rumble_pad_fn)(int pad);

/* Optional export: the game's state in memory, for NSO's rewind (src/rewind.h local mode). save()
 * writes `size` bytes; load() restores them before the next frame(). */
typedef struct NsomodSnapshot {
    size_t size;
    bool (*save)(void *buf);
    bool (*load)(const void *buf);
} NsomodSnapshot;
#define NSOMOD_SNAPSHOT_ENTRY "nsomod_snapshot"
typedef const NsomodSnapshot *(*nsomod_snapshot_fn)(void);


/* Optional: true once the game has been completed (its ending / credits reached), for Completionist
 * mode (src/modes.h). NSO polls it while the game runs and remembers the completion. A port using
 * sdk/nsomod_glue.h can define GLUE_COMPLETED and glue_completed() instead. Missing: the game never
 * reports completion. */
#define NSOMOD_COMPLETED_ENTRY "nsomod_completed"
typedef bool (*nsomod_completed_fn)(void);

/* Optional: CVars for the per-port settings page (src/portset.h, src/embed.h). */
#define NSOMOD_CVAR_ENTRY "nsomod_cvar"
#define NSOMOD_CVAR_VERSION 1
typedef struct NsomodCvar {
    int version;
    int (*get_int)(const char *name, int def);
    void (*set_int)(const char *name, int val);
    float (*get_float)(const char *name, float def);
    void (*set_float)(const char *name, float val);
    void (*save)(void);
    void (*apply)(const char *name);   /* live apply after a set; NULL = none extra */
} NsomodCvar;
typedef const NsomodCvar *(*nsomod_cvar_fn)(void);

/* Optional: pictures per second NSO should show (interpolation). 0 or missing =
 * use NsomodApi.fps (the game's own rate). */
#define NSOMOD_PRESENT_FPS_ENTRY "nsomod_present_fps"
typedef double (*nsomod_present_fps_fn)(void);

/* Optional: true if the last frame() advanced game logic (not just an
 * interpolated picture). Missing: every frame() is a logic frame. */
#define NSOMOD_DID_LOGIC_ENTRY "nsomod_did_logic"
typedef bool (*nsomod_did_logic_fn)(void);

/* Optional: true if the next frame() will advance game logic (no leftover
 * interpolated picture). Missing: every frame() advances logic. */
#define NSOMOD_WILL_LOGIC_ENTRY "nsomod_will_logic"
typedef bool (*nsomod_will_logic_fn)(void);

/* Optional: during rewind / fast forward, skip interpolation recording. */
#define NSOMOD_SKIP_INTERP_ENTRY "nsomod_skip_interp"
typedef void (*nsomod_skip_interp_fn)(bool on);

/* Optional (v3): the port's real game frame rate, logic frames per second over a rolling second of
 * real time (not the host's GetFPS); 0 before the game runs. The host draws it on the picture when
 * its port-settings option is on (src/portset.h gNsoShowFps, docs/PORT_CONTRACT.md). Missing: the
 * toggle is hidden (or does nothing). */
#define NSOMOD_GAME_FPS_ENTRY "nsomod_game_fps"
typedef float (*nsomod_game_fps_fn)(void);

/* Optional: NSO reports the host window size when a port starts and when that
 * window is actually resized (IsWindowResized(), never every frame). The module
 * caps its render size at w x h, keeping its aspect, and may enlarge its drawable
 * up to that limit; a port with this export is placed by Embed_DestRectWindow. */
#define NSOMOD_HOST_SIZE_ENTRY "nsomod_host_size"
typedef void (*nsomod_host_size_fn)(int w, int h);

/* ---- API v3 optional exports for raylib ports (docs/PORT_CONTRACT.md) -------------------------
 * Each is looked up with dlsym; a module without it (any v2 module, or a v3 one that hands RGB24)
 * keeps working as before.
 *
 * Shared raylib: the module does not link raylib. It includes NSO's raylib.h / rlgl.h and calls
 * raylib and rlgl, which resolve to NSO's own copy (the dev build's libraylib.so; the release binary
 * exports raylib's API, see the Makefile), in NSO's GL context. That context is current during
 * init() and frame(), both outside NSO's BeginDrawing/EndDrawing. The module never calls
 * InitWindow/CloseWindow or raw GL, flushes its batch (EndTextureMode / rlDrawRenderBatchActive)
 * and leaves the framebuffer, viewport and matrices as it found them. */

/* Optional: the RAYLIB_VERSION string the module was built against. If it is not NSO's, NSO does
 * not start the module (another raylib.h is another ABI). Missing: not checked. */
#define NSOMOD_RAYLIB_VERSION_ENTRY "nsomod_raylib_version"
typedef const char *(*nsomod_raylib_version_fn)(void);

/* Optional: zero-copy picture. The picture as an OpenGL texture in the host's context: the module
 * renders in the host's GL context (current during init() and frame()), into a texture of its own
 * (e.g. a raylib RenderTexture2D), and restores the host's framebuffer, viewport, program and vertex
 * array before returning. NSO copies it once on the GPU into its own RenderTexture. The host
 * draws that texture; frame()'s rgb24 is then not used. No hidden window, no context switch,
 * no glReadPixels, no CPU frame copy.
 * flip_y: true if the texture's rows are bottom-up (OpenGL's order, as in a raylib RenderTexture).
 * NSO draws it onto a top-left canvas with a negative source height. false: rows are top-down
 * (a regular Texture2D); NSO draws it with a positive source height. The copy lands in NSO's
 * RenderTexture, which is itself bottom-up and is presented with a negative source height.
 * Placement still comes from frame(): NsomodFrame aspect_x:aspect_y and NsomodApi fb_w/fb_h
 * (native size); the texture's width/height are detail only. */
typedef struct NsomodTexture {
    unsigned int id;
    int width, height;
    bool flip_y;
} NsomodTexture;
#define NSOMOD_FRAME_TEXTURE_ENTRY "nsomod_frame_texture"
typedef bool (*nsomod_frame_texture_fn)(NsomodTexture *out);

/* The display's refresh rate (the game rate's cap); width/height as nsomod_host_size's. */
#define NSOMOD_SET_TARGET_ENTRY "nsomod_set_target"
typedef void (*nsomod_set_target_fn)(int width, int height, int refresh_hz);

/* Players 1-4, once per tick before that tick's frame() calls; pads[0] is also frame()'s argument. */
#define NSOMOD_INPUT_PADS_ENTRY "nsomod_input_pads"
typedef void (*nsomod_input_pads_fn)(const NsomodInput *pads, int count);

/* Optional: the real time, in seconds, the next frame() covers; called before every frame(). The
 * game's logic advances by it: no fixed step, no interpolation, every frame() is one real update and
 * its picture. It is the time NSO measured that tick (at most 0.1 s), spread over the frames it runs
 * then. Fast forward runs more frames with the same step; a rewound frame is replayed with the step
 * it had; the frame shown after a suspend point load gets 1 / NsomodApi.fps. */
#define NSOMOD_FRAME_DT_ENTRY "nsomod_frame_dt"
typedef void (*nsomod_frame_dt_fn)(double seconds);

/* Optional, test only (tools/oracle.c; NSO never calls it): the console state after the last frame(),
 * so the port can be compared with a reference emulator frame by frame. A field is 0/NULL when the
 * port has no such state. */
typedef struct NsomodApuWrite {
    uint32_t cycle;                 /* CPU cycles after the frame's NMI; NSOMOD_CYCLE_UNKNOWN = not counted */
    uint16_t addr;                  /* NES: $4000-$4017 */
    uint8_t value;
} NsomodApuWrite;
#define NSOMOD_CYCLE_UNKNOWN UINT32_MAX
/* One sound channel's live counters (NES: pulse 1, pulse 2, triangle, noise, DMC). */
typedef struct NsomodApuChannel {
    int32_t length;                 /* length counter (DMC: bytes remaining) */
    int32_t volume;                 /* envelope output 0-15 (DMC: output level 0-127; triangle: 0) */
    int32_t linear;                 /* triangle linear counter, else 0 */
} NsomodApuChannel;
typedef struct NsomodProbe {
    const uint8_t *ram;             /* CPU RAM (NES: 2 KB, $0000-$07FF) */
    size_t ram_size;
    const uint32_t *palette;        /* 64 x 0xRRGGBB: the colours frame()'s rgb24 uses for NES colours $00-$3F */
    const uint32_t *argb;           /* test only: the frame's ARGB pixels, same source as rgb24 */
    const uint8_t *ppu_palette;     /* test only: 32-byte PPU palette RAM */
    size_t ppu_palette_len;
    const uint8_t *ciram;           /* test only: PPU nametable/CIRAM */
    size_t ciram_len;
    const uint8_t *oam;             /* test only: 256-byte OAM */
    size_t oam_len;
    const uint8_t *rgb;          /* test only: displayed frame (no-hardware-limits redraw) */
    size_t rgb_len;
    const NsomodApuWrite *writes;   /* this frame's sound register writes, in order */
    size_t write_count;
    const NsomodApuWrite *reads;    /* this frame's $4016/$4017 reads, in order (test only) */
    size_t read_count;
    NsomodApuChannel channel[5];
    bool has_channels;
    const uint8_t *apu_regs;        /* test only: 24-byte APU register state $4000-$4017 */
    size_t apu_regs_len;
    uint64_t cpu[7];                /* test only: A, X, Y, P (N V - B D I Z C), PC, SP, CPU cycles since
                                     * power-on (DMA included); has_cpu false when the port has no such state */
    bool has_cpu;
} NsomodProbe;
#define NSOMOD_PROBE_ENTRY "nsomod_probe"
typedef bool (*nsomod_probe_fn)(NsomodProbe *out);


/* ---- System-owned data descriptors ----------------------------------------------------------
 * Data that belongs to exactly one system (its theme colors, its music track lists and catalog
 * entries, its controller line art) lives in that system's own files under systems/<id>/ and is
 * described with the types below. NSO keeps all the logic, once, and reads the data from there
 * (src/theme.h, src/music_ui.h, src/padui.h). Descriptors are data only: no functions. */
typedef struct NsomodThemeDesc {
    const char *id;                  /* system id, e.g. "nes" */
    unsigned char background[4];     /* RGBA */
    unsigned char sidebar[4];        /* RGBA */
    bool light;                      /* light sidebar: dark icons and highlight */
} NsomodThemeDesc;

typedef enum {
    MUS_TRIG_NES_RAM = 0,
    MUS_TRIG_SNES_SPC,
    MUS_TRIG_SNES_RAM,
    MUS_TRIG_NES_CALL
} MusicTrigKind;

typedef struct {
    const char *name;
    uint32_t addr;
    uint8_t val;
} MusicTrackDef;

typedef struct {
    const char *sysId;       /* "nes" or "snes" */
    const char *sysName;     /* "NES" or "SNES" */
    const char *dir;         /* e.g. "systems/nes/games/smb" */
    const char *binary;      /* e.g. "libsmbrmod.so" */
    const char *title;
    MusicTrigKind kind;
    int bootFrames;
    bool pressStart;
    const MusicTrackDef *tracks;
    int trackCount;
} MusicGameDef;

typedef struct NsomodVec2 { float x, y; } NsomodVec2;   /* same layout as raylib's Vector2 */
typedef struct NsomodPolyline { const NsomodVec2 *p; int n; } NsomodPolyline;

/* ---- System module data (sdk/nsomod.h) ---------------------------------------------------------
 * Each system's own module library (systems/<id>/lib<id>core.so) exports nsomod_system(), which
 * returns that system's data descriptor. NSO loads the installed systems' module libraries at
 * startup (src/sysmod.h) and reads the data from the descriptors. NSO never includes system files.
 * A system whose library is missing contributes nothing. */
typedef struct NsomodAudioAdapter {
    NsomodApi api;
    size_t (*read)(int16_t *, size_t);
} AudioAdapter;

typedef struct NsomodSystemDesc {
    int version;
    const char *id;                          /* system id, e.g. "nes" */
    const NsomodThemeDesc *theme;            /* NULL: no theme */
    const MusicGameDef *music;               /* NULL: no music catalog */
    int music_count;
    const NsomodPolyline *pad_lines;         /* controller line art; NULL: none */
    int pad_line_count;
    /* NES audio adapter (NES modules return individual samples); NULL: none */
    size_t (*audio_read)(AudioAdapter *a, int16_t *out, size_t max);
    const NsomodApi *(*audio_bind)(AudioAdapter *a, void *dl, const NsomodApi *api,
                                   size_t (*pull)(int16_t *, size_t));
} NsomodSystemDesc;

#define NSOMOD_SYSTEM_VERSION 1
#define NSOMOD_SYSTEM_ENTRY "nsomod_system"
typedef const NsomodSystemDesc *(*nsomod_system_fn)(void);

/* ---- Controller mapping screen data -------------------------------------------------------------
 * Each system describes its controller as shapes in its own reference units, and the buttons the
 * Suspend Menu > Controller screen offers. NSO draws and edits them with one shared screen.
 * Buttons: left column, then right column, top to bottom; each column is two groups. */
#define NSOMOD_PAD_MAX 22
typedef enum {
    NSOMOD_ART_RRECT,       /* rounded rectangle x0,y0 - x1,y1, corner radius r */
    NSOMOD_ART_RECT,
    NSOMOD_ART_PILL,        /* rounded rectangle, filled when lit */
    NSOMOD_ART_FILL_PILL,   /* only the fill, when lit */
    NSOMOD_ART_CIRCLE,      /* centre x0,y0, radius r */
    NSOMOD_ART_FILL_CIRCLE, /* only the fill, when lit */
    NSOMOD_ART_LOOP,
    NSOMOD_ART_BAND,        /* open path p; when lit, filled down to under[] */
    NSOMOD_ART_ARROW,       /* centre x0,y0; direction x1 */
    NSOMOD_ART_CAPSULE,     /* x0,y0 - x1,y1, radius r */
    NSOMOD_ART_ROUND_POLY,  /* rounded polygon; radii per point, or all r when radii is NULL */
    NSOMOD_ART_ROUND_CONVEX
} NsomodPadArtKind;

typedef struct NsomodPadShape {
    NsomodPadArtKind kind;
    int btn;                          /* index in NsomodControllerDesc.names, -1: never lit */
    int weight;                       /* 0: outer line, 1: detail, 2: hairline */
    float x0, y0, x1, y1, r;
    const NsomodVec2 *p;
    int n;
    const NsomodVec2 *under;
    const float *radii;
} NsomodPadShape;

typedef struct NsomodPadButton {
    int btn;
    float x, y;                       /* where the leader line meets the controller */
} NsomodPadButton;

typedef struct NsomodPadGame {
    const char *game;                 /* installed folder systems/<id>/games/<game> */
    const char *repo;                 /* source folder systems/<id>/repos/<repo> */
} NsomodPadGame;

typedef struct NsomodControllerDesc {
    const char *const *names;         /* every button's config name, in PadSys order */
    int name_count;
    const NsomodPadButton *buttons;   /* the buttons shown on the mapping screen */
    int button_count;
    const NsomodPadShape *shapes;
    int shape_count;
    float x, y, width, height;        /* the drawing's box */
    float game_width;                 /* width on the mapping screen, as a fraction of the screen */
    float top, bottom;                /* the leader rows sit above top and below bottom */
    bool turbo;                       /* A and B offer Turbo */
    const char *legend_file;          /* systems/<id>/repos/<game>/<legend_file> */
    const NsomodPadGame *aliases;
    int alias_count;
} NsomodControllerDesc;

/* Optional export, so older system modules keep loading. */
#define NSOMOD_CONTROLLER_ENTRY "nsomod_controller"
typedef const NsomodControllerDesc *(*nsomod_controller_fn)(void);



#ifdef __cplusplus
}
#endif
#endif

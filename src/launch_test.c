#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
#include "launch.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails = 0;
#define EXPECT(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void write_file(const char *path, const char *data)
{
    FILE *f = fopen(path, "wb");
    EXPECT(f != NULL);
    if (!f) return;
    fputs(data ? data : "", f);
    fclose(f);
}

int main(void)
{
    char tmp[] = "/tmp/nso-launch-test-XXXXXX";
    char game[2048], sub[2048], xdg[2048], marker_dir[2048], marker[2048];
    char out[2048];
    char path_a[2048], path_b[2048], path_sub[2048];
    char d1[2048], d2[2048];
    NsoRomImport spec;
    int st;
    char fake_bin[2048], log_path[2048], script[4096];

    if (!mkdtemp(tmp)) { perror("mkdtemp"); return 1; }

    snprintf(game, sizeof(game), "%s/game", tmp);
    snprintf(sub, sizeof(sub), "%s/nested", game);
    snprintf(xdg, sizeof(xdg), "%s/xdg", tmp);
    EXPECT(mkdir(game, 0755) == 0);
    EXPECT(mkdir(sub, 0755) == 0);
    EXPECT(mkdir(xdg, 0755) == 0);
    setenv("XDG_DATA_HOME", xdg, 1);

    spec = (NsoRomImport){
        .ext = ".nes",
        .importArg = "--import-rom",
        .importedRel = "opendana/content/base/pack.json",
    };

    /* No ROM, no marker: not needed. */
    EXPECT(!NsoRomImportDone(&spec));
    EXPECT(!NsoRomImportNeeded(game, &spec, out, sizeof(out)));
    EXPECT(NsoPrepareRomImport(game, "./missing", &spec) == NSO_ROM_IMPORT_SKIP);

    /* A ROM only in a subdirectory is ignored. */
    snprintf(path_sub, sizeof(path_sub), "%s/hidden.nes", sub);
    write_file(path_sub, "nope");
    EXPECT(!NsoFindTopLevelExt(game, ".nes", out, sizeof(out)));
    EXPECT(!NsoRomImportNeeded(game, &spec, out, sizeof(out)));

    /* Two top-level ROMs: pick the lexicographically first; .NES matches. */
    snprintf(path_b, sizeof(path_b), "%s/zeta.nes", game);
    snprintf(path_a, sizeof(path_a), "%s/alpha.NES", game);
    write_file(path_b, "b");
    write_file(path_a, "a");
    EXPECT(NsoFindTopLevelExt(game, ".nes", out, sizeof(out)));
    EXPECT(strcmp(out, path_a) == 0);
    EXPECT(NsoRomImportNeeded(game, &spec, out, sizeof(out)) && strcmp(out, path_a) == 0);

    /* Marker present: skip even if a ROM is there. */
    snprintf(d1, sizeof(d1), "%s/opendana", xdg);
    snprintf(d2, sizeof(d2), "%s/opendana/content", xdg);
    snprintf(marker_dir, sizeof(marker_dir), "%s/opendana/content/base", xdg);
    EXPECT(mkdir(d1, 0755) == 0);
    EXPECT(mkdir(d2, 0755) == 0);
    EXPECT(mkdir(marker_dir, 0755) == 0);
    snprintf(marker, sizeof(marker), "%s/pack.json", marker_dir);
    write_file(marker, "{}");
    EXPECT(NsoRomImportDone(&spec));
    EXPECT(!NsoRomImportNeeded(game, &spec, out, sizeof(out)));
    EXPECT(NsoPrepareRomImport(game, "./missing", &spec) == NSO_ROM_IMPORT_SKIP);

    /* Remove the marker and run a fake importer that records argv and exits 1. */
    EXPECT(unlink(marker) == 0);
    snprintf(fake_bin, sizeof(fake_bin), "%s/fakeimport", game);
    snprintf(log_path, sizeof(log_path), "%s/argv.log", game);
    snprintf(script, sizeof(script),
             "#!/bin/sh\nprintf '%%s\\n' \"$0\" \"$@\" > \"%s\"\nexit 1\n", log_path);
    write_file(fake_bin, script);
    EXPECT(chmod(fake_bin, 0755) == 0);

    st = NsoPrepareRomImport(game, "./fakeimport", &spec);
    EXPECT(st == NSO_ROM_IMPORT_RAN);
    {
        FILE *f = fopen(log_path, "rb");
        char line0[256] = {0}, line1[256] = {0}, line2[2048] = {0};
        EXPECT(f != NULL);
        if (f) {
            if (fgets(line0, sizeof(line0), f)) line0[strcspn(line0, "\n")] = 0;
            if (fgets(line1, sizeof(line1), f)) line1[strcspn(line1, "\n")] = 0;
            if (fgets(line2, sizeof(line2), f)) line2[strcspn(line2, "\n")] = 0;
            fclose(f);
        }
        EXPECT(strcmp(line0, "./fakeimport") == 0);
        EXPECT(strcmp(line1, "--import-rom") == 0);
        EXPECT(strcmp(line2, path_a) == 0);
    }

    EXPECT(NsoPrepareRomImport(game, "./fakeimport", NULL) == NSO_ROM_IMPORT_SKIP);

    {   /* GameEntry.args / .env word lists */
        char buf[64] = "  --boot  --window 640x480 ";
        char *w[4];
        EXPECT(NsoSplitWords(buf, w, 4) == 3);
        EXPECT(strcmp(w[0], "--boot") == 0);
        EXPECT(strcmp(w[1], "--window") == 0);
        EXPECT(strcmp(w[2], "640x480") == 0);
        char one[16] = "A=1 B=2 C=3";
        EXPECT(NsoSplitWords(one, w, 2) == 2);
        EXPECT(strcmp(w[1], "B=2") == 0);
        char none[4] = "   ";
        EXPECT(NsoSplitWords(none, w, 4) == 0);
    }

    {   /* Mednafen: Pixel Perfect and Scanlines are independent Game Screen toggles */
        char buf[1024];
        char *w[40];
#if !defined(_WIN32)
        const int soundArgs = 2;   /* -sound.device sexyal-literal-default */
#else
        const int soundArgs = 0;
#endif
        /* Both on (recommended): integer square scale + scanlines 90, shader none. */
        int n = NsoMednafenArgv("snes", true, true, "/r/Super Mario Kart.sfc", 1920, 1080, buf, sizeof(buf), w, 40);
        EXPECT(n == 33 + soundArgs);
        EXPECT(strcmp(w[0], "-video.fs") == 0 && strcmp(w[1], "0") == 0);
        EXPECT(strcmp(w[3], "state.%X") == 0);
        EXPECT(strcmp(w[4], "-snes.xscale") == 0 && strcmp(w[6], "-snes.yscale") == 0);
        EXPECT(atof(w[5]) == 4.0 && atof(w[7]) == 4.0);             /* 1080/239 floors to 4 */
        EXPECT(strcmp(w[10], "-snes.shader") == 0 && strcmp(w[11], "none") == 0);
        EXPECT(strcmp(w[12], "-snes.videoip") == 0 && strcmp(w[13], "0") == 0);
        EXPECT(strcmp(w[14], "-snes.scanlines") == 0 && strcmp(w[15], "90") == 0);
        EXPECT(strcmp(w[n - 1], "/r/Super Mario Kart.sfc") == 0);
        /* Rewind (Backspace) on, 1800 frames (30 s) of history, before the ROM. */
        EXPECT(strcmp(w[16], "-srwautoenable") == 0 && strcmp(w[17], "1") == 0);
        EXPECT(strcmp(w[18], "-srwframes") == 0 && strcmp(w[19], "1800") == 0);
        /* Rewind, fast forward and pause on F13-F15, pressed by NSO (rewind.h). */
        EXPECT(strcmp(w[20], "-command.state_rewind") == 0 && strcmp(w[21], "keyboard 0x0 104") == 0);
        EXPECT(strcmp(w[22], "-command.fast_forward") == 0 && strcmp(w[23], "keyboard 0x0 105") == 0);
        EXPECT(strcmp(w[24], "-command.pause") == 0 && strcmp(w[25], "keyboard 0x0 106") == 0);
        EXPECT(strcmp(w[26], "-fftoggle") == 0 && strcmp(w[27], "0") == 0);
#if !defined(_WIN32)
        /* ALSA's "default" (the sound server), not Mednafen's hw:0, which NSO's audio owns. */
        EXPECT(strcmp(w[28], "-sound.device") == 0 && strcmp(w[29], "sexyal-literal-default") == 0);
#endif
        /* Pixel Perfect only. */
        n = NsoMednafenArgv("nes", true, false, "a.nes", 1920, 1080, buf, sizeof(buf), w, 40);
        EXPECT(n == 33 + soundArgs && strcmp(w[4], "-nes.xscale") == 0);
        EXPECT(atof(w[5]) == 4.0 && atof(w[7]) == 4.0);             /* integer, square */
        EXPECT(strcmp(w[11], "none") == 0 && strcmp(w[13], "0") == 0);
        EXPECT(strcmp(w[14], "-nes.scanlines") == 0 && strcmp(w[15], "0") == 0);
        /* Scanlines only: non-integer scale, same aspect, videoip 1, scanlines 90. */
        n = NsoMednafenArgv("nes", false, true, "a.nes", 1280, 720, buf, sizeof(buf), w, 40);
        EXPECT(n == 33 + soundArgs && strcmp(w[11], "none") == 0);
        EXPECT(fabs(atof(w[5]) - atof(w[7])) < 0.001);
        EXPECT(fabs(atof(w[7]) - 720.0 / 224.0) < 0.001);
        EXPECT(strcmp(w[13], "1") == 0);
        EXPECT(strcmp(w[14], "-nes.scanlines") == 0 && strcmp(w[15], "90") == 0);
        /* Both off: as large as fits, width-limited, no scanlines. */
        n = NsoMednafenArgv("nes", false, false, "a.nes", 800, 1080, buf, sizeof(buf), w, 40);
        EXPECT(n == 33 + soundArgs && fabs(atof(w[5]) * 256.0 - 800.0) < 0.5);
        EXPECT(fabs(atof(w[5]) - atof(w[7])) < 0.001 && strcmp(w[15], "0") == 0);
        EXPECT(NsoMednafenArgv("nes", false, false, "a.nes", 1920, 1080, buf, 20, w, 40) == 0);
        EXPECT(NsoMednafenArgv("nes", false, false, "a.nes", 1920, 1080, buf, sizeof(buf), w, 5) == 0);
        /* CRT Effect: the nsocrt shader replaces Mednafen's own scanlines (the shader draws the beam lines);
         * the word count stays the same, and scale/aspect are unchanged. */
        n = NsoMednafenArgvEx("nes", true, true, true, 0, "a.nes", 1920, 1080, buf, sizeof(buf), w, 40, NULL, 0);
        EXPECT(n == 33 + soundArgs && strcmp(w[10], "-nes.shader") == 0 && strcmp(w[11], "nsocrt") == 0);
        EXPECT(strcmp(w[14], "-nes.scanlines") == 0 && strcmp(w[15], "0") == 0);
        EXPECT(atof(w[5]) == 4.0 && strcmp(w[13], "0") == 0);
        {   /* extra words (the controller bindings) go right before the ROM */
            char *extra[2] = { (char *)"-nes.input.port1.gamepad.a", (char *)"keyboard 0x0 4 || joystick 0x0 button_1" };
            n = NsoMednafenArgvEx("nes", true, true, false, 0, "a.nes", 1920, 1080, buf, sizeof(buf), w, 40, extra, 2);
            EXPECT(n == 35 + soundArgs && strcmp(w[19], "1800") == 0);
            EXPECT(strcmp(w[28 + soundArgs], "-osd.message_display_time") == 0
                   && strcmp(w[29 + soundArgs], "0") == 0);
            EXPECT(strcmp(w[30 + soundArgs], "-osd.state_display_time") == 0
                   && strcmp(w[31 + soundArgs], "0") == 0);
            EXPECT(strcmp(w[32 + soundArgs], "-nes.input.port1.gamepad.a") == 0
                   && strncmp(w[33 + soundArgs], "keyboard 0x0 4 ||", 17) == 0);
            EXPECT(strcmp(w[34 + soundArgs], "a.nes") == 0);
            EXPECT(NsoMednafenArgvEx("nes", true, true, false, 0, "a.nes", 1920, 1080, buf, sizeof(buf), w, 22, extra, 2) == 0);
        }
        /* NES Integer Scaling: Original / 2x / 4x over Pixel Perfect (videoip 0), 4x clamped to the window */
        EXPECT(NsoScaleParse("1") == 1 && NsoScaleParse("2") == 2 && NsoScaleParse("4") == 4);
        EXPECT(NsoScaleParse("3") == 0 && NsoScaleParse("x") == 0 && NsoScaleParse(NULL) == 0);
        EXPECT(NsoScaleNext(0) == 1 && NsoScaleNext(1) == 2 && NsoScaleNext(2) == 4 && NsoScaleNext(4) == 0);
        EXPECT(NsoScaleFit(4, 3) == 3 && NsoScaleFit(2, 4) == 2 && NsoScaleFit(1, 0) == 1);
        n = NsoMednafenArgvEx("nes", false, true, false, 1, "a.nes", 1920, 1080, buf, sizeof(buf), w, 40, NULL, 0);
        EXPECT(n == 33 + soundArgs && atof(w[5]) == 1.0 && atof(w[7]) == 1.0 && strcmp(w[13], "0") == 0);
        EXPECT(strcmp(w[15], "90") == 0);   /* scanlines unchanged */
        n = NsoMednafenArgvEx("nes", false, false, false, 2, "a.nes", 1920, 1080, buf, sizeof(buf), w, 40, NULL, 0);
        EXPECT(atof(w[5]) == 2.0 && atof(w[7]) == 2.0 && strcmp(w[13], "0") == 0);
        n = NsoMednafenArgvEx("nes", true, false, true, 4, "a.nes", 1920, 1080, buf, sizeof(buf), w, 40, NULL, 0);
        EXPECT(atof(w[5]) == 4.0 && strcmp(w[11], "nsocrt") == 0);
        n = NsoMednafenArgvEx("nes", true, false, false, 4, "a.nes", 1366, 768, buf, sizeof(buf), w, 40, NULL, 0);
        EXPECT(atof(w[5]) == 3.0 && atof(w[7]) == 3.0);
        /* All modules: OSD times 0 so "-srwautoenable 1" does not show
         * "State rewind functionality enabled" on a first-run cfg. */
        n = NsoMednafenArgv("md", true, false, "a.md", 1920, 1080, buf, sizeof(buf), w, 40);
        EXPECT(n == 33 + soundArgs && strcmp(w[4], "-md.xscale") == 0);
        EXPECT(strcmp(w[16], "-srwautoenable") == 0 && strcmp(w[17], "1") == 0);
        EXPECT(strcmp(w[18], "-srwframes") == 0 && strcmp(w[19], "1800") == 0);
        EXPECT(strcmp(w[28 + soundArgs], "-osd.message_display_time") == 0
               && strcmp(w[29 + soundArgs], "0") == 0);
        EXPECT(strcmp(w[30 + soundArgs], "-osd.state_display_time") == 0
               && strcmp(w[31 + soundArgs], "0") == 0);
        EXPECT(strcmp(w[n - 1], "a.md") == 0);
        n = NsoMednafenArgv("nes", true, false, "a.nes", 1920, 1080, buf, sizeof(buf), w, 40);
        {
            int k, hasOsd = 0;
            for (k = 0; k < n; k++)
                if (strcmp(w[k], "-osd.message_display_time") == 0) hasOsd = 1;
            EXPECT(hasOsd);
        }
        n = NsoMednafenArgv("snes", true, false, "a.sfc", 1920, 1080, buf, sizeof(buf), w, 40);
        {
            int k, hasOsd = 0;
            for (k = 0; k < n; k++)
                if (strcmp(w[k], "-osd.message_display_time") == 0) hasOsd = 1;
            EXPECT(hasOsd);
        }
    }

    if (fails) {
        fprintf(stderr, "launch_test: %d failure(s)\n", fails);
        return 1;
    }
    printf("launch_test: ok\n");
    return 0;
}

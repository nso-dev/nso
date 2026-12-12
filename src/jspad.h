/* jspad.h - raw Linux joystick (/dev/input/js*) controls for the controller
 * configuration. Mednafen reads a pad through this same API, so a button or axis
 * recorded here by index is the one its bindings name (padmap.h). Open every js
 * device while a screen needs it; JsPad_Update drains the events. Kinds and
 * indexes are padmap.h's PAD_JS_*. Not Linux: no device, nothing recorded. */
#ifndef NSO_JSPAD_H
#define NSO_JSPAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

bool JsPad_Open(void);                 /* true if at least one device opened */
void JsPad_Close(void);
void JsPad_Update(void);
bool JsPad_AnyDown(void);              /* is any button held or any axis away from its rest */
bool JsPad_Down(int kind, int idx);    /* is that button / axis half held on any device */
/* The first press since the last call (a button down, or an axis moved far from its
 * rest), with Mednafen's 32-hex-digit id of its device. */
bool JsPad_TakePress(int *kind, int *idx, char *devId, size_t n);
/* Mednafen's id of the first js device, without keeping it open. */
bool JsPad_FirstId(char *out, size_t n);
/* Mednafen ids of every connected js device, in js order. Returns the count. */
int JsPad_ListIds(char ids[][40], int max);
/* The same with each device's js number (the N of /dev/input/jsN). */
int JsPad_ListDevs(int js[], char ids[][40], int max);
/* Button presses seen on jsN since it was opened (0 if it is not open). */
unsigned JsPad_Presses(int js);
/* That button / axis half held on jsN only. */
bool JsPad_DownOn(int js, int kind, int idx);
/* jsN's latest press (kind, idx) and a count of its presses (buttons and axes) to tell a new one. */
unsigned JsPad_LastPress(int js, int *kind, int *idx);

/* Field 0..5 (bus, vendor, product, version, axes, buttons) of such an id; 0 if the id is not 32 digits. */
static inline unsigned JsPad_IdField(const char *id, int field)
{
    char tmp[5];
    if (!id || strlen(id) != 32 || field < 0 || field > 5) return 0;
    memcpy(tmp, id + field * 4, 4);
    tmp[4] = '\0';
    return (unsigned)strtoul(tmp, NULL, 16);
}

#endif /* NSO_JSPAD_H */

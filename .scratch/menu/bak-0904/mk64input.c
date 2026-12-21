/* Controller input through raylib (C23), shaped like the game's struct Controller:
 * held buttons, buttonPressed and stickPressed, gathered over the rendered frames
 * between two 30 Hz game frames. Bindings follow NSO's N64 defaults (src/padmap.h). */
#include "mk64.h"

typedef struct {
    int key;
    int button;
    uint16_t bit;
} Bind;

static const Bind binds[] = {
    { 0, GAMEPAD_BUTTON_LEFT_FACE_UP, BTN_DU },    { 0, GAMEPAD_BUTTON_LEFT_FACE_DOWN, BTN_DD },
    { 0, GAMEPAD_BUTTON_LEFT_FACE_LEFT, BTN_DL },  { 0, GAMEPAD_BUTTON_LEFT_FACE_RIGHT, BTN_DR },
    { KEY_ENTER, GAMEPAD_BUTTON_MIDDLE_RIGHT, BTN_START },
    { KEY_X, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, BTN_A }, { KEY_Z, GAMEPAD_BUTTON_RIGHT_FACE_DOWN, BTN_B },
    { KEY_LEFT_SHIFT, GAMEPAD_BUTTON_LEFT_TRIGGER_2, BTN_Z },
    { KEY_C, GAMEPAD_BUTTON_LEFT_TRIGGER_1, BTN_L }, { KEY_V, GAMEPAD_BUTTON_RIGHT_TRIGGER_1, BTN_R },
    { KEY_I, -1, BTN_CU }, { KEY_K, -1, BTN_CD }, { KEY_J, -1, BTN_CL }, { KEY_L, -1, BTN_CR },
};

static uint16_t held, pressed, stick_dirs, stick_pressed, injected;

/* Stick direction bits: the arrow keys are the stick, plus the pad's left stick past half way. */
static uint16_t read_stick(void) {
    uint16_t d = 0;
    if (IsKeyDown(KEY_UP)) d |= BTN_DU;
    if (IsKeyDown(KEY_DOWN)) d |= BTN_DD;
    if (IsKeyDown(KEY_LEFT)) d |= BTN_DL;
    if (IsKeyDown(KEY_RIGHT)) d |= BTN_DR;
    if (IsGamepadAvailable(0)) {
        float x = GetGamepadAxisMovement(0, GAMEPAD_AXIS_LEFT_X), y = GetGamepadAxisMovement(0, GAMEPAD_AXIS_LEFT_Y);
        if (y < -0.5f) d |= BTN_DU;
        if (y > 0.5f) d |= BTN_DD;
        if (x < -0.5f) d |= BTN_DL;
        if (x > 0.5f) d |= BTN_DR;
    }
    return d;
}

void pad_poll(void) {
    uint16_t now = 0;
    for (size_t i = 0; i < sizeof binds / sizeof binds[0]; i++) {
        bool down = (binds[i].key && IsKeyDown(binds[i].key)) ||
                    (binds[i].button >= 0 && IsGamepadAvailable(0) && IsGamepadButtonDown(0, binds[i].button));
        if (down) now |= binds[i].bit;
    }
    pressed |= now & (uint16_t)~held;
    held = now;
    uint16_t s = read_stick();
    stick_pressed |= s & (uint16_t)~stick_dirs;
    stick_dirs = s;
}

void pad_inject(uint16_t p) { injected |= p; }

Pad pad_take(void) {
    Pad p = { .held = held, .pressed = (uint16_t)(pressed | injected), .stick_pressed = stick_pressed };
    pressed = stick_pressed = injected = 0;
    return p;
}

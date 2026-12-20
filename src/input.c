/* input.c — keyboard and gamepads to ng_input_t (see input.h). */
#include "input.h"
#include "settings.h"
#include <stdio.h>
#include <string.h>

static const char *const k_act_key[ACT_COUNT] = {
    "up", "down", "left", "right", "a", "b", "c", "d", "start", "select", "switch"
};
static const char *const k_act_name[ACT_COUNT] = {
    "Up", "Down", "Left", "Right", "A", "B", "C", "D", "Start", "Select", "Switch Fielder"
};
static const uint8_t k_act_bit[ACT_COUNT] = { NG_UP, NG_DOWN, NG_LEFT, NG_RIGHT, NG_A, NG_B, NG_C, NG_D, 0, 0, 0 };

/* Neo Geo A/B/C/D on the face buttons in reading order: south, east, west, north. */
static const char *const k_default[2][ACT_COUNT] = {
    { "key:Up, pad:dpup, axis:lefty-", "key:Down, pad:dpdown, axis:lefty+",
      "key:Left, pad:dpleft, axis:leftx-", "key:Right, pad:dpright, axis:leftx+",
      "key:Z, pad:a", "key:X, pad:b", "key:C, pad:x", "key:V, pad:y",
      "key:Return, pad:start", "key:Backspace, pad:back",
      "key:Tab, pad:leftshoulder, pad:rightshoulder" },
    { "pad:dpup, axis:lefty-", "pad:dpdown, axis:lefty+", "pad:dpleft, axis:leftx-", "pad:dpright, axis:leftx+",
      "pad:a", "pad:b", "pad:x", "pad:y", "pad:start", "pad:back",
      "pad:leftshoulder, pad:rightshoulder" },
};

enum { B_KEY, B_BUTTON, B_AXIS };
typedef struct { uint8_t kind; int8_t dir; int16_t code; } bind_t;   /* code: scancode, button or axis */

static bind_t s_bind[2][ACT_COUNT][INPUT_MAX_BINDS];
static int s_nbind[2][ACT_COUNT];
static SDL_Gamepad *s_pad[2];
static SDL_GamepadType s_last_type = SDL_GAMEPAD_TYPE_STANDARD;
static int s_last_pad;
static char s_msg[160];
static int s_has_msg;

#define AXIS_ON 13000          /* ~40% of the travel */
#define AXIS_CAPTURE 22000

/* ---- tokens ---- */

static int parse(const char *tok, bind_t *b) {
    if (!strncmp(tok, "key:", 4)) {
        SDL_Scancode sc = SDL_GetScancodeFromName(tok + 4);
        if (sc == SDL_SCANCODE_UNKNOWN) return -1;
        b->kind = B_KEY; b->code = (int16_t)sc; b->dir = 0;
        return 0;
    }
    if (!strncmp(tok, "pad:", 4)) {
        SDL_GamepadButton bt = SDL_GetGamepadButtonFromString(tok + 4);
        if (bt == SDL_GAMEPAD_BUTTON_INVALID) return -1;
        b->kind = B_BUTTON; b->code = (int16_t)bt; b->dir = 0;
        return 0;
    }
    if (!strncmp(tok, "axis:", 5)) {
        char name[32];
        size_t n = strlen(tok + 5);
        if (n < 2 || n >= sizeof(name)) return -1;
        memcpy(name, tok + 5, n - 1);
        name[n - 1] = 0;
        char sign = tok[5 + n - 1];
        SDL_GamepadAxis ax = SDL_GetGamepadAxisFromString(name);
        if (ax == SDL_GAMEPAD_AXIS_INVALID || (sign != '+' && sign != '-')) return -1;
        b->kind = B_AXIS; b->code = (int16_t)ax; b->dir = (int8_t)(sign == '+' ? 1 : -1);
        return 0;
    }
    return -1;
}

static void format(const bind_t *b, char *out, size_t n) {
    if (b->kind == B_KEY) snprintf(out, n, "key:%s", SDL_GetScancodeName((SDL_Scancode)b->code));
    else if (b->kind == B_BUTTON) snprintf(out, n, "pad:%s", SDL_GetGamepadStringForButton((SDL_GamepadButton)b->code));
    else snprintf(out, n, "axis:%s%c", SDL_GetGamepadStringForAxis((SDL_GamepadAxis)b->code), b->dir > 0 ? '+' : '-');
}

static void load_list(int p, int a, const char *list) {
    s_nbind[p][a] = 0;
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", list);
    for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
        while (*tok == ' ') tok++;
        char *end = tok + strlen(tok);
        while (end > tok && end[-1] == ' ') *--end = 0;
        bind_t b;
        if (!*tok) continue;
        if (parse(tok, &b)) { fprintf(stderr, "[input] p%d_%s: cannot read \"%s\"\n", p + 1, k_act_key[a], tok); continue; }
        if (s_nbind[p][a] < INPUT_MAX_BINDS) s_bind[p][a][s_nbind[p][a]++] = b;
    }
}

static void save_list(int p, int a) {
    char key[32], val[256] = "", t[64];
    snprintf(key, sizeof(key), "p%d_%s", p + 1, k_act_key[a]);
    for (int i = 0; i < s_nbind[p][a]; i++) {
        format(&s_bind[p][a][i], t, sizeof(t));
        if (i) strncat(val, ", ", sizeof(val) - strlen(val) - 1);
        strncat(val, t, sizeof(val) - strlen(val) - 1);
    }
    settings_set(key, val[0] ? val : "none");
}

/* ---- setup ---- */

void input_init(void) {
    for (int p = 0; p < 2; p++)
        for (int a = 0; a < ACT_COUNT; a++) {
            char key[32];
            snprintf(key, sizeof(key), "p%d_%s", p + 1, k_act_key[a]);
            const char *v = settings_get(key, k_default[p][a]);
            load_list(p, a, strcmp(v, "none") ? v : "");
        }
}

void input_defaults(int p) {
    for (int a = 0; a < ACT_COUNT; a++) {
        load_list(p, a, k_default[p][a]);
        save_list(p, a);
    }
}

int input_bind(int p, int a, const char *token) {
    bind_t b;
    if (parse(token, &b)) return -1;
    for (int i = 0; i < s_nbind[p][a]; i++)
        if (!memcmp(&s_bind[p][a][i], &b, sizeof(b))) return 1;
    if (s_nbind[p][a] == INPUT_MAX_BINDS) {          /* full: the oldest goes */
        memmove(&s_bind[p][a][0], &s_bind[p][a][1], (INPUT_MAX_BINDS - 1) * sizeof(bind_t));
        s_nbind[p][a]--;
    }
    s_bind[p][a][s_nbind[p][a]++] = b;
    save_list(p, a);
    return 0;
}

void input_clear(int p, int a) {
    s_nbind[p][a] = 0;
    save_list(p, a);
}

/* ---- pads ---- */

static void say(const char *fmt, const char *name, int player) {
    snprintf(s_msg, sizeof(s_msg), fmt, name ? name : "Controller", player);
    s_has_msg = 1;
}

static void pad_added(SDL_JoystickID id) {
    for (int i = 0; i < 2; i++)
        if (s_pad[i] && SDL_GetGamepadID(s_pad[i]) == id) return;
    for (int i = 0; i < 2; i++)
        if (!s_pad[i]) {
            s_pad[i] = SDL_OpenGamepad(id);
            if (s_pad[i]) {
                fprintf(stderr, "[input] %s (%04x:%04x) is player %d\n", SDL_GetGamepadName(s_pad[i]),
                        SDL_GetGamepadVendor(s_pad[i]), SDL_GetGamepadProduct(s_pad[i]), i + 1);
                say("%s: player %d", SDL_GetGamepadName(s_pad[i]), i + 1);
                s_last_type = SDL_GetGamepadType(s_pad[i]);
            }
            return;
        }
}

static void pad_removed(SDL_JoystickID id) {
    for (int i = 0; i < 2; i++)
        if (s_pad[i] && SDL_GetGamepadID(s_pad[i]) == id) {
            say("%s disconnected (player %d)", SDL_GetGamepadName(s_pad[i]), i + 1);
            SDL_CloseGamepad(s_pad[i]);
            s_pad[i] = NULL;
        }
}

void input_event(const SDL_Event *e) {
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED: pad_added(e->gdevice.which); break;
    case SDL_EVENT_GAMEPAD_REMOVED: pad_removed(e->gdevice.which); break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        s_last_pad = 1;
        s_last_type = SDL_GetGamepadTypeForID(e->gbutton.which);
        break;
    case SDL_EVENT_KEY_DOWN:
        s_last_pad = 0;
        break;
    default: break;
    }
}

void input_shutdown(void) {
    for (int i = 0; i < 2; i++)
        if (s_pad[i]) { SDL_CloseGamepad(s_pad[i]); s_pad[i] = NULL; }
}

const char *input_pad_name(int player) { return s_pad[player] ? SDL_GetGamepadName(s_pad[player]) : NULL; }
int input_last_was_pad(void) { return s_last_pad; }

const char *input_take_message(void) {
    if (!s_has_msg) return NULL;
    s_has_msg = 0;
    return s_msg;
}

/* ---- reading ---- */

static int active(int p, const bind_t *b, const bool *keys) {
    switch (b->kind) {
    case B_KEY:
        /* Alt+Enter is full screen, not Start */
        if ((b->code == SDL_SCANCODE_RETURN || b->code == SDL_SCANCODE_KP_ENTER) && (SDL_GetModState() & SDL_KMOD_ALT)) return 0;
        return keys[b->code];
    case B_BUTTON: return s_pad[p] && SDL_GetGamepadButton(s_pad[p], (SDL_GamepadButton)b->code);
    default: {
        if (!s_pad[p]) return 0;
        int v = SDL_GetGamepadAxis(s_pad[p], (SDL_GamepadAxis)b->code);
        return b->dir > 0 ? v > AXIS_ON : v < -AXIS_ON;
    }
    }
}

static int s_switch_prev[2], s_switch_edge[2];

int input_switch_edge(int player) {
    return (player >= 0 && player < 2) ? s_switch_edge[player] : 0;
}

void input_read(ng_input_t *in) {
    const bool *keys = SDL_GetKeyboardState(NULL);
    for (int p = 0; p < 2; p++) {
        uint8_t bits = 0, start = 0, select = 0;
        int sw = 0;
        for (int a = 0; a < ACT_COUNT; a++) {
            int on = 0;
            for (int i = 0; i < s_nbind[p][a] && !on; i++) on = active(p, &s_bind[p][a][i], keys);
            if (!on) continue;
            if (a == ACT_START) start = 1;
            else if (a == ACT_SELECT) select = 1;
            else if (a == ACT_SWITCH) sw = 1;
            else bits |= k_act_bit[a];
        }
        s_switch_edge[p] = sw && !s_switch_prev[p];
        s_switch_prev[p] = sw;
        /* A joystick can't push both ways at once; neither wins. */
        if ((bits & (NG_UP | NG_DOWN)) == (NG_UP | NG_DOWN)) bits &= (uint8_t)~(NG_UP | NG_DOWN);
        if ((bits & (NG_LEFT | NG_RIGHT)) == (NG_LEFT | NG_RIGHT)) bits &= (uint8_t)~(NG_LEFT | NG_RIGHT);
        if (p == 0) { in->p1 |= bits; in->start1 |= start; in->select1 |= select; }
        else { in->p2 |= bits; in->start2 |= start; in->select2 |= select; }
    }
}

/* ---- names ---- */

const char *input_action_name(int act) { return k_act_name[act]; }

enum { FAM_XBOX, FAM_PS, FAM_NINTENDO };
static int family(SDL_GamepadType t) {
    switch (t) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return FAM_PS;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return FAM_NINTENDO;
    default: return FAM_XBOX;
    }
}

static const char *button_name(SDL_GamepadType type, SDL_GamepadButton b) {
    static const char *const labels[] = { "?", "A", "B", "X", "Y", "Cross", "Circle", "Square", "Triangle" };
    int f = family(type);
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_WEST: case SDL_GAMEPAD_BUTTON_NORTH: {
        SDL_GamepadButtonLabel l = SDL_GetGamepadButtonLabelForType(type, b);
        return (int)l > 0 && (int)l < (int)(sizeof(labels) / sizeof(labels[0])) ? labels[l] : "?";
    }
    case SDL_GAMEPAD_BUTTON_BACK: return f == FAM_PS ? (type == SDL_GAMEPAD_TYPE_PS5 ? "Create" : "Share") : f == FAM_NINTENDO ? "-" : "View";
    case SDL_GAMEPAD_BUTTON_START: return f == FAM_PS ? "Options" : f == FAM_NINTENDO ? "+" : "Menu";
    case SDL_GAMEPAD_BUTTON_GUIDE: return f == FAM_PS ? "PS" : f == FAM_NINTENDO ? "Home" : "Guide";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return f == FAM_PS ? "L1" : f == FAM_NINTENDO ? "L" : "LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return f == FAM_PS ? "R1" : f == FAM_NINTENDO ? "R" : "RB";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return f == FAM_PS ? "L3" : "LS";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return f == FAM_PS ? "R3" : "RS";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "D-pad Up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "D-pad Down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "D-pad Left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-pad Right";
    case SDL_GAMEPAD_BUTTON_MISC1: return f == FAM_NINTENDO ? "Capture" : f == FAM_PS ? "Mic" : "Share";
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return "Touchpad";
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1: return "Paddle R1";
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1: return "Paddle L1";
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2: return "Paddle R2";
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2: return "Paddle L2";
    default: return SDL_GetGamepadStringForButton(b);
    }
}

static const char *axis_name(SDL_GamepadType type, SDL_GamepadAxis a, int dir) {
    int f = family(type);
    switch (a) {
    case SDL_GAMEPAD_AXIS_LEFTX: return dir > 0 ? "L-stick Right" : "L-stick Left";
    case SDL_GAMEPAD_AXIS_LEFTY: return dir > 0 ? "L-stick Down" : "L-stick Up";
    case SDL_GAMEPAD_AXIS_RIGHTX: return dir > 0 ? "R-stick Right" : "R-stick Left";
    case SDL_GAMEPAD_AXIS_RIGHTY: return dir > 0 ? "R-stick Down" : "R-stick Up";
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return f == FAM_PS ? "L2" : f == FAM_NINTENDO ? "ZL" : "LT";
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return f == FAM_PS ? "R2" : f == FAM_NINTENDO ? "ZR" : "RT";
    default: return "?";
    }
}

const char *input_button_label(SDL_GamepadButton button) { return button_name(s_last_type, button); }

void input_binding_text(int p, int a, char *out, size_t n) {
    SDL_GamepadType type = s_pad[p] ? SDL_GetGamepadType(s_pad[p]) : s_last_type;
    out[0] = 0;
    for (int i = 0; i < s_nbind[p][a]; i++) {
        const bind_t *b = &s_bind[p][a][i];
        char t[64];
        if (b->kind == B_KEY) {
            const char *k = SDL_GetKeyName(SDL_GetKeyFromScancode((SDL_Scancode)b->code, SDL_KMOD_NONE, false));
            snprintf(t, sizeof(t), "%s", k && *k ? k : SDL_GetScancodeName((SDL_Scancode)b->code));
        } else if (b->kind == B_BUTTON) {
            snprintf(t, sizeof(t), "Pad %s", button_name(type, (SDL_GamepadButton)b->code));
        } else {
            snprintf(t, sizeof(t), "Pad %s", axis_name(type, (SDL_GamepadAxis)b->code, b->dir));
        }
        if (i) strncat(out, ", ", n - strlen(out) - 1);
        strncat(out, t, n - strlen(out) - 1);
    }
    if (!out[0]) snprintf(out, n, "-");
}

void input_button_text(int p, int a, int pad, char *out, size_t n) {
    SDL_GamepadType type = s_pad[p] ? SDL_GetGamepadType(s_pad[p]) : s_last_type;
    const bind_t *pick = NULL;
    for (int pass = 0; pass < 2 && !pick; pass++)        /* the kind asked for, else any */
        for (int i = 0; i < s_nbind[p][a] && !pick; i++) {
            const bind_t *b = &s_bind[p][a][i];
            if (pass || (b->kind == B_KEY) == !pad) pick = b;
        }
    if (!pick) { snprintf(out, n, "(none)"); return; }
    if (pick->kind == B_KEY) {
        const char *k = SDL_GetKeyName(SDL_GetKeyFromScancode((SDL_Scancode)pick->code, SDL_KMOD_NONE, false));
        snprintf(out, n, "%s", k && *k ? k : SDL_GetScancodeName((SDL_Scancode)pick->code));
    } else if (pick->kind == B_BUTTON) {
        snprintf(out, n, "%s", button_name(type, (SDL_GamepadButton)pick->code));
    } else {
        snprintf(out, n, "%s", axis_name(type, (SDL_GamepadAxis)pick->code, pick->dir));
    }
}

int input_capture(const SDL_Event *e, char *token, size_t n) {
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        if (e->key.repeat || e->key.scancode == SDL_SCANCODE_ESCAPE) return 0;
        snprintf(token, n, "key:%s", SDL_GetScancodeName(e->key.scancode));
        return 1;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (e->gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) return 0;
        snprintf(token, n, "pad:%s", SDL_GetGamepadStringForButton((SDL_GamepadButton)e->gbutton.button));
        return 1;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e->gaxis.value > AXIS_CAPTURE || e->gaxis.value < -AXIS_CAPTURE) {
            int trigger = e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
            if (trigger && e->gaxis.value < 0) return 0;
            snprintf(token, n, "axis:%s%c", SDL_GetGamepadStringForAxis((SDL_GamepadAxis)e->gaxis.axis),
                     e->gaxis.value > 0 ? '+' : '-');
            return 1;
        }
        return 0;
    default:
        return 0;
    }
}

/* Keyboard and gamepads, mapped to the Neo Geo's controls for two players.
 *
 * Each player's action has up to INPUT_MAX_BINDS bindings, saved in
 * settings.ini as "p1_a = key:Z, pad:a": key:<SDL scancode name>,
 * pad:<SDL gamepad button>, axis:<SDL gamepad axis><+|->. Pad bindings
 * mean that player's pad: the first pad connected is player 1's, the
 * second player 2's. */
#pragma once
#include <SDL3/SDL.h>
#include <neogeorecomp/neogeo.h>

enum { ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_A, ACT_B, ACT_C, ACT_D, ACT_START, ACT_SELECT, ACT_SWITCH, ACT_COUNT };
#define INPUT_MAX_BINDS 4

void        input_init(void);                      /* bindings from settings; opens pads already there */
void        input_event(const SDL_Event *e);       /* hot-plug, and which device was used last */
void        input_read(ng_input_t *in);
int         input_switch_edge(int player);         /* 1 on rising edge of ACT_SWITCH */
void        input_shutdown(void);

const char *input_action_name(int act);
void        input_binding_text(int player, int act, char *out, size_t n);
/* The first key (pad = 0) or pad button (pad = 1) bound to the action, by its name: "Z", "Cross" */
void        input_button_text(int player, int act, int pad, char *out, size_t n);
int         input_bind(int player, int act, const char *token);   /* adds; 0 = ok, 1 = was there */
void        input_clear(int player, int act);
void        input_defaults(int player);
/* While rebinding: a key, pad button or stick push in `e` as a token. */
int         input_capture(const SDL_Event *e, char *token, size_t n);

const char *input_pad_name(int player);           /* NULL: no pad */
int         input_last_was_pad(void);              /* the last input came from a pad */
/* What the pad last used calls `button` (for prompts), e.g. "A" or "Cross". */
const char *input_button_label(SDL_GamepadButton button);
/* One message for the screen ("Pad connected: ..."), or NULL. */
const char *input_take_message(void);

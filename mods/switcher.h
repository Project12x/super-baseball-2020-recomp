/* switcher.h — runtime hook module for manual fielder switching. */
#pragma once

int  switcher_args(int *argc, char **argv);    /* --switch-fix, --switch-log */
void switcher_init(int fix, int switchable);
void switcher_set(int fix);
int  switcher_on(void);
void switcher_frame(long frame);
int  switcher_selected(void);                  /* 0..8 or -1 */
void switcher_trigger(int player);             /* called by window.c on ACT_SWITCH rising edge */

/* widescreen.h — 16:9 widescreen hooks (wing columns + widened entity culling). */
#pragma once

int  widescreen_args(int *argc, char **argv);
void widescreen_init(void);
void widescreen_set(int on);
int  widescreen_on(void);
int  widescreen_scene_wide(void);
int  widescreen_fielding_map_active(void);
int  widescreen_diamond_on_screen(void);
void widescreen_hud_set(int on);
int  widescreen_hud_on(void);
int  widescreen_hud_mask(void);

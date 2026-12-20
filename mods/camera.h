/* Fielding camera look-ahead mod (mods/README.md #12b). */
#pragma once

int  camera_args(int *argc, char **argv);
void camera_init(void);
void camera_set(int on);
int  camera_on(void);
void camera_frame(long frame);

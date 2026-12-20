/* throws.h — runtime hook module for preventing unintended throw interceptions. */
#pragma once

int  throws_args(int *argc, char **argv);   /* --throw-fix, --throw-log */
void throws_init(int fix, int switchable);
void throws_set(int fix);
int  throws_on(void);
void throws_frame(long frame);

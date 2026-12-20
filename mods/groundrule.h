/* Ground-rule double mod for balls stuck in the stands (mods/README.md #8). */
#pragma once

int  groundrule_args(int *argc, char **argv);
void groundrule_init(void);
void groundrule_set(int on);
int  groundrule_on(void);
void groundrule_frame(long frame);

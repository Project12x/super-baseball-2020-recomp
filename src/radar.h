/* radar.h — reads live work RAM into radar_state_t for radar_draw(). */
#pragma once
#include "radar_logic.h"

void radar_set_enabled(int on);
int  radar_enabled(void);
int  radar_is_active_now(void);
void radar_snapshot(radar_state_t *out);

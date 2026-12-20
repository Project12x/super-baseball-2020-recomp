/* radar.h — reads live work RAM into radar_state_t for radar_draw(). */
#pragma once
#include "radar_logic.h"

void radar_snapshot(radar_state_t *out);

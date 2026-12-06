/* (Longshot Oberon) The game's HD rumble on the DualSense's actuators (host/ps5/haptics.c), for player 0's pad. */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the haptic path on the first call (once player 0 has a pad); true while it plays, false when it is switched off,
 * could not start or failed later (the pad is then in the two-motor rumble mode, and the motor rumble applies). */
bool haptics_active(void);
/* One side's value (0 left, 1 right): amplitudes 0..1, frequencies in Hz. A side not set for 250 ms fades out. */
void haptics_set(int side, float amp_low, float freq_low, float amp_high, float freq_high);
/* Stops the feeder and closes the port; the pad goes back to the two-motor mode. */
void haptics_stop(void);

#ifdef __cplusplus
}
#endif

/* Saving the battery while the drone plays: the screen dims after a while without a press (the sound
 * goes on), frames that haven't changed aren't shown again, and the battery's level is read for the
 * header. No SDL here, so the harness can run it; main_trimui.c does the dimming and the drawing. */
#pragma once

/* the dim: after dim_ms without a press (0: never) */
void power_init(int dim_ms);
/* a press (or a stick moved): 1 if it only woke the screen and must go no further */
int power_press(int now_ms);
/* once a frame: 1 the screen should dim now, -1 it should come back now, 0 nothing to do */
int power_tick(int now_ms);
int power_dimmed(void);

/* the frames: how long until the next one, given how many in a row came out the same (a press draws at
 * once whatever this says) */
int power_frame_ms(int same_frames);

/* the battery, from a power_supply folder (/sys/class/power_supply, or the harness's): its level in
 * percent (-1: none found) and whether it charges */
int power_battery(const char *root, int *charging);

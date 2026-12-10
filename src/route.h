/* Where the sound goes on the output's channels (brickio's process_mc gives the app every channel).
 * MULTICHANNEL off: the mix on the pair chosen in the audio pop-up (OUT CH), as before 0.7.2.
 * On: channels 1-2 the mix, 3-7 the five strings, each alone and mono (the plan's layout).
 * A lane past the interface's channels is dropped: its string is in the mix anyway. A one-channel
 * output gets the mix in mono, as brickio gives it.
 *
 * The audio thread routes with a table made on the main thread: two tables and an atomic index, so a
 * change is taken whole at the start of a callback, never half made. */
#pragma once
#include "engine.h" /* NS */

#define ROUTE_MAXCH 32 /* brickio's most on the direct path */
#define ROUTE_NONE 0xff

typedef struct {
    int mix_at;                  /* the mix's first channel (0: 1-2) */
    unsigned char lane_at[NS];   /* each string's channel, or ROUTE_NONE */
} RouteTable;

/* the table for a setting: multichannel 0/1, out_pair the pop-up's OUT CH (0: 1-2) */
void route_build(RouteTable *t, int multichannel, int out_pair);
/* frames of the mix (stereo float) and the lanes (NS floats a frame, or NULL: silence) into out
 * (out_ch interleaved, already zeroed). Nothing past out_ch is written */
void route_apply(const RouteTable *t, const float *mix, const float *lanes, float *out, int out_ch, int frames);
/* the channels a lane reaches on an output of out_ch: how many strings have their own (for the row) */
int route_lanes_heard(const RouteTable *t, int out_ch);

/* main thread: a new setting for the audio thread (made in the table it isn't reading) */
void route_set(int multichannel, int out_pair);
/* audio thread, once a callback: the table to route with (copied, so a change can't tear it) */
void route_take(RouteTable *t);

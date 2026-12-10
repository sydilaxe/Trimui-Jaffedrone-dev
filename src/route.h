/* Where the sound goes on the interface's channels (brickio 0.7.2's process_mc: every channel is the
 * app's to fill).
 *
 *   MULTICHANNEL OFF  the mix on the pair chosen in the audio pop-up (OUT CH; 1-2 at first), as before
 *                     process_mc: a pair the interface hasn't falls back to 1-2, a mono output gets
 *                     the two sides' average
 *   MULTICHANNEL ON   1-2 the mix; 3-7 strings 1-5, each mono (dry, lined up with the mix). The strings
 *                     stay in the mix as well, so 1-2 sound the same either way. A string whose channel
 *                     the interface hasn't is dropped (it is still in the mix)
 *
 * The routing is a table made on the main thread (route_make) and handed to the audio thread through a
 * double buffer and an atomic index (route_publish / route_current), so the audio thread never sees half a
 * change, and never waits, allocates or locks. route_apply is all the audio thread does with it; the
 * channel count is its argument, read each call (it changes when the interface does). Jaffedrone is a
 * synth: no input (no_input = 1), so nothing here routes one. */
#pragma once
#include <stdint.h>

#define ROUTE_LANES 5    /* the strings (NS) */
#define ROUTE_MAXCH 32   /* the most channels brickio hands an app (direct path) */
#define ROUTE_LANE0 2    /* string 1's channel, counted from 0 (output 3) */

typedef struct {
    int multichannel;            /* the setting */
    int mix_ch;                  /* the mix's left channel, from 0 (its right is the next) */
    int8_t lane_ch[ROUTE_LANES]; /* each string's channel, from 0, or -1: not sent on its own */
} Route;

/* the table for the setting and the pop-up's OUT CH pair (UaStatus.out_pair) */
void route_make(Route *r, int multichannel, int out_pair);

/* out: out_ch channels interleaved, already zeroed (brickio does). mix: the engine's 16-bit stereo;
 * lanes: ROUTE_LANES floats a frame, or NULL (silent). Writes nothing past out_ch. Real-time safe */
void route_apply(const Route *r, const int16_t *mix, const float *lanes, float *out, int out_ch, int frames);

/* how many of the strings have a channel on an interface with out_ch outputs */
int route_lanes_on(const Route *r, int out_ch);

/* the hand-over: the main thread writes the slot the audio thread isn't reading, then flips the index. The
 * audio thread says which slot it took (seen); until it has taken the newest, the main thread writes nothing
 * (route_publish returns 0: try again next frame), so a slot is never rewritten while it is being read */
typedef struct {
    Route slot[2];
    int ix;   /* the slot to read (atomic) */
    int seen; /* the slot the audio thread took last (atomic) */
} RouteBox;
void route_box_init(RouteBox *b, const Route *r);
int route_publish(RouteBox *b, const Route *r); /* main thread: 1 handed over, 0 not yet (call again) */
const Route *route_current(RouteBox *b);        /* audio thread: once a callback */

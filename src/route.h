/* Where the sound goes on the interface's channels (brickio's process_mc: every channel is the app's to fill),
 * by brickio's routing (lib/brickio/uaroute.h), as in the other TrimUI apps, on Jaffedrone's own page: one lane a
 * string, STRING 1 .. STRING 5, each with
 *   OUT  MAIN OUT (only in the mix), or an output of its own as well: one channel, or a pair (the string,
 *        mono, on both sides)
 * A string is always in the mix too (UAR_LANE_MIXED: its own output is a dry copy, lined up with the mix).
 * Where a string's own output takes up the main pair (the pop-up's OUT CH), the mix isn't sent at all.
 *
 * Presets: MIX ONLY (the mix on OUT CH, exactly as before) and STEMS (the mix on OUT CH, strings 1-5 on 3-7,
 * each mono: the old MULTICHANNEL ON), TWO OUTS (the strings together on 3-4) and FOUR OUTS (strings 1-2 on 3-4, 3-4 on
 * 5-6, 5 on 7-8), for a stereo interface on each pair (brickio's OUTPUT 2 to 4). Kept in jaffedrone_routing.cfg; the old jaffedrone_audio.cfg
 * multichannel=1 is read into it once.
 *
 * The main thread changes the routing (the page) and publishes it (route_box); the audio thread follows it
 * (uar_follow, a 10 ms dip around a change), and each call makes the table for the interface of the moment
 * (route_make): no waiting, allocating or locking. The inputs have a routing of their own (inputs.h); both are set on
 * the ROUTING page (ui_route.c). */
#pragma once
#include <stdint.h>
#include "uaroute.h" /* lib/brickio: the routing page every app shares */

#define ROUTE_LANES 5    /* the strings (NS) */
#define ROUTE_DRONE 5    /* the lane after them carries the drone's own OUT (InputsCfg.drone_out) to the audio thread:
                          * UAR_OUT_MAIN (or 0), a pair, or ROUTE_OUT_OFF */
enum { ROUTE_OUT_DRONE = 40, ROUTE_OUT_OFF = 41 }; /* outputs beyond brickio's: the drone's effects (an input's); none (the drone's) */

typedef struct {
    int mix_ch;                  /* the mix's left channel, from 0 (its right is the next); -1: not sent */
    int8_t lane_ch[ROUTE_LANES]; /* each string's own channel, from 0, or -1: not sent on its own */
    int8_t lane_n[ROUTE_LANES];  /* ... 1 channel, or 2 (a pair, the string on both) */
} Route;

/* the strings' routing, its file (route_page: what brickio reads and writes it by) and its hand-over */
extern UarRouting route_r;
extern UarPage route_page;
extern UarBox route_box;
void route_default(UarRouting *r); /* MIX ONLY */

/* the table for a routing on an interface of out_ch outputs, with the pop-up's OUT CH pair (UaStatus.out_pair) */
void route_make(Route *t, const UarRouting *r, int out_ch, int out_pair);

/* out: out_ch channels interleaved, already zeroed (brickio does). mix: the engine's 16-bit stereo;
 * lanes: ROUTE_LANES floats a frame, or NULL (silent). Writes nothing past out_ch. Real-time safe */
void route_apply(const Route *t, const int16_t *mix, const float *lanes, float *out, int out_ch, int frames);

/* how many of the strings have a channel of their own */
int route_lanes_on(const Route *t);

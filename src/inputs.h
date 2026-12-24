/* The interface's inputs, each through a chain of effects of its own (the ROUTING page, ui_route.c).
 *
 * STANDARD is one stereo input; MULTI up to five, each a pair or one channel. Every input has a LEVEL, up to
 * five effects in a row (NSLOT_MULTI in MULTI: five chains share one core), DRY ON or WET ONLY (for a mixer's
 * send: only what the effects make comes back) and an output: the main mix, a pair or channel of its own, or the
 * drone's own effects (engine_input). With no effect it is plain stereo.
 *
 * The chains are made in the audio callback itself (brickio's thread, a core of its own), not in the render
 * ahead, so an input comes back after the interface's own latency and no more. They share nothing with the
 * drone's effects but the song's settings: BODY's TYPE, the sympathetic strings' RING, the DELAY's TIME and
 * FEEDBK, the REVERB's TIME and TONE and the binaural BEAT and MODE are the song's, how much is the slot's.
 * SYMP and AURA are tuned to the drone's five notes as they are now.
 *
 * The main thread edits in_cfg and calls inputs_publish; inputs_process (audio thread) follows, a change of
 * what goes where dipping that input for 10 ms. Nothing there allocates, locks or waits. */
#pragma once
#include "engine.h"
#include "route.h"

#define NIN 5
#define NSLOT 5
#define NSLOT_MULTI 3
/* the effects (kept in the file by number: a new one goes at the end) */
enum { IF_NONE, IF_BODY, IF_SYMP, IF_BOWL, IF_GONG, IF_GLASS, IF_BINAURAL, IF_DELAY, IF_REVERB, NIF };

typedef struct {
    unsigned char in, out;    /* UAR_IN_* (never PREV), UAR_OUT_* (never NEXT) or ROUTE_OUT_DRONE */
    unsigned char level, wet; /* 0 .. 100, 80 as it comes; 1: WET ONLY */
    unsigned char fx[NSLOT], amt[NSLOT]; /* IF_*, each kind once (one AURA); 0 .. 100 */
} InChain;
typedef struct {
    unsigned char multi, drone_out;  /* the drone's mix: UAR_OUT_MAIN, a pair, or ROUTE_OUT_OFF */
    unsigned char order[NDFX];          /* the drone's effects (engine_set_fx_order) */
    InChain c[NIN];
} InputsCfg;
extern InputsCfg in_cfg; /* the main thread's */

void inputs_default(InputsCfg *c);
int inputs_count(const InputsCfg *c);  /* 1 or NIN */
int inputs_slots(const InputsCfg *c);  /* a chain's effects now */
int inputs_wanted(const InputsCfg *c); /* any input in use: the interface's input is to be opened */
int inputs_to_drone(const InputsCfg *c); /* any input into the drone's effects */
const char *inputs_fx_name(int fx);
int inputs_fx_free(const InChain *c, int slot, int fx); /* fx may go in slot: no other slot has it */
int inputs_save(const InputsCfg *c, const char *path);
int inputs_load(InputsCfg *c, const char *path); /* 0: no file (c untouched) */

void inputs_publish(const InputsCfg *c);
void inputs_init(int rate); /* before the first process */
/* Adds every input in use onto out (out_ch interleaved, the drone already there); drone gets what goes into the
 * drone's effects, mono. in NULL: silence comes in and the tails ring out */
void inputs_process(const float *in, int in_ch, float *out, int out_ch, int frames, int in_pair, int out_pair,
                    void (*drone)(const float *mono, int frames));
/* the audio thread, before inputs_process: what the inputs add to the sound is added here too, in stereo whichever
 * outputs they go to (the recorder's; not what goes into the drone's effects, which comes back in its mix). NULL: no */
void inputs_tap(float *stereo);
float inputs_meter(int k); /* input k's peak since it was last asked */

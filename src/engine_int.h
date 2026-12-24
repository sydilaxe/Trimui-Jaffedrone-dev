/* The engine's own declarations, shared by its files (engine.c: the voices, rings and effects;
 * engine_params.c: the scales and the settings' names and ranges; engine_harmony.c: the chords and the
 * progression; engine_song.c: the song, its file and the older files). Not for the platform or the UI:
 * they use engine.h. Small helpers the sound uses every block are inline here, so the split costs nothing. */
#pragma once
#include "sung.h"
#include "engine.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* fmaxf / fminf are library calls on the Cortex-A7 (no VMAXNM before
 * ARMv8) and on x86 without fast-math: plain compares are much cheaper */
static inline float jd_maxf(float a, float b) { return a > b ? a : b; }
static inline float jd_minf(float a, float b) { return a < b ? a : b; }
#define fmaxf jd_maxf
#define fminf jd_minf

/* sin(2 pi t) for t in [0, 1), within 1e-6: folded to a quarter wave, then
 * a minimax odd polynomial */
static inline float sin01(float t)
{
    float x = 6.2831853f * (t < 0.5f ? t : t - 1.f); /* -pi .. pi */
    if (x > 1.5707963f)
        x = 3.1415927f - x;
    else if (x < -1.5707963f)
        x = -3.1415927f - x;
    float x2 = x * x;
    return x * (0.99999660f + x2 * (-0.16664824f + x2 * (0.00830629f - 0.00018363f * x2)));
}

/* e^x for x <= 0, within about 2e-5 relative: 2^(x log2 e), the integer
 * part into the exponent bits and a polynomial for the fraction */
static inline float exp_neg(float x)
{
    float y = x * 1.4426950f;
    if (y < -126.f)
        return 0.f;
    float fi = (float)(int)y;
    if (fi > y)
        fi -= 1.f;
    float f = y - fi; /* 0 .. 1 */
    float p = 1.f + f * (0.69314718f + f * (0.24022650f + f * (0.05550411f + f * (0.00961813f + f * 0.00133336f))));
    union { float f; int32_t i; } u = {p};
    u.i += (int32_t)fi * (1 << 23);
    return u.f;
}

static inline float midi_hz(float m) { return 440.f * exp2f((m - 69.f) / 12.f); }
static inline int clampi(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

#define NBEAT 33 /* binaural beat settings */

typedef struct {
    const char *name;
    int n;
    float cents[12];
    int style;
    const char *deg[12]; /* degree names; none: note names */
    int nh;              /* ST_CHORD: chords use these degrees (0: all) */
    int harm[7];
    float period; /* 0: 1200 cents */
} Scale;
#define NSCALE 17
extern const Scale scales[NSCALE];
extern Scale own_scale; /* the song's own (tuning.c) */
static inline float sc_period(const Scale *sc) { return sc->period > 0.f ? sc->period : 1200.f; }

/* the settings: ranges, defaults and the tables the sound and the names share (engine_params.c) */
extern const ParamDef sparams[NSP], gparams[NGP], lparams[NLP], fparams[NFX];
extern const int def_sp[NS][NSP], def_gp[NGP], def_lfo[NLFO][NLP], def_fx[NFX];
extern const int rate_t24[NRATE], change_bars[6], ppqn_values[NPPQN];
extern const float beat_hz[NBEAT], lfo_div16[7], dly_div16[8], glide_div16[8];
extern const char *const note_names[12];
int beat_index(float hz);

/* what an SP_VOICE value is: 0 a string, 1 a wind, 2 struck, 3 sung */
static inline int vkind(int v) { return v == 0 ? 0 : v <= NEXCITE ? 1 : v < VOICE_SUNG(0) ? 2 : 3; }
static inline const Scale *cur_scale(void) { return song.gp[GP_SCALE] == SCALE_OWN ? &own_scale : &scales[song.gp[GP_SCALE]]; }
static inline int fdiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static inline int fmod_i(int a, int b) { return a - fdiv(a, b) * b; }
static inline float deg_cents(const Scale *sc, int d)
{
    int o = fdiv(d, sc->n);
    return o * sc_period(sc) + sc->cents[d - o * sc->n];
}
/* LATCH RELEASE: 0.05 s .. 20 s, finer at the short end */
static inline float rel_secs(int x) { return 0.05f * powf(400.f, x / 100.f); }
/* LATCH bow ATTACK: 0.05 s .. 10 s (68: 1.8 s, a bow drawn slowly) */
static inline float atk_secs(int x) { return 0.05f * powf(200.f, x / 100.f); }
/* ATTACK and RELEASE: 0.02 s .. 10 s, finer at the short end */
static inline float fade_secs(int x) { return 0.02f * powf(500.f, x / 100.f); }
static inline float rate16(int r) { return rate_t24[r < 0 || r >= NRATE ? 0 : r] / 6.f; } /* in 16ths */

/* the engine's random numbers (engine.c): the voices and the chords draw from one generator, in turn */
extern uint32_t rng;
static inline uint32_t xr(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}
static inline float frand(void) { return (xr() >> 8) * (1.f / 16777216.f); }
static inline float fnoise(void) { return frand() * 2.f - 1.f; }

/* the sympathetic strings' tuning and meters, and the tempo (engine.c) */
extern int symp_deg[NSYMP];
extern float symp_fine[NSYMP], symp_pk[NSYMP];
extern float bpm_f;

/* the chords (engine_harmony.c) */
extern int ch_root, ch_prev, ch_away, ch_kind;
void symp_tune(const Scale *sc, int count);
void name_standing(void);
int nearest_degree(const Scale *sc, float cents);
void chords_home(void); /* the progression starts again from the first chord */

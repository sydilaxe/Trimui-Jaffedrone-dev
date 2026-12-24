/* Sung voices: see sung.h. The source is a glottal pulse (the flow t^2 (1 - t) while the folds are open,
 * heard as its slope, shut with a snap: Rosenberg, Klatt), the tract five resonances in a row, as in
 * Klatt's synthesizer, so their levels follow from their pitches as a real throat's do. */
#include "sung.h"
#include <math.h>
#include <string.h>

#define NVOW 5 /* OO OH AH EH EE, as VOWEL walks them */
typedef struct {
    float f[NVOW][SG_FORM], bw[SG_FORM];
    float oq, vib; /* the share of a cycle the folds are open; vibrato's depth (0.01: 17 cents) */
} Throat;
/* the formants of trained singers, as tabulated in the Csound manual's appendix */
static const Throat throats[NSUNG] = {
    [SG_BASS] = {{{350, 600, 2400, 2675, 2950}, {400, 750, 2400, 2600, 2900}, {600, 1040, 2250, 2450, 2750},
                  {400, 1620, 2400, 2800, 3100}, {250, 1750, 2600, 3050, 3340}}, {50, 75, 105, 120, 125}, 0.55f, 0.006f},
    [SG_TENOR] = {{{350, 600, 2700, 2900, 3300}, {400, 800, 2600, 2800, 3000}, {650, 1080, 2650, 2900, 3250},
                   {400, 1700, 2600, 3200, 3580}, {290, 1870, 2800, 3250, 3540}}, {60, 80, 110, 125, 130}, 0.6f, 0.010f},
    [SG_SOPRANO] = {{{325, 700, 2700, 3800, 4950}, {450, 800, 2830, 3800, 4950}, {800, 1150, 2900, 3900, 4950},
                     {350, 2000, 2800, 3600, 4950}, {270, 2140, 2950, 3900, 4950}}, {70, 90, 120, 150, 180}, 0.7f, 0.013f},
    [SG_CHOIR] = {{{340, 650, 2700, 3300, 3900}, {420, 800, 2700, 3200, 3900}, {720, 1110, 2750, 3300, 3950},
                   {400, 1800, 2700, 3350, 4000}, {280, 1950, 2850, 3500, 4100}}, {90, 110, 140, 170, 200}, 0.65f, 0.009f},
    /* overtone singing: a tight, dark throat; the 2nd and 3rd formants meet on one harmonic */
    [SG_THROAT] = {{{280, 600, 2400, 2900, 3400}, {280, 750, 2400, 2900, 3400}, {280, 1040, 2400, 2900, 3400},
                    {280, 1620, 2400, 2900, 3400}, {280, 1750, 2600, 2900, 3400}}, {90, 60, 80, 160, 200}, 0.35f, 0.f},
};
#define PI2 6.2831853f

int sung_overtone(float vowel, float hz)
{
    int n = 4 + (int)(vowel * 12.f + 0.5f);
    while (n > 2 && n * hz > 4000.f)
        n--;
    return n;
}

void sung_setup(SungVoice *v, Singer *s, int kind, float hz, float vowel, float bright, float air, float head, float rasp,
                float sr, int nn, const float noise[2])
{
    const Throat *t = &throats[kind];
    static const float detune[SG_CHO] = {1.f, 1.0041f, 0.9966f, 1.0018f}; /* +7, -6, +3 cents */
    v->n = kind == SG_CHOIR ? SG_CHO : 1;
    for (int k = 0; k < v->n; k++) {
        s->vph[k] += (5.4f + 0.23f * (float)((k * 3) % 4)) * nn / sr;
        s->vph[k] -= (int)s->vph[k];
        float u = s->vph[k] < 0.5f ? 4.f * s->vph[k] - 1.f : 3.f - 4.f * s->vph[k]; /* about a sine */
        s->wander[k] += ((k & 1 ? noise[1] : noise[0]) * (k & 2 ? -1.f : 1.f) - s->wander[k]) * 0.004f; /* never quite still */
        float m = 1.f + t->vib * s->vib * u * (1.5f - 0.5f * u * u) + 0.02f * s->wander[k];
        v->inc[k] = fminf(hz * m * (v->n > 1 ? detune[k] : 1.f), 0.2f * sr) / sr;
        v->rinc[k] = 1.f / v->inc[k];
    }
    s->vib += ((s->breath > 0.05f ? 1.f : 0.f) - s->vib) * nn / (0.7f * sr); /* a held note's vibrato comes in late */
    v->oq = t->oq - 0.12f * bright; /* a brighter voice is pressed harder */
    v->roq = 1.f / v->oq, v->each = 1.f / v->n;
    v->tilt = 1.f - expf(-PI2 * 350.f * powf(24.f, bright) / sr);
    v->low = 1.f - expf(-PI2 * 500.f / sr);
    v->ring = (1.f + 3.f * bright) * (vowel > 0.5f && kind != SG_THROAT ? 4.f * vowel - 1.f : 1.f); /* EH and EE live on their 2nd formant */
    air *= air;
    float whisper = air * air * air * air; /* AIR^8, and ^4 below: clear most of the way up, a whisper at the top */
    v->air = 0.01f + 0.2f * air * air + 0.6f * whisper * whisper * whisper;
    v->rasp = 0.75f * rasp;
    v->shut_k = expf(-1.f / (0.035f * sr));
    v->level = kind == SG_THROAT ? 1.3f : kind == SG_CHOIR ? 1.6f : 1.f;

    float jaw = fminf(hz * 1.03f, 3000.f), slide = 1.f - expf(-nn / (0.03f * sr)), size = 1.f - 0.4f * head;
    float over = kind == SG_THROAT ? sung_overtone(vowel, hz) * hz : 0.f;
    if (vowel != s->vowel || head != s->head || s->f[0] <= 0.f) { /* where the formants are heading */
        float x = vowel * (NVOW - 1);
        int i = x >= NVOW - 1 ? NVOW - 2 : (int)x;
        x -= i;
        x = x * x * (3.f - 2.f * x); /* it rests a little on each vowel */
        for (int k = 0; k < SG_FORM; k++)
            s->to[k] = t->f[i][k] * powf(t->f[i + 1][k] / t->f[i][k], x) * size;
        s->vowel = vowel, s->head = head;
    }
    for (int k = 0; k < SG_FORM; k++) {
        float f = s->to[k];
        if (over > 0.f && (k == 1 || k == 2))
            f = over;
        else if (k == 0) /* a high note: the jaw drops, and the first formant goes up with it */
            f = fmaxf(f, jaw);
        else if (over <= 0.f)
            f = fmaxf(f, s->f[k - 1] * 1.1f);
        s->f[k] = s->f[k] > 0.f ? s->f[k] + (f - s->f[k]) * slide : f;
        /* the M: the mouth shut, a low hum with the rest far away */
        float now = s->f[k], bw = t->bw[k] * (0.7f + 0.3f * size);
        if (k == 0)
            now += (fmaxf(230.f, jaw) - now) * s->shut;
        else
            bw *= 1.f + 6.f * s->shut;
        now = fminf(now, 0.4f * sr);
        if (fabsf(now - s->at[k]) > 0.0003f * now || fabsf(bw - s->bw[k]) > 0.003f * bw) { /* (a held vowel: as it was) */
            float r = expf(-0.5f * PI2 * bw / sr);
            s->c[k] = r * cosf(PI2 * now / sr), s->s[k] = r * sinf(PI2 * now / sr);
            s->a[k] = (1.f - 2.f * s->c[k] + r * r) / s->s[k]; /* a steady push passes as it is */
            s->at[k] = now, s->bw[k] = bw;
        }
    }
    /* a formant on a harmonic would shout: the voice keeps the loudness of its source, vowel to vowel */
    float g = 1.f - expf(-nn / (0.08f * sr));
    s->in_ms += (s->blk_in / nn - s->in_ms) * g;
    s->out_ms += (s->blk_out / nn - s->out_ms) * g;
    s->blk_in = s->blk_out = 0.f;
    float want = fminf(8.f, sqrtf((s->in_ms + 1e-9f) / (s->out_ms + 1e-9f)));
    s->gain += (want - s->gain) * (1.f - expf(-nn / (0.02f * sr)));
}

float sung_tick(Singer *s, const SungVoice *v, float p, float in, float noise)
{
    s->shut *= v->shut_k;
    s->breath = p;
    float src = 0.f, flow = 0.f;
    for (int k = 0; k < v->n; k++) {
        s->ph[k] += v->inc[k];
        if (s->ph[k] >= 1.f)
            s->ph[k] -= 1.f, s->odd[k] ^= 1;
        float t = s->ph[k] * v->roq, g = 0.f, d = (s->ph[k] - v->oq) * v->rinc[k];
        if (t < 1.f) {
            g = t * (2.f - 3.f * t);
            flow += 6.75f * t * t * (1.f - t);
        }
        if (d >= 0.f && d < 1.f) /* the snap shut, without aliasing (polyBLEP) */
            g -= 0.5f * (1.f - d) * (1.f - d);
        else if (d < 0.f && d > -1.f)
            g += 0.5f * (1.f + d) * (1.f + d);
        src += s->odd[k] ? g * (1.f - v->rasp) : g; /* RASP: every second pulse weaker, an octave below */
    }
    src = (src + noise * v->air * (0.3f * v->n + flow)) * v->each * p + in;
    s->blk_in += src * src;
    s->lp += (src - s->lp) * v->tilt;
    s->lo += (s->lp - s->lo) * v->low;
    float y = s->lp + (s->lp - s->lo) * v->ring; /* a trained voice carries: more above 500 Hz */
    for (int k = 0; k < SG_FORM; k++) {
        float re = s->z[k][0], im = s->z[k][1]; /* a turning pair: it can only lose energy, however fast its pitch moves */
        s->z[k][0] = s->c[k] * re - s->s[k] * im + s->a[k] * y;
        s->z[k][1] = y = s->s[k] * re + s->c[k] * im;
    }
    s->blk_out += y * y;
    return y * s->gain * v->level * (1.f - 0.5f * s->shut);
}

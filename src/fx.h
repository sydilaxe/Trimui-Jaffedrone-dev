/* The effects' parts the drone (engine.c) and the inputs' chains (inputs.c) are both made of, each with its own
 * state. Inline here, so sharing them costs nothing */
#pragma once
#include "engine_int.h"

/* a read position brought back into a ring of n: a hair under 0 plus n rounds to n itself, past its end */
static inline float ring_back(float p, int n)
{
    if (p < 0.f)
        p += n;
    return p < n ? p : 0.f;
}

static inline float softclip(float x)
{
    if (x > 3.f)
        return 1.f;
    if (x < -3.f)
        return -1.f;
    float x2 = x * x;
    return x * (27.f + x2) / (27.f + 9.f * x2);
}

/* tiny numbers in decaying tails are flushed to zero: on ARM VFP and x86
 * SSE alike they would otherwise cost many times a normal multiply */
static inline void flush_denormals(void)
{
#if defined(__arm__) && defined(__ARM_PCS_VFP)
    unsigned int fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= 1u << 24; /* FZ */
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
#elif defined(__aarch64__)
    uint64_t fpcr;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= 1u << 24; /* FZ */
    __asm__ volatile("msr fpcr, %0" : : "r"(fpcr));
#elif defined(__SSE__)
    unsigned int csr;
    __asm__ volatile("stmxcsr %0" : "=m"(csr));
    csr |= 0x8040; /* FTZ | DAZ */
    __asm__ volatile("ldmxcsr %0" : : "m"(csr));
#endif
}

/* the reverb: an eight-line feedback delay network with a Householder mix, damping in every line, two lines
 * slowly modulated so the tail never rings, and four allpasses in front to thicken the onset */
#define FDN 8
#define FDN_MAX 4096
#define NPRE 4
static const int fdn_len48[FDN] = {1123, 1361, 1597, 1801, 2063, 2311, 2621, 2903};
typedef struct {
    /* the lines are written at the same place each sample: 144 more apart than FDN_MAX, or they would all fall in
     * the same few lines of the processor's first cache and push each other out */
    float buf[FDN][FDN_MAX + 144], lp[FDN];
    float lenf[FDN]; /* the lines' lengths at this sample rate */
    int leni[FDN], w;
    float pre[NPRE][1024];
    int pre_i[NPRE];
    float mod; /* the slow wobble's phase */
} Verb;
static inline void verb_reset(Verb *v, float rate)
{
    memset(v, 0, sizeof *v);
    for (int l = 0; l < FDN; l++) {
        v->lenf[l] = fdn_len48[l] * rate / 48000.f;
        v->leni[l] = (int)lrintf(v->lenf[l]);
    }
}
/* TIME sets the decay (0.5 .. 10 s) in g, TONE the damping (returned) */
static inline float verb_set(float *g, int time, int tone, float rate)
{
    float t60 = 0.5f * powf(20.f, time / 100.f);
    for (int l = 0; l < FDN; l++)
        g[l] = powf(10.f, -3.f * fdn_len48[l] * (rate / 48000.f) / (t60 * rate));
    return 0.15f + 0.8f * tone / 100.f;
}
static inline void verb_tick(Verb *v, float in, float *outL, float *outR, const float *g, float damp, float mod)
{
    /* four allpasses diffuse an attack into a bloom before the lines */
    static const int pre_len[NPRE] = {142, 379, 557, 821};
    float x = in;
    for (int k = 0; k < NPRE; k++) {
        float *b = v->pre[k];
        int i = v->pre_i[k];
        float d = b[i], u = x + 0.6f * d;
        b[i] = u;
        x = d - 0.6f * u;
        v->pre_i[k] = i + 1 < pre_len[k] ? i + 1 : 0;
    }
    float o[FDN], sum = 0.f;
    for (int l = 0; l < FDN; l++) {
        float y;
        if (l == 0 || l == 5) { /* the two wobbling lines read between samples */
            float rp = ring_back((float)v->w - (v->lenf[l] + (l ? -mod : mod)), FDN_MAX);
            int ri = (int)rp, rj = (ri + 1) & (FDN_MAX - 1);
            y = v->buf[l][ri] + (v->buf[l][rj] - v->buf[l][ri]) * (rp - ri);
        }
        else /* the rest at whole samples */
            y = v->buf[l][(v->w - v->leni[l]) & (FDN_MAX - 1)];
        v->lp[l] += (y - v->lp[l]) * damp;
        o[l] = v->lp[l] * g[l];
        sum += o[l];
    }
    sum *= 2.f / FDN; /* Householder: o - 2/N * sum */
    for (int l = 0; l < FDN; l++)
        v->buf[l][v->w] = o[l] - sum + ((l & 1) ? -x : x);
    v->w = (v->w + 1) & (FDN_MAX - 1);
    *outL = (o[0] - o[2] + o[4] - o[6]) * 0.5f;
    *outR = (o[1] - o[3] + o[5] - o[7]) * 0.5f;
}

/* binaural: a Hilbert pair (two allpass chains 90 degrees apart) and a slowly turning phasor shift the spectrum
 * by a few hertz */
static const float hil_a[4] = {0.47940086558884f, 0.87621849353931f, 0.976597589508199f, 0.997499255935549f};
static const float hil_b[4] = {0.161758498367701f, 0.733028932341480f, 0.945349700329112f, 0.990599156684529f};
/* one Hilbert chain step: y = a (x + y2) - x2 per section */
static inline float hil_chain(float x, const float *a, float (*st)[4])
{
    for (int k = 0; k < 4; k++) {
        float y = a[k] * (x + st[k][3]) - st[k][1];
        st[k][1] = st[k][0];
        st[k][0] = x;
        st[k][3] = st[k][2];
        st[k][2] = y;
        x = y;
    }
    return x;
}

typedef struct {
    float lp[2];         /* the split at about 1 kHz */
    float hil[3][4][4];  /* chain (low I, low Q, all), section, {x1, x2, y1, y2} */
    float d;             /* the second chain's one-sample delay */
} ShiftCh;
typedef struct {
    ShiftCh c[2];
} Shift;
/* one channel: only the part below about 1 kHz (lk) is shifted, as the ear forms beats there; the highs pass
 * through the same allpass unshifted, so nothing smears above. c, s: the phasor (s the other way for the other
 * ear; 0: OMBAK, where each ear hears both, down and up, so the low end beats in the air like a gamelan's
 * paired instruments) */
static inline float shift_tick(ShiftCh *h, float x, float lk, float c, float s, float mix)
{
    h->lp[0] += (x - h->lp[0]) * lk;
    h->lp[1] += (h->lp[0] - h->lp[1]) * lk;
    float lo = h->lp[1];
    float i_all = hil_chain(x, hil_a, h->hil[2]);
    float i_ = hil_chain(lo, hil_a, h->hil[0]);
    float q_ = h->d;
    h->d = hil_chain(lo, hil_b, h->hil[1]);
    return i_all + (i_ * c + q_ * s - i_) * mix;
}

/* the song's body, blend (0 .. 1) of the way from its TYPE to its TYPE 2, as five filters (engine.c) */
#define NBODYMODE 5
void body_modes(float blend, float *a1, float *a2, float *a3, float *g);
/* what the body makes of one channel's sample; ic: the filters' state */
static inline float body_tick(float (*ic)[2], float x, const float *a1, const float *a2, const float *a3, const float *g)
{
    float bo = 0.f;
    for (int i = 0; i < NBODYMODE; i++) {
        float v3 = x - ic[i][1];
        float v1 = a1[i] * ic[i][0] + a2[i] * v3;
        float v2 = ic[i][1] + a2[i] * ic[i][0] + a3[i] * v3;
        ic[i][0] = 2.f * v1 - ic[i][0];
        ic[i][1] = 2.f * v2 - ic[i][1];
        bo += v1 * g[i];
    }
    return bo;
}

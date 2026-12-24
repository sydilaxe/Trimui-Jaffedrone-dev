/* A sung voice: the pulses of the vocal folds through the resonances (formants) of a throat and mouth, so
 * the vowel is a setting that slides. engine.c gives it breath and a pitch; this makes the sound. */
#ifndef SUNG_H
#define SUNG_H
enum { SG_BASS, SG_TENOR, SG_SOPRANO, SG_CHOIR, SG_THROAT, NSUNG };
#define SG_FORM 5 /* formants */
#define SG_CHO 4  /* the choir's singers */

typedef struct { /* a voice's memory: all 0 is silence */
    float ph[SG_CHO], vph[SG_CHO], wander[SG_CHO];
    int odd[SG_CHO];
    float f[SG_FORM], to[SG_FORM];                 /* the formants now, sliding to their vowel's (Hz) */
    float vowel, head;                             /* ... which was worked out for these */
    float at[SG_FORM], bw[SG_FORM], a[SG_FORM], c[SG_FORM], s[SG_FORM]; /* the resonators' tuning, and its numbers */
    float z[SG_FORM][2];                           /* the resonators */
    float lp, lo, breath, vib, shut, in_ms, out_ms, gain, blk_in, blk_out;
} Singer;

typedef struct { /* its settings, worked out every few samples */
    int n;                                         /* how many sing */
    float inc[SG_CHO], rinc[SG_CHO], each;         /* their pitch, cycles a sample, and 1 over it */
    float oq, roq, tilt, low, ring, air, rasp, shut_k;
    float level;
} SungVoice;

/* noise: white, -1 .. 1. kind: SG_BASS ..; hz the note; vowel, bright, air, head, rasp 0 .. 1; nn the samples until the next call */
void sung_setup(SungVoice *v, Singer *s, int kind, float hz, float vowel, float bright, float air, float head, float rasp,
                float sr, int nn, const float noise[2]);
/* one sample: p the breath (0 .. about 1.3), in a sound from outside */
float sung_tick(Singer *s, const SungVoice *v, float p, float in, float noise);
/* a new syllable: the lips close on an M and open into the vowel */
static inline void sung_syllable(Singer *s) { s->shut = 1.f; }
int sung_overtone(float vowel, float hz); /* THROAT: the harmonic VOWEL picks out */
#endif

/* The interface's inputs through their own effects: see inputs.h */
#include "inputs.h"

#include <stdatomic.h>

#include "fx.h"
#include "safefile.h"

InputsCfg in_cfg;

/* ------------------------------------------------------------ the settings */
void inputs_default(InputsCfg *c)
{
    memset(c, 0, sizeof *c);
    c->drone_out = UAR_OUT_MAIN;
    for (int k = 0; k < NDFX; k++)
        c->order[k] = (unsigned char)k;
    for (int i = 0; i < NIN; i++) {
        c->c[i].in = UAR_IN_OFF, c->c[i].out = UAR_OUT_MAIN, c->c[i].level = 80;
        for (int k = 0; k < NSLOT; k++)
            c->c[i].amt[k] = 50;
    }
}
int inputs_count(const InputsCfg *c) { return c->multi ? NIN : 1; }
int inputs_slots(const InputsCfg *c) { return c->multi ? NSLOT_MULTI : NSLOT; }
int inputs_wanted(const InputsCfg *c)
{
    for (int i = 0; i < inputs_count(c); i++)
        if (c->c[i].in != UAR_IN_OFF)
            return 1;
    return 0;
}
int inputs_to_drone(const InputsCfg *c)
{
    for (int i = 0; i < inputs_count(c); i++)
        if (c->c[i].in != UAR_IN_OFF && c->c[i].out == ROUTE_OUT_DRONE)
            return 1;
    return 0;
}
const char *inputs_fx_name(int fx)
{
    static const char *const n[NIF] = {"-", "BODY", "SYMP", "AURA BOWL", "AURA GONG", "AURA GLASS", "BINAURAL", "DELAY",
                                       "REVERB"};
    return fx >= 0 && fx < NIF ? n[fx] : "-";
}
static int is_aura(int fx) { return fx >= IF_BOWL && fx <= IF_GLASS; }
int inputs_fx_free(const InChain *c, int slot, int fx)
{
    for (int k = 0; k < NSLOT; k++)
        if (k != slot && fx != IF_NONE && (c->fx[k] == fx || (is_aura(fx) && is_aura(c->fx[k]))))
            return 0;
    return 1;
}

/* every value one the page could have set */
static void fix(InputsCfg *c)
{
    c->multi = c->multi != 0;
    if (c->drone_out != ROUTE_OUT_OFF && c->drone_out != UAR_OUT_MAIN && (c->drone_out < UAR_OUT_PAIR || c->drone_out >= UAR_OUT_CH))
        c->drone_out = UAR_OUT_MAIN;
    if (!engine_fx_order_ok(c->order))
        for (int k = 0; k < NDFX; k++)
            c->order[k] = (unsigned char)k;
    for (int i = 0; i < NIN; i++) {
        InChain *h = &c->c[i];
        if (h->in >= UAR_NIN || h->in == UAR_IN_PREV)
            h->in = UAR_IN_OFF;
        if (h->out != ROUTE_OUT_DRONE && (h->out >= UAR_NOUT || h->out == UAR_OUT_NEXT))
            h->out = UAR_OUT_MAIN;
        h->level = (unsigned char)clampi(h->level, 0, 100), h->wet = h->wet != 0;
        for (int k = 0; k < NSLOT; k++) {
            h->amt[k] = (unsigned char)clampi(h->amt[k], 0, 100);
            if (h->fx[k] >= NIF || !inputs_fx_free(h, k, h->fx[k]))
                h->fx[k] = IF_NONE;
        }
    }
}

_Static_assert(NSLOT == 5 && NDFX == 5, "the file's lines spell out five of each");
int inputs_save(const InputsCfg *c, const char *path)
{
    SafeFile sf;
    FILE *f = safe_open(&sf, path);
    if (!f)
        return 0;
    fprintf(f, "jdinputs 1\nmulti=%d\ndrone=%d %d %d %d %d %d\n", c->multi, c->drone_out, c->order[0], c->order[1],
            c->order[2], c->order[3], c->order[4]);
    for (int i = 0; i < NIN; i++) {
        const InChain *h = &c->c[i];
        fprintf(f, "input=%d %d %d %d", h->in, h->out, h->level, h->wet);
        for (int k = 0; k < NSLOT; k++)
            fprintf(f, " %d:%d", h->fx[k], h->amt[k]);
        fprintf(f, "\n");
    }
    return safe_close(&sf, 0);
}
int inputs_load(InputsCfg *c, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    InputsCfg n;
    inputs_default(&n);
    char line[160];
    int i = 0;
    while (fgets(line, sizeof line, f)) {
        int v[4 + 2 * NSLOT];
        if (sscanf(line, "multi=%d", &v[0]) == 1)
            n.multi = v[0] != 0;
        else if (sscanf(line, "drone=%d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6) {
            n.drone_out = (unsigned char)clampi(v[0], 0, 255);
            for (int k = 0; k < NDFX; k++)
                n.order[k] = (unsigned char)clampi(v[1 + k], 0, 255);
        }
        else if (i < NIN && sscanf(line, "input=%d %d %d %d %d:%d %d:%d %d:%d %d:%d %d:%d", &v[0], &v[1], &v[2], &v[3], &v[4],
                                   &v[5], &v[6], &v[7], &v[8], &v[9], &v[10], &v[11], &v[12], &v[13]) == 14) {
            InChain *h = &n.c[i++];
            for (int k = 0; k < 4 + 2 * NSLOT; k++)
                v[k] = clampi(v[k], 0, 255);
            h->in = (unsigned char)v[0], h->out = (unsigned char)v[1];
            h->level = (unsigned char)v[2], h->wet = (unsigned char)v[3];
            for (int k = 0; k < NSLOT; k++)
                h->fx[k] = (unsigned char)v[4 + 2 * k], h->amt[k] = (unsigned char)v[5 + 2 * k];
        }
    }
    fclose(f);
    fix(&n);
    *c = n;
    return 1;
}

/* ------------------------------------------------------------ the hand-over */
/* a sequence count over atomic words: the audio thread takes a whole copy or none */
#define NWORD ((sizeof(InputsCfg) + 3) / 4)
static atomic_uint box_seq, box_w[NWORD];
void inputs_publish(const InputsCfg *c)
{
    unsigned w[NWORD] = {0};
    memcpy(w, c, sizeof *c);
    unsigned s = atomic_load_explicit(&box_seq, memory_order_relaxed);
    atomic_store_explicit(&box_seq, s + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (size_t k = 0; k < NWORD; k++)
        atomic_store_explicit(&box_w[k], w[k], memory_order_relaxed);
    atomic_store_explicit(&box_seq, s + 2, memory_order_release);
}
static int box_take(InputsCfg *into)
{
    unsigned w[NWORD], s = atomic_load_explicit(&box_seq, memory_order_acquire);
    if (!s || s & 1)
        return 0;
    for (size_t k = 0; k < NWORD; k++)
        w[k] = atomic_load_explicit(&box_w[k], memory_order_relaxed);
    atomic_thread_fence(memory_order_acquire);
    if (atomic_load_explicit(&box_seq, memory_order_relaxed) != s)
        return 0;
    memcpy(into, w, sizeof *into);
    return 1;
}

/* ------------------------------------------------------------ the effects */
#define BLK 64
#define NSY 8       /* sympathetic strings a chain */
#define SYB 2048
#define NOTES 5
#define NMODES 5    /* a bowl, gong or glass: its modes, for each of the five notes */
typedef float v4 __attribute__((vector_size(16))); /* they are made four at a time */
#define NV4 ((NOTES * NMODES + 3) / 4)
typedef union {
    v4 v[NV4];
    float f[4 * NV4]; /* note k's mode m at NMODES * k + m; the last three stay 0 */
} Modes;
#define DLN (1 << 18)
#define AURA_TOP 0.4f
typedef struct {
    float body[2][NBODYMODE][2];
    float sy_lp[NSY], sy_d[NSY];
    int sy_w;
    Modes zr, zi; /* AURA: each mode a turning, dying vector */
    float aura_env;
    Shift shift;
    float bc, bs; /* binaural's phasor */
    float dly_t, dly_lp[2];
    unsigned dly_w, dly_n; /* written since the delay came in: nothing older is heard */
    /* the big ones, cleared only for a chain that has them */
    float sy[NSY][SYB];
    Verb verb;
} FxState;
typedef struct {
    InChain cur;
    float gain;  /* the dip around a change */
    float lev, amt[NSLOT];
    unsigned quiet; /* frames with nothing in or out: past DLN, longer than the longest echo, the chain rests */
    FxState fx;
} Strip;
static Strip strip[NIN];
static float dl[NIN][2][DLN];
static volatile float meter[NIN];
static float rate = 48000.f;

/* what every chain shares, worked out again every few milliseconds */
static struct {
    unsigned left; /* frames until then */
    float notes[NOTES];
    float a1[NBODYMODE], a2[NBODYMODE], a3[NBODYMODE], g[NBODYMODE];
    float sy_d[NSY], sy_rho;
    Modes mr[3], mi[3], mg[3];
    float bin_dc, bin_ds, bin_lk;
    int ombak;
    float dly_t, dly_fb;
    float vg[FDN], vdamp;
} P;

/* the drone's note, moved by octaves to lo .. lo + 12 */
static float fold_note(float n, float lo)
{
    n = fmodf(n - lo, 12.f);
    return lo + (n < 0.f ? n + 12.f : n);
}
static void shared(void)
{
    int moved = 0;
    for (int k = 0; k < NOTES; k++) {
        float n = engine_string_pitch(k);
        moved |= n != P.notes[k];
        P.notes[k] = n;
    }
    body_modes(song.fx[FX_BBLEND] / 100.f, P.a1, P.a2, P.a3, P.g);
    P.sy_rho = 0.97f + 0.0295f * sqrtf(song.fx[FX_SRING] / 100.f);
    if (moved) {
        /* modes against the note, seconds each rings, how loud: a singing bowl, a gong (its note low, a shimmer
         * over it), glass */
        static const float ratio[3][NMODES] = {{1.f, 2.71f, 5.18f, 8.2f, 11.7f}, {0.5f, 1.f, 1.483f, 2.02f, 2.74f},
                                               {1.f, 2.32f, 4.25f, 6.63f, 9.38f}};
        static const float ring[3][NMODES] = {{9.f, 6.f, 3.5f, 2.f, 1.2f}, {7.f, 6.f, 4.5f, 3.5f, 2.5f}, {4.f, 3.f, 2.f, 1.2f, 0.8f}};
        static const float loud[3][NMODES] = {{1.f, 0.7f, 0.4f, 0.25f, 0.15f}, {0.8f, 1.f, 0.7f, 0.5f, 0.35f}, {1.f, 0.6f, 0.4f, 0.25f, 0.2f}};
        static const float low[3] = {57.f, 50.f, 69.f};
        for (int b = 0; b < 3; b++)
            for (int k = 0; k < NOTES; k++) {
                float f0 = midi_hz(fold_note(P.notes[k], low[b]));
                for (int m = 0; m < NMODES; m++) {
                    float f = f0 * ratio[b][m], r = expf(-6.9f / (ring[b][m] * rate)), w = 6.2831853f * f / rate;
                    int j = NMODES * k + m;
                    P.mr[b].f[j] = r * cosf(w), P.mi[b].f[j] = r * sinf(w);
                    /* between as loud on a held note and as loud on noise, however long it rings (aura_run levels the rest) */
                    P.mg[b].f[j] = f < 0.45f * rate ? loud[b][m] * powf(1.f - r, 0.85f) : 0.f;
                }
            }
        for (int k = 0; k < NSY; k++) /* the five notes, then three an octave up */
            P.sy_d[k] = fminf(rate / midi_hz(fold_note(P.notes[k % NOTES], k < NOTES ? 50.f : 62.f)) - 1.f, SYB - 3.f);
    }
    float hz = live.bin_hz > 0.f ? live.bin_hz : 5.f; /* the song's BEAT; theta while it is OFF */
    P.bin_dc = cosf(3.14159265f * hz / rate), P.bin_ds = sinf(3.14159265f * hz / rate);
    P.bin_lk = 1.f - expf(-6.2831853f * 1000.f / rate);
    P.ombak = song.fx[FX_BINLOCK] == BIN_OMBAK;
    P.dly_t = fminf(rate * 15.f / bpm_f * dly_div16[song.fx[FX_DTIME]], DLN - 4.f);
    P.dly_fb = song.fx[FX_DFB] / 100.f;
    P.vdamp = verb_set(P.vg, song.fx[FX_VTIME], song.fx[FX_VTONE], rate);
}

static int has(const InChain *h, int fx) { return memchr(h->fx, fx, NSLOT) != NULL; }
/* a chain starting afresh: nothing left of what its effects held before */
static void fx_clear(Strip *s)
{
    FxState *f = &s->fx;
    memset(f, 0, offsetof(FxState, sy));
    f->bc = 1.f;
    if (has(&s->cur, IF_SYMP))
        memset(f->sy, 0, sizeof f->sy);
    if (has(&s->cur, IF_REVERB))
        verb_reset(&f->verb, rate);
}

/* One effect over a block. d: the sound still as it came in; w: what the effects have made of it. Each effect
 * hears both. a0 .. a1: its amount over the block */
static void body_run(FxState *f, float (*d)[BLK], float (*w)[BLK], int n, float a0, float da)
{
    for (int ch = 0; ch < 2; ch++)
        for (int i = 0; i < n; i++) {
            float a = a0 + da * i, bo = body_tick(f->body[ch], d[ch][i] + w[ch][i], P.a1, P.a2, P.a3, P.g);
            float keep = 1.f - 0.6f * a;
            d[ch][i] *= keep;
            w[ch][i] = w[ch][i] * keep + bo * a;
        }
}
static void symp_run(FxState *f, float (*d)[BLK], float (*w)[BLK], int n, float a0, float da)
{
    float x[BLK], l[BLK] = {0}, r[BLK] = {0};
    for (int i = 0; i < n; i++)
        x[i] = 0.5f * (d[0][i] + w[0][i] + d[1][i] + w[1][i]) * 0.03f;
    for (int k = 0; k < NSY; k++) {
        float *b = f->sy[k], pan = (k & 1 ? 1.f : -1.f) * (0.25f + 0.6f * (float)k / NSY), lp = f->sy_lp[k];
        if (f->sy_d[k] <= 0.f)
            f->sy_d[k] = P.sy_d[k];
        float D = f->sy_d[k], dD = (P.sy_d[k] - D) * 0.02f / n; /* a new chord: they glide */
        for (int i = 0; i < n; i++) {
            int wi = (f->sy_w + i) & (SYB - 1);
            D += dD;
            float rp = ring_back(wi - D, SYB);
            int ri = (int)rp;
            float y0 = b[ri & (SYB - 1)], y = y0 + (b[(ri + 1) & (SYB - 1)] - y0) * (rp - ri);
            lp += (y - lp) * 0.5f;
            b[wi] = softclip(lp * P.sy_rho + x[i]);
            l[i] += y * (1.f - pan), r[i] += y * (1.f + pan);
        }
        f->sy_d[k] = D, f->sy_lp[k] = lp;
    }
    f->sy_w = (f->sy_w + n) & (SYB - 1);
    for (int i = 0; i < n; i++) {
        float a = (a0 + da * i) * 0.4f;
        w[0][i] += l[i] * a, w[1][i] += r[i] * a;
    }
}
static void aura_run(FxState *f, int b, float (*d)[BLK], float (*w)[BLK], int n, float a0, float da)
{
    static const float lift[3] = {26.f, 20.f, 22.f};
    float l[BLK], r[BLK];
    v4 x[BLK], lv[BLK] = {{0}}, rv[BLK] = {{0}};
    for (int i = 0; i < n; i++) {
        float m = 0.5f * (d[0][i] + w[0][i] + d[1][i] + w[1][i]);
        x[i] = (v4){m, m, m, m};
    }
    for (int j = 0; j < NV4; j++) {
        v4 zr = f->zr.v[j], zi = f->zi.v[j], pl, pr;
        const v4 c = P.mr[b].v[j], s = P.mi[b].v[j], g = P.mg[b].v[j];
        for (int q = 0; q < 4; q++) { /* the notes from left to right */
            float pan = ((4 * j + q) / NMODES - 2) * 0.35f;
            pl[q] = 1.f - pan, pr[q] = 1.f + pan;
        }
        for (int i = 0; i < n; i++) {
            v4 t = zr * c - zi * s + x[i] * g;
            zi = zr * s + zi * c;
            zr = t;
            lv[i] += zi * pl, rv[i] += zi * pr;
        }
        f->zr.v[j] = zr, f->zi.v[j] = zi;
    }
    for (int i = 0; i < n; i++) {
        l[i] = lv[i][0] + lv[i][1] + lv[i][2] + lv[i][3];
        r[i] = rv[i][0] + rv[i][1] + rv[i][2] + rv[i][3];
    }
    /* a note one of them is tuned to rings them many times louder than anything else: turned down smoothly past
     * about AURA_TOP, so it blooms instead of blaring */
    float up = 1.f - expf(-1.f / (0.005f * rate)), down = 1.f - expf(-1.f / (0.3f * rate));
    for (int i = 0; i < n; i++) {
        float pk = lift[b] * fmaxf(fabsf(l[i]), fabsf(r[i]));
        f->aura_env += (pk - f->aura_env) * (pk > f->aura_env ? up : down);
        float g = (a0 + da * i) * lift[b] / (1.f + f->aura_env / AURA_TOP);
        w[0][i] += l[i] * g, w[1][i] += r[i] * g;
    }
}
/* binaural turns the whole sound; WET ONLY, what the effects before it made, or with none the sound itself */
static void binaural_run(FxState *f, float (*d)[BLK], float (*w)[BLK], int n, float a0, float da, int only_wet)
{
    for (int i = 0; i < n; i++) {
        float c = f->bc * P.bin_dc - f->bs * P.bin_ds;
        f->bs = f->bs * P.bin_dc + f->bc * P.bin_ds;
        f->bc = c;
        for (int ch = 0; ch < 2; ch++) {
            float x = only_wet ? w[ch][i] : d[ch][i] + w[ch][i];
            float y = shift_tick(&f->shift.c[ch], x, P.bin_lk, f->bc, P.ombak ? 0.f : ch ? -f->bs : f->bs, a0 + da * i);
            if (only_wet)
                w[ch][i] = y;
            else
                d[ch][i] = y, w[ch][i] = 0.f;
        }
    }
    float mag = sqrtf(f->bc * f->bc + f->bs * f->bs); /* keep the phasor exactly round */
    f->bc /= mag, f->bs /= mag;
}
static void delay_run(FxState *f, float (*b)[DLN], float (*d)[BLK], float (*w)[BLK], int n, float a0, float da)
{
    if (f->dly_t <= 0.f)
        f->dly_t = P.dly_t;
    for (int i = 0; i < n; i++) {
        f->dly_t += (P.dly_t - f->dly_t) * 0.0005f;
        float y[2] = {0.f, 0.f};
        int back = (int)f->dly_t; /* whole samples and the rest apart: exact however long it has run */
        float fr = f->dly_t - back;
        if ((unsigned)back + 1 < f->dly_n)
            for (int ch = 0; ch < 2; ch++) {
                float p = b[ch][(f->dly_w - (unsigned)back) & (DLN - 1)], q = b[ch][(f->dly_w - (unsigned)back - 1) & (DLN - 1)];
                y[ch] = p + (q - p) * fr;
            }
        f->dly_lp[0] += (y[0] - f->dly_lp[0]) * 0.5f;
        f->dly_lp[1] += (y[1] - f->dly_lp[1]) * 0.5f;
        b[0][f->dly_w & (DLN - 1)] = softclip(d[0][i] + w[0][i] + f->dly_lp[1] * P.dly_fb); /* ping-pong */
        b[1][f->dly_w & (DLN - 1)] = softclip(d[1][i] + w[1][i] + f->dly_lp[0] * P.dly_fb);
        f->dly_w++;
        if (f->dly_n < DLN)
            f->dly_n++;
        float a = a0 + da * i;
        w[0][i] += y[0] * a, w[1][i] += y[1] * a;
    }
}
static void verb_run(FxState *f, float (*d)[BLK], float (*w)[BLK], int n, float a0, float da)
{
    float mv = 8.f * sinf(f->verb.mod);
    f->verb.mod += 6.2831853f * 0.13f * n / rate;
    if (f->verb.mod > 6.2831853f)
        f->verb.mod -= 6.2831853f;
    for (int i = 0; i < n; i++) {
        float l, r;
        verb_tick(&f->verb, 0.5f * (d[0][i] + w[0][i] + d[1][i] + w[1][i]) * (a0 + da * i) * 0.31f, &l, &r, P.vg, P.vdamp, mv);
        w[0][i] += l, w[1][i] += r;
    }
}

/* ------------------------------------------------------------ the audio thread */
void inputs_init(int r)
{
    rate = (float)r;
    memset(&P, 0, sizeof P);
    for (int k = 0; k < NOTES; k++)
        P.notes[k] = -1000.f;
    for (int i = 0; i < NIN; i++) {
        Strip *s = &strip[i];
        s->cur = (InChain){.in = UAR_IN_OFF, .out = UAR_OUT_MAIN};
        s->gain = 0.f, s->quiet = 0;
        fx_clear(s);
    }
}
float inputs_meter(int k)
{
    float m = meter[k];
    meter[k] = 0.f;
    return m;
}

/* a chain as it plays: OFF beyond STANDARD's one, the slots there are */
static InChain playing(const InputsCfg *c, int i)
{
    InChain h = c->c[i];
    if (i >= inputs_count(c))
        h.in = UAR_IN_OFF;
    for (int k = inputs_slots(c); k < NSLOT; k++)
        h.fx[k] = IF_NONE;
    return h;
}
static int same_path(const InChain *a, const InChain *b)
{
    return a->in == b->in && a->out == b->out && a->wet == b->wet && !memcmp(a->fx, b->fx, sizeof a->fx);
}
/* past 0.9 a sum of the drone and the inputs bends over instead of clipping; below it nothing changes */
static inline float knee(float x)
{
    float a = fabsf(x);
    if (a <= 0.9f)
        return x;
    float t = (a - 0.9f) * 10.f, y = 0.9f + 0.1f * t / (1.f + t);
    return x < 0.f ? -y : y;
}

static float *tap;
void inputs_tap(float *stereo) { tap = stereo; }

void inputs_process(const float *in, int in_ch, float *out, int out_ch, int frames, int in_pair, int out_pair,
                    void (*drone)(const float *mono, int frames))
{
    static InputsCfg want;
    static int have;
    have |= box_take(&want);
    if (!have || out_ch <= 0)
        return;
    InChain to[NIN];
    int busy = 0;
    for (int i = 0; i < NIN; i++) {
        to[i] = playing(&want, i);
        busy |= to[i].in != UAR_IN_OFF || strip[i].cur.in != UAR_IN_OFF;
    }
    if (!busy)
        return;
    flush_denormals();
    int to_drone = inputs_to_drone(&want);
    /* the main pairs, by the same rule as the strings' (an interface without the pop-up's pair: its first) */
    UarPlan pl;
    uar_resolve(&pl, &(UarRouting){0}, 0, NULL, in ? in_ch : 0, out_ch, in_pair, out_pair);
    /* MONO+CLK: the drone's pair has the clock's pulses on one side; an input there goes on the other, mono */
    int clk = song.gp[GP_OUTPUT] == OUT_MONO_CLOCK && pl.main_out_n > 1;
    unsigned touched = 0; /* the output channels an input went onto */
    for (int t0 = 0; t0 < frames; t0 += BLK) {
        int n = frames - t0 < BLK ? frames - t0 : BLK;
        if (P.left < (unsigned)n)
            shared(), P.left = 256;
        P.left -= (unsigned)n;
        const float *ip = in && in_ch > 0 ? in + (size_t)t0 * (size_t)in_ch : NULL;
        float *op = out + (size_t)t0 * (size_t)out_ch;
        float dr[BLK] = {0};
        for (int i = 0; i < NIN; i++) {
            Strip *s = &strip[i];
            const InChain h = to[i];
            float g0 = s->gain, step = n / (0.01f * rate);
            if (!same_path(&s->cur, &h)) { /* out over 10 ms, changed in the silence */
                if (s->cur.in == UAR_IN_OFF || g0 <= 0.f) {
                    s->cur = h, g0 = 0.f, s->quiet = 0;
                    s->lev = h.level / 80.f, s->lev *= s->lev;
                    for (int k = 0; k < NSLOT; k++)
                        s->amt[k] = h.amt[k] / 100.f;
                    fx_clear(s);
                    s->gain = fminf(1.f, step);
                }
                else
                    s->gain = fmaxf(0.f, g0 - step);
            }
            else
                s->gain = fminf(1.f, g0 + step);
            if (s->cur.in == UAR_IN_OFF)
                continue;
            s->cur.level = h.level;
            memcpy(s->cur.amt, h.amt, sizeof h.amt);

            /* the input: the pop-up's IN CH pair, a pair, or one channel to both sides */
            float d[2][BLK] = {{0}}, w[2][BLK] = {{0}}, pk = 0.f;
            int c0 = 0, nc = 0;
            if (ip && s->cur.in == UAR_IN_MAIN)
                c0 = pl.main_in_c, nc = pl.main_in_n;
            else if (ip)
                nc = uar_in_chans(s->cur.in, in_ch, &c0);
            float lt = s->cur.level / 80.f, dl_ = (lt * lt - s->lev) / n;
            if (nc > 0)
                for (int k = 0; k < n; k++) {
                    float a = ip[k * in_ch + c0], b = ip[k * in_ch + c0 + nc - 1], g = s->lev + dl_ * k;
                    d[0][k] = a * g, d[1][k] = b * g;
                    pk = fmaxf(pk, fmaxf(fabsf(d[0][k]), fabsf(d[1][k])));
                }
            s->lev = lt * lt;
            if (pk > meter[i])
                meter[i] = pk;
            if (pk > 1e-5f)
                s->quiet = 0;
            else if (s->quiet > DLN)
                continue; /* rung out, nothing coming in: it costs nothing */

            int made = 0; /* an effect so far makes sound of its own */
            for (int k = 0; k < NSLOT; k++) {
                int fx = s->cur.fx[k];
                float a0 = s->amt[k], a1 = a0 + (s->cur.amt[k] / 100.f - a0) * 0.2f, da = (a1 - a0) / n;
                s->amt[k] = a1;
                switch (fx) {
                case IF_BODY: body_run(&s->fx, d, w, n, a0, da); break;
                case IF_SYMP: symp_run(&s->fx, d, w, n, a0, da); break;
                case IF_BOWL: case IF_GONG: case IF_GLASS: aura_run(&s->fx, fx - IF_BOWL, d, w, n, a0, da); break;
                case IF_BINAURAL: binaural_run(&s->fx, d, w, n, a0, da, s->cur.wet && made); break;
                case IF_DELAY: delay_run(&s->fx, dl[i], d, w, n, a0, da); break;
                case IF_REVERB: verb_run(&s->fx, d, w, n, a0, da); break;
                default: continue;
                }
                made |= fx != IF_BINAURAL;
            }
            /* WET ONLY: what the effects made. Binaural alone makes nothing beside the sound: it is the effect.
             * No effect at all: nothing comes back */
            float dry = !s->cur.wet || (!made && has(&s->cur, IF_BINAURAL)) ? 1.f : 0.f, dg = (s->gain - g0) / n, opk = 0.f;
            int o0 = 0, on = 0;
            if (s->cur.out != ROUTE_OUT_DRONE) {
                on = uar_out_chans(s->cur.out, out_ch, &o0);
                if (on <= 0) /* the main mix, or not on this interface: the main mix, as for the strings */
                    o0 = pl.main_out_c + (clk && song.gp[GP_CLKSIDE]), on = clk ? 1 : pl.main_out_n;
            }
            for (int k = 0; k < n; k++) {
                float g = g0 + dg * k, l = (d[0][k] * dry + w[0][k]) * g, r = (d[1][k] * dry + w[1][k]) * g;
                opk = fmaxf(opk, fmaxf(fabsf(l), fabsf(r)));
                if (tap && on > 0)
                    tap[2 * (t0 + k)] += l, tap[2 * (t0 + k) + 1] += r;
                if (on == 2)
                    op[k * out_ch + o0] += l, op[k * out_ch + o0 + 1] += r;
                else if (on == 1)
                    op[k * out_ch + o0] += 0.5f * (l + r);
                else
                    dr[k] += 0.5f * (l + r);
            }
            for (int c = o0; c < o0 + on && c < 32; c++)
                touched |= 1u << c;
            s->quiet = pk <= 1e-5f && opk < 1e-5f ? s->quiet + (unsigned)n : 0; /* nothing left to come? */
        }
        if (to_drone && drone)
            drone(dr, n);
        for (int c = 0; c < out_ch && c < 32; c++)
            if (touched >> c & 1)
                for (int k = 0; k < n; k++)
                    op[k * out_ch + c] = knee(op[k * out_ch + c]);
    }
}

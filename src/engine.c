/* The sound: the voices (strings, winds, struck), the rings, the LFOs, the sympathetic strings, the body
 * and the effects, block by block (engine.h). The scales and settings are in engine_params.c, the chords
 * in engine_harmony.c, the song file in engine_song.c; engine_int.h is what they share. */
#include "engine_int.h"
#include "fx.h"

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "aclock.h"

Song song;
Live live;
/* each voice's recent sound, kept only while the log reads pitches */
#define VCAP 2048
static float vcap[NS][VCAP];
static volatile int vcap_w;
EngineStats stats = {.lev_min = 99.f};

void engine_stats_reset(void)
{
    stats.frames = stats.clips = 0;
    stats.peak = stats.rms_acc = stats.lev_acc = 0.f;
    stats.lev_min = 99.f;
}

/* ------------------------------------------------------------------ dsp */

static float sr;
uint32_t rng = 0x9e3779b9u;
/* the output dither draws from its own generator: it is made by the effects
 * stage, which may run on another core from the voices (see engine_post) */
static uint32_t rng_d = 0x2545f491u;
static inline float dfrand(void)
{
    rng_d ^= rng_d << 13;
    rng_d ^= rng_d >> 17;
    rng_d ^= rng_d << 5;
    return (rng_d >> 8) * (1.f / 16777216.f);
}
/* triangular dither, its two draws in a fixed order */
static inline float dither(void)
{
    float a = dfrand();
    return a - dfrand();
}

#define DL_MAX 8192
#define PMAX 24 /* struck: most modes, twins included */
typedef struct {
    float buf[DL_MAX];
    int w;
    float lp;     /* loop damping state */
    float env;    /* loop amplitude follower, for the bow's energy balance */
    float bow_lp; /* bow noise colour */
    float gain;   /* on/off fade */
    float drift, drift_target, drift_t;
    float vis_ph;
    int burst, burst_len; /* pluck: samples of burst left, and its length */
    float burst_amp, burst_lp;
    int hammer;              /* the burst is a hammer's strike, not a pluck */
    int bounce_n;            /* samples until the hammer bounces back onto the string */
    float bounce_amp;
    int bounce_gap;          /* ... and the gap before that touch: each rebound lower and sooner */
    int over_kick;           /* WIND: samples left of a hard attack's overblow */
    /* STRUCK: the modes (velocity + i w displacement, which simply rotates)
     * and the mallet: its height over the surface, its speed, how hard */
    float zr[PMAX] __attribute__((aligned(16))); /* kept apart, four at a time for the vector unit */
    float zi[PMAX] __attribute__((aligned(16)));
    float hm_y, hm_v, hm_hard;
    int hm_on, hm_new;
    float bow_lpn;           /* rosin: the bow's slow noise */
    float bow_ud;            /* the surface's speed under the bow, last sample */
    float inj_pk;            /* the most the bridge pushed it, last sub-block */
    float lim_g;             /* its limiter's gain (1: not limiting) */
    float ap[2][2]; /* STIFF: two dispersive allpasses in the loop */
    float fold_x1;  /* FOLD: last input, for the anti-aliased folder */
    /* WIND: the jet delay, a DC blocker, the lip resonator, breath and tongue */
    float jet[2048];
    int jw, chiff_n;
    float dcx, dcy, lx1, lx2, lz1, lz2;
    float odx, ody; /* the wind voice's sound, kept free of DC */
    float tg, chiff, pr, vph, gr_lp, nlp, frph, fr_amp;
    float fl_env, fl_ph;     /* flutter tongue: how deep the tongue's roll is now, and its phase */
    float art_t, art_amp; /* a tongued note: its time (samples, <0 idle) and strength */
    /* the player's ear: the sounding period from zero crossings of a
     * lowpassed copy, and the bore correction that pulls it onto the note */
    float tr_a, tr_b, tr_prev, tr_count, tr_period, corr;
    float midi_cur; /* GLIDE: the pitch slides here toward its target */
    int midi_set;
    Singer sing;    /* SUNG: its folds and throat */
    float last_y;   /* last loop output, for the bridge */
    int bow_open;   /* bow ring: open on its pulses */
    float bow_env;  /* the bow swell following bow_open */
    int hand;       /* bowed by hand */
    float hand_p;   /* ... how hard (1: as R2; a stick or MIDI presses less) */
    int over;       /* ... and overblown, or touched at a harmonic */
    float hand_env; /* the hand bow's own swell */
    /* undertones: crossings of a lowpassed copy pulse resonators below */
    float sb_a, sb_b, sb_prev, sb_r[2][2];
    int sb_n;
    float f_sound; /* the voice's pitch in Hz now */
    int voice_was; /* SP_VOICE last sub-block: a change starts the voice afresh */
    /* played by hand (or MIDI) with the drone stopped: it sounds through
     * this gate instead of the drone's; hand_hold keeps it open after a
     * pluck or a let-go until the voice has died away */
    float hand_g;
    int hand_hold, hand_quiet;
    float vib_ph; /* MIDI vibrato's phase (cycles) */
    int klatch;   /* a key voice played as a latch (its own, whatever PLAY MODE is) */
    float acc, acc_env; /* ACCENT: the last ring hit's, and its push dying away */
    int latched;   /* LATCH: LATCH_PLUCK or LATCH_BOW while it drones, else LATCH_OFF */
    int switching; /* SP_VOICE changed: fading out before the new voice */

    /* per sub-block targets, ramped */
    float D, D_cur, lvl, lvl_cur;
} String;
/* where the hand bow's swell is heading: its pressure while bowed */
#define HAND_T(st) ((st)->hand ? (st)->hand_p : 0.f)

static String str[NV];
/* the key voices (NS .. NV - 1): the string each sounds like, its note,
 * whether it runs, and how long it has been silent since let go */
static int key_src[NV], key_live[NV], key_quiet[NV];
static float key_note[NV];
/* live expression on a voice's controls (engine_express_param), declared here for the key voices */
static volatile signed char ex_on[NV][NSP];
#define VSRC(v) ((v) < NS ? (v) : key_src[v])
/* they draw on random numbers of their own, so playing them never changes
 * the rhythms' chances or the chords that come */
static uint32_t rng_k = 0x6c8e9cf5u;
#define KEY_RNG(stmt)                                                                                                  \
    do {                                                                                                               \
        uint32_t keep_ = rng;                                                                                          \
        rng = rng_k;                                                                                                   \
        stmt;                                                                                                          \
        rng_k = rng;                                                                                                   \
        rng = keep_;                                                                                                   \
    } while (0)
/* AIR, LISTEN: a listening voice is never played (no bow, breath, strikes or
 * plucks); it sounds only from the others' sound reaching it through the air */
int engine_listen;   /* one bit a voice */
#define LISTENING(st) ((engine_listen >> (int)((st) - str)) & 1)
static double beat_phase, sync_rate = 1.0;
static uint32_t beat;
static int64_t last24 = -1;  /* the last 24th of a beat the rhythms acted on */
static float acc_dec;        /* an accent's push, per sample */
static float flash[NS][NRING];
/* sympathetic coupling: every string hears the others through the bridge */
static float bridge, bridge_x1, bridge_hp;
/* AURA: the listening voices (LISTEN, and BOTH, which play as well) hear the voices being
 * played through the air of a shared room. Each voice stands where its PAN
 * puts it across a small stage; what a listener hears is the players' sound,
 * later and fainter with distance (343 m/s), pushing on its string, reed or
 * body. The sound goes one way through the air, so it never comes back round:
 *   SEND    hears nothing
 *   BOTH    hears the SEND voices, and the BOTH voices before it (by number)
 *   LISTEN  hears all of those, and the LISTEN voices before it
 * A LISTEN voice passes nothing onto the bridge. A BOTH voice does, being played: with COUPLE up a little
 * of what it hears reaches the others, far too little to build up (tools/proto/air_sweep.c), and what
 * the air carries to a voice is limited besides */
int engine_air_hears(int a, int b)
{
    static const int rank[4] = {[AIR_SENDS] = 1, [AIR_BOTH] = 2, [AIR_LISTENS] = 3, [AIR_OUT] = 0};
    int ra = rank[song.sp[a][SP_LISTEN]], rb = rank[song.sp[b][SP_LISTEN]];
    return ra > 1 && rb && (rb < ra || (rb == ra && b < a));
}
float engine_air = 0.f; /* 0 .. 1, off by default */
float air_k[4] = {1.f, 2.f, 2.f, 2.f}; /* how strongly each family hears the air: string, wind, struck, sung */
float air_kb[4] = {0.1f, 1.f, 1.f, 1.f}; /* the same for a voice that plays too (BOTH): gentler, or played strings pile up */
float air_send[4] = {1.f, 1.f, 0.3f, 1.f}; /* how loudly each sends (a struck body less: it would smother a player) */
float engine_vout_pk[NS]; /* each voice's loudest sound (after its level), for the tests and the AIR sweep */
#define AIRN 1024                           /* up to 21 ms of travel: about 7 m */
static float air_hist[NS][AIRN];
static int air_w;
/* body: five resonant modes per channel */
static float body_ic[2][NBODYMODE][2], body_blend; /* its filters, and where BLEND is now */
/* sympathetic strings: plain loops, never plucked or bowed, fed only by
 * the bridge; they ring when the played strings hit their pitches */
#define SB 2048
typedef struct {
    float buf[SB];
    int w, set;
    float lp, D, D_cur, midi, peak;
} Symp;
static Symp sy[NSYMP];
int symp_deg[NSYMP];
float symp_fine[NSYMP]; /* cents: doubled strings shimmer against each other */
float symp_pk[NSYMP];
float bpm_f = 72.f;
static float master_g, play_g;
/* loudness: a slow gain keeps the average level near AGC_TARGET (lifting
 * by up to AGC_MAX, rising over seconds, never on silence), then a
 * look-ahead limiter only ever turns peaks down to LIM_CEIL before MASTER */
#define AGC_TARGET 0.15f
#define AGC_MAX 30.f
#define LIM_CEIL 0.7f
static float agc_ms, agc_g = 4.f, lev_env, lev_g = 1.f;
/* look-ahead: the leveller sees the sound 6 ms before it is heard, so it
 * can turn down smoothly ahead of a pluck instead of flattening its front */
#define LA_MAX 512
static float la_buf[2][LA_MAX];
static float la_lane[NS][LA_MAX]; /* the strings' own lanes, held back the same (engine_effects_lanes) */
static int la_w;
static float f_ic1[2], f_ic2[2];
static float lfo_rand[NLFO];
static int lfo_cycle[NLFO];
static uint32_t rng_l; /* the third LFO's RANDOM: numbers of its own, so the sound is the same without it as before it */
/* tempo delay: up to 4 s per channel */
#define DLY_MAX (1 << 18)
static float dly[2][DLY_MAX];
static uint32_t dly_w;
static float dly_time_cur, dly_lp[2];
static Verb verb;
#define VERB_IN 0.22f
static Shift shift; /* binaural's filters, a channel each */
static double bin_journey_t;
static int bin_mode_was = -1;
static float bin_c = 1.f, bin_s;

/* a pluck is a short burst of noise into the loop, about one period long
 * (at most 6 ms), shaped by a raised cosine so it has no hard edges */
#define CHIFF_MS 0.03f
#define PERC_CEIL 0.5f /* a struck voice's output ceiling, before its level */
static void perc_strike(String *s, float amp, float hard);
static void string_pluck(String *s, float amp)
{
    if (LISTENING(s))
        return;
    if (vkind(s->voice_was) == 2) { /* struck: the mallet falls */
        perc_strike(s, amp, 1.f);
        return;
    }
    if (vkind(s->voice_was) == 1) { /* the voice sounding now */
        /* a tongued note: a push of breath that falls back, with a chiff */
        s->art_t = 0.f;
        s->art_amp = amp;
        s->chiff = amp;
        s->chiff_n = (int)(CHIFF_MS * sr);
        return;
    }
    if (vkind(s->voice_was) == 3) { /* sung: a new syllable, "ma" */
        s->art_t = 0.f;
        s->art_amp = amp;
        sung_syllable(&s->sing);
        return;
    }
    int len = s->D_cur > 8.f ? (int)s->D_cur : (int)(0.004f * sr);
    if (len > (int)(0.006f * sr))
        len = (int)(0.006f * sr);
    s->burst = s->burst_len = len;
    s->burst_amp = amp;
    s->hammer = 0, s->bounce_n = 0;
}

/* a tap. A string: a hammer like a dulcimer's falls on it, a short bright
 * strike (about 0.35 ms of contact), and bounces back for a lighter second
 * touch 22 ms later. A wind voice: a hard attack, the breath pushed so
 * hard the note jumps to its overblown register for a moment and settles */
/* the dulcimer mallet, dropped: like a bouncing ball, it lands again a
 * little after the strike, each rebound lower (half the force) and sooner
 * (60% of the gap before: 50, 30, 18, 11 ms ...) until it comes to rest */
#define DROP_GAP 0.05f
/* the dropped mallet on a struck body: a little softer than it sounds,
 * harder than a pluck's (it lands again and again on a ringing body) */
#define HM_AMP 0.8f
#define HM_HARD 2.f
int engine_mallet_lands; /* the dropped mallets' landings, counted (for the tests) */
static void hammer_drop(String *s, float amp)
{
    s->bounce_gap = (int)(DROP_GAP * sr);
    s->bounce_n = s->bounce_gap;
    s->bounce_amp = amp * 0.5f;
}
/* a sample of the dropped mallet: 1 when it lands again (then the next
 * rebound is set up) */
static inline int hammer_lands(String *s)
{
    if (s->bounce_n <= 0 || --s->bounce_n > 0)
        return 0;
    s->bounce_gap = (int)(s->bounce_gap * 0.6f);
    if (s->bounce_amp > 0.04f && s->bounce_gap > (int)(0.003f * sr)) {
        s->bounce_n = s->bounce_gap; /* the next, lower and sooner */
        s->bounce_amp *= 0.5f;
    }
    engine_mallet_lands++;
    return 1;
}

static void string_hammer(String *s, float amp)
{
    if (LISTENING(s))
        return;
    if (vkind(s->voice_was) == 2) { /* struck: a hard mallet, hit harder, dropped so it bounces */
        perc_strike(s, amp * HM_AMP, HM_HARD);
        hammer_drop(s, amp * HM_AMP);
        return;
    }
    if (vkind(s->voice_was) == 1) { /* a breath: a flutter tongue, the tongue rolling "frrr" and settling */
        s->art_t = 0.f;
        s->art_amp = fminf(1.f, amp * 1.2f);
        s->chiff = amp * 0.6f;
        s->chiff_n = (int)(CHIFF_MS * sr);
        s->fl_env = fminf(1.f, amp);
        s->fl_ph = 0.f;
        return;
    }
    if (vkind(s->voice_was) == 3) { /* sung: a rolled R into the vowel */
        s->art_t = 0.f;
        s->art_amp = fminf(1.f, amp * 1.2f);
        s->fl_env = fminf(1.f, amp);
        s->fl_ph = 0.f;
        return;
    }
    s->burst = s->burst_len = (int)(0.00035f * sr) + 2; /* a hard hammer: a very short contact */
    s->burst_amp = amp;
    s->hammer = 1;
    hammer_drop(s, amp);
}

void engine_pluck(int s)
{
    if (s >= 0 && s < NS)
        str[s].hand_hold = 1;
    if (s >= 0 && s < NS && song.on[s])
        flash[s][RING_PLUCK] = 1.f; /* a pluck by hand lights the ring too */
    if (s >= 0 && s < NS && song.on[s])
        string_pluck(&str[s], 0.9f);
}

void engine_pluck_amp(int s, float amp)
{
    if (s >= 0 && s < NS)
        str[s].hand_hold = 1;
    if (s >= 0 && s < NS && song.on[s]) {
        flash[s][RING_PLUCK] = 1.f;
        string_pluck(&str[s], amp < 0.05f ? 0.05f : amp > 1.f ? 1.f : amp);
    }
    else if (s >= NS && s < NV && key_live[s])
        KEY_RNG(string_pluck(&str[s], amp < 0.05f ? 0.05f : amp > 1.f ? 1.f : amp));
}

float engine_string_pitch(int s)
{
    if (s >= NS && s < NV)
        return key_note[s];
    if (s < 0 || s >= NS)
        return 0.f;
    int note = song.gp[GP_MODE] == MODE_MONO ? song.sp[0][SP_NOTE] : song.sp[s][SP_NOTE];
    return song.gp[GP_ROOT] + (deg_cents(cur_scale(), note) + song.sp[s][SP_FINE]) / 100.f;
}

void engine_hammer(int s)
{
    if (s >= 0 && s < NS)
        str[s].hand_hold = 1;
    if (s >= 0 && s < NS && song.on[s]) {
        flash[s][RING_PLUCK] = 1.f;
        string_hammer(&str[s], 0.95f);
    }
}

void engine_hammer_amp(int s, float amp)
{
    amp = amp < 0.05f ? 0.05f : amp > 1.f ? 1.f : amp;
    if (s >= 0 && s < NS) {
        str[s].hand_hold = 1;
        if (song.on[s]) {
            flash[s][RING_PLUCK] = 1.f;
            string_hammer(&str[s], amp);
        }
    }
    else if (s >= NS && s < NV && key_live[s])
        KEY_RNG(string_hammer(&str[s], amp));
}

float engine_scale_snap(float note)
{
    const Scale *sc = cur_scale();
    float rel = note - song.gp[GP_ROOT];
    float oct = sc_period(sc) / 100.f; /* in semitones */
    int o = (int)floorf(rel / oct);
    float c = (rel - oct * o) * 100.f, best = 0.f, bd = 1e9f;
    for (int d = 0; d <= sc->n; d++) { /* the octave above too */
        float e = fabsf(deg_cents(sc, d) - c);
        if (e < bd)
            bd = e, best = deg_cents(sc, d);
    }
    return song.gp[GP_ROOT] + oct * o + best / 100.f;
}

void engine_bow(int s, int on)
{
    if (s >= 0 && s < NV)
        str[s].hand = on && !LISTENING(&str[s]), str[s].hand_hold = 1;
}

int engine_bowing(int s) { return s >= 0 && s < NV && str[s].hand; }

int engine_latch(int s, int how)
{
    if (s >= NS && s < NV) { /* a key voice */
        String *st = &str[s];
        if (!key_live[s])
            return LATCH_OFF;
        if (st->latched)
            st->latched = LATCH_OFF;
        else {
            st->latched = how;
            st->klatch = 1;
            if (how == LATCH_PLUCK)
                KEY_RNG(string_pluck(st, 0.9f));
            if (how == LATCH_HAMMER)
                KEY_RNG(string_hammer(st, 0.95f));
        }
        return st->latched;
    }
    if (s < 0 || s >= NS || LISTENING(&str[s])) /* a listener is never played */
        return LATCH_OFF;
    String *st = &str[s];
    st->hand_hold = 1;
    if (st->latched) /* played again: let go, it fades over its RELEASE */
        st->latched = LATCH_OFF;
    else {
        st->latched = how;
        flash[s][how == LATCH_BOW ? RING_BOW : RING_PLUCK] = 1.f;
        if (how == LATCH_PLUCK && song.on[s])
            string_pluck(st, 0.9f);
        if (how == LATCH_HAMMER && song.on[s])
            string_hammer(st, 0.95f);
    }
    live.latch[s] = st->latched;
    return st->latched;
}

void engine_unlatch_all(void)
{
    for (int s = 0; s < NS; s++)
        str[s].latched = LATCH_OFF, live.latch[s] = LATCH_OFF, str[s].over = 0;
    for (int v = NS; v < NV; v++)
        str[v].latched = LATCH_OFF, str[v].over = 0;
}

int engine_latch_state(int v) { return v >= 0 && v < NV ? str[v].latched : LATCH_OFF; }

void engine_overblow(int s, int on)
{
    if (s >= 0 && s < NV)
        str[s].over = on;
}

/* live expression, from the sticks and MIDI: on top of the song, never saved */
static volatile float ex_bend[NV], ex_tone, ex_space;
void engine_bow_pressure(int s, float p)
{
    if (s >= 0 && s < NV)
        str[s].hand_p = p < 0.f ? 0.f : p > 1.5f ? 1.5f : p;
}

void engine_key_voice(int v, int src, float note)
{
    if (v < NS || v >= NV || src < 0 || src >= NS)
        return;
    String *st = &str[v];
    if (!key_live[v] || st->voice_was != song.sp[src][SP_VOICE]) { /* silent, or another kind: afresh */
        memset(st, 0, sizeof *st);
        st->art_t = -1.f, st->lim_g = 1.f, st->hand_p = 1.f, st->gain = 1.f;
        st->voice_was = song.sp[src][SP_VOICE];
    }
    if (!key_live[v]) /* nothing of the last key's expression is left */
        for (int p = 0; p < NSP; p++)
            ex_on[v][p] = 0;
    key_src[v] = src, key_note[v] = note, key_live[v] = 1, key_quiet[v] = 0;
    st->klatch = st->latched != LATCH_OFF; /* how it plays now: engine_latch makes it a latch */
    st->midi_set = 0; /* straight to the key's note, no glide */
}

int engine_key_sounding(int v) { return v >= NS && v < NV && key_live[v]; }

void engine_express_bend(int s, float semitones)
{
    if (s >= 0 && s < NV)
        ex_bend[s] = semitones < -24.f ? -24.f : semitones > 24.f ? 24.f : semitones;
}
void engine_express_tone(float octaves) { ex_tone = octaves < -4.f ? -4.f : octaves > 4.f ? 4.f : octaves; }
void engine_express_space(float amt) { ex_space = amt < -1.f ? -1.f : amt > 1.f ? 1.f : amt; }

/* a voice's sound control played live (the right stick): the voices use
 * this value in place of the song's while it is on; the song is untouched */
static volatile signed char ex_on[NV][NSP];
static int engine_param_played_base(int s, int p); /* a string's from the song; a key voice's from its string as played */
static volatile int ex_val[NV][NSP];
void engine_express_param(int s, int p, int on, int value)
{
    if (s < 0 || s >= NV || p < 0 || p >= NSP)
        return;
    const ParamDef *d = &sparams[p];
    ex_val[s][p] = value < d->min ? d->min : value > d->max ? d->max : value;
    ex_on[s][p] = (signed char)(on != 0);
}
int engine_param_played(int s, int p)
{
    if (s < 0 || s >= NV || p < 0 || p >= NSP)
        return 0;
    return ex_on[s][p] ? ex_val[s][p] : engine_param_played_base(s, p);
}
static int engine_param_played_base(int s, int p)
{
    if (s < NS)
        return song.sp[s][p];
    int q = key_src[s];
    return ex_on[q][p] ? ex_val[q][p] : song.sp[q][p];
}

/* MIDI vibrato on a key voice, semitones deep (0: none) */
static volatile float ex_vib[NV];
void engine_key_vibrato(int v, float semitones)
{
    if (v >= NS && v < NV)
        ex_vib[v] = semitones < 0.f ? 0.f : semitones > 2.f ? 2.f : semitones;
}

/* the song's voice controls with what is played live on top, for one block */
static void played_params(int out[NV][NSP])
{
    memcpy(out, song.sp, sizeof song.sp);
    for (int s = 0; s < NS; s++)
        for (int p = 0; p < NSP; p++)
            if (ex_on[s][p])
                out[s][p] = ex_val[s][p];
    /* a key voice: its string's controls as played, with its own on top */
    for (int v = NS; v < NV; v++) {
        if (!key_live[v])
            continue;
        memcpy(out[v], out[key_src[v]], sizeof out[v]);
        for (int p = 0; p < NSP; p++)
            if (ex_on[v][p])
                out[v][p] = ex_val[v][p];
    }
}

static void motion_reset(void);
void engine_set_playing(int on)
{
    if (on && !live.playing)
        motion_reset();
    live.playing = on;
}

float engine_bpm(void) { return bpm_f; }
void engine_set_bpm(float b)
{
    bpm_f = b < 40.f ? 40.f : b > 250.f ? 250.f : b;
    song.gp[GP_BPM] = (int)(bpm_f + 0.5f);
}

double engine_position(void) { return ((double)beat + beat_phase) * 4.0; }

void engine_set_position(double steps)
{
    double was = engine_position();
    if (steps < 0.0)
        steps = 0.0;
    beat = (uint32_t)(steps / 4.0);
    beat_phase = steps / 4.0 - beat;
    live.beat = beat;
    last24 = (int64_t)beat * 24 + (int)(beat_phase * 24.0); /* no double hit after a jump */
    aclock_shift(engine_position() - was);
}

int engine_lookahead(void) { return (int)(0.006f * sr) < LA_MAX - 1 ? (int)(0.006f * sr) : LA_MAX - 1; }

double engine_steps_per_frame(void) { return live.playing && sr > 0.f ? bpm_f / 15.0 / sr * sync_rate : 0.0; }

/* a new 16th: advance the rings, pluck, open bows, maybe change chord */
/* a new 24th of a beat: the rings whose step it starts advance (each at its
 * own rate: straight, triplet, dotted, quintuple), pluck and open bows;
 * on a 16th, maybe a chord change */
/* a rate changed while playing: the rings go on from the step after the last one played, on the
 * new rate's grid, instead of jumping to where k / div would put them (ring_off) */
static int64_t ring_off[NS][NRING], ring_last[NS][NRING];
static int ring_div[NS][NRING];
/* the rings' motion: PHASE's turns since START, and the hits SWING and LOOSE hold back (samples to go;
 * the pluck's strength and accent, the bow's opening) */
static int phase_rot[NS][NRING];
static const int phase_bars[NPHASE] = {0, 16, 8, 4, 2, 1};
static const float feel_off[NFEEL][4] = {{0, 1, 0, 1}, {0, .5f, .25f, .75f}, {0, .25f, .5f, .75f}, {0, 0, 1, 0}};
/* the LFOs on the rings (-0.5 .. 0.5 x depth, summed), set each sub-block; the stick's scrub */
static float mod_swing, mod_loose, mod_pulses, mod_rot;
static volatile int scrub_rot[NS][NRING];
/* B LENGTH: a bow ring pulse's length in steps (0: STEP, as before) */
static const float blen_steps[NBLEN] = {0.f, 0.25f, 0.5f, 0.75f, 2.f, 3.f, 4.f, 8.f};
static int bow_left[NS]; /* samples the bow stays open (B LENGTH), 0: none */
typedef struct {
    int pluck_n, bow_n; /* samples until the held hit (0: none) */
    float amp, acc;
    int bow_open;
    int bow_len; /* B LENGTH: samples it then stays open */
} Held;
static Held held_hit[NS];
static void pluck_now(String *st, const int *P, float amp, float acc)
{
    st->acc = acc;
    if (st->acc > 0.f) /* ACCENT: a harder hit, the bow lifted for a moment */
        amp *= 1.f + 0.5f * st->acc, st->acc_env = 1.f;
    string_pluck(st, amp);
    (void)P;
}
/* the bow ring opens (or closes) the bow; len: B LENGTH's samples it holds open */
static void bow_set(int s, int open, int len)
{
    str[s].bow_open = open && !LISTENING(&str[s]);
    bow_left[s] = open ? len : 0;
}
/* each sample: the held hits whose time has come, and the bows whose B LENGTH is up */
static void held_tick(void)
{
    for (int s = 0; s < NS; s++) {
        Held *h = &held_hit[s];
        if (h->pluck_n > 0 && --h->pluck_n == 0)
            pluck_now(&str[s], song.sp[s], h->amp, h->acc);
        if (h->bow_n > 0 && --h->bow_n == 0)
            bow_set(s, h->bow_open, h->bow_len);
        if (bow_left[s] > 0 && --bow_left[s] == 0)
            str[s].bow_open = 0;
    }
}
/* START: the rings back where they were, nothing held */
static void motion_reset(void)
{
    memset(phase_rot, 0, sizeof phase_rot);
    memset(held_hit, 0, sizeof held_hit);
    memset(bow_left, 0, sizeof bow_left);
    for (int s = 0; s < NS; s++)
        for (int r = 0; r < NRING; r++)
            live.phase_rot[s][r] = 0;
}
static int ring_rate(const int *P, int r)
{
    int x = r == RING_BOW && P[SP_BRATE] > 0 ? P[SP_BRATE] - 1 : P[SP_RATE];
    return x < 0 || x >= NRATE ? 0 : x;
}
int engine_ring_rate(int s, int r) { return ring_rate(song.sp[s], r); }
void engine_scrub(int s, int r, int steps)
{
    if (s >= 0 && s < NS && r >= 0 && r < NRING)
        scrub_rot[s][r] = steps;
}
/* the ring's shape now: its steps, its pulses (with the LFOs) and its rotation (with PHASE, the LFOs and
 * the stick); with nothing moving it, the song's, as before */
static void ring_shape(int s, int r, int *steps, int *pulses, int *rot, int show)
{
    const int *P = song.sp[s];
    int st = P[RING_P(r, 1)], pu = P[RING_P(r, 2)], ro = P[RING_P(r, 3)];
    int pm = 0, rm = scrub_rot[s][r];
    if (st > 0) {
        if (mod_pulses != 0.f)
            pm = (int)lrintf(mod_pulses * st);
        if (mod_rot != 0.f)
            rm += (int)lrintf(mod_rot * st);
        if (pm)
            pu = clampi(pu + pm, 1, st);
        ro = ((ro + phase_rot[s][r] + rm) % st + st) % st;
    }
    if (show) /* (the audio thread's; the lanes only look) */
        live.pulse_mod[s][r] = pm, live.rot_mod[s][r] = rm;
    *steps = st, *pulses = pu, *rot = ro;
}
/* ring r of string s's step index on 24th k (div: its step length), going on from the last step played
 * after a rate change; commit: it is played now */
static int64_t ring_index(int s, int r, int64_t k, int div, int commit)
{
    int64_t off = ring_off[s][r];
    if (ring_div[s][r] && div != ring_div[s][r])
        off = ring_last[s][r] + 1 - k / div;
    if (commit) {
        ring_off[s][r] = off;
        ring_div[s][r] = div;
        ring_last[s][r] = k / div + off;
    }
    return k / div + off;
}
void engine_rings_keep(RingPlaces *p)
{
    memcpy(p->off, ring_off, sizeof ring_off);
    memcpy(p->div, ring_div, sizeof ring_div);
    memcpy(p->phase, phase_rot, sizeof phase_rot);
}
void engine_rings_put(const RingPlaces *p)
{
    static const RingPlaces lined_up;
    if (!p)
        p = &lined_up;
    memcpy(ring_off, p->off, sizeof ring_off);
    memcpy(ring_div, p->div, sizeof ring_div);
    memcpy(phase_rot, p->phase, sizeof phase_rot);
    for (int s = 0; s < NS; s++)
        for (int r = 0; r < NRING; r++)
            live.phase_rot[s][r] = phase_rot[s][r];
}
/* the pluck ring's pulse on 24th k, as set (for COMP to listen to): 1 a pulse where the ring is on and
 * the string not muted */
static int pluck_pulse(int s, int64_t k)
{
    const int *P = song.sp[s];
    int div = rate_t24[ring_rate(P, RING_PLUCK)];
    if (k % div || !P[SP_PON] || !song.on[s])
        return 0;
    int steps, pulses, rot;
    ring_shape(s, RING_PLUCK, &steps, &pulses, &rot, 0);
    return steps > 0 && euclid_hit(steps, pulses, rot, (int)(ring_index(s, RING_PLUCK, k, div, 0) % steps));
}
/* COMP: the hit the pluck ring plays, given its own and the previous string's */
static int comp_hit(int s, int hit, const int *pre)
{
    switch (song.sp[s][SP_COMP]) {
    case COMP_AVOID: return hit && !pre[(s + NS - 1) % NS];
    case COMP_FILL: return !pre[(s + NS - 1) % NS];
    }
    return hit;
}
int engine_lane_hit(int s, int r, int64_t k)
{
    if (s < 0 || s >= NS || r < 0 || r >= NRING || k < 0)
        return -1;
    const int *P = song.sp[s];
    int div = rate_t24[ring_rate(P, r)];
    if (k % div)
        return -1;
    int steps, pulses, rot;
    ring_shape(s, r, &steps, &pulses, &rot, 0);
    if (steps <= 0 || !P[RING_P(r, 0)])
        return 0;
    int hit = euclid_hit(steps, pulses, rot, (int)(ring_index(s, r, k, div, 0) % steps));
    if (r == RING_PLUCK && P[SP_COMP]) {
        int pre[NS] = {0};
        int n = (s + NS - 1) % NS;
        pre[n] = pluck_pulse(n, k);
        int c = comp_hit(s, hit, pre);
        return hit && !c ? 2 : c; /* (2: a pulse of its own COMP leaves out) */
    }
    return hit;
}
/* NOTE OUT's queue: one writer (the voices' thread), one reader (midi.c's sender) */
#define NHITQ 256
volatile int engine_hits_on;
static EngineHit hitq[NHITQ];
static unsigned hit_w, hit_r;
static void hit_push(int s, float amp, double pos, float len)
{
    unsigned w = hit_w;
    if (w - __atomic_load_n(&hit_r, __ATOMIC_ACQUIRE) >= NHITQ)
        return; /* the reader is behind: this one is dropped */
    EngineHit *h = &hitq[w % NHITQ];
    h->s = s, h->note = engine_string_pitch(s), h->pos = pos, h->len = len;
    int v = (int)(20.f + 107.f * amp / 1.275f); /* the hardest: 0.85, half again with ACCENT */
    h->vel = v < 1 ? 1 : v > 127 ? 127 : v;
    __atomic_store_n(&hit_w, w + 1, __ATOMIC_RELEASE);
}
int engine_take_hit(EngineHit *h)
{
    unsigned r = hit_r;
    if (r == __atomic_load_n(&hit_w, __ATOMIC_ACQUIRE))
        return 0;
    *h = hitq[r % NHITQ];
    __atomic_store_n(&hit_r, r + 1, __ATOMIC_RELEASE);
    return 1;
}

static void on_step(int64_t k)
{
    /* PHASE: on each bar, the rings due turn on a step */
    if (k > 0 && k % 96 == 0)
        for (int s = 0; s < NS; s++)
            for (int r = 0; r < NRING; r++) {
                int pb = phase_bars[clampi(song.sp[s][r ? SP_BPHASE : SP_PPHASE], 0, NPHASE - 1)];
                if (pb && (k / 96) % pb == 0) {
                    int steps = song.sp[s][RING_P(r, 1)] > 0 ? song.sp[s][RING_P(r, 1)] : 1;
                    phase_rot[s][r] = (phase_rot[s][r] + 1) % steps;
                    live.phase_rot[s][r] = phase_rot[s][r];
                }
            }
    if (song.gp[GP_PLAYMODE] == PLAY_LATCH) /* in LATCH the rings rest */
        goto chords;
    /* COMP: the pluck rings' pulses on this 24th, as set, before any ring moves on */
    int pre[NS] = {0};
    for (int s = 0; s < NS; s++)
        if (song.sp[(s + 1) % NS][SP_COMP])
            pre[s] = pluck_pulse(s, k);
    for (int s = 0; s < NS; s++) {
        const int *P = song.sp[s];
        String *st = &str[s];
        Held *h = &held_hit[s];
        int late = 0, late_div = 0; /* SWING and LOOSE: how late this step's hits sound, in samples */
        for (int r = 0; r < NRING; r++) {
            int div = rate_t24[ring_rate(P, r)];
            if (k % div)
                continue;
            int64_t idx = ring_index(s, r, k, div, 1);
            if (div != late_div) { /* (both rings on one rate: one lateness, as before) */
                late = 0, late_div = div;
                float loose = clampf(P[SP_LOOSE] / 100.f + mod_loose, 0.f, 1.f);
                float swing = clampf(P[SP_SWING] / 100.f + mod_swing, 0.f, 1.f);
                if (swing > 0.f || loose > 0.f) {
                    float step_smp = div / 24.f * 60.f / bpm_f * sr;
                    float d = swing * feel_off[clampi(P[SP_FEEL], 0, NFEEL - 1)][idx % 4] * 0.5f * step_smp;
                    if (loose > 0.f) /* (its random numbers only drawn when it's on: an older song's sequence kept) */
                        d += frand() * loose * fminf(0.015f * sr, 0.4f * step_smp);
                    late = (int)d;
                }
            }
            float loose = clampf(P[SP_LOOSE] / 100.f + mod_loose, 0.f, 1.f);
            /* a hit still held from the ring's last step sounds now */
            if (r == RING_PLUCK && h->pluck_n > 0)
                h->pluck_n = 0, pluck_now(st, P, h->amp, h->acc);
            if (r == RING_BOW && h->bow_n > 0)
                h->bow_n = 0, bow_set(s, h->bow_open, h->bow_len);
            int steps, pulses, rot;
            ring_shape(s, r, &steps, &pulses, &rot, 1);
            int i = (int)(idx % steps), hit = euclid_hit(steps, pulses, rot, i);
            live.step[s][r] = i;
            if (!P[RING_P(r, 0)]) {
                if (r == RING_BOW)
                    bow_set(s, 1, 0);
                continue;
            }
            if (r == RING_PLUCK)
                hit = comp_hit(s, hit, pre);
            /* CHANCE: each pulse plays only so often */
            if (hit && frand() * 100.f >= P[r == RING_BOW ? SP_BCHANCE : SP_PCHANCE])
                hit = 0;
            if (r == RING_BOW) {
                /* B LENGTH: a pulse holds the bow open so long, through the rests after it */
                int bl = clampi(P[SP_BLEN], 0, NBLEN - 1);
                int len = bl ? (int)(blen_steps[bl] * div / 24.f * 60.f / bpm_f * sr) + 1 : 0;
                if (!hit && bow_left[s] > 0)
                    ; /* still held open */
                else if (late > 0)
                    h->bow_n = late, h->bow_open = hit, h->bow_len = len;
                else
                    bow_set(s, hit, len);
            }
            if (!hit)
                continue;
            flash[s][r] = 1.f;
            if (r == RING_PLUCK && song.on[s]) {
                /* the first pulse of the cycle a little stronger; LOOSE spreads the others wider */
                int first = ((i - rot) % steps + steps) % steps == 0;
                float amp = first ? 0.85f : 0.55f - 0.25f * loose + (0.2f + 0.45f * loose) * frand();
                float acc = P[SP_ACCENT] / 100.f;
                if (engine_hits_on) /* NOTE OUT: where the hit falls, its lateness too */
                    hit_push(s, amp * (1.f + 0.5f * acc), k / 6.0 + late * (bpm_f / 15.0 / sr), div / 6.f * 0.9f);
                if (late > 0)
                    h->pluck_n = late, h->amp = amp, h->acc = acc;
                else
                    pluck_now(st, P, amp, acc);
            }
        }
    }
chords:
    if (k % 6) /* the chords change on 16ths */
        return;
    int64_t k16 = k / 6;
    int bars = change_bars[song.gp[GP_CHANGES]];
    if (bars && k16 > 0 && k16 % (16 * bars) == 0 && frand() * 100.f < song.gp[GP_CHANCE])
        engine_next_chord();
}

void engine_set_rate(double r) { sync_rate = r < 0.9 ? 0.9 : r > 1.1 ? 1.1 : r; }

int euclid_hit(int steps, int pulses, int rot, int step)
{
    if (steps <= 0 || pulses <= 0)
        return 0;
    if (pulses >= steps)
        return 1;
    int j = ((step - rot) % steps + steps) % steps;
    return (j * pulses) % steps < pulses;
}

/* a new rhythm for one ring: few steps, few pulses, like a tanpura's */
void engine_euclid_random(int s, int ring)
{
    static const int st[6] = {3, 4, 5, 5, 6, 8};
    int *P = song.sp[s];
    int steps = st[xr() % 6];
    P[RING_P(ring, 1)] = steps;
    P[RING_P(ring, 2)] = ring == RING_BOW ? 1 + (int)(xr() % (unsigned)(steps - 1)) : 1 + (xr() % 4 == 0);
    P[RING_P(ring, 3)] = (int)(xr() % (unsigned)steps);
    P[RING_P(ring, 0)] = 1;
}

/* FOLD: the triangle folder and its antiderivative, for anti-aliasing */
static inline float fold_u(float x)
{
    /* (x + 1) mod 4 in [0, 4), without a library call: whole fours are
     * taken off exactly (the result keeps every bit of x) */
    float y = x + 1.f, q = y * 0.25f;
    int k = (int)q;
    k -= (float)k > q;
    float u = y - 4.f * (float)k;
    return u < 4.f ? u : 0.f;
}
static inline float fold_f(float x)
{
    float u = fold_u(x);
    return u < 2.f ? u - 1.f : 3.f - u;
}
static inline float fold_F(float x)
{
    float u = fold_u(x);
    return u < 2.f ? 0.5f * u * u - u : 3.f * (u - 2.f) - 0.5f * (u * u - 4.f);
}

/* LFO value 0..1 from the beat position */
static float lfo_value(int l, double pos16)
{
    const int *P = song.lfo[l];
    double cyc = pos16 / lfo_div16[P[LP_RATE]];
    int n = (int)cyc;
    float ph = (float)(cyc - n);
    if (n != lfo_cycle[l]) {
        lfo_cycle[l] = n;
        if (l < 2)
            lfo_rand[l] = frand();
        else {
            rng_l = rng_l * 1664525u + 1013904223u;
            lfo_rand[l] = (rng_l >> 8) * (1.f / 16777216.f);
        }
    }
    switch (P[LP_SHAPE]) {
    case SH_SINE: return 0.5f - 0.5f * cosf(ph * 6.2831853f);
    case SH_TRI: return ph < 0.5f ? ph * 2.f : 2.f - ph * 2.f;
    case SH_SAW: return 1.f - ph;
    case SH_SQUARE: return ph < 0.5f ? 1.f : 0.f;
    default: return lfo_rand[l];
    }
}

/* ------------------------------------------------------------------ wind
 *
 * A wind voice is a bore: one delay line closed by a loss filter (the open
 * end and the walls), driven at the mouthpiece by an exciter, after the
 * Cook / Smith waveguide instruments:
 *   LIP       a lip resonator near the note, squared into a pressure valve;
 *             the bore is two periods long, so the lips pick an upper mode
 *   REED      a single reed: a pressure-controlled valve on a cylindrical
 *             bore half a period long (odd harmonics, like a clarinet)
 *   DOUBLE    a stiffer double reed on a full-length bore (all harmonics)
 *   FLUTE     an air jet: breath through a jet delay into a cubic edge
 *   FREE      a free reed sounding at its own pitch into a short pipe
 *   RECORDER  a duct-guided jet: steady, sweet, a chiff on each attack
 *   BANSURI   a transverse bamboo flute: a longer, breathier jet
 * The material sets the losses, a little wall dispersion, and the body. */
/* found by sweeping each against pitch and stability (jd_test checks them):
 * the jets' share of the loss filter's delay, the lips' opening gain and
 * rest, the jet length (of the bore), the jets' peak breath and noise, and
 * where the jets' and the double reed's bores are damped (in multiples of
 * the note) with the double reed's bore length to keep it in tune.
 * The jet x(x^2-1) has no gain at a breath of 0.58: the peak breath must
 * reach well past it for the jet to drive the bore, and the damping keeps
 * that strong jet on the note instead of a high mode. */
#ifndef JET_CAP
#define JET_CAP 1.2f
#endif
static const float jet_lpfac = 0.4f, lip_gain = 10.f, lip_rest = 0.3f, jet_ratio = 0.5f, jet_loop = 1.f,
                   jet_pmax = 1.5f, jet_cap = JET_CAP, jet_air = 0.5f, jet_damp = 3.f, dbl_damp = 3.f, dbl_loop = 1.04f;
typedef struct {
    float lp_scale, rho, disp;
    float f[NBODYMODE], q[NBODYMODE];
    int root_rel; /* body modes as ratios of the root */
} Material;
static const Material materials[NMATERIAL] = {
    {0.75f, 0.990f, 0.00f, {420, 900, 1800, 3200, 5200}, {6, 7, 8, 8, 6}, 0},          /* wood: warm, soft walls */
    {1.00f, 0.997f, 0.12f, {2.0f, 5.40f, 8.93f, 13.3f, 18.6f}, {40, 40, 50, 50, 60}, 1}, /* metal: bright, ringing */
    {0.90f, 0.994f, 0.05f, {330, 760, 1350, 2400, 3900}, {14, 12, 10, 9, 8}, 0},       /* ceramic: an earthen hollow */
    {1.10f, 0.998f, 0.28f, {1900, 3300, 5100, 7400, 9800}, {70, 70, 80, 80, 90}, 0},   /* glass: pure, sparkling */
};

typedef struct {
    int ex, reg;
    int sung; /* a sung voice: the breath's settings below, and its own */
    SungVoice sv;
    float target_period, tr_k; /* the ear: the period wanted, its lowpass */
    float base, air, lpk, rho, disp, emb, vib, growl;
    float pmax, bp_cap, att_k, art_k, art_hold, bow_k, hand_k, hand_rel, out_g, odc_r;
    float roff, rslope;                  /* reeds */
    int latch;                           /* LATCH: the latch breathes like the hand */
    float lb0, la1, la2, lgain;          /* lips */
    float jetD, jet_refl, end_refl;      /* jets */
    float fr_inc, fr_k, fr_th;           /* free reed */
    float vib_inc;
} WindVoice;

static float rd_hermite(const float *buf, int w, float D)
{
    float rp = ring_back(w - D, DL_MAX);
    int ri = (int)rp;
    float fr = rp - ri;
    int r0 = ri ? ri - 1 : DL_MAX - 1, r2 = ri + 1 < DL_MAX ? ri + 1 : 0, r3 = r2 + 1 < DL_MAX ? r2 + 1 : 0;
    float y0 = buf[r0], y1 = buf[ri], y2 = buf[r2], y3 = buf[r3];
    float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * fr + c2) * fr + c1) * fr + y1;
}

/* one sample of a player's breath, for a wind voice or a sung one: atk is a tongued note's attack (1 to 0),
 * flut how open a flutter tongue leaves the air */
static float breath_tick(String *st, const WindVoice *v, float *atk, float *flut)
{
    /* breath: steady blowing (BREATH, opened by the breath ring or the
     * hand), plus tongued notes that push and fall back */
    st->bow_env += ((float)st->bow_open - st->bow_env) * v->bow_k;
    st->hand_env += (HAND_T(st) - st->hand_env) * (st->hand ? v->hand_k : v->hand_rel);
    float h = v->latch ? fmaxf(st->hand_env, st->bow_env) : st->hand_env;
    /* a tongued note, like a player's "ta": the tongue stops the air for a
     * moment, lets it go in a quick breathy push (and, on lips, a buzzing
     * rasp), the note holds for most of a step, then lets go. Not a pluck:
     * no decay, the breath shapes it */
    float stop = 1.f, push = 0.f;
    *atk = 0.f;
    if (st->art_t >= 0.f) {
        float t = st->art_t / sr, a = st->art_amp;
        const float t_stop = 0.015f, t_atk = 0.05f, t_rel = 0.12f;
        if (t < t_stop)
            stop = 1.f - 0.85f * t / t_stop;
        else if (t < t_atk) {
            float u = (t - t_stop) / (t_atk - t_stop);
            stop = 0.15f + 0.85f * u;
            push = a * u;
        }
        else if (t < t_atk + v->art_hold)
            push = a * (1.f - 0.25f * (t - t_atk) / v->art_hold);
        else if (t < t_atk + v->art_hold + t_rel)
            push = a * 0.75f * (1.f - (t - t_atk - v->art_hold) / t_rel);
        else
            st->art_t = -2.f; /* done */
        if (t >= t_stop && t < t_stop + 0.08f)
            *atk = 1.f - (t - t_stop) / 0.08f;
        st->art_t += 1.f;
        if (st->art_t < 0.f)
            st->art_t = -1.f;
    }
    float target = v->base * fmaxf(st->bow_env, h) * stop + (fmaxf(v->base, 0.8f) - v->base) * h + push;
    /* the push comes in quicker than the steady breath settles */
    st->pr += (target - st->pr) * (push > 0.f ? fmaxf(v->att_k, v->art_k) : v->att_k);
    st->vph += v->vib_inc;
    if (st->vph >= 1.f)
        st->vph -= 1.f;
    float p = st->pr * (1.f + v->vib * 0.07f * sin01(st->vph));
    *flut = 1.f;
    if (st->fl_env > 1e-3f) { /* flutter tongue: the air cut about 24 times a second, the roll slowing as it fades */
        st->fl_ph += (18.f + 8.f * st->fl_env) / sr;
        if (st->fl_ph >= 1.f)
            st->fl_ph -= 1.f;
        float cut = 0.5f + 0.5f * sin01(st->fl_ph); /* 0 .. 1: the tongue against the palate */
        *flut = 1.f - 0.85f * st->fl_env * cut * cut;
        p *= *flut;
        st->fl_env *= 1.f - 2.2f / sr; /* the roll fades over about half a second */
    }
    return p;
}

/* one sample of a wind voice: y is the bore (for meters and the bridge),
 * o the sound */
static void wind_tick(String *st, const WindVoice *v, float inj, float *py, float *po)
{
    float atk, flut, p = breath_tick(st, v, &atk, &flut);
    st->gr_lp += (fnoise() - st->gr_lp) * 0.004f; /* growl: a slow rasp, rough at a lip attack */
    p *= 1.f + (v->growl + (v->ex == EX_LIP ? 0.5f * atk : 0.f)) * 4.f * st->gr_lp;
    float bp = fminf(v->pmax * (1.f - exp_neg(-2.5f * fmaxf(p, 0.f))), v->bp_cap);
    st->nlp += (fnoise() - st->nlp) * 0.55f;
    bp *= 1.f + st->nlp * v->air * (1.f + 5.f * atk); /* the attack is breathy */
    float ch = 0.f;
    if (st->chiff_n > 0) {
        ch = fnoise() * st->chiff * st->chiff_n / (CHIFF_MS * sr);
        st->chiff_n--;
    }

    float y = rd_hermite(st->buf, st->w, st->D_cur), x = y;
    if (v->disp > 0.f)
        for (int k = 0; k < 2; k++) {
            float *a = st->ap[k];
            float yk = v->disp * x + a[0] - v->disp * a[1];
            a[0] = x;
            a[1] = yk;
            x = yk;
        }
    st->lp += (x - st->lp) * v->lpk;
    float b = st->lp * v->rho, out, o;
    switch (v->ex) {
    case EX_REED:
    case EX_DOUBLE: {
        /* the reed opens and closes with the pressure across it */
        float pd = (v->ex == EX_REED ? -0.95f : 0.95f) * b - bp;
        float t = v->roff + v->rslope * pd;
        t = t > 1.f ? 1.f : t < -1.f ? -1.f : t;
        out = bp + pd * t + ch * 0.15f;
        o = y * v->out_g;
        break;
    }
    case EX_LIP: {
        /* the lips ring near the note; their opening lets breath through */
        /* the lips: a resonance near the note driven by the pressure across
         * them (no response to steady pressure), resting slightly open */
        float mp = bp, refl = 0.85f * b, dp = mp - refl;
        float l = v->lb0 * (dp - st->lx2) + v->la1 * st->lz1 - v->la2 * st->lz2;
        st->lx2 = st->lx1;
        st->lx1 = dp;
        st->lz2 = st->lz1;
        st->lz1 = l;
        float area = lip_rest + v->lgain * l * (1.f + 0.6f * atk);
        area = area < 0.f ? 0.f : area > 1.f ? 1.f : area;
        area *= area;
        out = area * mp + (1.f - area) * refl + ch * 0.05f;
        o = y * v->out_g;
        break;
    }
    case EX_FREE: {
        /* the reed swings at its own pitch; puffs of air sound the pipe */
        st->fr_amp += (bp - st->fr_amp) * v->fr_k;
        st->frph += v->fr_inc;
        if (st->frph >= 1.f)
            st->frph -= 1.f;
        float r = sin01(st->frph) + v->fr_th;
        float flow = st->fr_amp * (r > 0.f ? r * r : 0.f) - st->fr_amp * 0.4f;
        out = flow * 0.3f + b * 0.6f;
        o = (y + flow * 0.6f) * v->out_g;
        break;
    }
    default: {
        /* the jet: breath crosses a gap and splits on the edge */
        float breath = bp + ch;
        float pd = breath - v->jet_refl * b;
        st->jet[st->jw] = pd;
        float rp = ring_back(st->jw - v->jetD, 2048);
        int ri = (int)rp, rj = (ri + 1) & 2047;
        pd = st->jet[ri] + (st->jet[rj] - st->jet[ri]) * (rp - ri);
        st->jw = (st->jw + 1) & 2047;
        pd = pd * (pd * pd - 1.f);
        pd = pd > 1.f ? 1.f : pd < -1.f ? -1.f : pd;
        out = pd + v->end_refl * b;
        /* a flutter tongue stops the jet itself, not only the breath behind
         * it: the bore would ring on through each cut */
        o = out * v->out_g * flut;
        break;
    }
    }
    /* keep the loop free of DC. A single reed's bore turns its reflection
     * over, so no DC builds; a double reed's doesn't, and without this its
     * loop fills with DC and the reed sticks */
    if (v->ex != EX_REED) {
        float d = out - st->dcx + 0.995f * st->dcy;
        st->dcx = out;
        st->dcy = d;
        out = d;
    }
    st->buf[st->w] = softclip(out + inj);
    st->w = st->w + 1 < DL_MAX ? st->w + 1 : 0;
    st->env = fmaxf(fabsf(y), st->env * 0.9997f);
    /* the ear: when the voice is sounding, compare its period with the
     * note's and nudge the bore (slowly, within 20%) */
    if (v->target_period > 0.f) {
        st->tr_a += (y - st->tr_a) * v->tr_k;
        st->tr_b += (st->tr_a - st->tr_b) * v->tr_k;
        float z = st->tr_b;
        st->tr_count += 1.f;
        if (st->tr_prev < 0.f && z >= 0.f) {
            float frac = st->tr_prev / (st->tr_prev - z), per = st->tr_count - 1.f + frac;
            st->tr_count = 1.f - frac;
            if (st->env > 0.02f && per > 0.6f * v->target_period && per < 1.6f * v->target_period) {
                st->tr_period = st->tr_period > 0.f ? st->tr_period + (per - st->tr_period) * 0.2f : per;
                st->corr *= 1.f - 0.02f * (st->tr_period / v->target_period - 1.f);
                st->corr = st->corr < 0.8f ? 0.8f : st->corr > 1.25f ? 1.25f : st->corr;
            }
        }
        st->tr_prev = z;
    }
    /* what is heard carries no DC: a jet's steady breath and a double
     * reed's loop hold a large offset under a small tone, which the
     * leveller would take for loudness and turn the whole mix down for */
    float od = o - st->odx + v->odc_r * st->ody;
    st->odx = o;
    st->ody = od;
    *py = y;
    *po = od;
}

/* the wind voice's settings for this sub-block (pitch dependent) and its
 * bore length */
/* ------------------------------------------------------------ struck
 * A struck voice is a body of resonant modes (modal physical modelling).
 * Each mode is a damped oscillator kept as z = v + i w x (velocity plus
 * i omega displacement), which simply rotates and shrinks each sample.
 * The mallet is a mass on a spring: it meets the surface where it strikes,
 * pushes while the spring is compressed and leaves on its own, so a hard
 * mallet makes a short bright contact, a soft one a long dark push, and it
 * may bounce back for a second touch. The bow is stick-slip friction at a
 * point: the surface catches on the bow and slips, so the modes it meets
 * grow until they sing (a rubbed bowl, a bowed cymbal).
 * The mode frequencies follow measurements and theory:
 *   GENDER   gamelan bars: rectangular-bar modes 1, 2.76, 5.40, 8.93, with the
 *            harmonic partials makers shape in (Sethares); paired (ombak)
 *   BONANG   kettle gongs: 1, 1.52, 3.46, 3.92 (as commonly cited); paired
 *   GONG     a large gong, low and slow, its pairs beating near 3 Hz (as
 *            measured on a Balinese gong ageng)
 *   BOWL     a singing bowl: 1, 2.9, 5.7, 9.1 (Inacio, Henrique and Antunes),
 *            each mode a split pair that beats slowly
 *   HANDPAN  fundamental, octave and compound fifth, 1 : 2 : 3, tuned
 *   STEELPAN the same family, brighter, with a 4th and 5th
 *   TONGUE   a steel tongue: a bar clamped at one end, 1, 6.27, 17.5
 *   CYMBAL   a thin plate's dense series, about n^1.5 (from measured cymbals)
 *   DRUM     a membrane: 1, 1.59, 2.14, 2.30, 2.65, 2.92, 3.16, 3.50 */
typedef struct {
    int n;
    float r[16], g[16]; /* frequency over the fundamental; how strongly struck and heard */
    float t60;          /* the fundamental's ring at RING 50, seconds */
    float hf;           /* how much faster the higher modes die */
    float split;        /* Hz between a mode and its twin (beating); 0 none */
    int pairs;          /* how many of the lowest modes have a twin */
} PercModel;
static PercModel perc_models[NPERC] = {
    {6, {1, 2.0f, 2.756f, 3.0f, 5.404f, 8.933f}, {1, .25f, .55f, .18f, .3f, .15f}, 2.5f, 1.0f, 6.f, 3},
    {6, {1, 1.52f, 2.0f, 3.46f, 3.92f, 5.2f}, {1, .45f, .3f, .35f, .25f, .12f}, 1.8f, 1.2f, 4.f, 2},
    {7, {1, 1.47f, 2.0f, 2.5f, 3.0f, 3.6f, 4.6f}, {1, .35f, .45f, .25f, .3f, .15f, .1f}, 8.f, 0.6f, 3.f, 3},
    {5, {1, 2.9f, 5.7f, 9.1f, 13.0f}, {1, .5f, .3f, .18f, .1f}, 12.f, 0.5f, 0.8f, 3},
    {5, {1, 2.f, 3.f, 4.9f, 6.3f}, {1, .6f, .4f, .08f, .05f}, 3.5f, 1.4f, 0.5f, 1},
    {5, {1, 2.f, 3.f, 4.f, 5.f}, {1, .75f, .45f, .25f, .12f}, 1.6f, 1.5f, 0.f, 0},
    {3, {1, 6.267f, 17.547f}, {1, .18f, .06f}, 3.f, 1.2f, 0.f, 0},
    {12, {0}, {0}, 6.f, 0.4f, 1.5f, 4}, /* CYMBAL: filled in at start */
    {8, {1, 1.59f, 2.14f, 2.30f, 2.65f, 2.92f, 3.16f, 3.50f}, {1, .8f, .6f, .5f, .4f, .35f, .3f, .25f}, 0.6f, 1.6f, 0.f,
     0},
    /* beyond the acoustic instruments: */
    /* GLASS: a glass harmonica or crystal glass, a thin pure shell, made to be rubbed */
    {5, {1, 2.32f, 4.25f, 6.63f, 9.6f}, {1, .35f, .15f, .08f, .04f}, 20.f, 0.3f, 0.4f, 2},
    /* CHORD: a metal body whose modes are the scale's own notes stacked in thirds
     * (set from the scale each moment), so it rings as a chord in tune with the drone */
    {8, {1, 1.25f, 1.5f, 1.875f, 2.25f, 2.8f, 3.4f, 4.f}, {1, .6f, .55f, .45f, .4f, .3f, .25f, .2f}, 6.f, 0.5f, 0.7f, 2},
    /* ALIEN: modes a golden ratio apart, evenly spaced in pitch yet never harmonic,
     * shimmering slowly: no body on earth rings like this */
    {7, {0}, {1, .7f, .55f, .4f, .3f, .2f, .14f}, 10.f, 0.4f, 0.35f, 4},
};

/* RING: how long a struck voice rings, in seconds: a sixth to five times
 * its model's ring up to 95, and from there up to ten minutes, a metal drone
 * that hardly fades */
static float perc_ring(const PercModel *m, int d)
{
    if (d <= 95)
        return m->t60 * powf(6.f, (d - 50) / 50.f);
    float r95 = m->t60 * powf(6.f, 0.9f);
    return r95 * powf(600.f / r95, (d - 95) / 5.f);
}
float engine_perc_ring(int voice, int d) { return perc_ring(&perc_models[voice - 1 - NEXCITE], d); }

typedef struct {
    int n;                    /* the modes, padded to a multiple of four */
    int nact;                 /* ... of which the first nact still sound */
    float ar[PMAX] __attribute__((aligned(16))); /* each mode's rotation and decay per sample */
    float ai[PMAX] __attribute__((aligned(16)));
    float phi[PMAX] __attribute__((aligned(16)));   /* how the mode moves where it is struck or bowed */
    float bow_w[PMAX] __attribute__((aligned(16))); /* ... how much of it the bow catches */
    float out[PMAX] __attribute__((aligned(16)));   /* how loud it is heard */
    float pw[PMAX];           /* phi / omega: the displacement the mallet meets */
    float K;                  /* the mallet's spring */
    float sizzle, bow_p, bow_v;
    /* what the modes were worked out from: they are worked out again only
     * when one of these changes (the pitch alone redoes just the turning) */
    int key[7];
    float r_was[16], hz;
    int nm;                   /* the modes before padding */
    float rr[PMAX], off[PMAX], rad[PMAX]; /* frequency over the note, Hz either side, decay */
} PercVoice;
static int perc_gen; /* a new start: every body works its modes out afresh */

/* silent modes are skipped: the modes run from low to high, and once the
 * highest have died below about -100 dB they are set to rest and left out,
 * four at a time, until the mallet or bow wakes the body again. (Off only
 * to test that skipping changes nothing that can be heard.) */
int engine_perc_skip = 1;
int engine_perc_cache = 1; /* the modes kept between sub-blocks (off only to test it changes nothing) */
#define PERC_REST 1e-10f /* a mode's energy at rest (|z| 1e-5) */

static void perc_init_models(void)
{
    PercModel *a = &perc_models[PC_ALIEN];
    for (int k = 0; k < a->n; k++)
        a->r[k] = powf(1.6180340f, (float)k);
    PercModel *c = &perc_models[PC_CYMBAL];
    for (int k = 0; k < c->n; k++) {
        c->r[k] = powf((k + 3) / 3.f, 1.5f);
        c->g[k] = 0.9f * powf(0.84f, (float)k) + 0.08f;
    }
}

static void perc_strike(String *s, float amp, float hard)
{
    s->hm_on = 1;
    s->hm_new = 1; /* touching the surface (wherever it is), moving in */
    s->hm_v = amp;
    s->hm_hard = hard;
}

/* the voice's modes for this sub-block, from its model and controls */
static void perc_setup(PercVoice *v, String *st, const int *P, float hz, float bow_amt)
{
    int model = st->voice_was - 1 - NEXCITE;
    PercModel *m = &perc_models[model];
    if (model == PC_CHORD) { /* the scale's notes stacked in thirds (every other degree), two octaves and more */
        const Scale *sc = cur_scale();
        for (int k = 0; k < m->n; k++)
            m->r[k] = exp2f(deg_cents(sc, 2 * k) / 1200.f);
    }
    /* STRETCH pulls the partials apart, gently at first and far at the top:
     * an exponent from 1 (as the body is) to 2.2, clangor no body has */
    float sx = P[SP_STIFF] / 100.f, stretch = 1.f + 1.2f * sx * sqrtf(sx);
    float ring = perc_ring(m, P[SP_DECAY]);
    /* a long ring keeps its shimmer: the highs die almost as slowly as the
     * fundamental (metal and glass; a drum skin's highs always die fast) */
    float hf = model == PC_DRUM ? m->hf : m->hf * (1.f - 0.75f * fminf(1.f, fmaxf(0.f, (P[SP_DECAY] - 70) / 30.f)));
    float pos = P[SP_POS] / 100.f, bright = P[SP_BRIGHT] / 100.f;
    int sing = P[SP_HARM] + (st->over ? 1 : 0); /* the mode the bow favours; a touch moves it up */
    int key[7] = {perc_gen, model, P[SP_STIFF], P[SP_DECAY], P[SP_POS], sing, st->over};
    int fresh = memcmp(key, v->key, sizeof key) || memcmp(m->r, v->r_was, sizeof v->r_was);
    fresh |= !engine_perc_cache;
    if (fresh) {
        memcpy(v->key, key, sizeof key);
        memcpy(v->r_was, m->r, sizeof v->r_was);
        /* low to high, each twin beside its mode, so the highest (which die
         * first) can be left out together; a mode always keeps its place */
        int n = 0;
        for (int i = 0; i < m->n && n < PMAX; i++)
            for (int t = 0; t < (i < m->pairs ? 2 : 1) && n < PMAX; t++, n++) {
                /* a pair straddles its note, half the split below and half above, so
                 * it beats around the pitch rather than pulling it sharp */
                float r = powf(m->r[i], stretch), half = i < m->pairs ? 0.5f * m->split : 0.f;
                v->rr[n] = r;
                v->off[n] = t ? half : -half;
                float t60 = ring * powf(r, -0.7f * hf);
                if (st->over && i == 0) /* a finger on the fundamental's antinode: it dies, the next mode rings */
                    t60 = fminf(t60, 0.05f);
                v->rad[n] = fminf(powf(10.f, -3.f / (t60 * sr)), 0.9999998f); /* never 1: rounding must not grow it */
                v->phi[n] = 0.2f + 0.8f * fabsf(cosf(3.14159265f * i * pos * 0.9f)); /* where it is struck */
                v->bow_w[n] = v->phi[n] * (i == sing ? 1.f : 0.3f);
                v->out[n] = m->g[i] * (t ? 0.85f : 1.f) / sqrtf(r);
            }
        v->nm = n;
    }
    if (fresh || hz != v->hz) { /* the turning, from the pitch; one beyond the hearing range is silent */
        v->hz = hz;
        int n = v->nm;
        for (int k = 0; k < n; k++) {
            float f = hz * v->rr[k] + v->off[k];
            if (f > 0.42f * sr || f <= 0.f) {
                v->ar[k] = v->ai[k] = v->pw[k] = 0.f;
                continue;
            }
            float w = 6.2831853f * f / sr;
            v->ar[k] = v->rad[k] * cosf(w), v->ai[k] = v->rad[k] * sinf(w);
            v->pw[k] = v->phi[k] / w;
        }
        for (int k = n; k < ((n + 3) & ~3); k++) /* padding: modes that never move */
            v->ar[k] = v->ai[k] = v->phi[k] = v->bow_w[k] = v->out[k] = v->pw[k] = 0.f;
        v->n = (n + 3) & ~3;
    }
    int n = v->nm;
    /* the body's own limiter: strike after strike on a long ring piles up
     * energy; above a ceiling all the modes ease down together (within
     * about 10 ms), so it never builds too far, and the tone stays */
    if (st->env > PERC_CEIL) {
        float g = powf(PERC_CEIL / st->env, 0.15f);
        for (int k = 0; k < n; k++)
            st->zr[k] *= g, st->zi[k] *= g;
        st->env *= g;
    }
    /* driven: struck, bowed or fed by the sympathetic strings, when every
     * mode may wake (the bridge reaches modes that are at rest) */
    int driven = !engine_perc_skip || st->hm_on || bow_amt > 1e-3f || st->inj_pk > 0.f, top = 0;
    st->inj_pk = 0.f;
    for (int k = 0; k < v->n; k++) { /* and a last guard: no mode ever runs away */
        float e = st->zr[k] * st->zr[k] + st->zi[k] * st->zi[k];
        if (e > 400.f || !(e == e)) {
            float g = e == e ? 20.f / sqrtf(e) : 0.f;
            st->zr[k] *= g, st->zi[k] *= g;
        }
        if (driven || e > PERC_REST)
            top = k + 1;
    }
    v->nact = (top + 3) & ~3;
    for (int k = v->nact; k < PMAX; k++) /* the silent top, at rest */
        st->zr[k] = st->zi[k] = 0.f;
    /* MALLET: the contact lasts 4 ms (felt) down to 0.3 ms (hard), a spring for a mass of 1 */
    float tau = 0.004f * powf(0.07f, bright);
    v->K = 9.8696f / (tau * tau);
    v->sizzle = P[SP_BUZZ] / 100.f;
    v->bow_p = bow_amt;
    v->bow_v = 0.25f;
}

/* one sample of a struck voice: y is its motion where it is struck (for
 * the bridge), o the sound */
static void perc_tick(String *st, const PercVoice *v, float inj, float *py, float *po)
{
    const float T = 1.f / sr;
    float F = 0.f, Fb = 0.f;
    if (st->hm_on) { /* the mallet against the surface */
        float u = 0.f;
        for (int k = 0; k < v->n; k++)
            u += v->pw[k] * st->zi[k]; /* displacement: Im(z) / omega */
        u *= T; /* (per sample units) */
        if (st->hm_new) { /* it meets the surface where the surface is now: a body already
                           * ringing is not struck from inside it (a violent spike) */
            st->hm_y = u;
            st->hm_new = 0;
        }
        float d = st->hm_y - u;
        if (d > 0.f)
            F = v->K * st->hm_hard * d * (1.f + d * 4000.f); /* the felt stiffens as it is pressed */
        st->hm_v -= F * T;
        st->hm_y += st->hm_v * T;
        if (d < 0.f && st->hm_v < 0.f) /* it has left the surface */
            st->hm_on = 0;
    }
    if (v->bow_p > 1e-3f) { /* the bow: stick and slip, against the surface's speed under it (last sample) */
        float ud = st->bow_ud;
        st->bow_lpn += (fnoise() - st->bow_lpn) * 0.02f;
        float dv = v->bow_v * (1.f + 0.05f * st->bow_lpn) - ud;
        float slope = 5.f - 3.5f * fminf(1.f, v->bow_p);
        float q = fabsf(dv * slope) + 0.75f;
        q = q * q;
        Fb = v->bow_p * 900.f * dv / (q * q); /* the bow table: grips when slow, lets go when fast */
    }
    float o = 0.f, y = 0.f, ud = 0.f, fs = F * T + inj * 0.02f, fb = Fb * T;
    st->inj_pk = fmaxf(st->inj_pk, fabsf(inj));
    /* all the modes while a mallet is on (it may have struck mid-block),
     * otherwise only those still sounding; each turns and shrinks, pushed by
     * mallet and bow */
    int cnt = st->hm_on ? v->n : v->nact;
#ifdef __ARM_NEON
    float32x4_t O = vdupq_n_f32(0.f), Y = O, U = O, vf = vdupq_n_f32(fs), vb = vdupq_n_f32(fb);
    for (int k = 0; k < cnt; k += 4) {
        float32x4_t zr = vld1q_f32(st->zr + k), zi = vld1q_f32(st->zi + k);
        float32x4_t ar = vld1q_f32(v->ar + k), ai = vld1q_f32(v->ai + k);
        float32x4_t ph = vld1q_f32(v->phi + k), bw = vld1q_f32(v->bow_w + k);
        float32x4_t nr = vmlaq_f32(vmlaq_f32(vmlsq_f32(vmulq_f32(ar, zr), ai, zi), ph, vf), bw, vb);
        float32x4_t ni = vmlaq_f32(vmulq_f32(ar, zi), ai, zr);
        vst1q_f32(st->zr + k, nr);
        vst1q_f32(st->zi + k, ni);
        O = vmlaq_f32(O, vld1q_f32(v->out + k), nr);
        Y = vmlaq_f32(Y, ph, ni);
        U = vmlaq_f32(U, bw, nr);
    }
    float32x2_t o2 = vadd_f32(vget_low_f32(O), vget_high_f32(O)), y2 = vadd_f32(vget_low_f32(Y), vget_high_f32(Y)),
                u2 = vadd_f32(vget_low_f32(U), vget_high_f32(U));
    o = vget_lane_f32(vpadd_f32(o2, o2), 0);
    y = vget_lane_f32(vpadd_f32(y2, y2), 0);
    ud = vget_lane_f32(vpadd_f32(u2, u2), 0);
#else
    for (int k = 0; k < cnt; k++) {
        float zr = st->zr[k], zi = st->zi[k];
        float nr = v->ar[k] * zr - v->ai[k] * zi + v->phi[k] * fs + v->bow_w[k] * fb;
        float ni = v->ar[k] * zi + v->ai[k] * zr;
        st->zr[k] = nr, st->zi[k] = ni;
        o += v->out[k] * nr;
        y += v->phi[k] * ni;
        ud += v->bow_w[k] * nr;
    }
#endif
    st->bow_ud = ud;
    o *= 0.35f;
    float a = fabsf(o);
    /* the limiter: the voice turned down the moment a peak would pass the
     * ceiling, and let back up over about 80 ms. A gain that is held, not one
     * that follows the waveform, so the peak is kept from passing without its
     * shape being clipped flat (which crunched on hard mallet strikes); over
     * the ceiling the modes are eased down too, so energy cannot pile up */
    float need = a > PERC_CEIL ? PERC_CEIL / a : 1.f;
    if (need < st->lim_g)
        st->lim_g = need;
    else
        st->lim_g += (1.f - st->lim_g) * (12.5f / sr); /* back up over about 80 ms */
    if (a > PERC_CEIL) {
        for (int k = 0; k < cnt; k++)
            st->zr[k] *= 0.998f, st->zi[k] *= 0.998f;
    }
    o *= st->lim_g;
    if (v->sizzle > 0.f) /* a rattle that follows how loud it rings */
        o *= 1.f + v->sizzle * 1.5f * fnoise() * fminf(1.f, fabsf(o) * 3.f);
    st->env = fmaxf(fabsf(o), st->env * 0.9997f);
    *py = y * 0.05f;
    *po = o;
}

/* LATCH: how fast the latch opens (a pluck at once, a bow or breath over
 * the string's ATTACK) and closes (its RELEASE, to about -40 dB) */
static float latch_k(const String *st, const int *P, int wind)
{
    (void)wind;
    float t = st->latched == LATCH_PLUCK || st->latched == LATCH_HAMMER ? 0.008f
              : st->latched == LATCH_BOW ? atk_secs(P[SP_LATK]) / 3.f /* about full by the ATTACK time */
                                         : rel_secs(P[SP_RELEASE]) / 4.6f;
    return 1.f - expf(-1.f / (t * sr));
}

/* how a player breathes, for a wind voice or a sung one */
static void breath_setup(WindVoice *v, const String *st, const int *P, float sps16, float hand_rel)
{
    v->base = P[SP_BOW] / 100.f;
    v->latch = st >= str + NS ? st->klatch : song.gp[GP_PLAYMODE] == PLAY_LATCH; /* a key voice: its own */
    v->bow_k = v->latch ? latch_k(st, P, 1) : 1.f - expf(-1.f / fmaxf(0.2f * sps16 * rate16(P[SP_RATE]), 0.03f * sr));
    v->hand_k = 1.f - expf(-1.f / (0.15f * sr)); /* breath comes quicker than a drawn bow */
    v->hand_rel = hand_rel;
    /* a tongued note holds for most of a ring step (0.08 .. 1 s) */
    v->art_hold = fminf(1.f, fmaxf(0.08f, 0.6f * sps16 * rate16(P[SP_RATE]) / sr));
    v->art_k = 1.f - expf(-1.f / (0.006f * sr));
    v->vib_inc = (4.6f + 0.3f * (float)(st - str)) / sr; /* cycles a sample */
}

#ifndef REED_DAMP
#define REED_DAMP 10.f /* the reed loop's corner, in multiples of the note */
#endif
static void wind_setup(WindVoice *v, String *st, const int *P, float hz, float sps16, float hand_rel)
{
    const Material *m = &materials[song.gp[GP_MATERIAL]];
    int ex = st->voice_was - 1; /* the sounding voice (a change waits for its fade) */
    v->ex = ex;
    v->reg = P[SP_HARM] + 1;
    if (st->over || st->over_kick > 0) /* overblown by hand, or a hard attack: a reed like a clarinet's jumps a twelfth, the rest an octave */
        v->reg *= ex == EX_REED ? 3 : 2;
    float d = P[SP_DECAY] / 100.f;
    v->air = 0.015f + 0.2f * d * d * d * d; /* breath is never perfectly still */
    float br = P[SP_BRIGHT] / 100.f;
    v->lpk = fminf(0.95f, (0.25f + 0.7f * powf(br, 1.2f)) * m->lp_scale);
    if (ex == EX_FLUTE || ex == EX_RECORDER || ex == EX_BANSURI) /* the jets sound an octave up */
        v->lpk = fminf(v->lpk, 1.f - expf(-6.2831853f * jet_damp * 2.f * hz * v->reg / sr));
    if (ex == EX_DOUBLE && v->reg == 1)
        v->lpk = fminf(v->lpk, 1.f - expf(-6.2831853f * dbl_damp * hz / sr));
    if (ex == EX_REED && v->reg == 1) {
        /* a clarinet keeps to its low register unless its register key is
         * opened: damp the loop above the note so the twelfth can't take
         * over at the attack */
        float kc = 1.f - expf(-6.2831853f * REED_DAMP * hz / sr);
        v->lpk = fminf(v->lpk, kc);
    }
    v->rho = m->rho;
    v->disp = m->disp;
    v->emb = P[SP_STIFF] / 100.f;
    v->vib = P[SP_POS] / 100.f;
    v->growl = P[SP_BUZZ] / 100.f;
    breath_setup(v, st, P, sps16, hand_rel);
    static const float pmax[NEXCITE] = {1.0f, 0.95f, 0.8f, 1.25f, 1.0f, 1.1f, 1.2f};
    static const float att[NEXCITE] = {0.015f, 0.02f, 0.02f, 0.012f, 0.04f, 0.01f, 0.015f};
    static const float outg[NEXCITE] = {1.0f, 1.0f, 1.8f, 0.3f, 0.8f, 0.3f, 0.3f};
    v->pmax = pmax[ex];
    v->bp_cap = 1e9f;
    if (ex == EX_FLUTE || ex == EX_RECORDER || ex == EX_BANSURI) {
        /* a gentle jet locks to the fundamental; some turbulence is always
         * there to start it */
        v->pmax = jet_pmax;
        v->bp_cap = jet_cap; /* past it the jet clips and has no gain: a hard push would choke it */
        v->air = 0.01f + v->air * jet_air;
    }
    v->att_k = 1.f - expf(-1.f / (att[ex] * sr));
    v->out_g = outg[ex];
    v->odc_r = 1.f - 6.2831853f * 10.f / sr; /* the DC blocker's corner: 10 Hz */
    if (ex == EX_BANSURI)
        v->air += 0.06f; /* bamboo breathes */
    if (ex == EX_RECORDER)
        v->air *= 0.4f;

    float f = hz, loop;
    switch (ex) {
    case EX_LIP:
        loop = (0.6f + 2.2f / f) * sr / f; /* the lips pull the pitch down: a shorter bore */
        {
            float lf = f * v->reg * (1.f + 0.05f * v->emb), r = 0.997f, w = 6.2831853f * lf / sr;
            v->lb0 = 0.5f - 0.5f * r * r;
            v->la1 = 2.f * r * cosf(w);
            v->la2 = r * r;
            v->lgain = lip_gain * (0.7f + 0.6f * v->emb);
        }
        break;
    case EX_REED:
        loop = 0.5f * sr / (f * v->reg); /* half a period: odd harmonics */
        v->roff = 0.7f;
        v->rslope = -0.3f + 0.2f * v->emb;
        break;
    case EX_DOUBLE:
        loop = dbl_loop * sr / (f * v->reg);
        v->roff = 0.6f;
        v->rslope = -0.6f + 0.35f * v->emb;
        break;
    case EX_FREE:
        loop = sr / (f * v->reg);
        v->fr_inc = f * v->reg / sr;
        v->fr_k = 1.f - expf(-1.f / (0.04f * sr));
        v->fr_th = -0.2f + 0.6f * v->emb;
        break;
    default: { /* FLUTE, RECORDER, BANSURI: an octave up (flutes are high), on a
                * bore two periods long whose second mode the jet locks to */
        f *= 2.f;
        loop = jet_loop * sr / (f * v->reg); /* REGISTER: a shorter bore, as by cross-fingering */
        /* EMBOUCH shortens the jet: the note bends up, under a semitone */
        float ratio = jet_ratio * (1.f - 0.15f * v->emb);
        v->jetD = fminf(fmaxf(loop * ratio, 2.f), 2040.f);
        v->jet_refl = ex == EX_BANSURI ? 0.55f : ex == EX_RECORDER ? 0.45f : 0.5f;
        v->end_refl = ex == EX_BANSURI ? 0.45f : 0.5f;
        break;
    }
    }
    /* the note that should sound, for the ear (the free reed keeps its own) */
    float sound = ex == EX_LIP ? f * v->reg : 0.f; /* only the lips need lipping into tune */
    if (ex == EX_LIP)
        loop /= v->reg;
    v->target_period = sound > 0.f ? sr / sound : 0.f;
    st->f_sound = f * v->reg;
    /* the loss filter's and the wall allpasses' delay at the note itself,
     * so high notes stay in tune */
    float fs = st->f_sound;
    float w = 6.2831853f * fminf(fs, 0.45f * sr) / sr, c1 = 1.f - v->lpk;
    float lp_delay = atan2f(c1 * sinf(w), 1.f - c1 * cosf(w)) / w, ap_delay = 0.f;
    if (ex >= EX_FLUTE && ex != EX_FREE)
        lp_delay *= jet_lpfac;
    if (v->disp > 0.f) {
        float a = v->disp, ph = atan2f(-sinf(w), a + cosf(w)) - atan2f(-a * sinf(w), 1.f + a * cosf(w));
        ap_delay = -2.f * ph / w;
    }
    v->tr_k = 1.f - expf(-6.2831853f * 1.4f * fmaxf(sound, 20.f) / sr);
    if (st->corr <= 0.f)
        st->corr = 1.f;
    st->D = fmaxf(3.f, fminf(loop * st->corr - lp_delay - ap_delay, DL_MAX - 4.f));
}

/* a sung voice's settings for this sub-block; vowel: how far the LFOs move it (0 .. 1) */
static void sung_voice_setup(WindVoice *v, String *st, const int *P, float hz, float sps16, float hand_rel, float vowel, int nn)
{
    breath_setup(v, st, P, sps16, hand_rel);
    v->vib = 0.f; /* (its vibrato is in the pitch) */
    v->att_k = 1.f - expf(-1.f / (0.03f * sr));
    /* the register; overblown, a jump to the falsetto, an octave up */
    st->f_sound = hz * (P[SP_HARM] + 1) * (st->over ? 2.f : 1.f);
    vowel += P[SP_POS] / 100.f;
    float noise[2];
    noise[0] = fnoise(), noise[1] = fnoise();
    sung_setup(&v->sv, &st->sing, st->voice_was - VOICE_SUNG(0), st->f_sound, fmaxf(0.f, fminf(1.f, vowel)), P[SP_BRIGHT] / 100.f,
               P[SP_DECAY] / 100.f, P[SP_STIFF] / 100.f, P[SP_BUZZ] / 100.f, sr, nn, noise);
}

static float sung_voice_tick(String *st, const WindVoice *v, float inj)
{
    float atk, flut, p = breath_tick(st, v, &atk, &flut);
    float y = sung_tick(&st->sing, &v->sv, 1.f - exp_neg(-1.6f * fmaxf(p, 0.f)), inj, fnoise());
    st->env = fmaxf(fabsf(y), st->env * 0.9997f);
    return y;
}

/* a voice's pitch from its recent sound: the normalized difference (YIN)
 * over periods within 40% of its note, refined between samples. For the
 * log, from the main thread; a few hundred thousand operations a voice */
float engine_voice_pitch(int v)
{
    if (v < 0 || v >= NS || str[v].f_sound <= 0.f)
        return 0.f;
    static float x[VCAP];
    int w = vcap_w;
    for (int i = 0; i < VCAP; i++)
        x[i] = vcap[v][(w + i) & (VCAP - 1)];
    float want = sr / str[v].f_sound;
    int lo = (int)(want * 0.7f), hi = (int)(want * 1.4f) + 1, n = VCAP / 2;
    if (lo < 2 || hi + n >= VCAP)
        return 0.f;
    float d[VCAP / 2 + 2], e0 = 0.f;
    for (int i = 0; i < n; i++)
        e0 += x[i] * x[i];
    if (e0 < 1e-9f)
        return 0.f;
    int best = -1;
    for (int lag = lo; lag <= hi && lag < VCAP / 2; lag++) {
        float acc = 0.f, e1 = 0.f;
        for (int i = 0; i < n; i++) {
            float dd = x[i] - x[i + lag];
            acc += dd * dd;
            e1 += x[i + lag] * x[i + lag];
        }
        d[lag] = acc / (e0 + e1);
        if (best < 0 || d[lag] < d[best])
            best = lag;
    }
    if (best <= lo || best >= hi || d[best] > 0.5f)
        return 0.f; /* no clear period near the note */
    float y0 = d[best - 1], y1 = d[best], y2 = d[best + 1], den = y0 - 2.f * y1 + y2;
    float off = den != 0.f ? 0.5f * (y0 - y2) / den : 0.f;
    return sr / (best + (off > -1.f && off < 1.f ? off : 0.f));
}

#define SUB 64

/* The sound is made in two stages. The voices (strings, winds, struck
 * bodies, the bridge between them, AURA and the undertones) are tied to each
 * other sample by sample, so they are made together. Everything after them
 * (the sympathetic strings, body, binaural, TONE, delay, reverb, leveller
 * and master) only hears them and never feeds back. engine_voices makes a
 * block of the voices and hands it on; engine_effects finishes it. They may
 * run one after the other (engine_render) or on two cores, a block apart
 * (see ahead.c): the sound is the same, sample for sample. */
typedef struct {
    float L, R;   /* the voices, panned */
    float br;     /* the bridge, as the sympathetic strings hear it */
    float lane[NS]; /* each string alone, dry (its own output on a multichannel interface) */
    float play;   /* the START fade */
    double phase; /* the beat's phase, for the clock out */
    int playing;
} VoiceOut;
typedef struct {
    float cut, dly, verb, body; /* the LFOs on TONE, delay, reverb and the body's BLEND */
    float sy_target[NSYMP]; /* where each sympathetic string is tuned */
} SubMod;
struct EngineBlock {
    int frames, cap;
    int agc_hold; /* LATCH: the leveller may turn down but not lift */
    int nsy;      /* sympathetic strings sounding */
    VoiceOut *v;
    SubMod *m;
};

EngineBlock *engine_block_new(int frames)
{
    EngineBlock *b = calloc(1, sizeof *b);
    if (!b)
        return NULL;
    b->cap = frames;
    b->v = calloc((size_t)frames, sizeof *b->v);
    b->m = calloc((size_t)(frames + SUB - 1) / SUB, sizeof *b->m);
    if (!b->v || !b->m) {
        engine_block_free(b);
        return NULL;
    }
    return b;
}

void engine_block_free(EngineBlock *b)
{
    if (!b)
        return;
    free(b->v);
    free(b->m);
    free(b);
}

/* a voice's settings for a block, worked out once from its controls (dD, dl and the undertones' once a SUB) */
typedef struct {
    float midi;                                /* its note, before the glide */
    float lp_k, rho, harm_n, stiff_a, pos_f;   /* the string's loop */
    float bow_k, bow_amp, bow_col, pk_col, pk_gain;
    float buzz_th, buzz_k, fold_g;
    float gate_d, hand_t;                      /* how far its bow gates it; where its hand gate is heading */
    float sb_k, sb_a1[2], sb_amp[2];           /* its undertones */
    float dD, dl;                              /* its delay and level, a step a sample */
    float peak, meter;                         /* its loudest this block, as mixed and as played */
    int latch;                                 /* it drones by its latch (LATCH, or a key's own) */
    int blown, struck;                         /* wv or perc_k makes it, not a string */
    WindVoice wv;
} VoiceK;
static PercVoice perc_k[NV]; /* kept: the modes are worked out again only on a change */
static int played[NV][NSP];  /* the voices' controls as played: the song, and the right stick (or MIDI) on top */

/* what every voice shares for a block */
typedef struct {
    int frames, mono, clk_out, latch_mode, nsy;
    int agc_hold; /* LATCH: see latch_fading */
    const Scale *sc;
    float drift_amt, sps16, glide_samps;
    float play_t, g_ramp, att_k, rel_k, hand_k, hand_rel;
    float couple;              /* COUPLE: how much of the bridge each string hears */
    int air_on, air_d[NS][NS]; /* AIR: how long each voice's sound takes to reach each other, */
    float air_g[NS][NS];       /* and how faint it has grown */
    const int *sdiv;           /* the undertones: which divisions, how long they ring, how loud */
    float sub_r, sb_a2, sub_g;
    float m_lvl, m_pitch, m_bow, m_vow; /* the LFOs on the voices, once a SUB */
    VoiceK v[NV];
} Voices;

/* the key voices draw their own random numbers: once before them and once after */
static void rng_swap(void)
{
    uint32_t r = rng;
    rng = rng_k, rng_k = r;
}

/* LATCH: while a string fades over its RELEASE, or when every string
 * has been let go, the leveller must not lift the sound back up, or a
 * long release would never die away */
static int latch_fading(void)
{
    int any_on = 0, fading = 0;
    for (int s = 0; s < NV; s++) {
        if (str[s].latched)
            any_on = 1;
        else if (str[s].bow_env > 0.002f)
            fading = 1;
    }
    return !any_on || fading;
}

/* AIR: where each voice stands (PAN across 3 m, the voices a little
 * apart in depth), how long the others' sound takes to reach it and how
 * faint it has grown */
static void air_setup(Voices *vs)
{
    engine_air = song.fx[FX_AIR] / 100.f;
    engine_listen = 0;
    int hearing = 0; /* anyone who hears */
    for (int a = 0; a < NS; a++) {
        engine_listen |= (song.sp[a][SP_LISTEN] == AIR_LISTENS) << a;
        hearing |= song.sp[a][SP_LISTEN] == AIR_LISTENS || song.sp[a][SP_LISTEN] == AIR_BOTH;
    }
    vs->air_on = engine_air > 0.f && hearing;
    if (!vs->air_on)
        return;
    for (int a = 0; a < NS; a++)
        for (int b_ = 0; b_ < NS; b_++) {
            float dx = vs->clk_out ? 0.f : (song.sp[a][SP_PAN] - song.sp[b_][SP_PAN]) / 50.f * 1.5f, dz = 0.4f + 0.25f * abs(a - b_);
            float d = sqrtf(dx * dx + dz * dz);
            vs->air_d[a][b_] = (int)(d / 343.f * sr) + 1;
            if (vs->air_d[a][b_] > AIRN - 1)
                vs->air_d[a][b_] = AIRN - 1;
            vs->air_g[a][b_] = engine_air_hears(a, b_) ? engine_air * 0.4f / d : 0.f;
        }
}

/* what every voice shares, from the song's controls */
static void voices_shared(Voices *vs, int frames)
{
    vs->frames = frames;
    vs->drift_amt = song.gp[GP_DRIFT] / 100.f;
    vs->play_t = live.playing ? 1.f : 0.f;
    vs->g_ramp = 1.f / (0.02f * sr);
    /* ATTACK and RELEASE: the drone fades in and out with START */
    vs->att_k = 1.f - expf(-3.f / (fade_secs(song.gp[GP_ATTACK]) * sr));
    vs->rel_k = 1.f - expf(-3.f / (fade_secs(song.gp[GP_RELEASE]) * sr));
    vs->mono = song.gp[GP_MODE] == MODE_MONO;
    vs->sps16 = sr * 15.f / bpm_f; /* samples per 16th */
    vs->clk_out = song.gp[GP_OUTPUT] == OUT_MONO_CLOCK;
    /* GLIDE OFF still slides over ~10 ms, so a jump never clicks */
    vs->glide_samps = fmaxf(vs->sps16 * glide_div16[song.gp[GP_GLIDE]], 0.01f * sr);
    vs->latch_mode = song.gp[GP_PLAYMODE] == PLAY_LATCH;
    vs->agc_hold = vs->latch_mode && latch_fading(); /* (before the voices are set up: that stops a listener's bow) */
    /* COUPLE: how much of the bridge each string hears */
    vs->couple = song.fx[FX_SYMP] / 100.f;
    vs->couple = vs->couple * vs->couple * 0.012f;
    /* the hand bow is drawn slowly across the string: it swells over about
     * two seconds and lets go in about half a second */
    vs->hand_k = 1.f - expf(-1.f / (0.6f * sr));
    vs->hand_rel = 1.f - expf(-1.f / (0.15f * sr));
    vs->sc = cur_scale();
    vs->nsy = song.fx[FX_SCOUNT];
    static const int sub_divs[NSUBDIV][2] = {{2, 0}, {3, 0}, {4, 0}, {2, 3}};
    vs->sdiv = sub_divs[song.gp[GP_SUBDIV]];
    vs->sub_g = song.gp[GP_SUB] / 100.f * 3.f;
    vs->sub_r = expf(-1.f / ((0.06f + 1.5f * song.gp[GP_SUBRES] / 100.f) * sr));
    vs->sb_a2 = vs->sub_r * vs->sub_r;
}

/* voice s: how its hand touches and gates it */
static void voice_touch(Voices *vs, VoiceK *vk, int s)
{
    int q = VSRC(s); /* a key voice: the string it sounds like */
    const int *P = played[s];
    vk->harm_n = P[SP_HARM] ? (float)(P[SP_HARM] + 1) : 0.f;
    vk->hand_t = s < NS && (str[s].hand || str[s].latched || str[s].hand_hold) ? 1.f : 0.f;
    if (str[s].over) /* touched by hand: the next harmonic up */
        vk->harm_n = vk->harm_n > 0.f ? fminf(vk->harm_n + 1.f, 6.f) : 2.f;
    vk->gate_d = vs->latch_mode ? 1.f : song.sp[q][SP_GATE] / 100.f; /* LATCH: the sound follows the latch */
    if (s >= NS) /* a key voice: the key decides (a latch follows its bow; else its pluck rings on) */
        vk->gate_d = str[s].klatch ? 1.f : 0.f;
    if (s < NS && song.fx[FX_AIR] > 0 && song.sp[s][SP_LISTEN] == AIR_LISTENS)
        vk->gate_d = 0.f; /* a listener is never played: nothing of its own to gate it */
}

/* voice s: its string, its bow and its colours from its controls */
static void voice_setup(Voices *vs, VoiceK *vk, int s)
{
    const int *P = played[s];
    String *st = &str[s];
    st->drift_t -= vs->frames;
    if (st->drift_t <= 0.f) {
        st->drift_t = (1.f + 2.f * frand()) * sr;
        st->drift_target = fnoise();
    }
    st->drift += (st->drift_target - st->drift) * 0.002f * vs->frames / 64.f;
    float cents = P[SP_FINE] + st->drift * 25.f * vs->drift_amt;
    int note = vs->mono ? played[0][SP_NOTE] : P[SP_NOTE];
    if (s >= NS) /* a key voice: the key, with the voice's drift */
        vk->midi = key_note[s] + st->drift * 0.25f * vs->drift_amt;
    else
        vk->midi = song.gp[GP_ROOT] + (deg_cents(vs->sc, note) + cents) / 100.f;
    vk->lp_k = 0.08f + 0.9f * powf(P[SP_BRIGHT] / 100.f, 1.5f);
    float d = P[SP_DECAY] / 100.f;
    vk->rho = 0.85f + 0.14995f * powf(d, 0.35f);
    vk->bow_amp = P[SP_BOW] / 100.f * 0.02f;
    vk->bow_col = 0.05f + 0.5f * P[SP_BRIGHT] / 100.f;
    vk->pk_col = 0.12f + 0.6f * P[SP_BRIGHT] / 100.f;
    vk->pk_gain = 1.4f / sqrtf(vk->pk_col / (2.f - vk->pk_col)); /* make up the noise lowpass's loss */
    /* BUZZ: a jawari-like bridge; past a threshold the string's swing
     * is squashed, so a strong note buzzes and the buzz blooms and
     * fades as it decays */
    float bz = P[SP_BUZZ] / 100.f;
    vk->buzz_th = 0.4f * (1.f - bz) * (1.f - bz) + 0.01f;
    vk->buzz_k = bz > 0.f ? 40.f * bz : 0.f;
    /* bow ring: the bow swells in and out over about half a step */
    vk->latch = s < NS ? vs->latch_mode : st->klatch; /* a key voice latches on its own */
    if (vk->latch) /* LATCH: the hand's latch holds the bow (see latch_k) */
        st->bow_open = st->latched != LATCH_OFF;
    else if (s >= NS) /* a key voice has no rings: only the key bows it */
        st->bow_open = 0;
    else if (!live.playing && play_g < 1e-4f) /* the drone stopped: its rings rest */
        st->bow_open = 0;
    else if (!P[SP_BON])
        st->bow_open = 1;
    if (LISTENING(st)) /* never played: it only hears */
        st->bow_open = 0, st->hand = 0, st->bow_env = st->hand_env = 0.f, st->burst = 0, st->art_t = -1.f, st->hm_on = 0;
    vk->bow_k = vk->latch ? latch_k(st, P, 0)
                          : 1.f - expf(-1.f / fmaxf(0.2f * vs->sps16 * rate16(P[SP_RATE]), 0.03f * sr));
    /* tone shapers: FOLD drives the output into a wavefolder, STIFF
     * sets the allpass dispersion in the loop (inharmonic, bell-like),
     * POS is the pick-position comb (0 = off, else 1 .. 50% along) */
    vk->fold_g = P[SP_FOLD] / 100.f;
    vk->stiff_a = P[SP_STIFF] / 100.f * 0.7f;
    vk->pos_f = P[SP_POS] ? 0.005f + 0.495f * P[SP_POS] / 100.f : 0.f;
}

static void voices_setup(Voices *vs, int frames)
{
    voices_shared(vs, frames);
    air_setup(vs);
    played_params(played);
    for (int s = 0; s < NV; s++) {
        vs->v[s].peak = vs->v[s].meter = 0.f;
        voice_touch(vs, &vs->v[s], s);
    }
    /* sympathetic strings: where they are tuned (they sound in engine_effects) */
    if (vs->nsy)
        symp_tune(vs->sc, vs->nsy);
    for (int s = 0; s < NV; s++) {
        if (s == NS)
            rng_swap();
        if (s < NS || key_live[s])
            voice_setup(vs, &vs->v[s], s);
    }
    rng_swap();
}

/* the LFOs, once a SUB: on the voices (vs), on the effects (sm) and on the rings' next steps */
static void voices_mod(Voices *vs, SubMod *sm)
{
    double pos16 = engine_position();
    float m_cut = 0.f, m_dly = 1.f, m_verb = 1.f, m_body = 0.f;
    vs->m_lvl = 1.f, vs->m_pitch = 0.f, vs->m_bow = 1.f, vs->m_vow = 0.f;
    mod_swing = mod_loose = mod_pulses = mod_rot = 0.f;
    for (int l = 0; l < NLFO; l++) {
        float v = lfo_value(l, pos16), depth = song.lfo[l][LP_DEPTH] / 100.f;
        live.lfo_val[l] = v;
        switch (song.lfo[l][LP_TARGET]) {
        case LT_CUTOFF: m_cut += depth * 3.f * (v - 0.5f) * 2.f; break; /* octaves */
        case LT_LEVEL: vs->m_lvl *= 1.f - depth * (1.f - v); break;
        case LT_PITCH: vs->m_pitch += depth * (v - 0.5f) * 2.f; break; /* semitones */
        case LT_BOW: vs->m_bow *= 1.f - depth * (1.f - v); break;
        case LT_DELAY: m_dly *= 1.f - depth * (1.f - v); break;
        case LT_VERB: m_verb *= 1.f - depth * (1.f - v); break;
        case LT_SWING: mod_swing += depth * (v - 0.5f); break; /* (on the rings' next steps) */
        case LT_LOOSE: mod_loose += depth * (v - 0.5f); break;
        case LT_PULSES: mod_pulses += depth * (v - 0.5f); break;
        case LT_ROTATE: mod_rot += depth * (v - 0.5f); break;
        case LT_BODY: m_body += depth * (v - 0.5f); break;
        case LT_VOWEL: vs->m_vow += depth * (v - 0.5f); break;
        }
    }
    sm->cut = m_cut + ex_tone, sm->dly = m_dly, sm->verb = m_verb * (1.f + ex_space), sm->body = m_body;
    for (int k = 0; k < vs->nsy; k++)
        sm->sy_target[k] = song.gp[GP_ROOT] + (deg_cents(vs->sc, symp_deg[k]) + symp_fine[k]) / 100.f;
}

/* voice s for the next nn samples: its pitch, glided and moved, and what makes its sound tuned to it */
static void voice_tune(Voices *vs, VoiceK *vk, int s, int nn)
{
    int q = VSRC(s);
    String *st = &str[s];
    const int *P = played[s];
    /* portamento: a lag toward the target pitch that settles in
     * about the GLIDE time (4 time constants) */
    if (!st->midi_set) {
        st->midi_cur = vk->midi;
        st->midi_set = 1;
    }
    else
        st->midi_cur += (vk->midi - st->midi_cur) * (1.f - expf(-4.f * nn / vs->glide_samps));
    float vib = 0.f;
    if (ex_vib[s] > 0.f) { /* MIDI vibrato: 5.5 Hz */
        st->vib_ph += 5.5f * nn / sr;
        st->vib_ph -= (float)(int)st->vib_ph;
        vib = ex_vib[s] * sin01(st->vib_ph);
    }
    float hz = midi_hz(st->midi_cur + vs->m_pitch + ex_bend[s] + vib);
    hz = fmaxf(20.f, fminf(hz, sr / 8.f));
    /* a new kind of voice: the old one fades out first (20 ms), then
     * what it left in the loop is cleared and the new one fades in,
     * so a change never cuts the sound off with a click */
    st->switching = song.sp[q][SP_VOICE] != st->voice_was;
    if (st->switching && st->gain < 1e-3f) {
        st->switching = 0;
        st->voice_was = song.sp[q][SP_VOICE];
        memset(st->buf, 0, sizeof st->buf);
        memset(st->jet, 0, sizeof st->jet);
        st->lp = st->env = st->dcx = st->dcy = st->odx = st->ody = st->lx1 = st->lx2 = st->lz1 = st->lz2 = 0.f;
        st->tg = st->pr = st->chiff = st->corr = st->last_y = st->gain = 0.f;
        st->ap[0][0] = st->ap[0][1] = st->ap[1][0] = st->ap[1][1] = 0.f;
        st->burst = 0;
        st->art_t = -1.f;
        memset(st->zr, 0, sizeof st->zr);
        memset(st->zi, 0, sizeof st->zi);
        st->hm_on = 0;
        memset(&st->sing, 0, sizeof st->sing);
    }
    vk->wv.sung = vkind(st->voice_was) == 3;
    vk->blown = vkind(st->voice_was) == 1 || vk->wv.sung; /* the voice sounding now, until a change has faded */
    vk->struck = vkind(st->voice_was) == 2;
    if (vk->struck) {
        float h = vk->latch ? fmaxf(st->hand_env, st->bow_env) : st->hand_env;
        float bow = P[SP_BOW] / 100.f * fmaxf(st->bow_env, h) * vs->m_bow + 0.4f * h; /* the hand presses harder */
        st->bow_env += ((float)st->bow_open - st->bow_env) * fminf(1.f, vk->bow_k * nn);
        st->hand_env += (HAND_T(st) - st->hand_env) * fminf(1.f, (st->hand ? vs->hand_k : vs->hand_rel) * nn);
        perc_setup(&perc_k[s], st, P, hz, bow);
        st->f_sound = hz;
    }
    else if (vk->blown) {
        if (vk->wv.sung)
            sung_voice_setup(&vk->wv, st, P, hz, vs->sps16, vs->hand_rel, vs->m_vow, nn);
        else
            wind_setup(&vk->wv, st, P, hz, vs->sps16, vs->hand_rel);
        if (st->over_kick > 0)
            st->over_kick -= nn;
        vk->wv.base *= vs->m_bow;
        if (st->D_cur <= 0.f)
            st->D_cur = st->D;
    }
    else {
        st->f_sound = hz;
        float lp_delay = (1.f - vk->lp_k) / vk->lp_k;
        if (lp_delay > 6.f)
            lp_delay = 6.f;
        float ap_delay = vk->stiff_a > 0.f ? 2.f * (1.f - vk->stiff_a) / (1.f + vk->stiff_a) : 0.f;
        st->D = fmaxf(3.f, fminf(sr / hz - lp_delay - ap_delay, DL_MAX - 4.f));
        if (st->D_cur <= 0.f)
            st->D_cur = st->D;
    }
    float l = P[SP_LEVEL] / 100.f;
    st->lvl = l * l * vs->m_lvl;
}

/* voice s's undertones, tuned to it */
static void undertone_setup(const Voices *vs, VoiceK *vk, int s)
{
    float fv = fmaxf(str[s].f_sound, 20.f);
    vk->sb_k = 1.f - expf(-6.2831853f * 1.3f * fv / sr);
    for (int j = 0; j < 2; j++) {
        if (!vs->sdiv[j]) {
            vk->sb_a1[j] = vk->sb_amp[j] = 0.f;
            continue;
        }
        float w = 6.2831853f * fv / vs->sdiv[j] / sr;
        vk->sb_a1[j] = 2.f * vs->sub_r * cosf(w);
        /* a pulse per sub period keeps the ring at the voice's level */
        vk->sb_amp[j] = sinf(w) * (1.f - powf(vs->sub_r, sr * vs->sdiv[j] / fv));
    }
}

static void voices_tune(Voices *vs, int nn)
{
    for (int s = 0; s < NV; s++) {
        if (s == NS)
            rng_swap();
        if (s < NS || key_live[s])
            voice_tune(vs, &vs->v[s], s, nn);
    }
    rng_swap();
    for (int s = 0; s < NV; s++) {
        VoiceK *vk = &vs->v[s];
        if (vs->sub_g > 0.f)
            undertone_setup(vs, vk, s);
        vk->dD = (str[s].D - str[s].D_cur) / nn;
        vk->dl = (str[s].lvl - str[s].lvl_cur) / nn;
    }
}

/* the beat, a sample on: the rings' steps and the keys held on it */
static inline void beat_tick(void)
{
    beat_phase += bpm_f / 60.f / sr * sync_rate;
    if (beat_phase >= 1.0) {
        beat_phase -= 1.0;
        beat++;
        live.beat = beat;
    }
    int64_t k24 = (int64_t)beat * 24 + (int)(beat_phase * 24.0);
    if (k24 != last24) {
        last24 = k24;
        on_step(k24);
    }
    held_tick();
}

/* FOLD: triangle fold back into -1..1, anti-aliased: the average of the
 * fold over each sample step (from its antiderivative) instead of a point
 * sample */
static inline float fold_tick(String *st, float amt, float x)
{
    float g = 1.f + amt * 5.f, xf = x * g, dx = xf - st->fold_x1, f;
    if (fabsf(dx) > 1e-4f)
        f = (fold_F(xf) - fold_F(st->fold_x1)) / dx;
    else
        f = fold_f(0.5f * (xf + st->fold_x1));
    st->fold_x1 = xf;
    return f * (0.8f / sqrtf(g));
}

/* a string, one sample: pg the gate it sounds through, air what it hears of the others. Returns its swing at the
 * bridge, *po its sound */
static inline float string_tick(const Voices *vs, const VoiceK *vk, String *st, float pg, float air, float *po)
{
    /* fractional read D samples back: four-point Hermite, which
     * keeps the highs that linear interpolation would dull on
     * every pass, and still glides under pitch modulation */
    float rp = ring_back(st->w - st->D_cur, DL_MAX);
    int ri = (int)rp;
    float fr = rp - ri;
    int r0 = ri ? ri - 1 : DL_MAX - 1, r2 = ri + 1 < DL_MAX ? ri + 1 : 0, r3 = r2 + 1 < DL_MAX ? r2 + 1 : 0;
    float y0 = st->buf[r0], y1 = st->buf[ri], y2 = st->buf[r2], y3 = st->buf[r3];
    float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    float y = ((c3 * fr + c2) * fr + c1) * fr + y1;
    if (vk->harm_n > 0.f) {
        /* HARM: a light touch at 1/n of the string. Taps spaced
         * D/n apart agree only on multiples of the n-th harmonic,
         * so in the loop the others fade and a flageolet blooms */
        float acc = y;
        int nn_ = (int)vk->harm_n;
        for (int j = 1; j < nn_; j++) {
            float rq = rp + st->D_cur * j / vk->harm_n;
            if (rq >= DL_MAX)
                rq -= DL_MAX;
            int qi = (int)rq, qj = qi + 1 < DL_MAX ? qi + 1 : 0;
            acc += st->buf[qi] + (st->buf[qj] - st->buf[qi]) * (rq - qi);
        }
        y = 0.6f * y + 0.4f * acc / vk->harm_n;
    }
    *po = y;
    if (vk->pos_f > 0.f) {
        /* comb with a tap further back: the pick-position filter */
        float rq = ring_back(rp - st->D_cur * vk->pos_f, DL_MAX);
        int qi = (int)rq, qj = qi + 1 < DL_MAX ? qi + 1 : 0;
        *po = y - (st->buf[qi] + (st->buf[qj] - st->buf[qi]) * (rq - qi));
    }
    float x = y;
    if (vk->stiff_a > 0.f)
        for (int k = 0; k < 2; k++) {
            float *st2 = st->ap[k];
            float yk = vk->stiff_a * x + st2[0] - vk->stiff_a * st2[1];
            st2[0] = x;
            st2[1] = yk;
            x = yk;
        }
    if (vk->buzz_k > 0.f && x > vk->buzz_th) {
        float e = x - vk->buzz_th;
        x = vk->buzz_th + e / (1.f + vk->buzz_k * e);
    }
    st->lp += (x - st->lp) * vk->lp_k;
    float fbk = st->lp * vk->rho;

    st->env = fmaxf(fabsf(y), st->env * 0.9997f);
    float headroom = fmaxf(0.f, 1.f - st->env * 1.6f);
    /* the ring opens and closes the bow; the hand draws its own bow,
     * slowly, pressing harder (even at BOW 0), over whatever the ring
     * is doing, and keeps the string singing while it is held */
    st->bow_env += ((float)st->bow_open - st->bow_env) * vk->bow_k;
    st->hand_env += (HAND_T(st) - st->hand_env) * (st->hand ? vs->hand_k : vs->hand_rel);
    float h = vk->latch ? fmaxf(st->hand_env, st->bow_env) : st->hand_env; /* a latch bows like the hand */
    float open = fmaxf(st->bow_env, h);
    float hr = fmaxf(0.f, 1.f - st->env * 1.4f);
    /* a bow being drawn starts darker and brightens as it bites */
    st->bow_lp += (fnoise() - st->bow_lp) * vk->bow_col * (0.35f + 0.65f * open);
    float lift = st->acc_env > 0.f ? 1.f - 0.85f * st->acc * st->acc_env : 1.f; /* ACCENT: the bow lifts */
    float ex = st->bow_lp * pg * lift * (vk->bow_amp * vs->m_bow * open * (headroom + (hr - headroom) * h) + 0.09f * h * hr);
    /* the other strings, heard through the bridge */
    ex += vs->couple * (bridge - st->last_y) + air;
    if (st->bounce_n > 0) { /* the dropped hammer lands again */
        float amp = st->bounce_amp;
        if (hammer_lands(st)) {
            st->burst = st->burst_len = (int)(0.00025f * sr) + 2;
            st->burst_amp = amp;
            st->hammer = 1;
        }
    }
    if (st->burst > 0) {
        /* coloured by BRIGHT, windowed, and with less push into
         * a string that is already loud, so the loop never
         * clips on a pluck */
        float ph = 1.f - (float)st->burst / st->burst_len;
        float soft = pg * vk->pk_gain * (1.f - 0.6f * (1.f - st->acc) * fminf(1.f, st->env));
        st->burst--;
        if (st->hammer) /* a hammer: a short round push, bright, with a little felt noise */
            ex += (2.4f * sin01(ph) + 0.9f * fnoise()) * st->burst_amp * soft; /* one cycle: no DC left in the loop */
        else {
            float win = 0.5f - 0.5f * cosf(6.2831853f * ph);
            st->burst_lp += (fnoise() - st->burst_lp) * vk->pk_col;
            ex += st->burst_lp * st->burst_amp * win * soft;
        }
    }
    st->buf[st->w] = softclip(fbk + ex);
    st->w = st->w + 1 < DL_MAX ? st->w + 1 : 0;
    return y;
}

/* voice s's undertones, one sample, y its own swing */
static inline float undertone_tick(const Voices *vs, const VoiceK *vk, String *st, float y)
{
    /* undertones: every n-th upward crossing of the voice (lowpassed
     * to its fundamental) strikes a resonance n times lower */
    st->sb_a += (y - st->sb_a) * vk->sb_k;
    st->sb_b += (st->sb_a - st->sb_b) * vk->sb_k;
    int cross = st->sb_prev < 0.f && st->sb_b >= 0.f;
    st->sb_prev = st->sb_b;
    if (cross)
        st->sb_n = (st->sb_n + 1) % 12;
    float sub = 0.f;
    for (int j = 0; j < 2; j++) {
        if (!vs->sdiv[j])
            continue;
        float *r = st->sb_r[j];
        float in = cross && st->sb_n % vs->sdiv[j] == 0 ? vk->sb_amp[j] * fminf(st->env, 0.6f) * 1.6f : 0.f;
        float z = in + vk->sb_a1[j] * r[0] - vs->sb_a2 * r[1];
        r[1] = r[0];
        r[0] = z;
        sub += z;
    }
    /* a touch of saturation gives the undertone overtones a small
     * speaker can play; the ear hears the low note from them */
    return (sub + 0.35f * softclip(sub * 4.f)) * vs->sub_g;
}

/* the voices voice s hears through the air, as their sound reaches it */
static inline float air_tick(const Voices *vs, int s)
{
    float air = 0.f;
    for (int j = 0; j < NS; j++)
        air += vs->air_g[s][j] * air_hist[j][(air_w - vs->air_d[s][j]) & (AIRN - 1)];
    return air / (1.f + fabsf(air) * 4.f); /* the air carries only so much */
}

/* voice s, one sample, into the mix: the voices panned, the bridge, its own lane, and how far the gates are open */
static inline void voice_tick(const Voices *vs, VoiceK *vk, int s, VoiceOut *vo)
{
    String *st = &str[s];
    int key = s >= NS, von = key || song.on[s]; /* a key voice is out of the air, never muted */
    float on_t = von && !st->switching ? 1.f : 0.f;
    st->gain += (on_t - st->gain) * vs->g_ramp;
    st->D_cur += vk->dD;
    st->lvl_cur += vk->dl;
    if (vs->air_on && !key)
        air_hist[s][air_w] = 0.f; /* silent unless it sounds below */
    if (st->gain < 1e-4f && !von)
        return;
    /* the gate it sounds through: the drone's, or while the drone
     * is stopped, the hand's; a key voice is always played */
    if (!key && (st->hand_g > 0.f || vk->hand_t > 0.f))
        st->hand_g = vk->hand_t >= st->hand_g ? vk->hand_t : st->hand_g + (vk->hand_t - st->hand_g) * vs->rel_k;
    float pg = key ? 1.f : fmaxf(play_g, st->hand_g);
    vo->play = fmaxf(vo->play, pg);
    int listening = LISTENING(st);
    const float *hk = listening ? air_k : air_kb;
    float air = vs->air_on && !key ? air_tick(vs, s) : 0.f;

    float y, o;
    if (vk->struck) { /* a struck body barely hears the bridge */
        if (st->bounce_n > 0) { /* the dropped mallet lands again on the body */
            float amp = st->bounce_amp;
            if (hammer_lands(st))
                perc_strike(st, amp, HM_HARD);
        }
        perc_tick(st, &perc_k[s], 0.2f * vs->couple * (bridge - st->last_y) + hk[2] * air, &y, &o);
    }
    else if (vk->blown && vk->wv.sung) /* a throat rings with what comes in at the mouth */
        o = y = sung_voice_tick(st, &vk->wv, 0.1f * hk[3] * air);
    else if (vk->blown) /* air couples more gently than a bridge */
        wind_tick(st, &vk->wv, 0.3f * vs->couple * (bridge - st->last_y) + hk[1] * air, &y, &o);
    else
        y = string_tick(vs, vk, st, pg, hk[0] * air, &o);
    if (vk->fold_g > 0.f)
        o = fold_tick(st, vk->fold_g, o);
    st->last_y = y * st->gain;
    vo->br += listening ? 0.f : st->last_y; /* a listener passes nothing on */
    if (stats.detail && !key) /* the last moments of each voice as heard, for the log's pitch reading */
        vcap[s][vcap_w] = o;
    if (vs->sub_g > 0.f)
        o += undertone_tick(vs, vk, st, y);
    /* GATE: the voice's sound follows its bow (breath) ring */
    o *= st->lvl_cur * st->gain * pg * (1.f - vk->gate_d + vk->gate_d * fmaxf(st->bow_env, st->hand_env));
    if (st->acc_env > 0.f) { /* ACCENT: the hit pushed out of the drone, dying in about 70 ms */
        o *= 1.f + 1.2f * st->acc * st->acc_env;
        st->acc_env = st->acc_env > 1e-4f ? st->acc_env * acc_dec : 0.f;
    }
    float pan = vs->clk_out ? 0.f : song.sp[VSRC(s)][SP_PAN] / 50.f;
    vo->L += o * (1.f - pan);
    vo->R += o * (1.f + pan);
    vk->peak = fmaxf(vk->peak, fabsf(o));
    if (key)
        return;
    vo->lane[s] = o; /* as the mix has it at the centre (pan 0) */
    if (fabsf(o) > engine_vout_pk[s])
        engine_vout_pk[s] = fabsf(o);
    if (vs->air_on) /* its sound goes into the air (who hears it: see vs->air_g) */
        air_hist[s][air_w] = o * air_send[vk->struck ? 2 : !vk->blown ? 0 : vk->wv.sung ? 3 : 1];
    float a = fabsf(y);
    if (a > vk->meter)
        vk->meter = a;
    st->vis_ph += 0.6f / st->D_cur;
}

/* a block's end: hands let go and gone quiet, and what the screen and the log show */
static void voices_finish(const Voices *vs)
{
    /* a string played by hand with the drone stopped: its gate stays open
     * until it is let go and has been silent a tenth of a second (playing,
     * the drone's gate is open anyway) */
    for (int s = 0; s < NS; s++) {
        String *st = &str[s];
        if (!st->hand_hold)
            continue;
        int quiet = !st->hand && !st->latched && vs->v[s].peak < 1e-5f;
        st->hand_quiet = quiet ? st->hand_quiet + vs->frames : 0;
        if (live.playing || st->hand_quiet > (int)(0.1f * sr))
            st->hand_hold = st->hand_quiet = 0;
    }
    /* a key voice let go and silent for a tenth of a second stops */
    for (int v = NS; v < NV; v++) {
        String *st = &str[v];
        if (!key_live[v])
            continue;
        int quiet = !st->hand && !st->latched && vs->v[v].peak < 1e-5f && st->hand_env < 1e-3f && st->bow_env < 1e-3f;
        key_quiet[v] = quiet ? key_quiet[v] + vs->frames : 0;
        if (key_quiet[v] > (int)(0.1f * sr))
            key_live[v] = 0;
    }
    float fl = expf(-vs->frames / (0.3f * sr));
    for (int s = 0; s < NS; s++) {
        live.meter[s] = vs->v[s].meter;
        live.phase[s] = str[s].vis_ph;
        live.bow_env[s] = fmaxf(str[s].bow_env, str[s].hand_env);
        live.hand_env[s] = str[s].hand_env;
        for (int r = 0; r < NRING; r++)
            live.flash[s][r] = flash[s][r] *= fl;
        String *st = &str[s];
        stats.f_target[s] = st->f_sound;
        stats.meter[s] = live.meter[s];
        stats.breath[s] = engine_voice_wind(s) || engine_voice_sung(s) ? st->pr : fmaxf(st->bow_env, st->hand_env);
        stats.corr[s] = st->corr > 0.f ? st->corr : 1.f;
    }
}

void engine_voices(EngineBlock *b, int frames)
{
    flush_denormals();
    if (frames > b->cap)
        frames = b->cap;
    static Voices vs_; /* (one thread makes the voices) */
    Voices *vs = &vs_;
    voices_setup(vs, frames);
    b->frames = frames;
    b->agc_hold = vs->agc_hold;
    b->nsy = vs->nsy;
    for (int n0 = 0; n0 < frames; n0 += SUB) {
        int nn = frames - n0 < SUB ? frames - n0 : SUB;
        voices_mod(vs, &b->m[n0 / SUB]);
        voices_tune(vs, nn);
        for (int n = n0; n < n0 + nn; n++) {
            if (live.playing)
                beat_tick();
            play_g += (vs->play_t - play_g) * (vs->play_t > play_g ? vs->att_k : vs->rel_k);
            VoiceOut *vo = &b->v[n];
            *vo = (VoiceOut){.play = play_g};
            for (int s = 0; s < NV; s++) {
                if (s == NS)
                    rng_swap();
                if (s < NS || key_live[s])
                    voice_tick(vs, &vs->v[s], s, vo);
            }
            rng_swap();
            if (stats.detail)
                vcap_w = (vcap_w + 1) & (VCAP - 1);
            /* the bridge, without DC, for the next sample */
            bridge_hp = vo->br - bridge_x1 + 0.995f * bridge_hp;
            bridge_x1 = vo->br;
            bridge = bridge_hp;
            air_w = (air_w + 1) & (AIRN - 1);
            /* the dither once drew from this generator (two numbers a channel); it
             * has its own now, but the voices keep the same random sequence as
             * before, so a song plays the same progressions and patterns */
            xr(), xr();
            if (!vs->clk_out)
                xr(), xr();
            vo->br = bridge;
            vo->phase = beat_phase;
            vo->playing = live.playing;
        }
        for (int s = 0; s < NV; s++) {
            str[s].D_cur = str[s].D;
            str[s].lvl_cur = str[s].lvl;
        }
    }
    voices_finish(vs);
}

/* the drone's effects in the order chosen on the ROUTING page. TONE isn't one to place: it is the drone's own
 * filter, before the first of DELAY and REVERB, so a dark tone has dark echoes. One word carries the order from
 * the main thread (3 bits a place); the effects' thread takes it in the silence of a short dip */
#define DFX_TONE NDFX
#define FX_WORD(a, b, c, d, e) ((a) | (b) << 3 | (c) << 6 | (d) << 9 | (e) << 12)
#define FX_USUAL FX_WORD(DFX_SYMP, DFX_BODY, DFX_BINAURAL, DFX_DELAY, DFX_REVERB)
static int fx_want = FX_USUAL, fx_have = FX_USUAL, fx_going;
static float fx_dip = 1.f;
static unsigned char fx_now[NDFX + 1] = {DFX_SYMP, DFX_BODY, DFX_BINAURAL, DFX_TONE, DFX_DELAY, DFX_REVERB};
static void fx_take(int word)
{
    int n = 0, toned = 0;
    for (int k = 0; k < NDFX; k++) {
        int fx = word >> (3 * k) & 7;
        if (!toned && (fx == DFX_DELAY || fx == DFX_REVERB))
            fx_now[n++] = DFX_TONE, toned = 1;
        fx_now[n++] = (unsigned char)fx;
    }
    fx_have = word;
}
int engine_fx_order_ok(const unsigned char *o)
{
    int seen = 0;
    for (int k = 0; k < NDFX; k++)
        seen |= o[k] < NDFX ? 1 << o[k] : 0;
    return seen == (1 << NDFX) - 1;
}
void engine_set_fx_order(const unsigned char *o)
{
    __atomic_store_n(&fx_want, engine_fx_order_ok(o) ? FX_WORD(o[0], o[1], o[2], o[3], o[4]) : FX_USUAL, __ATOMIC_RELAXED);
}

/* mode i of body type bt: its pitch and its Q. WOOD and GOURD are fixed boxes, BRONZE rings inharmonically and TUNED on
 * the overtones, both tuned to the root; the rest are bodies of the bore materials */
static void body_mode(int bt, int i, float root_hz, float *f, float *q)
{
    static const float wood_f[NBODYMODE] = {105, 210, 330, 480, 1100}, wood_q[NBODYMODE] = {12, 10, 10, 8, 6};
    static const float gourd_f[NBODYMODE] = {140, 290, 520, 960, 2400}, gourd_q[NBODYMODE] = {8, 9, 10, 8, 5};
    static const float bronze_r[NBODYMODE] = {1.f, 2.76f, 5.40f, 8.93f, 13.34f};
    switch (bt) {
    case BODY_WOOD: *f = wood_f[i], *q = wood_q[i]; break;
    case BODY_GOURD: *f = gourd_f[i], *q = gourd_q[i]; break;
    case BODY_BRONZE: *f = root_hz * 2.f * bronze_r[i], *q = 70.f; break;
    case BODY_TUNED: *f = root_hz * (i + 1), *q = 40.f; break;
    default: {
        const Material *mt = &materials[MAT_METAL + bt - BODY_METAL];
        *f = mt->root_rel ? root_hz * mt->f[i] : mt->f[i], *q = mt->q[i];
    }
    }
}

/* BODY: the five modes as state-variable filters, blend of the way from TYPE to TYPE 2: each slides in pitch (evenly
 * by ear) and in how long it rings (the inputs' BODY uses them too) */
void body_modes(float blend, float *bm_a1, float *bm_a2, float *bm_a3, float *bm_g)
{
    static const float gain[NBODYMODE] = {1.f, 0.8f, 0.65f, 0.5f, 0.35f};
    float root_hz = midi_hz((float)song.gp[GP_ROOT]);
    while (root_hz < 90.f)
        root_hz *= 2.f;
    for (int i = 0; i < NBODYMODE; i++) {
        float f, q;
        body_mode(song.fx[FX_BTYPE], i, root_hz, &f, &q);
        if (blend > 0.f) {
            float f2, q2;
            body_mode(song.fx[FX_BTYPE2], i, root_hz, &f2, &q2);
            f *= powf(f2 / f, blend), q *= powf(q2 / q, blend);
        }
        f = fminf(f, 0.45f * sr);
        float g = tanf(3.14159265f * f / sr), k = 1.f / q;
        bm_a1[i] = 1.f / (1.f + g * (g + k));
        bm_a2[i] = g * bm_a1[i];
        bm_a3[i] = g * bm_a2[i];
        bm_g[i] = gain[i] * k * 2.2f; /* band output scaled to unity peak, then a lift */
    }
}

/* what one engine_effects_lanes works with: the settings as they are for these frames, then what moves every SUB of them */
typedef struct {
    float in_g;                /* INPUT, to the effects only; 0 none */
    float verb_send, fdn_g[FDN], fdn_damp, mod_inc;
    float master_t, g_ramp;
    int la_n, agc_hold;        /* the leveller's look-ahead, and the loudness held */
    float lev_rel, lev_att, lev_slow, agc_k, agc_up, agc_down;
    int clk_out, clk_left, clk_ppqn;
    double clk_spp, clk_w;     /* samples per clock pulse, and how many of them it is up */
    float dly_target, dly_fb, dly_mix_p;
    float body_amt, bm_a1[NBODYMODE], bm_a2[NBODYMODE], bm_a3[NBODYMODE], bm_g[NBODYMODE];
    float bin_hz, bin_mix, bin_dc, bin_ds, bin_lk;
    int ombak;
    int nsy;
    float glide_samps, sy_rho, sy_gain, sy_drive, sy_pl[NSYMP], sy_pr[NSYMP];
    float fa1, fa2, fa3, dly_mix, vsend, fdn_mv, sy_dD[NSYMP]; /* every SUB frames */
} Fx;
/* a frame on its way through: the sound, the strings' bridge, how far the drone plays, and the input */
typedef struct { float L, R, bridge_n, play_n, xin; } FxFrame;

/* the fader and the leveller */
static void fx_levels(Fx *fx, const EngineBlock *b)
{
    /* MASTER is a plain fader up to 80; above that it drives up to +14 dB
     * into the soft clipper, trading clean peaks for loudness */
    float m = song.gp[GP_MASTER] / 100.f;
    fx->master_t = m <= 0.8f ? m * m * 1.3f : 0.832f * exp2f((m - 0.8f) * 12.f);
    fx->g_ramp = 1.f / (0.02f * sr);
    /* the gain comes down within the look-ahead (about 3 time constants)
     * and climbs back slowly */
    fx->la_n = engine_lookahead();
    fx->lev_rel = expf(-1.f / (0.15f * sr)), fx->lev_att = 1.f - expf(-3.f / fx->la_n);
    fx->lev_slow = 1.f - expf(-1.f / (0.08f * sr));
    fx->agc_k = 1.f - expf(-1.f / (1.0f * sr));
    fx->agc_up = 1.f - expf(-1.f / (3.f * sr));
    fx->agc_down = 1.f - expf(-1.f / (0.4f * sr));
    fx->agc_hold = b->agc_hold;
}

/* MONO + CLOCK: the sound from the centre on one side, clock pulses on
 * the other. The pulses go out la_n samples late, with the sound the
 * look-ahead leveller holds back, so each lands on its beat. */
static void fx_clock(Fx *fx)
{
    fx->clk_out = song.gp[GP_OUTPUT] == OUT_MONO_CLOCK;
    fx->clk_left = song.gp[GP_CLKSIDE];
    fx->clk_ppqn = ppqn_values[song.gp[GP_PPQN]];
    fx->clk_spp = sr * 60.0 / (bpm_f * fx->clk_ppqn); /* samples per clock pulse */
    fx->clk_w = fmin(song.gp[GP_PULSE] * 0.001 * sr, fx->clk_spp * 0.5);
}

/* binaural: the beat in hertz; LOCK puts it on the nearest power-of-two
 * multiple of the beat rate, so it pulses with the rhythm */
static void fx_binaural_set(Fx *fx, const EngineBlock *b)
{
    int frames = b->frames;
    fx->bin_hz = beat_hz[song.fx[FX_BINBEAT]];
    fx->bin_mix = song.fx[FX_BINDEPTH] / 100.f;
    /* journeys: the beat glides down over minutes (alpha to theta, or theta
     * to delta), the time counted while the drone plays */
    if (song.fx[FX_BINLOCK] != bin_mode_was || song.fx[FX_BINBEAT] == 0) {
        bin_mode_was = song.fx[FX_BINLOCK];
        bin_journey_t = 0.0;
    }
    if (song.fx[FX_BINBEAT] && (song.fx[FX_BINLOCK] == BIN_AT || song.fx[FX_BINLOCK] == BIN_TD)) {
        static const float from[2] = {10.f, 6.f}, to[2] = {6.f, 2.5f}, mins[2] = {10.f, 15.f};
        int j = song.fx[FX_BINLOCK] - 2;
        if (frames && b->v[0].playing)
            bin_journey_t += frames / sr;
        float u = fminf(1.f, (float)(bin_journey_t / (mins[j] * 60.f)));
        fx->bin_hz = from[j] * powf(to[j] / from[j], u);
    }
    else if (fx->bin_hz > 0.f && song.fx[FX_BINLOCK] == 1) {
        float bb = bpm_f / 60.f;
        while (bb * 1.41421f < fx->bin_hz)
            bb *= 2.f;
        while (bb > fx->bin_hz * 1.41421f)
            bb *= 0.5f;
        fx->bin_hz = bb;
    }
    live.bin_hz = fx->bin_hz;
    fx->ombak = song.fx[FX_BINLOCK] == BIN_OMBAK;
    fx->bin_dc = cosf(3.14159265f * fx->bin_hz / sr);
    fx->bin_ds = sinf(3.14159265f * fx->bin_hz / sr); /* half the beat per ear */
    {
        float mag = sqrtf(bin_c * bin_c + bin_s * bin_s); /* keep the phasor exactly round */
        if (mag > 0.f)
            bin_c /= mag, bin_s /= mag;
    }
    fx->bin_lk = 1.f - expf(-6.2831853f * 1000.f / sr);
}

/* the effects themselves */
static void fx_set(Fx *fx, const EngineBlock *b)
{
    fx->verb_send = song.fx[FX_VSEND] / 100.f;
    float sps16 = sr * 15.f / bpm_f; /* samples per 16th */
    fx->glide_samps = fmaxf(sps16 * glide_div16[song.gp[GP_GLIDE]], 0.01f * sr);
    fx->dly_target = fminf(sps16 * dly_div16[song.fx[FX_DTIME]], DLY_MAX - 4.f);
    fx->dly_fb = song.fx[FX_DFB] / 100.f;
    fx->dly_mix_p = song.fx[FX_DMIX] / 100.f;
    if (dly_time_cur <= 0.f)
        dly_time_cur = fx->dly_target;
    fx->body_amt = song.fx[FX_BODY] / 100.f;
    if (fx->body_amt > 0.f)
        body_modes(body_blend, fx->bm_a1, fx->bm_a2, fx->bm_a3, fx->bm_g);
    /* reverb: TIME sets the decay (0.5 .. 10 s), TONE the damping */
    fx->fdn_damp = verb_set(fx->fdn_g, song.fx[FX_VTIME], song.fx[FX_VTONE], sr);
    fx->mod_inc = 6.2831853f * 0.13f / sr;
    /* sympathetic strings: their loop, level and place */
    fx->nsy = b->nsy;
    fx->sy_rho = 0.97f + 0.0295f * sqrtf(song.fx[FX_SRING] / 100.f);
    fx->sy_gain = fx->nsy ? song.fx[FX_SLEVEL] / 100.f * 2.5f / sqrtf((float)fx->nsy) : 0.f;
    fx->sy_drive = 0.02f;
    for (int k = 0; k < NSYMP; k++) { /* spread alternately left and right, wider up the set */
        float pan = fx->clk_out ? 0.f : (k & 1 ? 1.f : -1.f) * (0.25f + 0.6f * (float)k / NSYMP);
        fx->sy_pl[k] = 1.f - pan, fx->sy_pr[k] = 1.f + pan;
    }
}

/* what moves every SUB frames (nn of them): TONE, a new order fading in, BODY, the sends, the sympathetic strings' pitches */
static void fx_sub(Fx *fx, const SubMod *sm, int nn)
{
    float cut = 60.f * powf(300.f, song.gp[GP_CUTOFF] / 100.f) * exp2f(sm->cut);
    float fg = tanf(3.14159265f * fminf(fmaxf(cut, 30.f), 0.45f * sr) / sr), fk = 1.2f;
    fx->fa1 = 1.f / (1.f + fg * (fg + fk));
    fx->fa2 = fg * fx->fa1, fx->fa3 = fg * fx->fa2;
    if (fx_going) { /* a new order: 10 ms out, changed in the silence, 10 ms in */
        fx_dip -= nn / (0.01f * sr);
        if (fx_dip <= 0.f)
            fx_dip = 0.f, fx_take(__atomic_load_n(&fx_want, __ATOMIC_RELAXED)), fx_going = 0;
    }
    else if (fx_dip < 1.f)
        fx_dip = fminf(1.f, fx_dip + nn / (0.01f * sr));
    else if (fx_have != __atomic_load_n(&fx_want, __ATOMIC_RELAXED))
        fx_going = 1;
    if (fx->body_amt > 0.f) { /* BLEND and the LFO on it, eased over about 30 ms */
        float to = clampf(song.fx[FX_BBLEND] / 100.f + sm->body, 0.f, 1.f), d = to - body_blend;
        if (d != 0.f) {
            body_blend = fabsf(d) < 0.0005f ? to : body_blend + d * (1.f - expf(-nn / (0.03f * sr)));
            body_modes(body_blend, fx->bm_a1, fx->bm_a2, fx->bm_a3, fx->bm_g);
        }
    }
    fx->dly_mix = fx->dly_mix_p * sm->dly;
    fx->vsend = fx->verb_send * sm->verb;
    fx->fdn_mv = 8.f * sinf(verb.mod); /* the reverb's slow wobble, once a sub-block */
    for (int k = 0; k < fx->nsy; k++) {
        Symp *q = &sy[k];
        float target = sm->sy_target[k];
        if (!q->set) {
            q->midi = target;
            q->set = 1;
        }
        else
            q->midi += (target - q->midi) * (1.f - expf(-4.f * nn / fx->glide_samps));
        float hz = fmaxf(30.f, fminf(midi_hz(q->midi), sr / 8.f));
        q->D = fmaxf(2.f, fminf(sr / hz - 1.f, SB - 3.f)); /* the lowpass adds about a sample */
        if (q->D_cur <= 0.f)
            q->D_cur = q->D;
        fx->sy_dD[k] = (q->D - q->D_cur) / nn;
    }
}

/* the sympathetic strings hear the bridge, spread across the stereo field, and go to the reverb a little more */
static inline void fx_symp(Fx *fx, FxFrame *s)
{
    if (fx->nsy) {
        float sl = 0.f, sr_ = 0.f;
        for (int k = 0; k < fx->nsy; k++) {
            Symp *q = &sy[k];
            q->D_cur += fx->sy_dD[k];
            float rp = ring_back(q->w - q->D_cur, SB);
            int ri = (int)rp, rj = ri + 1 < SB ? ri + 1 : 0;
            float y = q->buf[ri] + (q->buf[rj] - q->buf[ri]) * (rp - ri);
            q->lp += (y - q->lp) * 0.5f;
            q->buf[q->w] = softclip(fx->in_g > 0.f ? q->lp * fx->sy_rho + s->bridge_n * fx->sy_drive + s->xin * 0.05f
                                               : q->lp * fx->sy_rho + s->bridge_n * fx->sy_drive);
            q->w = q->w + 1 < SB ? q->w + 1 : 0;
            sl += y * fx->sy_pl[k];
            sr_ += y * fx->sy_pr[k];
            float a = fabsf(y);
            if (a > q->peak)
                q->peak = a;
        }
        s->L += sl * fx->sy_gain * s->play_n;
        s->R += sr_ * fx->sy_gain * s->play_n;
    }
}

/* the body resonates under the strings */
static inline void fx_body(Fx *fx, FxFrame *s)
{
    if (fx->body_amt > 0.f)
        for (int ch = 0; ch < 2; ch++) {
            float x = ch ? s->R : s->L, bo = body_tick(body_ic[ch], x, fx->bm_a1, fx->bm_a2, fx->bm_a3, fx->bm_g);
            x = x * (1.f - 0.6f * fx->body_amt) + bo * fx->body_amt;
            if (ch)
                s->R = x;
            else
                s->L = x;
        }
}

/* binaural: left a little down, right a little up, so every partial of every string beats between the ears */
static inline void fx_binaural(Fx *fx, FxFrame *s)
{
    if (fx->bin_hz > 0.f) {
        float nc = bin_c * fx->bin_dc - bin_s * fx->bin_ds;
        bin_s = bin_s * fx->bin_dc + bin_c * fx->bin_ds;
        bin_c = nc;
        for (int ch = 0; ch < 2; ch++) {
            float x = shift_tick(&shift.c[ch], ch ? s->R : s->L, fx->bin_lk, bin_c, fx->ombak ? 0.f : ch ? -bin_s : bin_s, fx->bin_mix);
            if (ch)
                s->R = x;
            else
                s->L = x;
        }
    }
}

/* the tempo delay; returns what the reverb hears of it just after it */
static inline float fx_delay(Fx *fx, FxFrame *s)
{
    float post = 0.5f * (s->L + s->R);
    /* tempo delay, time slewed so tempo changes glide */
    dly_time_cur += (fx->dly_target - dly_time_cur) * 0.0005f;
    /* the write position wrapped to the buffer first: a float can't
     * hold a sample count past 2^24 (5.8 minutes) to the sample */
    float rp = ring_back((float)(dly_w & (DLY_MAX - 1)) - dly_time_cur, DLY_MAX);
    uint32_t ri = (uint32_t)rp;
    float fr = rp - ri;
    float dl0 = dly[0][ri & (DLY_MAX - 1)] + (dly[0][(ri + 1) & (DLY_MAX - 1)] - dly[0][ri & (DLY_MAX - 1)]) * fr;
    float dr0 = dly[1][ri & (DLY_MAX - 1)] + (dly[1][(ri + 1) & (DLY_MAX - 1)] - dly[1][ri & (DLY_MAX - 1)]) * fr;
    dly_lp[0] += (dl0 - dly_lp[0]) * 0.5f;
    dly_lp[1] += (dr0 - dly_lp[1]) * 0.5f;
    if (fx->in_g > 0.f) { /* the input echoes, but isn't heard dry */
        dly[0][dly_w & (DLY_MAX - 1)] = softclip(s->L + dly_lp[1] * fx->dly_fb + s->xin * 0.7f);
        dly[1][dly_w & (DLY_MAX - 1)] = softclip(s->R + dly_lp[0] * fx->dly_fb + s->xin * 0.7f);
    }
    else {
        dly[0][dly_w & (DLY_MAX - 1)] = softclip(s->L + dly_lp[1] * fx->dly_fb); /* ping-pong */
        dly[1][dly_w & (DLY_MAX - 1)] = softclip(s->R + dly_lp[0] * fx->dly_fb);
    }
    dly_w++;
    s->L += dl0 * fx->dly_mix;
    s->R += dr0 * fx->dly_mix;
    return post + (dl0 + dr0) * 0.5f * fx->dly_mix;
}

/* the reverb: hears, what goes into it */
static inline void fx_reverb(Fx *fx, FxFrame *s, float hears)
{
    float wl = 0.f, wr = 0.f;
    verb.mod += fx->mod_inc;
    if (verb.mod > 6.2831853f)
        verb.mod -= 6.2831853f;
    /* the reverb hears the sound after TONE, so a dark tone has dark echoes */
    float rin = hears * fx->vsend * VERB_IN * 1.4f;
    if (fx->in_g > 0.f) /* the input into the reverb, at least a quarter send */
        rin += s->xin * fmaxf(fx->vsend, 0.25f) * VERB_IN * 1.4f;
    verb_tick(&verb, rin, &wl, &wr, fx->fdn_g, fx->fdn_damp, fx->fdn_mv);
    s->L += wl;
    s->R += wr;
}

/* the master lowpass: 2-pole SVF with a little resonance */
static inline void fx_tone(Fx *fx, FxFrame *s)
{
    for (int ch = 0; ch < 2; ch++) {
        float x = ch ? s->R : s->L;
        float v3 = x - f_ic2[ch];
        float v1 = fx->fa1 * f_ic1[ch] + fx->fa2 * v3;
        float v2 = f_ic2[ch] + fx->fa2 * f_ic1[ch] + fx->fa3 * v3;
        f_ic1[ch] = 2.f * v1 - f_ic1[ch];
        f_ic2[ch] = 2.f * v2 - f_ic2[ch];
        if (ch)
            s->R = v2;
        else
            s->L = v2;
    }
}

/* the effects, in the drone's order (engine_set_fx_order) */
static inline void fx_chain(Fx *fx, FxFrame *s)
{
    float feed = 0.f; /* what the reverb hears of a delay just before it */
    for (int k = 0; k < NDFX + 1; k++)
        switch (fx_now[k]) {
        case DFX_SYMP: fx_symp(fx, s); break;
        case DFX_BODY: fx_body(fx, s); break;
        case DFX_BINAURAL: fx_binaural(fx, s); break;
        case DFX_DELAY: feed = fx_delay(fx, s); break;
        case DFX_REVERB: fx_reverb(fx, s, k && fx_now[k - 1] == DFX_DELAY ? feed : 0.5f * (s->L + s->R)); break;
        case DFX_TONE: fx_tone(fx, s); break;
        }
    if (fx_dip < 1.f || fx_going) /* the order changing: out, then in again */
        s->L *= fx_dip, s->R *= fx_dip;
}

/* the loudness, the leveller and the fader; the strings' own lanes through the same (lanes: this frame's, or NULL) */
static inline void fx_level(Fx *fx, FxFrame *s, const VoiceOut *vo, float *lanes)
{
    /* loudness, slowly: the average level held steady, so a quiet
     * dark drone is lifted as much as a bright plucked one, without
     * pumping on each pluck; silence (a stopped drone) is not lifted */
    agc_ms += (0.5f * (s->L * s->L + s->R * s->R) - agc_ms) * fx->agc_k;
    if (agc_ms > 1e-7f && s->play_n > 0.5f) {
        float want = fminf(AGC_MAX, fmaxf(0.5f, AGC_TARGET / sqrtf(agc_ms)));
        if (want < agc_g || !fx->agc_hold) /* held: it may turn down, never lift */
            agc_g += (want - agc_g) * (want > agc_g ? fx->agc_up : fx->agc_down);
    }
    s->L *= agc_g;
    s->R *= agc_g;
    /* then peaks only turned down, a few ms ahead of time */
    float pk = fmaxf(fabsf(s->L), fabsf(s->R));
    lev_env = pk > lev_env ? pk : lev_env * fx->lev_rel;
    float lev_t = fminf(1.f, LIM_CEIL / fmaxf(lev_env, 1e-6f));
    lev_g += (lev_t - lev_g) * (lev_t < lev_g ? fx->lev_att : fx->lev_slow);
    la_buf[0][la_w] = s->L;
    la_buf[1][la_w] = s->R;
    int la_r = la_w - fx->la_n;
    if (la_r < 0)
        la_r += LA_MAX;
    int la_w_prev = la_w;
    la_w = la_w + 1 < LA_MAX ? la_w + 1 : 0;
    s->L = la_buf[0][la_r] * lev_g;
    s->R = la_buf[1][la_r] * lev_g;

    master_g += (fx->master_t - master_g) * fx->g_ramp;
    s->L = softclip(s->L * master_g);
    s->R = softclip(s->R * master_g);
    if (lanes)
        for (int k = 0; k < NS; k++) {
            la_lane[k][la_w_prev] = vo->lane[k] * agc_g;
            lanes[k] = softclip(la_lane[k][la_r] * lev_g * master_g);
        }
}

/* for the meter and the log; returns the peak */
static inline float fx_stats(const FxFrame *s)
{
    float a = fmaxf(fabsf(s->L), fabsf(s->R));
    /* for the log */
    stats.rms_acc += 0.5f * (s->L * s->L + s->R * s->R);
    stats.clips += a > 0.98f;
    stats.lev_acc += agc_g * lev_g;
    if (agc_g * lev_g < stats.lev_min)
        stats.lev_min = agc_g * lev_g;
    return a;
}

/* a frame to the output */
static inline void fx_out(Fx *fx, const FxFrame *s, const VoiceOut *vo, int16_t *out)
{
    /* to 16 bits with triangular dither, rounded: quiet tails fade
     * into soft noise instead of grainy steps */
    if (fx->clk_out) {
        float mono_out = 0.5f * (s->L + s->R);
        double ph = fmod(vo->phase * fx->clk_ppqn - fx->la_n / fx->clk_spp, 1.0);
        int16_t c = vo->playing && (ph < 0.0 ? ph + 1.0 : ph) * fx->clk_spp < fx->clk_w ? 30400 : 0;
        int16_t a16 = (int16_t)lrintf(fminf(1.02f, fmaxf(-1.02f, mono_out)) * 32000.f + dither());
        out[0] = fx->clk_left ? c : a16;
        out[1] = fx->clk_left ? a16 : c;
        return;
    }
    /* held to 16 bits: past full scale a sample would wrap round to
     * the other side, a loud click (the leveller should never let it) */
    out[0] = (int16_t)lrintf(fminf(1.02f, fmaxf(-1.02f, s->L)) * 32000.f + dither());
    out[1] = (int16_t)lrintf(fminf(1.02f, fmaxf(-1.02f, s->R)) * 32000.f + dither());
}

/* the sympathetic strings' meters */
static void fx_symp_meter(int nsy)
{
    float smx = 0.f;
    for (int k = 0; k < NSYMP; k++) {
        symp_pk[k] = k < nsy ? sy[k].peak : 0.f;
        sy[k].peak *= 0.5f;
        if (symp_pk[k] > smx)
            smx = symp_pk[k];
    }
    live.symp_meter = smx;
}

void engine_effects(const EngineBlock *b, int16_t *out) { engine_effects_lanes(b, out, NULL); }

/* the strings' own lanes (lanes: NS a frame, or NULL): each string dry, through the mix's own leveller,
 * loudness and MASTER, and held back the same look-ahead, so they line up with the mix sample for sample.
 * Nothing of the mix's own arithmetic (nor its dither) changes with them */
int (*engine_input)(float *mono, int frames);
volatile float engine_input_gain;
#define IN_MAX 8192

void engine_effects_lanes(const EngineBlock *b, int16_t *out, float *lanes)
{
    flush_denormals();
    int frames = b->frames;
    Fx fxs, *fx = &fxs;
    static float in_buf[IN_MAX];
    fx->in_g = engine_input && engine_input_gain > 0.f && frames <= IN_MAX ? engine_input_gain : 0.f;
    if (fx->in_g > 0.f) {
        int got = engine_input(in_buf, frames);
        for (int i = got < 0 ? 0 : got; i < frames; i++)
            in_buf[i] = 0.f;
    }
    fx_levels(fx, b);
    fx_clock(fx);
    fx_set(fx, b);
    fx_binaural_set(fx, b);
    float mm = 0.f;
    for (int n0 = 0; n0 < frames; n0 += SUB) {
        int nn = frames - n0 < SUB ? frames - n0 : SUB;
        fx_sub(fx, &b->m[n0 / SUB], nn);
        for (int n = n0; n < n0 + nn; n++) {
            const VoiceOut *vo = &b->v[n];
            FxFrame s = {vo->L, vo->R, vo->br, vo->play, fx->in_g > 0.f ? in_buf[n] * fx->in_g : 0.f};
            fx_chain(fx, &s);
            fx_level(fx, &s, vo, lanes ? lanes + NS * n : NULL);
            mm = fmaxf(mm, fx_stats(&s));
            fx_out(fx, &s, vo, out + 2 * n);
        }
    }
    fx_symp_meter(fx->nsy);
    live.master_meter = mm;
    stats.frames += frames;
    if (mm > stats.peak)
        stats.peak = mm;
}

/* both stages, one after the other: the block grows to fit the longest
 * request (the tests ask for seconds at a time) */
void engine_render(int16_t *out, int frames) { engine_render_lanes(out, NULL, frames); }
void engine_render_lanes(int16_t *out, float *lanes, int frames)
{
    static EngineBlock *blk;
    if (frames <= 0)
        return;
    if (!blk || blk->cap < frames) {
        engine_block_free(blk);
        blk = engine_block_new(frames < 4096 ? 4096 : frames);
        if (!blk) {
            memset(out, 0, (size_t)frames * 4);
            if (lanes)
                memset(lanes, 0, sizeof(float) * NS * (size_t)frames);
            return;
        }
    }
    engine_voices(blk, frames);
    engine_effects_lanes(blk, out, lanes);
}

void engine_init(int sample_rate)
{
    sr = (float)sample_rate;
    perc_init_models();
    live.rate = sample_rate;
    memset(str, 0, sizeof str);
    memset(key_live, 0, sizeof key_live);
    rng_k = 0x6c8e9cf5u;
    for (int s = 0; s < NS; s++)
        str[s].art_t = -1.f, str[s].lim_g = 1.f, str[s].hand_p = 1.f; /* no tongued note yet; nothing limited */
    acc_dec = expf(-1.f / (0.07f * sr)); /* an accent's push dies in about 70 ms */
    bpm_f = (float)song.gp[GP_BPM];
    for (int s = 0; s < NS; s++)
        str[s].bow_open = 1, str[s].bow_env = 1.f;
    beat = 0;
    beat_phase = 0.0;
    last24 = -1;
    memset(ring_off, 0, sizeof ring_off);
    memset(ring_last, 0, sizeof ring_last);
    memset(ring_div, 0, sizeof ring_div);
    memset((void *)scrub_rot, 0, sizeof scrub_rot);
    mod_swing = mod_loose = mod_pulses = mod_rot = 0.f;
    motion_reset();
    dly_time_cur = 0.f;
    bridge = bridge_x1 = bridge_hp = 0.f;
    lev_env = 0.f;
    lev_g = 1.f;
    agc_ms = 0.f;
    agc_g = 4.f;
    memset(la_buf, 0, sizeof la_buf);
    memset(la_lane, 0, sizeof la_lane);
    memset(body_ic, 0, sizeof body_ic);
    body_blend = song.fx[FX_BBLEND] / 100.f;
    memset(sy, 0, sizeof sy);
    verb_reset(&verb, sr);
    bin_c = 1.f, bin_s = 0.f;
    /* and nothing left from before: no old echoes in the delay, the same
     * noise every time from here */
    memset(dly, 0, sizeof dly);
    dly_lp[0] = dly_lp[1] = 0.f;
    memset(&shift, 0, sizeof shift);
    f_ic1[0] = f_ic1[1] = f_ic2[0] = f_ic2[1] = 0.f;
    memset(flash, 0, sizeof flash);
    master_g = play_g = 0.f;
    memset(air_hist, 0, sizeof air_hist);
    air_w = 0;
    perc_gen++;
    la_w = 0;
    dly_w = 0;
    memset(lfo_rand, 0, sizeof lfo_rand);
    memset(lfo_cycle, 0, sizeof lfo_cycle);
    bin_journey_t = 0.0;
    rng = rng_l = 0x9e3779b9u;
    rng_d = 0x2545f491u;
    /* the progression starts afresh too: a fresh start sounds the same every time */
    ch_root = ch_away = ch_kind = 0;
    ch_prev = -1;
}

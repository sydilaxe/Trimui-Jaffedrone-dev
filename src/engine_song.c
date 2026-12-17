/* The song: its defaults, its file, and every older file brought up to it. */
#include "engine_int.h"


#define SONG_MAGIC 0x4a445214u    /* JDR20: the rings' motion: PHASE, SWING, FEEL, LOOSE, COMP, B RATE, B LENGTH (TrimUI) */
#define SONG_MAGIC_V19 0x4a445213u /* JDR19: triplet, dotted and quintuple ring rates, ACCENT (TrimUI) */
#define SONG_MAGIC_V18 0x4a445212u /* JDR18: the MIDI clock settings (TrimUI) */
#define SONG_MAGIC_V17 0x4a445211u /* JDR17: mono + clock output (v0.13) */
#define SONG_MAGIC_V16 0x4a445210u /* JDR16: AIR, and each voice playing or listening (v0.12) */
#define SONG_MAGIC_V15 0x4a44520fu /* JDR15: per-string LATCH bow ATTACK (v0.9) */
#define SONG_MAGIC_V14 0x4a44520eu /* JDR14: LATCH play mode, per-string RELEASE (v0.8) */
#define SONG_MAGIC_V13 0x4a44520du /* JDR13: each voice a string or a wind (v0.6) */
#define SONG_MAGIC_V12 0x4a44520cu /* JDR12: binaural beats as a table index (0.1 .. 40 Hz), journeys */
#define SONG_MAGIC_V11 0x4a44520bu /* JDR11: drone attack/release, key lock, modes, progression memory (v0.5) */
#define SONG_MAGIC_V10 0x4a44520au /* JDR10: WIND engine and undertones (v0.4) */
#define SONG_MAGIC_V8 0x4a445208u /* JDR8: chance, RELATE, HARM, string gates, binaural (v0.3) */
#define SONG_MAGIC_V7 0x4a445207u /* JDR7: sympathetic strings, pan, MOTION/HOME/COLOR/EVOLVE (v0.2) */
#define SONG_MAGIC_V6 0x4a445206u /* JDR6: scales, Euclidean rhythms, BUZZ, coupling, body (v0.1) */
#define SONG_MAGIC_V5 0x4a445205u /* JDR5: GLIDE global (v0.0.3) */
#define SONG_MAGIC_V4 0x4a445204u /* JDR4: five strings (v0.0.2) */
#define SONG_MAGIC_V3 0x4a445203u /* JDR3: four strings (v0.0.1) */
#define NS_V3 4
#define NSP_V5 10 /* note, fine, level, bow, pluck, decay, bright, fold, stiff, pos */
#define NGP_V5 8  /* mode, root, bpm, drift, glide, cutoff, master, sync */
#define NGP_V4 7  /* no GLIDE */
#define NFX_V5 9
typedef struct {
    uint32_t magic;
    int on[NS_V3];
    int sp[NS_V3][NSP_V5];
    int gp[NGP_V4];
    int lfo[NLFO][NLP];
    int fx[NFX_V5];
} SongV3;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V5];
    int gp[NGP_V4];
    int lfo[NLFO][NLP];
    int fx[NFX_V5];
} SongV4;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V5];
    int gp[NGP_V5];
    int lfo[NLFO][NLP];
    int fx[NFX_V5];
} SongV5;
#define NSP_V6 19
#define NSP_V12 24
#define NGP_V6 10
#define NFX_V6 12
#define NFX_V15 17 /* effect params up to JDR15 (before AIR) */
#define NSP_V18 28 /* string params up to JDR18 (before ACCENT) */
#define NSP_V19 29 /* string params up to JDR19 (before PHASE, SWING, FEEL, LOOSE) */
#define NSP_V15 27
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V6];
    int gp[NGP_V6];
    int lfo[NLFO][NLP];
    int fx[NFX_V6];
} SongV6;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][20];
    int gp[14];
    int lfo[NLFO][NLP];
    int fx[NFX_V15];
} SongV7;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V12];
    int gp[16];
    int lfo[NLFO][NLP];
    int fx[NFX_V15];
} SongV8;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V12];
    int gp[22];
    int lfo[NLFO][NLP];
    int fx[NFX_V15];
} SongV10;
typedef struct { /* JDR11 and JDR12: the song before SP_VOICE */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V12];
    int gp[27];
    int lfo[NLFO][NLP];
    int fx[NFX_V15];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV12;
typedef struct { /* JDR13: the song before LATCH and RELEASE */
    uint32_t magic;
    int on[NS];
    int sp[NS][25];
    int gp[27];
    int lfo[NLFO][NLP];
    int fx[NFX_V15];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV13;
typedef struct { /* JDR14: the song before the LATCH bow ATTACK */
    uint32_t magic;
    int on[NS];
    int sp[NS][26];
    int gp[28];
    int lfo[NLFO][NLP];
    int fx[NFX_V15];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV14;

typedef struct { /* JDR15: the song before AIR */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V15];
    int gp[28];
    int lfo[NLFO][NLP];
    int fx[NFX_V15];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV15;

typedef struct { /* JDR16: the song before the mono + clock output */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V18];
    int gp[28];
    int lfo[NLFO][NLP];
    int fx[NFX];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV16;

typedef struct { /* JDR17: the song before the MIDI clock settings */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V18];
    int gp[32];
    int lfo[NLFO][NLP];
    int fx[NFX];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV17;

typedef struct { /* JDR19: the song before the rings' motion */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V19];
    int gp[NGP];
    int lfo[NLFO][NLP];
    int fx[NFX];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV19;

typedef struct { /* JDR18: the song before the new rates and ACCENT */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V18];
    int gp[NGP];
    int lfo[NLFO][NLP];
    int fx[NFX];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV18;

/* ------------------------------------------------------------ song state */


static void fill_default(Song *s)
{
    memset(s, 0, sizeof *s);
    s->magic = SONG_MAGIC;
    for (int i = 0; i < NS; i++) {
        s->on[i] = 1;
        memcpy(s->sp[i], def_sp[i], sizeof s->sp[i]);
    }
    memcpy(s->gp, def_gp, sizeof s->gp);
    memcpy(s->lfo, def_lfo, sizeof s->lfo);
    memcpy(s->fx, def_fx, sizeof s->fx);
}

void song_default(void)
{
    fill_default(&song);
    name_standing();
    bpm_f = (float)song.gp[GP_BPM];
}

/* a v0.0.3 save, or an older one brought up to it: strings in EQUAL
 * semitones, PLUCK every N beats. The pluck becomes a one-pulse ring with
 * the same period and phase; the bow rings stay off, and COUPLE, BODY and
 * CHANGES stay off so the song sounds as it did. */
/* what is new since v0.1 stays out of an older song, so it sounds as it
 * did: no sympathetic strings, no EVOLVE, and the old gentle pan */
/* what is new in v0.3 stays out of an older song: every pulse plays, no
 * harmonic touch or string gate, every scheduled change happens with no
 * common-tone rule, binaural off (the old master gate is gone) */
static void neutral_v03(Song *s)
{
    for (int i = 0; i < NS; i++) {
        s->sp[i][SP_PCHANCE] = s->sp[i][SP_BCHANCE] = 100;
        s->sp[i][SP_HARM] = s->sp[i][SP_GATE] = 0;
    }
    s->gp[GP_CHANCE] = 100, s->gp[GP_RELATE] = 0;
    s->fx[FX_BINBEAT] = 0, s->fx[FX_BINDEPTH] = 100, s->fx[FX_BINLOCK] = 0;
}

static void from_v7(Song *s, const SongV7 *o)
{
    fill_default(s);
    memcpy(s->on, o->on, sizeof s->on);
    for (int i = 0; i < NS; i++)
        memcpy(s->sp[i], o->sp[i], sizeof o->sp[i]);
    memcpy(s->gp, o->gp, sizeof o->gp);
    memcpy(s->lfo, o->lfo, sizeof s->lfo);
    memcpy(s->fx, o->fx, sizeof o->fx);
    neutral_v03(s);
}

/* JDR11 .. JDR13 share their shape but for the per-string and global
 * params at the end: the new ones keep their defaults */
#define FROM_V1X(name, T)                                                                                              \
    static void name(Song *s, const T *o)                                                                              \
    {                                                                                                                  \
        fill_default(s);                                                                                               \
        memcpy(s->on, o->on, sizeof s->on);                                                                            \
        for (int i = 0; i < NS; i++)                                                                                   \
            memcpy(s->sp[i], o->sp[i], sizeof o->sp[i]);                                                               \
        memcpy(s->gp, o->gp, sizeof o->gp);                                                                            \
        memcpy(s->lfo, o->lfo, sizeof s->lfo);                                                                         \
        memcpy(s->fx, o->fx, sizeof o->fx);                                                                            \
        s->prog_n = o->prog_n, s->prog_pos = o->prog_pos;                                                              \
        memcpy(s->prog_note, o->prog_note, sizeof s->prog_note);                                                       \
        memcpy(s->prog_fine, o->prog_fine, sizeof s->prog_fine);                                                       \
        memcpy(s->prog_name, o->prog_name, sizeof s->prog_name);                                                       \
    }
FROM_V1X(from_v13, SongV13)
FROM_V1X(from_v14, SongV14)
FROM_V1X(from_v15, SongV15)
FROM_V1X(from_v16, SongV16)
FROM_V1X(from_v17, SongV17)
FROM_V1X(from_v18, SongV18)
FROM_V1X(from_v19, SongV19)

static void from_v12(Song *s, const SongV12 *o)
{
    fill_default(s);
    memcpy(s->on, o->on, sizeof s->on);
    for (int i = 0; i < NS; i++)
        memcpy(s->sp[i], o->sp[i], sizeof o->sp[i]);
    memcpy(s->gp, o->gp, sizeof o->gp);
    memcpy(s->lfo, o->lfo, sizeof s->lfo);
    memcpy(s->fx, o->fx, sizeof o->fx);
    s->prog_n = o->prog_n, s->prog_pos = o->prog_pos;
    memcpy(s->prog_note, o->prog_note, sizeof s->prog_note);
    memcpy(s->prog_fine, o->prog_fine, sizeof s->prog_fine);
    memcpy(s->prog_name, o->prog_name, sizeof s->prog_name);
}

static void from_v10(Song *s, const SongV10 *o)
{
    fill_default(s); /* the new globals take their defaults; no progression kept */
    memcpy(s->on, o->on, sizeof s->on);
    for (int i = 0; i < NS; i++)
        memcpy(s->sp[i], o->sp[i], sizeof o->sp[i]);
    memcpy(s->gp, o->gp, sizeof o->gp);
    memcpy(s->lfo, o->lfo, sizeof s->lfo);
    memcpy(s->fx, o->fx, sizeof o->fx);
}

static void from_v8(Song *s, const SongV8 *o)
{
    fill_default(s); /* every voice a string */
    memcpy(s->on, o->on, sizeof s->on);
    for (int i = 0; i < NS; i++)
        memcpy(s->sp[i], o->sp[i], sizeof o->sp[i]);
    memcpy(s->gp, o->gp, sizeof o->gp);
    memcpy(s->lfo, o->lfo, sizeof s->lfo);
    memcpy(s->fx, o->fx, sizeof o->fx);
}

static void legacy_quiet(Song *s)
{
    neutral_v03(s);
    static const int pan[NS] = {-12, -6, 0, 6, 12};
    for (int i = 0; i < NS; i++)
        s->sp[i][SP_PAN] = pan[i];
    s->gp[GP_MOTION] = 50, s->gp[GP_HOME] = 50, s->gp[GP_COLOR] = 45, s->gp[GP_EVOLVE] = 0;
    s->fx[FX_SCOUNT] = 0;
}

static void from_v6(Song *s, const SongV6 *o)
{
    fill_default(s);
    memcpy(s->on, o->on, sizeof s->on);
    for (int i = 0; i < NS; i++)
        memcpy(s->sp[i], o->sp[i], sizeof o->sp[i]);
    memcpy(s->gp, o->gp, sizeof o->gp);
    memcpy(s->lfo, o->lfo, sizeof s->lfo);
    memcpy(s->fx, o->fx, sizeof o->fx);
    legacy_quiet(s);
}

static void from_v5(Song *s, const SongV5 *o)
{
    static const int pk_steps[6] = {4, 1, 1, 1, 1, 2}, pk_rate[6] = {2, 2, 3, 4, 5, 5};
    fill_default(s);
    for (int i = 0; i < NS; i++) {
        const int *q = o->sp[i];
        int *P = s->sp[i];
        s->on[i] = o->on[i];
        P[SP_NOTE] = q[0], P[SP_FINE] = q[1], P[SP_LEVEL] = q[2], P[SP_BOW] = q[3];
        P[SP_DECAY] = q[5], P[SP_BRIGHT] = q[6], P[SP_FOLD] = q[7], P[SP_STIFF] = q[8], P[SP_POS] = q[9];
        P[SP_BUZZ] = 0;
        int pk = clampi(q[4], 0, 5);
        P[SP_PON] = pk > 0;
        P[SP_PSTEPS] = pk_steps[pk], P[SP_PPULSES] = 1, P[SP_PROT] = 0, P[SP_RATE] = pk_rate[pk];
        P[SP_BON] = 0;
    }
    const int *g = o->gp;
    s->gp[GP_MODE] = g[0], s->gp[GP_SCALE] = 0, s->gp[GP_ROOT] = g[1], s->gp[GP_CHANGES] = 0;
    s->gp[GP_BPM] = g[2], s->gp[GP_DRIFT] = g[3], s->gp[GP_GLIDE] = g[4], s->gp[GP_CUTOFF] = g[5];
    s->gp[GP_MASTER] = g[6], s->gp[GP_SYNC] = g[7];
    memcpy(s->lfo, o->lfo, sizeof s->lfo);
    memcpy(s->fx, o->fx, sizeof o->fx);
    s->fx[FX_SYMP] = s->fx[FX_BODY] = 0;
    s->fx[FX_BTYPE] = BODY_WOOD;
    legacy_quiet(s);
}

/* globals from a save without GLIDE (it gets v0.0.3's default) */
static void gp_from_v4(SongV5 *s, const int *g)
{
    s->gp[0] = g[0], s->gp[1] = g[1], s->gp[2] = g[2], s->gp[3] = g[3];
    s->gp[4] = 3;
    s->gp[5] = g[4], s->gp[6] = g[5], s->gp[7] = g[6];
}

/* a v0.0.2 save: five strings, no GLIDE */
static int load_v4(SongV5 *s, const unsigned char *buf, size_t got)
{
    SongV4 o;
    if (got != sizeof o)
        return 0;
    memcpy(&o, buf, sizeof o);
    memcpy(s->on, o.on, sizeof s->on);
    memcpy(s->sp, o.sp, sizeof s->sp);
    gp_from_v4(s, o.gp);
    memcpy(s->lfo, o.lfo, sizeof s->lfo);
    memcpy(s->fx, o.fx, sizeof s->fx);
    return 1;
}

/* a v0.0.1 save: strings 1-4 as saved, string 5 as v0.0.2's default */
static int load_v3(SongV5 *s, const unsigned char *buf, size_t got)
{
    static const int s5[NSP_V5] = {24, 2, 30, 55, 5, 93, 70, 0, 0, 0};
    SongV3 o;
    if (got != sizeof o)
        return 0;
    memcpy(&o, buf, sizeof o);
    for (int i = 0; i < NS_V3; i++) {
        s->on[i] = o.on[i];
        memcpy(s->sp[i], o.sp[i], sizeof s->sp[i]);
    }
    s->on[4] = 1;
    memcpy(s->sp[4], s5, sizeof s5);
    gp_from_v4(s, o.gp);
    memcpy(s->lfo, o.lfo, sizeof s->lfo);
    memcpy(s->fx, o.fx, sizeof s->fx);
    return 1;
}

/* read a song file of any version into s, checked and clamped */
static int song_read(const char *path, Song *out)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    Song s;
    SongV5 o;
    SongV10 o10;
    SongV12 o12;
    SongV13 o13;
    SongV14 o14;
    SongV15 o15;
    SongV16 o16;
    SongV17 o17;
    SongV18 o18;
    SongV19 o19;
    SongV6 o6;
    SongV7 o7;
    SongV8 o8;
    unsigned char buf[sizeof s + 1];
    size_t got = fread(buf, 1, sizeof buf, f);
    fclose(f);
    uint32_t magic = 0;
    if (got >= sizeof magic)
        memcpy(&magic, buf, sizeof magic);
    if (magic == SONG_MAGIC && got == sizeof s)
        memcpy(&s, buf, sizeof s);
    else if (magic == SONG_MAGIC_V19 && got == sizeof o19) {
        memcpy(&o19, buf, sizeof o19);
        from_v19(&s, &o19);
    }
    else if (magic == SONG_MAGIC_V18 && got == sizeof o18) {
        memcpy(&o18, buf, sizeof o18);
        from_v18(&s, &o18);
    }
    else if (magic == SONG_MAGIC_V17 && got == sizeof o17) {
        memcpy(&o17, buf, sizeof o17);
        from_v17(&s, &o17);
    }
    else if (magic == SONG_MAGIC_V16 && got == sizeof o16) {
        memcpy(&o16, buf, sizeof o16);
        from_v16(&s, &o16);
    }
    else if (magic == SONG_MAGIC_V15 && got == sizeof o15) {
        memcpy(&o15, buf, sizeof o15);
        from_v15(&s, &o15);
    }
    else if (magic == SONG_MAGIC_V14 && got == sizeof o14) {
        memcpy(&o14, buf, sizeof o14);
        from_v14(&s, &o14);
    }
    else if (magic == SONG_MAGIC_V13 && got == sizeof o13) {
        memcpy(&o13, buf, sizeof o13);
        from_v13(&s, &o13);
    }
    else if ((magic == SONG_MAGIC_V12 || magic == SONG_MAGIC_V11) && got == sizeof o12) {
        memcpy(&o12, buf, sizeof o12);
        from_v12(&s, &o12);
    }
    else if (magic == SONG_MAGIC_V10 && got == sizeof o10) {
        memcpy(&o10, buf, sizeof o10);
        from_v10(&s, &o10);
    }
    else if (magic == SONG_MAGIC_V8 && got == sizeof o8) {
        memcpy(&o8, buf, sizeof o8);
        from_v8(&s, &o8);
    }
    else if (magic == SONG_MAGIC_V7 && got == sizeof o7) {
        memcpy(&o7, buf, sizeof o7);
        from_v7(&s, &o7);
    }
    else if (magic == SONG_MAGIC_V6 && got == sizeof o6) {
        memcpy(&o6, buf, sizeof o6);
        from_v6(&s, &o6);
    }
    else {
        if (magic == SONG_MAGIC_V5 && got == sizeof o)
            memcpy(&o, buf, sizeof o);
        else if (!(magic == SONG_MAGIC_V4 && load_v4(&o, buf, got)) && !(magic == SONG_MAGIC_V3 && load_v3(&o, buf, got)))
            return 0;
        from_v5(&s, &o);
    }
    for (int i = 0; i < NS; i++) {
        s.on[i] = !!s.on[i];
        for (int p = 0; p < NSP; p++)
            s.sp[i][p] = clampi(s.sp[i][p], sparams[p].min, sparams[p].max);
    }
    for (int p = 0; p < NGP; p++)
        s.gp[p] = clampi(s.gp[p], gparams[p].min, gparams[p].max);
    for (int l = 0; l < NLFO; l++)
        for (int p = 0; p < NLP; p++)
            s.lfo[l][p] = clampi(s.lfo[l][p], lparams[p].min, lparams[p].max);
    for (int p = 0; p < NFX; p++)
        s.fx[p] = clampi(s.fx[p], fparams[p].min, fparams[p].max);
    /* (the magic numbers count up, JDR3 .. JDR20) */
    if (magic < SONG_MAGIC_V12) /* the beat was in half hertz before JDR12 */
        s.fx[FX_BINBEAT] = beat_index(s.fx[FX_BINBEAT] * 0.5f);
    if (magic < SONG_MAGIC_V19) /* no ACCENT before JDR19: the hits as they were */
        for (int i = 0; i < NS; i++)
            s.sp[i][SP_ACCENT] = 0;
    if (magic < SONG_MAGIC) /* no motion before JDR20: the rings as they were */
        for (int i = 0; i < NS; i++)
            s.sp[i][SP_PPHASE] = s.sp[i][SP_BPHASE] = s.sp[i][SP_SWING] = s.sp[i][SP_FEEL] = s.sp[i][SP_LOOSE] =
                s.sp[i][SP_COMP] = s.sp[i][SP_BRATE] = s.sp[i][SP_BLEN] = 0;
    if (magic < SONG_MAGIC_V13 && s.gp[GP_ENGINE] == ENG_WIND) {
        /* a WIND song from before v0.6: every voice takes the exciter, and
         * the body the bore's material, as the engine used to */
        for (int i = 0; i < NS; i++)
            s.sp[i][SP_VOICE] = 1 + s.gp[GP_EXCITE];
        int m = s.gp[GP_MATERIAL];
        s.fx[FX_BTYPE] = m == MAT_WOOD ? BODY_WOOD : BODY_METAL + m - MAT_METAL;
        s.gp[GP_ENGINE] = ENG_STRINGS;
    }
    s.prog_n = clampi(s.prog_n, 0, NPROG);
    s.prog_pos = s.prog_n ? clampi(s.prog_pos, 0, s.prog_n - 1) : 0;
    for (int k = 0; k < NPROG; k++) {
        for (int i = 0; i < NS; i++) {
            s.prog_note[k][i] = clampi(s.prog_note[k][i], -24, 24);
            s.prog_fine[k][i] = clampi(s.prog_fine[k][i], -50, 50);
        }
        s.prog_name[k][sizeof s.prog_name[k] - 1] = 0;
    }
    *out = s;
    return 1;
}

int song_peek(const char *path, Song *out) { return song_read(path, out); }

int song_load(const char *path)
{
    Song s;
    if (!song_read(path, &s))
        return 0;
    song = s;
    bpm_f = (float)song.gp[GP_BPM];
    name_standing();
    return 1;
}

int song_save(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return 0;
    int ok = fwrite(&song, sizeof song, 1, f) == 1;
    ok &= fclose(f) == 0;
    return ok && rename(tmp, path) == 0;
}

/* The song: its defaults, its file, and every older file brought up to it. */
#include "engine_int.h"

#include <fcntl.h>
#include <unistd.h>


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
#define NLFO_V20 2 /* the LFOs of every raw song */
#define NFX_V20 18 /* effect params of JDR16 .. JDR20 (before TYPE 2 and BLEND) */
typedef struct {
    uint32_t magic;
    int on[NS_V3];
    int sp[NS_V3][NSP_V5];
    int gp[NGP_V4];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V5];
} SongV3;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V5];
    int gp[NGP_V4];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V5];
} SongV4;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V5];
    int gp[NGP_V5];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V5];
} SongV5;
#define NSP_V6 19
#define NSP_V12 24
#define NGP_V6 10
#define NGP_V20 34 /* the globals JDR18 .. JDR20 have (MORPH and FADE came with JDS2) */
#define NSP_V20 37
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
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V6];
} SongV6;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][20];
    int gp[14];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V15];
} SongV7;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V12];
    int gp[16];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V15];
} SongV8;
typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V12];
    int gp[22];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V15];
} SongV10;
typedef struct { /* JDR11 and JDR12: the song before SP_VOICE */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V12];
    int gp[27];
    int lfo[NLFO_V20][NLP];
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
    int lfo[NLFO_V20][NLP];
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
    int lfo[NLFO_V20][NLP];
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
    int lfo[NLFO_V20][NLP];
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
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V20];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV16;

typedef struct { /* JDR17: the song before the MIDI clock settings */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V18];
    int gp[32];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V20];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV17;

typedef struct { /* JDR19: the song before the rings' motion */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V19];
    int gp[NGP_V20];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V20];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV19;

typedef struct { /* JDR18: the song before the new rates and ACCENT */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V18];
    int gp[NGP_V20];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V20];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV18;

typedef struct { /* JDR20: the last raw song, before JDS2 */
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP_V20];
    int gp[NGP_V20];
    int lfo[NLFO_V20][NLP];
    int fx[NFX_V20];
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
} SongV20;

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
    engine_tuning_changed();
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
    memcpy(s->lfo, o->lfo, sizeof o->lfo);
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
        memcpy(s->lfo, o->lfo, sizeof o->lfo);                                                                         \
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
FROM_V1X(from_v20, SongV20)

/* what a snapshot holds of a string: its sound and mix, not its note or its rings */
int snap_param(int p)
{
    return p != SP_NOTE && p != SP_FINE && !(p >= SP_PON && p <= SP_RATE) && p != SP_PCHANCE && p != SP_BCHANCE &&
           !(p >= SP_PPHASE && p <= SP_BLEN);
}

static void from_v12(Song *s, const SongV12 *o)
{
    fill_default(s);
    memcpy(s->on, o->on, sizeof s->on);
    for (int i = 0; i < NS; i++)
        memcpy(s->sp[i], o->sp[i], sizeof o->sp[i]);
    memcpy(s->gp, o->gp, sizeof o->gp);
    memcpy(s->lfo, o->lfo, sizeof o->lfo);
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
    memcpy(s->lfo, o->lfo, sizeof o->lfo);
    memcpy(s->fx, o->fx, sizeof o->fx);
}

static void from_v8(Song *s, const SongV8 *o)
{
    fill_default(s); /* every voice a string */
    memcpy(s->on, o->on, sizeof s->on);
    for (int i = 0; i < NS; i++)
        memcpy(s->sp[i], o->sp[i], sizeof o->sp[i]);
    memcpy(s->gp, o->gp, sizeof o->gp);
    memcpy(s->lfo, o->lfo, sizeof o->lfo);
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
    memcpy(s->lfo, o->lfo, sizeof o->lfo);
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
    memcpy(s->lfo, o->lfo, sizeof o->lfo);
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
    memcpy(s->lfo, o.lfo, sizeof o.lfo);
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
    memcpy(s->lfo, o.lfo, sizeof o.lfo);
    memcpy(s->fx, o.fx, sizeof s->fx);
    return 1;
}

/* read a song file of any version into s, checked and clamped */
/* ------------------------------------------------------------ the song file (JDS2)
 *
 * "JDS2", then chunks, each a four-letter id, its length in bytes (uint32) and that many bytes, little
 * endian. A reader starts from the defaults, takes the chunks it knows and skips the rest, and keeps the
 * default for any value a chunk doesn't carry: a newer song opens in an older build (without what it
 * doesn't know), and a new setting needs no new magic or frozen copy of the song, only its place at the
 * end of its list (the enums in engine.h only ever grow at the end). Where a new setting's default would
 * change how an older song sounds, set it in song_from_mem from the count the chunk carries (as the
 * fix-ups for the raw songs below do by their magic).
 *   ON  : NS int32, each string on
 *   SP  : int32 w (settings a string), then NS x w int32
 *   GP  : int32 each global setting       LFO : int32 w, then NLFO x w int32       FX  : int32 each effect
 *   PROG: int32 n, pos, then n x (NS notes, NS fines) int32    PNAM: n x 24 bytes, the chords' names
 *   SNAP: int32 has A, has B, w, nf, then for A and B: NS x w string settings and nf effects (only
 *         written once a snapshot is stored)
 *   TUNE: int32 n, period, style, then n notes (tuning.c), the song's own tuning, if it has one    TNAM: its name
 * The raw songs before it (JDR3 .. JDR20, the Song struct as it was) are still read. */
#define TAG(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define JDS2 TAG('J', 'D', 'S', '2')

static unsigned char *put_u32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v, p[1] = (unsigned char)(v >> 8), p[2] = (unsigned char)(v >> 16), p[3] = (unsigned char)(v >> 24);
    return p + 4;
}
static uint32_t get_u32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

typedef struct {
    unsigned char *p, *end;
    int over;
} Out;
static void out_bytes(Out *o, const void *b, size_t n)
{
    if (o->over || (size_t)(o->end - o->p) < n) {
        o->over = 1;
        return;
    }
    memcpy(o->p, b, n);
    o->p += n;
}
static void out_u32(Out *o, uint32_t v)
{
    unsigned char b[4];
    put_u32(b, v);
    out_bytes(o, b, 4);
}
/* a chunk of int32s: the id, then the values (head values first, then n from v) */
static void out_ints(Out *o, uint32_t id, const int *head, int nh, const int *v, int n)
{
    out_u32(o, id);
    out_u32(o, (uint32_t)(nh + n) * 4);
    for (int i = 0; i < nh; i++)
        out_u32(o, (uint32_t)head[i]);
    for (int i = 0; i < n; i++)
        out_u32(o, (uint32_t)v[i]);
}

size_t song_to_mem(const Song *g, void *buf, size_t cap)
{
    Out o = {buf, (unsigned char *)buf + cap, 0};
    out_u32(&o, JDS2);
    out_ints(&o, TAG('O', 'N', ' ', ' '), NULL, 0, g->on, NS);
    int w = NSP;
    out_ints(&o, TAG('S', 'P', ' ', ' '), &w, 1, &g->sp[0][0], NS * NSP);
    out_ints(&o, TAG('G', 'P', ' ', ' '), NULL, 0, g->gp, NGP);
    w = NLP;
    out_ints(&o, TAG('L', 'F', 'O', ' '), &w, 1, &g->lfo[0][0], NLFO * NLP);
    out_ints(&o, TAG('F', 'X', ' ', ' '), NULL, 0, g->fx, NFX);
    int n = g->prog_n < 0 ? 0 : g->prog_n > NPROG ? NPROG : g->prog_n, hd[2] = {n, g->prog_pos};
    int pv[NPROG * NS * 2];
    for (int k = 0; k < n; k++)
        for (int i = 0; i < NS; i++)
            pv[k * NS * 2 + i] = g->prog_note[k][i], pv[k * NS * 2 + NS + i] = g->prog_fine[k][i];
    out_ints(&o, TAG('P', 'R', 'O', 'G'), hd, 2, pv, n * NS * 2);
    out_u32(&o, TAG('P', 'N', 'A', 'M'));
    out_u32(&o, (uint32_t)n * 24);
    for (int k = 0; k < n; k++) {
        char nm[24] = {0};
        memcpy(nm, g->prog_name[k], sizeof nm - 1);
        out_bytes(&o, nm, sizeof nm);
    }
    if (g->snap_has[0] || g->snap_has[1]) {
        int sh[4] = {g->snap_has[0], g->snap_has[1], NSP, NFX};
        out_u32(&o, TAG('S', 'N', 'A', 'P'));
        out_u32(&o, (uint32_t)(4 + 2 * (NS * NSP + NFX)) * 4);
        for (int i = 0; i < 4; i++)
            out_u32(&o, (uint32_t)sh[i]);
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < NS; i++)
                for (int p = 0; p < NSP; p++)
                    out_u32(&o, (uint32_t)g->snap_sp[k][i][p]);
            for (int p = 0; p < NFX; p++)
                out_u32(&o, (uint32_t)g->snap_fx[k][p]);
        }
    }
    if (g->own.n) {
        int th[3] = {g->own.n, g->own.period, g->own.style};
        out_ints(&o, TAG('T', 'U', 'N', 'E'), th, 3, g->own.c, clampi(g->own.n, 0, TUNING_MAX));
        out_u32(&o, TAG('T', 'N', 'A', 'M'));
        out_u32(&o, sizeof g->own.name);
        out_bytes(&o, g->own.name, sizeof g->own.name);
    }
    return o.over ? 0 : (size_t)(o.p - (unsigned char *)buf);
}

/* JDS2 into s (from the defaults); 0 if it isn't one, or is cut short */
static int from_jds2(Song *s, const unsigned char *b, size_t got)
{
    if (got < 4 || get_u32(b) != JDS2)
        return 0;
    fill_default(s);
    s->prog_n = s->prog_pos = 0;
    size_t at = 4;
    int seen = 0;
    while (at < got) {
        if (got - at < 8)
            return 0;
        uint32_t id = get_u32(b + at), len = get_u32(b + at + 4);
        at += 8;
        if (len > got - at)
            return 0;
        const unsigned char *c = b + at;
        int n = (int)(len / 4);
#define V(i) ((int)get_u32(c + 4 * (size_t)(i)))
        if (id == TAG('O', 'N', ' ', ' '))
            for (int i = 0; i < NS && i < n; i++)
                s->on[i] = V(i);
        else if (id == TAG('S', 'P', ' ', ' ') && n >= 1) {
            int w = V(0);
            for (int i = 0; i < NS && w > 0 && 1 + (i + 1) * w <= n; i++)
                for (int p = 0; p < NSP && p < w; p++)
                    s->sp[i][p] = V(1 + i * w + p);
            seen |= 1;
        }
        else if (id == TAG('G', 'P', ' ', ' ')) {
            for (int p = 0; p < NGP && p < n; p++)
                s->gp[p] = V(p);
            seen |= 2;
        }
        else if (id == TAG('L', 'F', 'O', ' ') && n >= 1) {
            int w = V(0);
            for (int l = 0; l < NLFO && w > 0 && 1 + (l + 1) * w <= n; l++)
                for (int p = 0; p < NLP && p < w; p++)
                    s->lfo[l][p] = V(1 + l * w + p);
        }
        else if (id == TAG('F', 'X', ' ', ' '))
            for (int p = 0; p < NFX && p < n; p++)
                s->fx[p] = V(p);
        else if (id == TAG('P', 'R', 'O', 'G') && n >= 2) {
            int k = V(0);
            k = k < 0 ? 0 : k > NPROG ? NPROG : k;
            if (2 + k * NS * 2 > n)
                k = (n - 2) / (NS * 2);
            s->prog_n = k, s->prog_pos = V(1);
            for (int j = 0; j < k; j++)
                for (int i = 0; i < NS; i++)
                    s->prog_note[j][i] = V(2 + j * NS * 2 + i), s->prog_fine[j][i] = V(2 + j * NS * 2 + NS + i);
        }
        else if (id == TAG('S', 'N', 'A', 'P') && n >= 4) {
            int w = V(2), nf = V(3), at2 = 4; /* each snapshot: NS x w string settings, then nf effects */
            if (w > 0 && nf >= 0 && 4 + 2 * (NS * w + nf) <= n)
                for (int k = 0; k < 2; k++) {
                    s->snap_has[k] = V(k) != 0;
                    memcpy(s->snap_sp[k], s->sp, sizeof s->sp); /* what it doesn't carry: as the song */
                    memcpy(s->snap_fx[k], s->fx, sizeof s->fx);
                    for (int i = 0; i < NS; i++, at2 += w)
                        for (int p = 0; p < NSP && p < w; p++)
                            s->snap_sp[k][i][p] = V(at2 + p);
                    for (int p = 0; p < NFX && p < nf; p++)
                        s->snap_fx[k][p] = V(at2 + p);
                    at2 += nf;
                }
        }
        else if (id == TAG('T', 'U', 'N', 'E') && n >= 3) {
            s->own.n = V(0), s->own.period = V(1), s->own.style = V(2);
            for (int i = 0; i < TUNING_MAX && i < s->own.n && 3 + i < n; i++)
                s->own.c[i] = V(3 + i);
        }
        else if (id == TAG('T', 'N', 'A', 'M'))
            memcpy(s->own.name, c, len < sizeof s->own.name ? len : sizeof s->own.name - 1);
        else if (id == TAG('P', 'N', 'A', 'M'))
            for (int k = 0; k < NPROG && (size_t)(k + 1) * 24 <= len; k++)
                memcpy(s->prog_name[k], c + (size_t)k * 24, 24);
#undef V
        at += len;
    }
    s->magic = SONG_MAGIC;
    return seen == 3; /* a song has at least its strings and its globals */
}

/* a song from a file's bytes, either kind, brought up to now and every value in range */
int song_from_mem(const void *data, size_t got, Song *out)
{
    const unsigned char *buf = data;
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
    uint32_t magic = 0;
    if (got >= sizeof magic)
        memcpy(&magic, buf, sizeof magic);
    if (from_jds2(&s, buf, got))
        magic = SONG_MAGIC;
    else if (magic == SONG_MAGIC && got == sizeof(SongV20)) {
        SongV20 o20;
        memcpy(&o20, buf, sizeof o20);
        from_v20(&s, &o20);
    }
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
    for (int k = 0; k < 2; k++) {
        s.snap_has[k] = s.snap_has[k] != 0;
        if (!s.snap_has[k]) { /* unset: nothing in it */
            memset(s.snap_sp[k], 0, sizeof s.snap_sp[k]);
            memset(s.snap_fx[k], 0, sizeof s.snap_fx[k]);
            continue;
        }
        for (int i = 0; i < NS; i++)
            for (int p = 0; p < NSP; p++)
                s.snap_sp[k][i][p] = clampi(s.snap_sp[k][i][p], sparams[p].min, sparams[p].max);
        for (int p = 0; p < NFX; p++)
            s.snap_fx[k][p] = clampi(s.snap_fx[k][p], fparams[p].min, fparams[p].max);
    }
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
    if (!engine_tuning_ok(&s.own)) {
        memset(&s.own, 0, sizeof s.own);
        if (s.gp[GP_SCALE] == SCALE_OWN)
            s.gp[GP_SCALE] = 0;
    }
    for (size_t i = 0; i < sizeof s.own.name; i++) /* text the screen can show, and its end */
        if (s.own.name[i] && (s.own.name[i] < ' ' || s.own.name[i] > '~'))
            s.own.name[i] = '-';
    s.own.name[sizeof s.own.name - 1] = 0;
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

#define SONG_FILE_MAX (1 << 20)
static int song_read(const char *path, Song *out)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    unsigned char *buf = malloc(SONG_FILE_MAX);
    size_t got = buf ? fread(buf, 1, SONG_FILE_MAX, f) : 0;
    fclose(f);
    int ok = buf && got < SONG_FILE_MAX && song_from_mem(buf, got, out);
    free(buf);
    return ok;
}

int song_peek(const char *path, Song *out) { return song_read(path, out); }

int song_load(const char *path)
{
    Song s;
    if (!song_read(path, &s))
        return 0;
    song = s;
    engine_tuning_changed();
    bpm_f = (float)song.gp[GP_BPM];
    name_standing();
    return 1;
}

/* the folder too, so the rename itself is kept */
static void sync_dir(const char *path)
{
    char d[512];
    snprintf(d, sizeof d, "%s", path);
    char *sl = strrchr(d, '/');
    if (sl)
        *sl = 0;
    else
        snprintf(d, sizeof d, ".");
    int fd = open(d, O_RDONLY);
    if (fd >= 0) {
        fsync(fd);
        close(fd);
    }
}

int song_save(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return 0;
    static unsigned char buf[sizeof song * 2];
    size_t n = song_to_mem(&song, buf, sizeof buf);
    int ok = n && fwrite(buf, 1, n, f) == n;
    /* on the card before it takes the old one's place, so a power cut leaves one or the other whole */
    ok &= fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok &= fclose(f) == 0;
    ok = ok && rename(tmp, path) == 0;
    if (ok)
        sync_dir(path);
    else
        remove(tmp);
    return ok;
}

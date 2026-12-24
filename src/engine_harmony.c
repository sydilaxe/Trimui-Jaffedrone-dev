/* The chords: what SELECT and CHANGES play next in each scale's style, the progression memory, EVOLVE, and
 * the sympathetic strings' tuning. */
#include "engine_int.h"

/* ------------------------------------------------------- progressions */

int ch_root, ch_prev = -1, ch_away, ch_kind; /* ST_CHORD state */
static char chord_nm[48] = "";
#define NHIST 6
static char chord_hist[NHIST][48];
const char *engine_chord_name(void) { return chord_nm; }
const char *engine_chord_history(int i) { return i == 0 ? chord_nm : i < NHIST ? chord_hist[i] : ""; }

/* each string keeps to its own register (cents from the root) */
static const float reg_center[NS] = {-1200.f, 0.f, 700.f, 1200.f, 1900.f};
#define REG_HALF 800.f

static int clamp_deg(int d) { return d < -24 ? -24 : d > 24 ? 24 : d; }

int nearest_degree(const Scale *sc, float cents)
{
    int best = 0;
    float bd = 1e9f;
    for (int d = -24; d <= 24; d++) {
        float e = fabsf(deg_cents(sc, d) - cents);
        if (e < bd)
            bd = e, best = d;
    }
    return best;
}

void chords_home(void)
{
    ch_root = ch_away = 0;
    ch_prev = -1;
    name_standing();
}

void engine_set_scale(int sc)
{
    if (sc < 0 || sc > SCALE_OWN || (sc == SCALE_OWN && !song.own.n))
        return;
    const Scale *from = cur_scale(), *to = sc == SCALE_OWN ? &own_scale : &scales[sc];
    for (int s = 0; s < NS; s++)
        song.sp[s][SP_NOTE] = nearest_degree(to, deg_cents(from, song.sp[s][SP_NOTE]));
    song.gp[GP_SCALE] = sc;
    chords_home();
}

static int pick_weighted(const int *w, int n)
{
    int tot = 0;
    for (int i = 0; i < n; i++)
        tot += w[i];
    int r = (int)(xr() % (unsigned)tot);
    for (int i = 0; i < n; i++)
        if ((r -= w[i]) < 0)
            return i;
    return 0;
}

/* the degrees chords are built from: the scale's own, or in EQUAL (and a tuning of 12 notes) the mode
 * MODE asks for */
static const int modes12[NMODAL][7] = {{0, 2, 3, 5, 7, 9, 10}, {0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 9, 10},
                                       {0, 1, 3, 5, 7, 8, 10}, {0, 2, 4, 6, 7, 9, 11}, {0, 2, 4, 5, 7, 9, 10},
                                       {0, 2, 3, 5, 7, 8, 10}, {0, 1, 3, 5, 6, 8, 10}};
int engine_scale_modal(void)
{
    return song.gp[GP_SCALE] == 0 || (song.gp[GP_SCALE] == SCALE_OWN && own_scale.n == 12);
}
static const int *harm_list(const Scale *sc, int *m)
{
    if (engine_scale_modal()) {
        *m = 7;
        return modes12[song.gp[GP_MODALITY]];
    }
    *m = sc->nh ? sc->nh : sc->n;
    return sc->nh ? sc->harm : NULL;
}
static int harm_m(const Scale *sc)
{
    int m;
    harm_list(sc, &m);
    return m;
}

/* the scale degree (0..n-1) of harmony degree h */
static int harm_pc(const Scale *sc, int h)
{
    int m;
    const int *hl = harm_list(sc, &m);
    h = fmod_i(h, m);
    return hl ? hl[h] : h;
}

/* the degree nearest a target pitch among those whose degree class is in pcs */
static int voice(const Scale *sc, const int *pcs, int npc, const int *used, float target, float center, float rnd)
{
    int best = 0;
    float bc = 1e9f;
    for (int d = -24; d <= 24; d++) {
        float c = deg_cents(sc, d);
        if (fabsf(c - center) > REG_HALF)
            continue;
        int pc = fmod_i(d, sc->n), k;
        for (k = 0; k < npc && pcs[k] != pc; k++)
            ;
        if (k == npc)
            continue;
        float cost = fabsf(c - target) + (used ? 450.f * used[k] : 0.f) + rnd * frand();
        if (cost < bc)
            bc = cost, best = d;
    }
    return best;
}

static void name_add(const char *t)
{
    size_t l = strlen(chord_nm);
    snprintf(chord_nm + l, sizeof chord_nm - l, "%s%s", l ? " " : "", t);
}

static void deg_name_noct(const Scale *sc, int pc, char *b, int n)
{
    if (sc->deg[0]) {
        snprintf(b, n, "%s", sc->deg[pc]);
        return;
    }
    int mi = song.gp[GP_ROOT] + (int)floorf(sc->cents[pc] / 100.f + 0.5f);
    snprintf(b, n, "%s", note_names[mi % 12]);
}

/* how many notes of the triad on harmony degree c are sounding now */
static int shared_tones(const Scale *sc, int c)
{
    int t[3] = {harm_pc(sc, c), harm_pc(sc, c + 2), harm_pc(sc, c + 4)}, n = 0;
    for (int k = 0; k < 3; k++)
        for (int s = 0; s < NS; s++)
            if (song.on[s] && fmod_i(song.sp[s][SP_NOTE], sc->n) == t[k]) {
                n++;
                break;
            }
    return n;
}

static void next_chord_harmony(const Scale *sc)
{
    int m = harm_m(sc);
    /* root motion: by fourth and fifth most, then by third and step; the
     * longer it has been away from home, the likelier it returns */
    /* MOTION: calm, common-tone moves (low) .. bold ones (high); HOME
     * scales the pull back to the tonic */
    float mo = song.gp[GP_MOTION] / 100.f, home = song.gp[GP_HOME] / 50.f;
    static const int off7[7] = {3, 4, 1, -1, 2, -2, 5}, off5[4] = {1, -1, 2, -2};
    int w7[7], w5[4];
    for (int i = 0; i < 7; i++) {
        /* fourths and fifths always; thirds (two common tones) when calm;
         * steps and the far move when bold */
        float w = i < 2 ? 3.f : i < 4 ? 0.5f + 3.f * mo : i < 6 ? 3.5f - 2.f * mo : 2.f * mo;
        w7[i] = 1 + (int)(w * 4.f);
    }
    for (int i = 0; i < 4; i++)
        w5[i] = 1 + (int)(4.f * (i < 2 ? 1.6f - mo : 0.4f + mo));
    /* RELATE: the next chord keeps at least this many of the notes now
     * sounding, so every change grows out of the one before */
    int need = song.gp[GP_RELATE];
    int next = ch_root, best = -1, best_c = -1;
    if (ch_root != 0 && ch_away >= 2 && frand() < 0.15f * ch_away * home && shared_tones(sc, 0) >= need)
        next = 0;
    else {
        for (int tries = 0; tries < 24; tries++) {
            int c = m >= 7 ? fmod_i(ch_root + off7[pick_weighted(w7, 7)], m)
                           : fmod_i(ch_root + off5[pick_weighted(w5, 4)], m);
            if (c == ch_root || (c == ch_prev && tries < 12))
                continue;
            int sh = shared_tones(sc, c);
            if (sh > best_c)
                best_c = sh, best = c;
            if (sh >= need) {
                best = c;
                break;
            }
        }
        next = best >= 0 ? best : fmod_i(ch_root + 3, m);
    }
    ch_prev = ch_root;
    ch_root = next;
    ch_away = ch_root ? ch_away + 1 : 0;
    float r = frand();
    float co = song.gp[GP_COLOR] / 100.f; /* COLOR 45: about 1 in 7 sus, 1 in 3 sevenths */
    ch_kind = m < 6 ? 0 : r < 0.33f * co ? 2 : r < 1.1f * co ? 1 : 0; /* triad, seventh, sus */

    int tones[4], nt = 3;
    tones[0] = harm_pc(sc, ch_root);
    if (ch_kind == 2) {
        tones[1] = harm_pc(sc, ch_root + 3);
        tones[2] = harm_pc(sc, ch_root + 4);
    }
    else {
        tones[1] = harm_pc(sc, ch_root + 2);
        tones[2] = harm_pc(sc, ch_root + 4);
        if (ch_kind == 1)
            tones[nt++] = harm_pc(sc, ch_root + 6);
    }

    /* bass: the root, or (sometimes) hold the old bass as a pedal or an
     * inversion when it belongs to the new chord */
    int old_bass = fmod_i(song.sp[0][SP_NOTE], sc->n), keep = 0;
    for (int k = 0; k < nt; k++)
        keep |= tones[k] == old_bass;
    if (!(keep && frand() < 0.25f))
        song.sp[0][SP_NOTE] = voice(sc, tones, 1, NULL, reg_center[0], reg_center[0], 0.f);
    /* upper strings: each to the nearest chord tone, spreading over the
     * chord so every tone sounds */
    int used[4] = {0};
    for (int k = 0; k < nt; k++)
        used[k] = tones[k] == fmod_i(song.sp[0][SP_NOTE], sc->n);
    for (int s = 1; s < NS; s++) {
        float cur = deg_cents(sc, song.sp[s][SP_NOTE]);
        int d = voice(sc, tones, nt, used, cur, reg_center[s], 80.f);
        song.sp[s][SP_NOTE] = d;
        int pc = fmod_i(d, sc->n);
        for (int k = 0; k < nt; k++)
            if (tones[k] == pc)
                used[k]++;
    }
    for (int s = 0; s < NS; s++)
        song.sp[s][SP_FINE] = song.gp[GP_KEYLOCK] ? 0 : (int)(fnoise() * (sc->n == 12 ? 8.f : 2.f)); /* locked: exact */

    /* name: a roman numeral in seven-tone scales, else the root's name */
    char t[12];
    chord_nm[0] = 0;
    if (m == 7) {
        static const char *const up[7] = {"I", "II", "III", "IV", "V", "VI", "VII"};
        static const char *const lo[7] = {"i", "ii", "iii", "iv", "v", "vi", "vii"};
        float third = fmodf(sc->cents[tones[1]] - sc->cents[tones[0]] + sc_period(sc), sc_period(sc));
        snprintf(t, sizeof t, "%s%s", ch_kind == 2 || third > 350.f ? up[ch_root] : lo[ch_root],
                 ch_kind == 1 ? "7" : ch_kind == 2 ? "sus" : "");
    }
    else {
        deg_name_noct(sc, tones[0], t, sizeof t);
        if (ch_kind == 1)
            strcat(t, "7");
    }
    name_add(t);
}

static void next_chord_raga(const Scale *sc)
{
    /* tanpura: Sa low, and Pa (Ma if there is no Pa) below the middle Sa */
    int pa = -1, ma = -1;
    for (int i = 0; i < sc->n; i++) {
        if (fabsf(sc->cents[i] - 701.96f) < 20.f)
            pa = i;
        if (fabsf(sc->cents[i] - 498.04f) < 20.f)
            ma = i;
    }
    int second = pa >= 0 ? pa : ma >= 0 ? ma : 0;
    song.sp[0][SP_NOTE] = -sc->n;
    song.sp[1][SP_NOTE] = second - sc->n;
    song.sp[0][SP_FINE] = song.sp[1][SP_FINE] = 0;
    /* the upper strings wander a step or two; at least one moves, and no two
     * land on the same degree */
    /* MOTION: how far a voice may step (1 .. 3 degrees); HOME: the chance a
     * moving voice settles on Sa or the tanpura's second note instead */
    int reach = 1 + (int)(song.gp[GP_MOTION] / 40.f);
    float home = song.gp[GP_HOME] / 100.f * 0.4f;
    int moved = 0, hold = song.gp[GP_RELATE], held_mask = 0; /* RELATE: voices that stay */
    while (hold-- > 0)
        held_mask |= 1 << (2 + xr() % (NS - 2));
    for (int s = 2; s < NS; s++) {
        int cur = song.sp[s][SP_NOTE], d = cur;
        if ((held_mask & (1 << s)) && s != NS - 1)
            continue;
        for (int tries = 0; tries < 12; tries++) {
            int st = (int)(xr() % (unsigned)(2 * reach + 1)) - reach;
            d = clamp_deg(cur + st);
            if (frand() < home) {
                int o = fdiv(cur, sc->n), pc = frand() < 0.5f ? 0 : second;
                d = clamp_deg(o * sc->n + pc + (abs(o * sc->n + pc - cur) > abs(o * sc->n + pc + sc->n - cur) ? sc->n : 0));
            }
            if (s == NS - 1 && !moved && d == cur)
                continue;
            if (fabsf(deg_cents(sc, d) - reg_center[s]) > REG_HALF)
                continue;
            int dup = 0;
            for (int o = 2; o < s; o++)
                dup |= song.sp[o][SP_NOTE] == d;
            if (!dup)
                break;
        }
        if (fabsf(deg_cents(sc, d) - reg_center[s]) > REG_HALF)
            d = nearest_degree(sc, reg_center[s]);
        moved |= d != cur;
        song.sp[s][SP_NOTE] = d;
        song.sp[s][SP_FINE] = song.gp[GP_KEYLOCK] ? 0 : (int)(fnoise() * 2.f);
    }
    char t[12];
    chord_nm[0] = 0;
    for (int s = 2; s < NS; s++) {
        engine_degree_name(song.sp[s][SP_NOTE], t, sizeof t);
        name_add(t);
    }
}

static void next_chord_gamelan(const Scale *sc)
{
    /* the block moves in parallel; kempyung is three keys up in five tones */
    static const int mv[5] = {1, -1, 2, -2, 3};
    int r = fmod_i(song.sp[1][SP_NOTE], sc->n), k = sc->n == 5 ? 3 : 4, nr = r;
    int span = 2 + (int)(song.gp[GP_MOTION] / 34.f); /* MOTION: steps only .. leaps */
    if (span > 5)
        span = 5;
    if (r != 0 && frand() < song.gp[GP_HOME] / 100.f * 0.35f)
        nr = 0; /* HOME: back to the first tone */
    if (song.gp[GP_RELATE] && nr == r) /* RELATE: move by kempyung so one tone stays */
        nr = fmod_i(r + (frand() < 0.5f ? k : -k), sc->n);
    while (nr == r)
        nr = fmod_i(r + mv[xr() % (unsigned)span], sc->n);
    int om = song.gp[GP_KEYLOCK] ? 0 : 2 + song.gp[GP_COLOR] / 12; /* COLOR: how widely the pair beats */
    song.sp[0][SP_NOTE] = nr - sc->n; /* gong */
    song.sp[1][SP_NOTE] = nr;
    song.sp[2][SP_NOTE] = nr + k;
    song.sp[3][SP_NOTE] = nr; /* the pair, tuned apart so they beat (ombak) */
    song.sp[4][SP_NOTE] = nr + k + (nr + k + sc->n > 24 ? 0 : sc->n); /* (a tuning of 11 or 12: no higher than NOTE goes) */
    song.sp[0][SP_FINE] = 0;
    song.sp[1][SP_FINE] = -om;
    song.sp[3][SP_FINE] = om;
    song.sp[2][SP_FINE] = -2;
    song.sp[4][SP_FINE] = 2;
    char t[12];
    chord_nm[0] = 0;
    deg_name_noct(sc, nr, t, sizeof t);
    name_add(t);
    deg_name_noct(sc, fmod_i(nr + k, sc->n), t, sizeof t);
    name_add(t);
}

/* a name for the chord as it stands, before any change */
void name_standing(void)
{
    const Scale *sc = cur_scale();
    char t[12];
    chord_nm[0] = 0;
    memset(chord_hist, 0, sizeof chord_hist);
    if (sc->style == ST_CHORD) {
        if (harm_m(sc) == 7)
            snprintf(t, sizeof t, "%s", sc->n == 12 ? "i" : "I");
        else
            deg_name_noct(sc, fmod_i(song.sp[0][SP_NOTE], sc->n), t, sizeof t);
        name_add(t);
        return;
    }
    for (int s = sc->style == ST_RAGA ? 2 : 1; s < (sc->style == ST_RAGA ? NS : 3); s++) {
        if (sc->style == ST_RAGA)
            engine_degree_name(song.sp[s][SP_NOTE], t, sizeof t);
        else
            deg_name_noct(sc, fmod_i(song.sp[s][SP_NOTE], sc->n), t, sizeof t);
        name_add(t);
    }
}

/* the next chord. The strings are not plucked: they keep ringing and slide
 * (or jump) to the new notes, see GLIDE. */
/* EVOLVE: a chord change may also nudge one string's rhythm: rotate a ring,
 * add or take away a pulse or a step, or (rarely) start or stop a bow ring */
static void evolve(void)
{
    float ev = song.gp[GP_EVOLVE] / 100.f;
    if (frand() >= ev)
        return;
    int s = (int)(xr() % NS), r = (int)(xr() % NRING);
    int *P = song.sp[s];
    if (!P[RING_P(r, 0)] && r == RING_BOW && frand() < 0.3f * ev) {
        P[SP_BON] = 1;
        return;
    }
    if (!P[RING_P(r, 0)])
        r = RING_PLUCK;
    int steps = P[RING_P(r, 1)], dir = frand() < 0.5f ? -1 : 1;
    float k = frand();
    if (k < 0.5f)
        P[RING_P(r, 3)] = fmod_i(P[RING_P(r, 3)] + dir, steps);
    else if (k < 0.85f)
        P[RING_P(r, 2)] = P[RING_P(r, 2)] + dir < 1 ? 1 : P[RING_P(r, 2)] + dir > steps ? steps : P[RING_P(r, 2)] + dir;
    else {
        int ns = steps + dir < 2 ? 2 : steps + dir > 8 ? 8 : steps + dir;
        P[RING_P(r, 1)] = ns;
        if (P[RING_P(r, 2)] > ns)
            P[RING_P(r, 2)] = ns;
        P[RING_P(r, 3)] %= ns;
    }
    if (r == RING_BOW && P[SP_BON] && frand() < 0.15f * ev)
        P[SP_BON] = 0; /* the bow holds again */
}

/* the progression memory: keep the chord now at step k */
static void prog_store(int k)
{
    for (int s = 0; s < NS; s++) {
        song.prog_note[k][s] = song.sp[s][SP_NOTE];
        song.prog_fine[k][s] = song.sp[s][SP_FINE];
    }
    snprintf(song.prog_name[k], sizeof song.prog_name[k], "%.23s", chord_nm[0] ? chord_nm : "-");
}

void engine_prog_mode(int mode)
{
    if (mode < 0 || mode >= NPROGMODE)
        return;
    if (mode == PROG_RECORD) { /* afresh, from the chord sounding now */
        song.prog_n = 1;
        song.prog_pos = 0;
        prog_store(0);
    }
    if (mode == PROG_PLAY)
        song.prog_pos = song.prog_n ? song.prog_n - 1 : 0; /* the next change starts at the first */
    song.gp[GP_PROG] = mode;
}

void engine_next_chord(void)
{
    const Scale *sc = cur_scale();
    char prev[48];
    memcpy(prev, chord_nm, sizeof prev);
    if (song.gp[GP_PROG] == PROG_PLAY && song.prog_n > 0) {
        /* the kept progression, in turn */
        int k = song.prog_pos = (song.prog_pos + 1) % song.prog_n;
        for (int s = 0; s < NS; s++) {
            song.sp[s][SP_NOTE] = song.prog_note[k][s];
            song.sp[s][SP_FINE] = song.gp[GP_KEYLOCK] ? 0 : song.prog_fine[k][s];
        }
        snprintf(chord_nm, sizeof chord_nm, "%s", song.prog_name[k]);
        for (int i = NHIST - 1; i > 1; i--)
            memcpy(chord_hist[i], chord_hist[i - 1], sizeof chord_hist[i]);
        memcpy(chord_hist[1], prev, sizeof prev);
        evolve();
        live.chords++;
        return;
    }
    switch (sc->style) {
    case ST_RAGA: next_chord_raga(sc); break;
    case ST_GAMELAN: next_chord_gamelan(sc); break;
    default: next_chord_harmony(sc); break;
    }
    for (int i = NHIST - 1; i > 1; i--)
        memcpy(chord_hist[i], chord_hist[i - 1], sizeof chord_hist[i]);
    memcpy(chord_hist[1], prev, sizeof prev);
    if (song.gp[GP_PROG] == PROG_RECORD && song.prog_n < NPROG)
        prog_store(song.prog_n++);
    evolve();
    live.chords++;
}

/* where the sympathetic strings sit, as degrees from the root, rising */
void symp_tune(const Scale *sc, int count)
{
    int base = song.fx[FX_SOCT] * sc->n, m = harm_m(sc);
    int mono = song.gp[GP_MODE] == MODE_MONO;
    /* the chord as it sounds: the strings' degree classes, bass first */
    int pcs[NS * 2], np = 0;
    for (int s = 0; s < NS; s++) {
        if (!song.on[s])
            continue;
        int pc = fmod_i(mono ? song.sp[0][SP_NOTE] : song.sp[s][SP_NOTE], sc->n), k;
        for (k = 0; k < np && pcs[k] != pc; k++)
            ;
        if (k == np)
            pcs[np++] = pc;
    }
    if (!np)
        pcs[np++] = 0;
    int chord = np;
    if (song.fx[FX_STUNE] == STUNE_CHORD9) /* add the scale tone above each chord tone */
        for (int k = 0; k < chord; k++) {
            int up = fmod_i(pcs[k] + (sc->n == 12 ? 2 : 1), sc->n), j;
            for (j = 0; j < np && pcs[j] != up; j++)
                ;
            if (j == np)
                pcs[np++] = up;
        }
    /* sort the classes upward from the bass */
    int b0 = pcs[0];
    for (int i = 1; i < np; i++)
        for (int j = i; j > 0 && fmod_i(pcs[j] - b0, sc->n) < fmod_i(pcs[j - 1] - b0, sc->n); j--) {
            int t = pcs[j];
            pcs[j] = pcs[j - 1];
            pcs[j - 1] = t;
        }
    int fifth = 0;
    for (int i = 0; i < sc->n; i++)
        if (fabsf(sc->cents[i] - 701.96f) < fabsf(sc->cents[fifth] - 701.96f))
            fifth = i;
    /* each tuning repeats within two octaves; a second pass over the same
     * pitches is detuned a few cents, as on a sitar's taraf */
    for (int k = 0; k < count; k++) {
        int d, per, layer;
        switch (song.fx[FX_STUNE]) {
        case STUNE_SCALE: per = m; break;
        case STUNE_DRONE: per = 2; break;
        case STUNE_FIFTHS: per = 7; break;
        default: per = np; break;
        }
        layer = k / per;
        symp_fine[k] = layer >= 2 ? ((layer & 1) ? 5.f : -5.f) * (layer / 2) : 0.f;
        int o = layer % 2, i = k % per;
        switch (song.fx[FX_STUNE]) {
        case STUNE_SCALE: d = base + o * sc->n + harm_pc(sc, i); break;
        case STUNE_DRONE: d = base + o * sc->n + (i ? fifth : 0); break;
        case STUNE_FIFTHS: {
            float c = fmodf(701.96f * i, 1200.f) + 1200.f * o;
            d = base + nearest_degree(sc, c);
            break;
        }
        default: { /* CHORD, CHORD+: the chord's classes, rising */
            int pc = pcs[i];
            d = base + o * sc->n + fmod_i(pc - b0, sc->n) + b0;
            if (b0 >= sc->n / 2)
                d -= sc->n;
            break;
        }
        }
        symp_deg[k] = clamp_deg(d);
    }
}

int engine_symp_degree(int k) { return k >= 0 && k < NSYMP ? symp_deg[k] : 0; }
float engine_symp_meter(int k) { return k >= 0 && k < NSYMP ? symp_pk[k] : 0.f; }
int engine_scale_n(void) { return cur_scale()->n; }
float engine_scale_period(void) { return sc_period(cur_scale()); }
float engine_scale_cents(int i) { return cur_scale()->cents[i]; }
void engine_pc_name(int pc, char *b, int n) { deg_name_noct(cur_scale(), pc, b, n); }


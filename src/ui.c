/* Jaffedrone UI. The look borrows from Norman Jaffe's houses: long sloping
 * rooflines, chamfered angular masses, cedar and sandstone against slate,
 * one copper edge catching the light. */
#include "ui_int.h"
#include "safefile.h"
#include "padnav.h"
#include "rec.h"
#include "wavrec.h"

#include <stddef.h>
#include "logo_data.h"

static void nop(void) {}
void (*ui_lock)(void) = nop;
void (*ui_unlock)(void) = nop;
int (*ui_midi_follows)(void);

const uint32_t scol[NS] = {0xc9a67c, 0xad7f61, 0xd9c3a0, 0x9fb7a4, 0x7f9aa6};
const char *const page_names[PAGE_COUNT] = {"PLAY", "RHYTHM", "SOUND", "COMPOSE", "MIX", "SONG", "MIDI"};
int page, cur_s;
int ring;  /* PLAY: the selected ring of the selected string */
int quiet; /* PLAY: the quiet view, strings and rings only */
int lanes; /* PLAY: the lanes, every ring as a line of hits in time (START + Y) */
static int bowing = -1; /* the string bowed by hand (R2 held) */
static void set_playmode(int latch);
int harm_s = -1; /* LATCH: the string sounding a harmonic while B, or L2 and R2, are held */
static int harm_both;   /* ... started by both shoulders: it ends when either lets go */
static int pluck_s; /* the string L2 (or START + L2) plays */
/* LATCH: the string R2 just bowed on or let go, and how it was before: used
 * for an edit (R2 + another button), R2 puts it back as it was */
static int r2_undo_s = -1, r2_undo_was;
static int start_used;  /* START took part in a page change */
/* some button drivers send a quick release and press while a button is
 * held: a bow survives a gap this short, and a pluck is not repeated */
static int bow_release_ms, l2_up_ms = -1000;
int held[BTN_COUNT];
/* brickio's shared controls: the repeats' pace (the D-pad steady, X / B faster the longer they're held, bigger steps
 * after a while but never with L2 held) and L2 tapped alone (a pluck, on the settings pages) */
_Static_assert((int)BTN_UP == (int)PN_UP && (int)BTN_A == (int)PN_A && (int)BTN_L2 == (int)PN_L2 &&
                   (int)BTN_START == (int)PN_START, "Jaffedrone's buttons are padnav's, in its order");
static PadNav pad;
static int pad_ready;
int quit, changed, now_ms, toast_ms;
char toast[64];

static int wrap(int x, int n) { return ((x % n) + n) % n; }

/* ---------------------------------------------------------------- log
 * What the player does, for the log: every message shown is an event;
 * parameter changes are merged while a button repeats; presses, page time,
 * adjustments and hand playing are counted for the session summary. */
static const char *const btn_names[BTN_COUNT] = {"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y",
                                                 "L1", "R1", "L2", "R2", "SELECT", "START", "MENU"};
static int presses[BTN_COUNT], page_ms[8], hand_plucks, hand_bow_ms, bow_start_ms, chords_seen;
static uint32_t last_chords;
static Adj adj[NADJ];
static int nadj;
static char pend_name[32];
static int pend_from, pend_to, pend_ms = -1;

static void count_adjust(const char *name)
{
    for (int i = 0; i < nadj; i++)
        if (!strcmp(adj[i].name, name)) {
            adj[i].n++;
            return;
        }
    if (nadj < NADJ) {
        snprintf(adj[nadj].name, sizeof adj[nadj].name, "%s", name);
        adj[nadj++].n = 1;
    }
}

static void flush_param(void)
{
    if (pend_ms < 0)
        return;
    jdlog("param %s %d -> %d", pend_name, pend_from, pend_to);
    pend_ms = -1;
}

/* a parameter moved; repeats of the same one merge into one line */
static void log_param(const char *name, int from, int to)
{
    count_adjust(name);
    if (pend_ms >= 0 && strcmp(pend_name, name))
        flush_param();
    if (pend_ms < 0) {
        snprintf(pend_name, sizeof pend_name, "%s", name);
        pend_from = from;
    }
    pend_to = to;
    pend_ms = 0;
}

void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(toast, sizeof toast, fmt, ap);
    va_end(ap);
    toast_ms = 1400;
    jdlog("%s", toast);
}

void ui_summary(void (*out)(const char *line))
{
    char l[160];
    int n = 0;
    flush_param();
    n = snprintf(l, sizeof l, "presses:");
    for (int b = 0; b < BTN_COUNT; b++)
        if (presses[b] && n < (int)sizeof l - 16)
            n += snprintf(l + n, sizeof l - n, " %s %d", btn_names[b], presses[b]);
    out(l);
    n = snprintf(l, sizeof l, "time on pages:");
    for (int p = 0; p < PAGE_COUNT; p++)
        n += snprintf(l + n, sizeof l - n, " %s %.0f s", page_names[p], page_ms[p] / 1000.0);
    out(l);
    /* the five most adjusted */
    n = snprintf(l, sizeof l, "most adjusted:");
    for (int k = 0; k < 5; k++) {
        int best = -1;
        for (int i = 0; i < nadj; i++)
            if (adj[i].n > 0 && (best < 0 || adj[i].n > adj[best].n))
                best = i;
        if (best < 0)
            break;
        n += snprintf(l + n, sizeof l - n, " %s %d", adj[best].name, adj[best].n);
        adj[best].n = -adj[best].n; /* taken */
    }
    for (int i = 0; i < nadj; i++)
        adj[i].n = adj[i].n < 0 ? -adj[i].n : adj[i].n;
    out(l);
    snprintf(l, sizeof l, "hand: %d plucks or tongued notes, %.1f s bowed or blown; %d chord changes", hand_plucks,
             hand_bow_ms / 1000.0, chords_seen);
    out(l);
}

int splash_ms; /* the start-up screen, until a button or this runs out */
/* the self-update prompt (update.h): it covers the page once a newer release is found; the
 * sound goes on underneath. upd_ate: a press the prompt took, so its release is ignored too */
const UpdateStatus *upd;
static void (*upd_install)(void);
int upd_open, upd_asked, upd_ate[BTN_COUNT];

void ui_set_update(const UpdateStatus *status, void (*install)(void))
{
    upd = status;
    upd_install = install;
    upd_open = upd_asked = 0;
}

int ui_update_open(void) { return upd_open; }

/* the prompt's buttons: A updates (or tries again), B or MENU closes it */
static void update_action(int b)
{
    int st = upd->state;
    if (st == UP_INSTALLING || st == UP_INSTALLED)
        return;
    if (b == BTN_A && (st == UP_AVAILABLE || st == UP_FAILED)) {
        jdlog("update: installing v%s", upd->latest);
        upd_install();
    }
    else if (b == BTN_B || b == BTN_MENU) {
        upd_open = 0;
        if (st == UP_AVAILABLE)
            say("V%s IS OFFERED AGAIN NEXT TIME", upd->latest);
    }
}
void ui_init(void) { splash_ms = 2500; }
int ui_selected_string(void) { return cur_s; }
int ui_scrub_ring(int moved)
{
    if (page != PAGE_PLAY || !held[BTN_START] || latch_on() || splash_ms > 0)
        return -1;
    if (moved) /* (START let go then is no tap: the drone goes on) */
        start_used = 1;
    return ring;
}
int ui_lanes(void) { return lanes; }
int ui_page(void) { return page; }
int ui_splash_showing(void) { return splash_ms > 0; }

/* the Brick Pro's right stick: up / down plays HARM, left / right the
 * SOUND control mapped to it (R3 on a SOUND row maps that row) */
int sticks_on, stick_p = SP_BRIGHT;
void ui_set_sticks(int on) { sticks_on = on; }
int ui_stick_param(void) { return stick_p; }
static int stick_mappable(int p) { return p >= SP_NOTE && p <= SP_BUZZ && p != SP_FINE && p != SP_LEVEL; }
void ui_set_stick_param(int p)
{
    if (stick_mappable(p))
        stick_p = p;
}
void ui_notice(const char *msg) { say("%s", msg); }

int bat_pct = -1, bat_chg;
void ui_set_battery(int pct, int charging)
{
    /* a word on screen as it falls past 15% and 5%, not charging */
    if (!charging && bat_pct > 15 && pct <= 15 && pct > 5)
        say("BATTERY %d%%", pct);
    if (!charging && bat_pct > 5 && pct <= 5)
        say("BATTERY %d%%: CHARGE SOON", pct);
    bat_pct = pct, bat_chg = charging;
}
int ui_quit_requested(void) { return quit; }
int ui_take_changed(void)
{
    int c = changed;
    changed = 0;
    return c;
}

/* ------------------------------------------------------------- controls */

static void set_scale(int sc)
{
    if (song.gp[GP_KEYLOCK]) {
        say("KEY LOCKED");
        return;
    }
    engine_set_scale(wrap(sc, SCALE_OWN + (song.own.n > 0))); /* the song's own comes last, if it has one */
    say("%s", engine_scale_name(song.gp[GP_SCALE]));
}

/* ---------------------------------------------------------------- cells
 *
 * The SOUND, COMPOSE and MIX pages are laid out as cells, each one
 * parameter; the d-pad moves to the nearest cell in its direction. */
Cell cells[MAXC];
int ncell, sel_cell[PAGE_COUNT];

/* a cell of one setting, or a pair: b on B / X, b2 on R2 + B / X */
static void cell2(int x, int y, int w, int h, int kind, int a, int b, int b2)
{
    if (ncell < MAXC)
        cells[ncell++] = (Cell){(short)x, (short)y, (short)w, (short)h, (short)kind, (short)a, (short)b, (short)b2};
}
static void cell(int x, int y, int w, int h, int kind, int a, int b) { cell2(x, y, w, h, kind, a, b, -1); }

Cell cell_half(const Cell *c, int second)
{
    Cell p = *c;
    if (second && p.b2 >= 0)
        p.b = p.b2;
    p.b2 = -1;
    return p;
}

const char *cell_name(const Cell *c)
{
    const ParamDef *d;
    if (c->kind == CK_S)
        return sparam_name(c->a, c->b);
    cell_ref(c, &d);
    return d->name;
}

/* a ring's setting (P STEPS, B STEPS) in words, where no heading says which ring */
const char *ring_words(const char *nm)
{
    static char b[24];
    if ((nm[0] != 'P' && nm[0] != 'B') || nm[1] != ' ')
        return nm;
    snprintf(b, sizeof b, "%s %s", nm[0] == 'P' ? "PLUCK" : "BOW", nm + 2);
    return b;
}
/* the same under RHYTHM's headings, which do */
const char *ring_short(const char *nm)
{
    return page == PAGE_RHYTHM && (nm[0] == 'P' || nm[0] == 'B') && nm[1] == ' ' ? nm + 2 : nm;
}

const Cell *sel(void)
{
    layout(page);
    return sel_cell[page] < ncell ? &cells[sel_cell[page]] : NULL;
}

const Cell *sel_part(void)
{
    static Cell p;
    const Cell *c = sel();
    if (!c)
        return NULL;
    p = cell_half(c, held[BTN_R2]);
    return &p;
}

/* SOUND: per-string tone above, the shared resonance below. Settings that belong together share a
 * cell: the first on B / X, the second on R2 + B / X (the note and its harmonic; how stiff and where it's
 * played: a wind's embouchure and vibrato, a struck voice's stretch and spot, a sung one's head and vowel; the grit: fold and buzz) */
static const int sound_rows[NSOUNDR][2] = {{SP_NOTE, SP_HARM}, {SP_BOW, -1},     {SP_DECAY, -1},
                                           {SP_BRIGHT, -1},    {SP_STIFF, SP_POS}, {SP_FOLD, SP_BUZZ}};
/* RHYTHM: RATE; the pluck ring (its pattern: pulses and steps; its turn: rotate now and PHASE, a turn
 * every so many bars; COMP); the bow ring (its time: B RATE and B LEN; pattern; turn); the groove
 * (SWING and its FEEL) and LOOSE */
static const int rhythm_rows[NRHY][2] = {{SP_RATE, -1},           {SP_PPULSES, SP_PSTEPS}, {SP_PROT, SP_PPHASE},
                                         {SP_COMP, -1},           {SP_BRATE, SP_BLEN},     {SP_BPULSES, SP_BSTEPS},
                                         {SP_BROT, SP_BPHASE},    {SP_SWING, SP_FEEL},     {SP_LOOSE, -1}};
/* the ring a RHYTHM row belongs to (A there switches it), or -1 */
int row_ring(int p)
{
    if ((p >= SP_PON && p <= SP_PROT) || p == SP_PPHASE || p == SP_COMP)
        return RING_PLUCK;
    if ((p >= SP_BON && p <= SP_BROT) || p == SP_BPHASE || p == SP_BRATE || p == SP_BLEN)
        return RING_BOW;
    return -1;
}
/* the rows' places: RATE, then the pluck ring, the bow ring and the groove, each under its heading (the rings' with
 * their patterns drawn in it) */
const int rhy_heads[3] = {1, 4, 7}, rhy_head_h[3] = {32, 32, 22};
int rhy_y(int r)
{
    int y = RHY_Y + r * RHY_RH;
    for (int h = 0; h < 3; h++)
        y += r >= rhy_heads[h] ? rhy_head_h[h] : 0;
    return y;
}
/* COMPOSE: the progression on the left, its controls on the right */
static const int comp_a[7] = {GP_SCALE, GP_ROOT, GP_MODE, GP_CHANGES, GP_CHANCE, GP_GLIDE, GP_BPM};
static const int comp_b[7] = {GP_MOTION, GP_HOME, GP_COLOR, GP_EVOLVE, GP_RELATE, GP_DRIFT, GP_SYNC};

/* R3 on SOUND: the selected row goes on the right stick's left / right */
int ui_stick_map(void)
{
    if (page != PAGE_SOUND || splash_ms > 0)
        return 0;
    const Cell *c = sel_part();
    if (!c || c->kind != CK_S)
        return 0;
    if (c->b == SP_HARM)
        say("HARM IS ALWAYS ON RIGHT STICK UP/DOWN");
    else if (!stick_mappable(c->b))
        say("%s CAN'T GO ON THE STICK", sparam_name(c->a, c->b));
    else {
        stick_p = c->b;
        say("RIGHT STICK <>: %s", sparam_name(c->a, c->b));
    }
    return 1;
}

/* ------------------------------------------------------------- undo
 * Each press that changes the song is kept as what it changed: the song's words before and after (the
 * song is ints, the chord names aside, and a diff of them is exact). Undo puts back only those, so a chord
 * change or EVOLVE that came meanwhile stays; quick repeats on the same control are one step. Main thread,
 * under ui_lock (as the press is); a copy and a compare of the song, a few microseconds a press. */
#define NUNDO 64
#define SONG_WORDS ((int)(sizeof(Song) / sizeof(int32_t)))
typedef struct {
    int key, ms, n;
    uint16_t *idx;
    int32_t *was, *now;
} Edit;
static Edit undo_st[NUNDO], redo_st[NUNDO];
static int nundo, nredo;
static Song undo_pre;
static int undo_quiet; /* an undo or redo itself: not recorded */

static void edit_free(Edit *e)
{
    free(e->idx), free(e->was), free(e->now);
    memset(e, 0, sizeof *e);
}

void undo_before(void) { undo_pre = song; }

/* what the press (key) changed since undo_before, as a step, or merged into the last one */
#define UNDO_TAP (1 << 30) /* taps in a row are one step, slow ones too */
void undo_after(int key)
{
    if (undo_quiet) {
        undo_quiet = 0;
        return;
    }
    const int32_t *a = (const int32_t *)&undo_pre, *b = (const int32_t *)&song;
    int n = 0;
    for (int i = 0; i < SONG_WORDS; i++)
        n += a[i] != b[i];
    Edit *top = nundo ? &undo_st[nundo - 1] : NULL;
    int again = top && top->key == key && now_ms - top->ms <= (key == UNDO_TAP ? 2000 : 800);
    if (!n) {
        if (again && key == UNDO_TAP)
            top->ms = now_ms; /* a tap that changed nothing: still tapping */
        return;
    }
    if (again) { /* the same control again, at once: one step */
        int m = top->n;
        for (int i = 0; i < SONG_WORDS; i++) {
            if (a[i] == b[i])
                continue;
            int k = 0;
            while (k < m && top->idx[k] != i)
                k++;
            if (k < m)
                top->now[k] = b[i];
            else {
                top->idx = realloc(top->idx, sizeof *top->idx * (m + 1));
                top->was = realloc(top->was, sizeof *top->was * (m + 1));
                top->now = realloc(top->now, sizeof *top->now * (m + 1));
                top->idx[m] = (uint16_t)i, top->was[m] = a[i], top->now[m] = b[i];
                m++;
            }
        }
        top->n = m, top->ms = now_ms;
    }
    else {
        if (nundo == NUNDO) { /* the oldest goes */
            edit_free(&undo_st[0]);
            memmove(undo_st, undo_st + 1, sizeof undo_st[0] * (NUNDO - 1));
            memset(&undo_st[NUNDO - 1], 0, sizeof undo_st[0]);
            nundo--;
        }
        Edit *e = &undo_st[nundo++];
        e->key = key, e->ms = now_ms, e->n = n;
        e->idx = malloc(sizeof *e->idx * n), e->was = malloc(sizeof *e->was * n), e->now = malloc(sizeof *e->now * n);
        for (int i = 0, k = 0; i < SONG_WORDS; i++)
            if (a[i] != b[i])
                e->idx[k] = (uint16_t)i, e->was[k] = a[i], e->now[k] = b[i], k++;
    }
    while (nredo) /* a new change: what was undone can't come back */
        edit_free(&redo_st[--nredo]);
}

/* what a step changed, in words for the screen: a setting's name, or how many */
static void edit_name(const Edit *e, char *b, int n)
{
    const int on0 = (int)(offsetof(Song, on) / 4), sp0 = (int)(offsetof(Song, sp) / 4), gp0 = (int)(offsetof(Song, gp) / 4),
              lf0 = (int)(offsetof(Song, lfo) / 4), fx0 = (int)(offsetof(Song, fx) / 4), pr0 = (int)(offsetof(Song, prog_n) / 4),
              sn0 = (int)(offsetof(Song, snap_has) / 4), ow0 = (int)(offsetof(Song, own) / 4);
    int i = e->idx[0];
    if (e->idx[e->n - 1] >= ow0) /* (a change's words are in order) */
        snprintf(b, n, "TUNING");
    else if (e->n > 3)
        snprintf(b, n, "%d SETTINGS", e->n);
    else if (i >= on0 && i < sp0)
        snprintf(b, n, "STRING %d ON", i - on0 + 1);
    else if (i >= sp0 && i < gp0)
        snprintf(b, n, "%d %s", (i - sp0) / NSP + 1, ring_words(sparam_name((i - sp0) / NSP, (i - sp0) % NSP)));
    else if (i >= gp0 && i < lf0)
        snprintf(b, n, "%s", gparam_def(i - gp0)->name);
    else if (i >= lf0 && i < fx0)
        snprintf(b, n, "LFO %d %s", (i - lf0) / NLP + 1, lparam_def((i - lf0) % NLP)->name);
    else if (i >= fx0 && i < pr0)
        snprintf(b, n, "%s", fparam_def(i - fx0)->name);
    else
        snprintf(b, n, "%s", i < sn0 ? "CHORD MEMORY" : "SNAPSHOT");
}

/* undo (dir -1) or redo (+1) a step */
static void undo_step(int dir)
{
    Edit *from = dir < 0 ? undo_st : redo_st, *to = dir < 0 ? redo_st : undo_st;
    int *nf = dir < 0 ? &nundo : &nredo, *nt = dir < 0 ? &nredo : &nundo;
    if (!*nf) {
        say("%s", dir < 0 ? "NOTHING TO UNDO" : "NOTHING TO REDO");
        return;
    }
    Edit e = from[--*nf];
    memset(&from[*nf], 0, sizeof from[0]);
    int32_t *w = (int32_t *)&song;
    int bpm = song.gp[GP_BPM], pm = song.gp[GP_PLAYMODE];
    for (int k = 0; k < e.n; k++)
        w[e.idx[k]] = dir < 0 ? e.was[k] : e.now[k];
    engine_tuning_changed();
    if (song.gp[GP_BPM] != bpm)
        engine_set_bpm((float)song.gp[GP_BPM]);
    if (song.gp[GP_PLAYMODE] != pm)
        engine_unlatch_all();
    char nm[48];
    edit_name(&e, nm, sizeof nm);
    say("%s %s", dir < 0 ? "UNDO" : "REDO", nm);
    e.ms = -100000; /* never merged into */
    if (*nt == NUNDO)
        edit_free(&e);
    else
        to[(*nt)++] = e;
    changed = 1;
}

/* ------------------------------------------------------------- copy and paste
 * START + UP copies the string the cursor is on (PLAY: the selected one), START + DOWN pastes onto it. What
 * goes depends on the page: SOUND its sound, RHYTHM its rings, MIX its place in the mix, elsewhere all of it
 * but its tuning (NOTE and FINE are the chord's). A paste is one step to undo. */
enum { CP_ALL, CP_SOUND, CP_RINGS, CP_MIX, NCP };
static const char *const cp_names[NCP] = {"ALL", "SOUND", "RINGS", "MIX"};
static int cp_has, cp_from, cp_what, cp_sp[NSP];

static int cp_group(int p, int what)
{
    switch (what) {
    case CP_SOUND:
        return p == SP_VOICE || p == SP_HARM || (p >= SP_BOW && p <= SP_BUZZ && p != SP_LEVEL);
    case CP_RINGS:
        return (p >= SP_PON && p <= SP_RATE) || p == SP_PCHANCE || p == SP_BCHANCE || (p >= SP_PPHASE && p <= SP_BLEN);
    case CP_MIX:
        return p == SP_LEVEL || p == SP_PAN || p == SP_GATE || p == SP_RELEASE || p == SP_LATK || p == SP_ACCENT ||
               p == SP_LISTEN;
    default:
        return p != SP_NOTE && p != SP_FINE;
    }
}

static int cp_page_what(void)
{
    return page == PAGE_SOUND ? CP_SOUND : page == PAGE_RHYTHM ? CP_RINGS : page == PAGE_MIX ? CP_MIX : CP_ALL;
}

/* ------------------------------------------------------------ sound snapshots
 * A and B hold each string's sound and mix (snap_param) and the effects. MORPH (MIX) sits between them:
 * a setting of 50 or more points apart moves smoothly, a choice (a voice, a type) changes halfway. A on
 * MORPH crossfades to the other end over FADE. All on the main thread, and only while MORPH moves: the
 * sound engine sees ordinary edits, and a still MORPH costs nothing (a hand edit stays until it moves). */
static float morph_now = -1; /* the position applied; -1: take the song's as it is (a song loaded) */
static int morph_goal = -1, morph_wrote; /* a crossfade's end, and the MORPH it last wrote */

static int snap_mix(int a, int b, int lo, int hi, float m)
{
    if (a == b)
        return a;
    if (hi - lo < 50) /* a choice: changes halfway */
        return m < 50.f ? a : b;
    return (int)lrintf(a + (b - a) * m / 100.f);
}
static void snap_apply(float m)
{
    for (int s = 0; s < NS; s++)
        for (int p = 0; p < NSP; p++)
            if (snap_param(p)) {
                const ParamDef *d = sparam_def(p);
                song.sp[s][p] = snap_mix(song.snap_sp[0][s][p], song.snap_sp[1][s][p], d->min, d->max, m);
            }
    for (int p = 0; p < NFX; p++) {
        const ParamDef *d = fparam_def(p);
        song.fx[p] = snap_mix(song.snap_fx[0][p], song.snap_fx[1][p], d->min, d->max, m);
    }
}
static void snap_store(int k)
{
    for (int s = 0; s < NS; s++)
        memcpy(song.snap_sp[k][s], song.sp[s], sizeof song.sp[s]);
    memcpy(song.snap_fx[k], song.fx, sizeof song.fx);
    song.snap_has[k] = 1;
    song.gp[GP_MORPH] = k ? 100 : 0; /* the sound is that end now */
    morph_now = (float)song.gp[GP_MORPH], morph_goal = -1;
    changed = 1;
    say("SNAPSHOT %c: THE SOUND NOW%s", 'A' + k, song.snap_has[!k] ? "" : k ? "  (START+L2: A)" : "  (START+R2: B)");
}
static void snap_go(void)
{
    if (!song.snap_has[0] || !song.snap_has[1]) {
        say("STORE A AND B FIRST: START+L2 / START+R2");
        return;
    }
    morph_goal = song.gp[GP_MORPH] < 50 ? 100 : 0;
    morph_wrote = song.gp[GP_MORPH];
    say("TO %c", morph_goal ? 'B' : 'A');
}
static void snap_tick(int ms)
{
    int *g = &song.gp[GP_MORPH];
    if (morph_now < 0 || !song.snap_has[0] || !song.snap_has[1]) {
        morph_now = (float)*g, morph_goal = -1;
        return;
    }
    if (morph_goal >= 0 && *g != morph_wrote) /* moved by hand or CC meanwhile: that wins */
        morph_goal = -1;
    if (morph_goal >= 0) {
        static const int beats[NFADE] = {0, 1, 4, 8, 16, 32, 64};
        float bpm = engine_bpm(), secs = beats[clampi(song.gp[GP_FADE], 0, NFADE - 1)] * 60.f / (bpm > 1 ? bpm : 72);
        float step = secs > 0 ? 100.f * ms / (1000.f * secs) : 100.f;
        morph_now = morph_goal > morph_now ? fminf(morph_now + step, (float)morph_goal) : fmaxf(morph_now - step, (float)morph_goal);
        *g = morph_wrote = (int)lrintf(morph_now);
        snap_apply(morph_now);
        if (morph_now == (float)morph_goal) {
            morph_goal = -1;
            changed = 1;
            say("SNAPSHOT %c", *g ? 'B' : 'A');
        }
    }
    else if (*g != (int)lrintf(morph_now)) { /* moved by hand, MIDI or undo: there at once */
        morph_now = (float)*g;
        snap_apply(morph_now);
    }
}

static void copy_paste(int paste)
{
    int cs = page == PAGE_PLAY ? cur_s : cell_string();
    if (cs < 0) {
        say("%s", paste ? "PASTE ONTO A STRING'S CONTROL" : "COPY FROM A STRING'S CONTROL");
        return;
    }
    if (!paste) {
        cp_has = 1, cp_from = cs, cp_what = cp_page_what();
        memcpy(cp_sp, song.sp[cs], sizeof cp_sp);
        say("COPIED %d %s", cs + 1, cp_names[cp_what]);
        return;
    }
    if (!cp_has) {
        say("NOTHING COPIED: START + UP FIRST");
        return;
    }
    for (int p = 0; p < NSP; p++)
        if (cp_group(p, cp_what))
            song.sp[cs][p] = cp_sp[p];
    say("%d %s PASTED ONTO %d", cp_from + 1, cp_names[cp_what], cs + 1);
}

/* ------------------------------------------------------------- presets
 * Ten slots, each a whole song (sound, rings, tuning, the progression
 * memory) in its own file. What each holds is read back for the tiles. */
char preset_dir[400] = ".";
SlotInfo slot_info[NPRESET];
int slots_read;

static void chain_read(void);
void ui_set_dir(const char *dir)
{
    snprintf(preset_dir, sizeof preset_dir, "%s", dir);
    slots_read = 0;
    chain_read();
}

static void preset_path(int i, char *b, int n) { snprintf(b, n, "%s/preset_%02d.jds", preset_dir, i + 1); }

void read_slots(void)
{
    for (int i = 0; i < NPRESET; i++) {
        char p[512];
        Song t;
        preset_path(i, p, sizeof p);
        slot_info[i].used = song_peek(p, &t);
        if (slot_info[i].used) {
            slot_info[i].scale = t.gp[GP_SCALE];
            memcpy(slot_info[i].own, t.own.name, sizeof slot_info[i].own);
            slot_info[i].winds = engine_wind_count(&t);
            slot_info[i].percs = engine_perc_count(&t);
            slot_info[i].bpm = t.gp[GP_BPM];
            slot_info[i].prog_n = t.prog_n;
        }
    }
    slots_read = 1;
}

/* A preset's name is its slot's, as its bars in the chain are, and kept with them in chain.cfg: it stays when the slot
 * is saved over, and a cleared preset that is brought back has it still */
char preset_name[NPRESET][PRESET_NAME];
static const char *preset_label(int i)
{
    static char s[PRESET_NAME + 8];
    snprintf(s, sizeof s, preset_name[i][0] ? "%d %s" : "%d", i + 1, preset_name[i]);
    return s;
}

static int preset_used(int i)
{
    if (!slots_read)
        read_slots();
    return slot_info[i].used;
}

static void chain_write(void);
void preset_save(int i)
{
    char p[512];
    preset_path(i, p, sizeof p);
    if (!preset_used(i) && preset_name[i][0]) /* a new one: not by the name of the one cleared there */
        preset_name[i][0] = 0, chain_write();
    if (song_save(p))
        say("SAVED TO PRESET %s", preset_label(i));
    else
        say("COULD NOT SAVE PRESET %d", i + 1);
    slots_read = 0;
}

void preset_load(int i)
{
    char p[512];
    preset_path(i, p, sizeof p);
    /* the Wi-Fi, output and MIDI clock settings belong to the room, not the preset */
    int keep[7] = {song.gp[GP_SYNC], song.gp[GP_OUTPUT], song.gp[GP_CLKSIDE], song.gp[GP_PPQN], song.gp[GP_PULSE],
                   song.gp[GP_MIDI], song.gp[GP_MIDISTART]};
    if (song_load(p)) {
        pick_close();
        song.gp[GP_SYNC] = keep[0];
        morph_now = -1; /* its snapshots as they are, no glide from the last song's */
        for (int k = 0; k < 6; k++)
            song.gp[GP_OUTPUT + k] = keep[1 + k];
        engine_set_bpm((float)song.gp[GP_BPM]);
        say("PRESET %s", preset_label(i));
    }
    else
        say("PRESET %d IS EMPTY", i + 1);
}

/* saving over a preset and clearing one ask for the same press again, while the question is on the screen */
static int ask_slot = -1, ask_btn;
static int asked(int i, int b)
{
    int yes = ask_slot == i && ask_btn == b && toast_ms > 0;
    ask_slot = yes ? -1 : i, ask_btn = b;
    return yes;
}

static void preset_save_press(int i)
{
    if (!preset_used(i) || asked(i, BTN_X))
        preset_save(i);
    else
        say("X AGAIN: SAVE OVER PRESET %s", preset_label(i));
}

/* a cleared preset is kept beside its slot (preset_NN.old) until the next one cleared there: on the empty slot,
 * the same buttons bring it back */
static void preset_clear_press(int i)
{
    char p[512], old[520];
    preset_path(i, p, sizeof p);
    snprintf(old, sizeof old, "%.*sold", (int)strlen(p) - 3, p);
    if (!preset_used(i)) {
        say(rename(old, p) == 0 ? "PRESET %d IS BACK" : "PRESET %d IS EMPTY", i + 1);
    } else if (!asked(i, BTN_Y)) {
        say("R2+Y AGAIN: CLEAR PRESET %s", preset_label(i));
        return;
    } else if (rename(p, old) == 0)
        say("CLEARED %d  (R2+Y: BACK)", i + 1);
    else
        say("COULD NOT CLEAR PRESET %d", i + 1);
    slots_read = 0;
}

/* ------------------------------------------------------------ the preset chain
 * A set list: each preset in it plays for its bars (L2 + X / Y on its slot: OUT, 1 .. 32), then the next
 * in it, round again. L2 + A on a slot starts the chain there (again: stops it). The next preset is
 * loaded in the last step of the bar, after that step has played, so its rings start on the downbeat
 * (late, at once, if the screen's tick misses that step). Its bars are the Brick's, in chain.cfg. */
#define NCHAINB 7
static const int chain_bars_v[NCHAINB] = {0, 1, 2, 4, 8, 16, 32};
int chain_bars[NPRESET]; /* an index into chain_bars_v: 0 out of the chain */
int chain_on, chain_cur;
static double chain_next, chain_last; /* the step the next preset comes at; the position last seen */

static void chain_path(char *b, int n) { snprintf(b, n, "%s/chain.cfg", preset_dir); }
static void chain_read(void)
{
    char p[512], ln[256];
    chain_path(p, sizeof p);
    memset(chain_bars, 0, sizeof chain_bars);
    memset(preset_name, 0, sizeof preset_name);
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    while (fgets(ln, sizeof ln, f)) {
        int k, v;
        if (sscanf(ln, "bars %d %d", &k, &v) == 2 && k >= 1 && k <= NPRESET)
            chain_bars[k - 1] = clampi(v, 0, NCHAINB - 1);
        else if (sscanf(ln, "name %d %n", &k, &v) == 1 && k >= 1 && k <= NPRESET)
            np_fit(preset_name[k - 1], PRESET_NAME, ln + v, NP_NAME_MAX);
    }
    fclose(f);
}
static void chain_write(void)
{
    char p[512];
    chain_path(p, sizeof p);
    SafeFile sf;
    FILE *f = safe_open(&sf, p);
    if (!f)
        return;
    fprintf(f, "jdchain 1\n");
    for (int k = 0; k < NPRESET; k++)
        if (chain_bars[k])
            fprintf(f, "bars %d %d\n", k + 1, chain_bars[k]);
    for (int k = 0; k < NPRESET; k++)
        if (preset_name[k][0])
            fprintf(f, "name %d %s\n", k + 1, preset_name[k]);
    if (!safe_close(&sf, 0))
        say("CHAIN AND NAMES NOT SAVED: CARD FULL?");
}

/* Y on a preset: brickio's name pop-up takes the buttons while it is up; the drone goes on */
static int name_slot;
static void name_open(int i)
{
    char title[32], plain[24];
    if (!preset_used(i)) {
        say("PRESET %d IS EMPTY", i + 1);
        return;
    }
    snprintf(title, sizeof title, "NAME PRESET %d", i + 1);
    snprintf(plain, sizeof plain, "PRESET-%d", i + 1);
    np_open(&(NpOpen){.title = title, .name = preset_name[i][0] ? preset_name[i] : plain});
    name_slot = i;
}
static void name_button(int b)
{
    static const signed char key[BTN_COUNT] = {
        [BTN_UP] = NP_UP + 1,   [BTN_DOWN] = NP_DOWN + 1, [BTN_LEFT] = NP_LEFT + 1, [BTN_RIGHT] = NP_RIGHT + 1,
        [BTN_A] = NP_A + 1,     [BTN_B] = NP_B + 1,       [BTN_X] = NP_X + 1,       [BTN_Y] = NP_Y + 1,
        [BTN_L1] = NP_L1 + 1,   [BTN_R1] = NP_R1 + 1,     [BTN_START] = NP_START + 1};
    if (b == BTN_MENU)
        np_close();
    if (!key[b] || np_button(key[b] - 1) != NP_SAVED)
        return;
    char plain[24];
    snprintf(plain, sizeof plain, "PRESET-%d", name_slot + 1);
    np_result(preset_name[name_slot], PRESET_NAME, NULL, NULL, 0);
    if (!strcmp(preset_name[name_slot], plain)) /* its plain name is none */
        preset_name[name_slot][0] = 0;
    say("PRESET %s", preset_label(name_slot));
    chain_write();
}
int chain_bar_count(int k) { return chain_bars_v[clampi(chain_bars[k], 0, NCHAINB - 1)]; }
/* the bar of the preset playing in the chain, from 1 */
int chain_bar_now(void)
{
    int n = chain_bar_count(chain_cur), left = (int)ceil((chain_next - engine_position()) / 16.0);
    return clampi(n - left + 1, 1, n);
}

/* preset k now, and the next after its bars, counted from the bar it starts in */
static void chain_go(int k)
{
    chain_cur = k;
    preset_load(k);
    double pos = engine_position();
    chain_next = (floor(pos / 16.0) + chain_bar_count(k)) * 16.0;
    chain_last = pos;
}
static void chain_toggle(int k)
{
    if (chain_on) {
        chain_on = 0;
        say("CHAIN STOPPED");
        return;
    }
    if (!chain_bars[k]) {
        say("PRESET %d IS NOT IN THE CHAIN: L2+X GIVES IT BARS", k + 1);
        return;
    }
    if (!slot_info[k].used) {
        say("PRESET %d IS EMPTY", k + 1);
        return;
    }
    chain_on = 1;
    chain_go(k);
    say("CHAIN FROM PRESET %d (%d BARS)", k + 1, chain_bar_count(k));
}
static void chain_bars_step(int k, int dir)
{
    chain_bars[k] = clampi(chain_bars[k] + dir, 0, NCHAINB - 1);
    chain_write();
    if (chain_bars[k])
        say("PRESET %d: %d BAR%s IN THE CHAIN", k + 1, chain_bar_count(k), chain_bar_count(k) > 1 ? "S" : "");
    else
        say("PRESET %d OUT OF THE CHAIN", k + 1);
}
int ui_keeps_time(void) { return chain_on || morph_goal >= 0; }

static void chain_tick(void)
{
    if (!chain_on || !live.playing)
        return;
    double pos = engine_position();
    if (pos < chain_last - 1.0) /* started again, or placed: count from here */
        chain_next = (floor(pos / 16.0) + chain_bar_count(chain_cur)) * 16.0;
    chain_last = pos;
    if (pos < chain_next - 1.0 + 1e-6) /* the bar's last step not yet played */
        return;
    int k = chain_cur;
    for (int i = 1; i <= NPRESET; i++) { /* the next in the chain, round */
        int j = (chain_cur + i) % NPRESET;
        if (chain_bars[j] && slot_info[j].used) {
            k = j;
            break;
        }
    }
    if (!chain_bars[k] || !slot_info[k].used) { /* nothing left in it */
        chain_on = 0;
        say("CHAIN STOPPED: NOTHING IN IT");
        return;
    }
    double at = chain_next;
    chain_cur = k;
    preset_load(k);
    chain_next = at + chain_bar_count(k) * 16.0;
}

void layout(int pg)
{
    ncell = 0;
    const int cw = SCREEN_W / NS;
    switch (pg) {
    case PAGE_SOUND:
        for (int s = 0; s < NS; s++) /* each voice: a string, or one of the winds */
            cell(s * cw + 3, ENGINE_Y, cw - 6, 30, CK_S, s, SP_VOICE);
        for (int r = 0; r < NSOUNDR; r++)
            for (int s = 0; s < NS; s++)
                cell2(s * cw + 3, SOUND_Y + r * SOUND_RH, cw - 6, SOUND_RH - 3, CK_S, s, sound_rows[r][0], sound_rows[r][1]);
        /* the band: COUPLE, BODY and its TYPE, its BLEND into TYPE 2, the winds' BORE; the sympathetic strings (how
         * many and their tuning, their octave, their level and ring) and CUTOFF */
        cell(3, BAND_Y, 154, 33, CK_F, 0, FX_SYMP);
        cell2(163, BAND_Y, 154, 33, CK_F, 0, FX_BODY, FX_BTYPE);
        cell2(323, BAND_Y, 154, 33, CK_F, 0, FX_BBLEND, FX_BTYPE2);
        cell(483, BAND_Y, 154, 33, CK_G, 0, GP_MATERIAL);
        cell2(3, BAND_Y + 36, 154, 33, CK_F, 0, FX_SCOUNT, FX_STUNE);
        cell(163, BAND_Y + 36, 154, 33, CK_F, 0, FX_SOCT);
        cell2(323, BAND_Y + 36, 154, 33, CK_F, 0, FX_SLEVEL, FX_SRING);
        cell(483, BAND_Y + 36, 154, 33, CK_G, 0, GP_CUTOFF);
        break;
    case PAGE_RHYTHM:
        for (int r = 0; r < NRHY; r++)
            for (int s = 0; s < NS; s++)
                cell2(s * cw + 2, rhy_y(r), cw - 4, RHY_RH - 3, CK_S, s, rhythm_rows[r][0], rhythm_rows[r][1]);
        break;
    case PAGE_COMPOSE:
        for (int r = 0; r < 7; r++) {
            cell(COMP_X, BODY_Y + r * 34, COMP_CW - 6, 31, CK_G, 0, comp_a[r]);
            cell(COMP_X + COMP_CW, BODY_Y + r * 34, COMP_CW - 6, 31, CK_G, 0, comp_b[r]);
        }
        for (int l = 0; l < NLFO; l++)
            for (int p = 0; p < NLP; p++)
                cell(COMP_X + l * LFO_CW, LFO_Y + p * 33, LFO_CW - 6, 30, CK_L, l, p);
        break;
    case PAGE_SONG:
        for (int i = 0; i < NPRESET; i++)
            cell(5 + (i % 5) * 127, SLOT_Y + (i / 5) * 62, 122, 56, CK_SLOT, i, 0);
        {
            static const int rows[3][3] = {{GP_PROG, GP_ATTACK, GP_RELEASE},
                                           {GP_KEYLOCK, GP_ROOT, GP_MODALITY},
                                           {GP_SCALE, GP_CHANGES, GP_PLAYMODE}};
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++)
                    cell(3 + c * 213, SONGC_Y + r * 37, 207, 34, CK_G, 0, rows[r][c]);
            /* the output: stereo, or mono + clock pulses for other gear */
            for (int c = 0; c < 4; c++)
                cell(3 + c * 160, SONGC_Y + 3 * 37, 154, 34, CK_G, 0, GP_OUTPUT + c);
        }
        break;
    case PAGE_MIDI:
        for (int s = 0; s < NS; s++)
            cell(s * cw + 3, MIDI_Y, cw - 6, MIDI_RH - 3, CK_M, 0, M_VCH + s);
        for (int s = 0; s < NS; s++)
            cell(s * cw + 3, MIDI_Y + MIDI_RH, cw - 6, MIDI_RH - 3, CK_M, 0, M_OCH + s);
        for (int i = 0; i < 5; i++)
            cell(i * cw + 3, KEYS_Y, cw - 6, MIDI_RH - 3, CK_M, 0, M_KEYS + i);
        for (int i = 0; i < 5; i++)
            cell(i * cw + 3, KEYS_Y + MIDI_RH, cw - 6, MIDI_RH - 3, CK_M, 0, M_PLAY + i);
        for (int i = 0; i < 6; i++)
            cell(3 + (i % MAP_COLS) * MAP_CW, CLK_Y + (i / MAP_COLS) * MIDI_RH, MAP_CW - 6, MIDI_RH - 3, CK_M, 0, M_CLKIN + i);
        ccm_ready();
        if (map_top > 0 && map_top * MAP_COLS >= nccm)
            map_top = nccm > 0 ? (nccm - 1) / MAP_COLS : 0;
        for (int i = 0; i < MAP_COLS * MAP_ROWS; i++) {
            int k = map_top * MAP_COLS + i;
            if (k < nccm)
                cell(3 + (i % MAP_COLS) * MAP_CW, MAP_Y + (i / MAP_COLS) * MAP_RH, MAP_CW - 6, MAP_RH - 3, CK_MAP, k, 0);
        }
        break;
    case PAGE_MIX: /* a strip per string (with AURA: playing or listening), master, then the effects */
        for (int s = 0; s < NS; s++) {
            cell(s * cw + 3, BODY_Y + 42, cw - 6, 28, CK_S, s, SP_LEVEL);
            cell(s * cw + 3, BODY_Y + 73, cw - 6, 28, CK_S, s, SP_PAN);
            cell(s * cw + 3, BODY_Y + 104, cw - 6, 28, CK_S, s, latch_on() ? SP_RELEASE : SP_GATE);
            cell(s * cw + 3, BODY_Y + 135, cw - 6, 28, CK_S, s, SP_ACCENT); /* how its ring hits stand out */
            cell(s * cw + 3, BODY_Y + 166, cw - 6, 28, CK_S, s, SP_LISTEN);
        }
        cell(3, BODY_Y + 200, cw - 6, 28, CK_G, 0, GP_MASTER);
        cell(cw + 3, BODY_Y + 200, cw - 6, 28, CK_F, 0, FX_SLEVEL);
        cell(2 * cw + 3, BODY_Y + 200, cw - 6, 28, CK_G, 0, GP_SUB);
        cell(3 * cw + 3, BODY_Y + 200, cw - 6, 28, CK_G, 0, GP_SUBDIV);
        cell(4 * cw + 3, BODY_Y + 200, cw - 6, 28, CK_G, 0, GP_SUBRES);
        /* in the order the sound passes through them: AIR (at the instruments),
         * then delay, reverb and binaural */
        cell(4, MIX_FXC_Y, MIX_FXW - 8, 33, CK_F, 0, FX_AIR);
        cell(4, MIX_FXC_Y + 36, MIX_FXW - 8, 33, CK_G, 0, GP_MORPH); /* the snapshots, under AURA */
        cell(4, MIX_FXC_Y + 72, MIX_FXW - 8, 33, CK_G, 0, GP_FADE);
        for (int c = 0; c < 3; c++)
            for (int p = 0; p < 3; p++)
                cell((c + 1) * MIX_FXW + 4, MIX_FXC_Y + p * 36, MIX_FXW - 8, 33, CK_F, 0, c * 3 + p);
        break;
    }
}

static int dummy_val;
static const ParamDef slot_def = {"PRESET", 0, 1};
int *cell_ref(const Cell *c, const ParamDef **d)
{
    switch (c->kind) {
    case CK_SLOT: *d = &slot_def; return &dummy_val;
    case CK_M: *d = &m_defs[c->b]; return m_ref(c->b);
    case CK_MAP: *d = &map_def; return c->a < nccm ? &ccm[c->a].cc : &dummy_val;
    case CK_S: *d = sparam_def(c->b); return &song.sp[c->a][c->b];
    case CK_G: *d = gparam_def(c->b); return &song.gp[c->b];
    case CK_L: *d = lparam_def(c->b); return &song.lfo[c->a][c->b];
    default: *d = fparam_def(c->b); return &song.fx[c->b];
    }
}

void cell_format(const Cell *c, char *v, int n)
{
    switch (c->kind) {
    case CK_SLOT: v[0] = 0; (void)n; break;
    case CK_MAP: snprintf(v, n, "CC %d", c->a < nccm ? ccm[c->a].cc : 0); break;
    case CK_M: {
        int x = *m_ref(c->b);
        if (c->b >= M_OCH)
            snprintf(v, n, x ? "CH %d" : "OFF", x);
        else if (c->b < M_KEYS || c->b == M_KEYS)
            snprintf(v, n, x ? "CH %d" : c->b == M_KEYS ? "ANY" : "OFF", x);
        else if (c->b == M_AT || c->b == M_MOD)
            snprintf(v, n, "%s", midi_target_name(x));
        else if (c->b == M_BEND)
            snprintf(v, n, "+-%d", x);
        else if (c->b == M_PLAY)
            snprintf(v, n, "%s", kp_names[clampi(x, 0, NKP - 1)]);
        else if (c->b == M_HOLD)
            snprintf(v, n, "%s", kh_names[clampi(x, 0, NKH - 1)]);
        else if (c->b == M_SHIFT)
            snprintf(v, n, x > 0 ? "+%d" : "%d", x);
        else if (c->b == M_SNAP)
            snprintf(v, n, "%s", x ? "SCALE" : "OFF");
        else if (c->b == M_INDIV || c->b == M_OUTDIV)
            snprintf(v, n, "%s", midi_clkdiv_name(x));
        else if (c->b >= M_CLKIN && c->b < M_OCH)
            snprintf(v, n, "%s", x ? "ON" : "OFF");
        else
            snprintf(v, n, "%d", x);
        break;
    }
    case CK_S: sparam_format(c->a, c->b, v, n); break;
    case CK_G: gparam_format(c->b, v, n); break;
    case CK_L: lparam_format(c->a, c->b, v, n); break;
    default: fparam_format(c->b, v, n); break;
    }
}

/* the nearest cell from the selected one in a direction */
static void nav(int dx, int dy)
{
    layout(page);
    int cur = sel_cell[page] < ncell ? sel_cell[page] : 0, best = cur;
    float cx = cells[cur].x + cells[cur].w / 2.f, cy = cells[cur].y + cells[cur].h / 2.f, bc = 1e9f;
    for (int i = 0; i < ncell; i++) {
        float ex = cells[i].x + cells[i].w / 2.f - cx, ey = cells[i].y + cells[i].h / 2.f - cy;
        float along = ex * dx + ey * dy, across = fabsf(dx ? ey : ex);
        if (along < 4.f)
            continue;
        /* up / down: the nearest row, then the nearest cell in it (rows can have different columns) */
        float cost = dy ? 100.f * along + across : along + 3.f * across;
        if (cost < bc)
            bc = cost, best = i;
    }
    /* the MIDI map scrolls: past its last row shown, the next comes up */
    if (best == cur && page == PAGE_MIDI && cells[cur].kind == CK_MAP && dy) {
        int k = cells[cur].a + dy * MAP_COLS;
        if (k >= 0 && k < nccm && map_top + dy >= 0) {
            map_top += dy;
            layout(page);
            for (int i = 0; i < ncell; i++)
                if (cells[i].kind == CK_MAP && cells[i].a == k)
                    best = i;
        }
    }
    sel_cell[page] = best;
}

/* a ring's pulses never more than its steps; editing a ring switches it on */
static void ring_fix(const Cell *c)
{
    if (c->kind == CK_S && (c->b == SP_PSTEPS || c->b == SP_BSTEPS || c->b == SP_PPULSES || c->b == SP_BPULSES)) {
        int *P = song.sp[c->a], rg = c->b >= SP_BON;
        if (P[RING_P(rg, 2)] > P[RING_P(rg, 1)])
            P[RING_P(rg, 2)] = P[RING_P(rg, 1)];
        P[RING_P(rg, 0)] = 1;
    }
}

static void adjust(int dir, int repeats)
{
    const Cell *c = sel_part();
    if (!c)
        return;
    const ParamDef *d;
    int *v = cell_ref(c, &d);
    int step = (repeats > 12 && !held[BTN_L2] && d->max - d->min > 30) ? 4 : 1;
    int nv = clampi(*v + dir * step, d->min, d->max);
    if (c->kind == CK_S && c->b == SP_RATE) /* the rates, shortest to longest */
        nv = engine_rate_step(*v, dir);
    if (c->kind == CK_S && c->b == SP_BRATE) { /* SAME, then the rates shortest to longest */
        int rk = *v > 0 ? engine_rate_rank(*v - 1) + dir : dir > 0 ? 0 : -1;
        nv = rk < 0 ? 0 : engine_rate_at(rk > NRATE - 1 ? NRATE - 1 : rk) + 1;
    }
    if (c->kind == CK_MAP) /* a CC not fixed, and not another entry's */
        for (;;) {
            int used = cc_fixed(nv);
            for (int i = 0; i < nccm; i++)
                used |= i != c->a && ccm[i].cc == nv;
            if (!used || nv == d->min || nv == d->max)
                break;
            nv += dir;
        }
    if (c->kind == CK_M && c->b < M_KEYS) /* a channel no other voice has */
        for (;;) {
            int used = 0;
            for (int s = 0; s < NS; s++)
                used |= nv && s != c->b - M_VCH && midi_cfg.vch[s] == nv;
            if (!used || nv == d->min || nv == d->max)
                break;
            nv += dir;
        }
    if (c->kind == CK_S && c->b == SP_VOICE && held[BTN_R2]) {
        /* R2 + B / X on VOICE: the previous / next family, strings, winds,
         * struck, sung, starting at its first instrument */
        if (repeats)
            return;
        static const int first[4] = {0, 1, VOICE_PERC(0), VOICE_SUNG(0)};
        int fam = *v == 0 ? 0 : *v <= NEXCITE ? 1 : *v < VOICE_SUNG(0) ? 2 : 3;
        nv = first[(fam + dir + 4) % 4];
    }
    set_cell(c, d, v, nv);
    ring_fix(c);
}

/* Y on the settings pages: the dice on the selected setting (a value from anywhere in its range; a rate one of the
 * rates). Not on the MIDI map, the channels or the preset slots */
static void dice(void)
{
    const Cell *c = sel_part();
    if (!c)
        return;
    if (c->kind != CK_S && c->kind != CK_G && c->kind != CK_L && c->kind != CK_F) {
        say("NO DICE HERE");
        return;
    }
    const ParamDef *d;
    int *v = cell_ref(c, &d);
    int nv = d->min + rand() % (d->max - d->min + 1);
    if (c->kind == CK_S && c->b == SP_RATE)
        nv = engine_rate_at(rand() % NRATE);
    if (c->kind == CK_S && c->b == SP_BRATE)
        nv = rand() % (NRATE + 1) ? engine_rate_at(rand() % NRATE) + 1 : 0;
    if (c->kind == CK_G && c->b == GP_SCALE)
        nv = rand() % (SCALE_OWN + (song.own.n > 0));
    set_cell(c, d, v, nv);
    ring_fix(c);
}

/* a cell to a new value, with all that goes with it (as a press would): the
 * log, key lock, the scale, the progression, the tempo, the play mode */
void set_cell(const Cell *c, const ParamDef *d, int *v, int nv)
{
    if (nv == *v)
        return;
    changed = 1;
    {
        char nm[32];
        if (c->kind == CK_S)
            snprintf(nm, sizeof nm, "%d %s", c->a + 1, sparam_name(c->a, c->b));
        else if (c->kind == CK_M && c->b < M_KEYS)
            snprintf(nm, sizeof nm, "VOICE %d CH", c->b - M_VCH + 1);
        else if (c->kind == CK_M && c->b >= M_OCH)
            snprintf(nm, sizeof nm, "VOICE %d NOTE OUT", c->b - M_OCH + 1);
        else if (c->kind == CK_L)
            snprintf(nm, sizeof nm, "LFO%d %s", c->a + 1, d->name);
        else
            snprintf(nm, sizeof nm, "%s", d->name);
        log_param(nm, *v, nv);
    }
    if (c->kind == CK_SLOT)
        return;
    if (c->kind == CK_M || c->kind == CK_MAP) { /* the Brick's: written to midi.cfg a moment later */
        *v = nv;
        midi_dirty_ms = 0;
        if (c->kind == CK_M && c->b == M_CLKIN) {
            set_clk(nv, clk_out());
            if (!nv)
                engine_set_rate(1.0);
            say("%s", nv ? "CLOCK IN: FOLLOWS A CLOCK THAT COMES IN" : "CLOCK IN OFF: AN INCOMING CLOCK IS IGNORED");
        }
        if (c->kind == CK_M && c->b == M_CLKOUT) {
            set_clk(clk_in(), nv);
            say("%s", nv ? "CLOCK OUT: SENT WHILE THE DRONE PLAYS" : "CLOCK OUT OFF: NO CLOCK SENT");
        }
        if (c->kind == CK_M && c->b == M_STARTIN) {
            song.gp[GP_MIDISTART] = !nv;
            say("%s", nv ? "START IN: STARTS AND STOPS WITH THE CLOCK" : "START IN OFF: THE CLOCK'S TEMPO ONLY");
        }
        if (c->kind == CK_M && c->b >= M_OCH)
            say("VOICE %d NOTE OUT %s", c->b - M_OCH + 1, nv ? "ON: ITS RING HITS SENT AS NOTES" : "OFF");
        if (c->kind == CK_M && c->b == M_STARTOUT)
            say("%s", nv ? "START OUT: START AND STOP SENT WITH THE CLOCK" : "START OUT OFF: THE CLOCK ALONE");
        if (c->kind == CK_M && (c->b == M_INDIV || c->b == M_OUTDIV)) {
            double r = midi_clkdiv_ratio(nv);
            say("%s %s: %s", c->b == M_INDIV ? "IN" : "OUT", midi_clkdiv_name(nv),
                r == 1.0 ? "AT THE TEMPO" : r < 1.0 ? (c->b == M_INDIV ? "SLOWER THAN THE CLOCK" : "SLOWER THAN THE DRONE")
                                                    : (c->b == M_INDIV ? "FASTER THAN THE CLOCK" : "FASTER THAN THE DRONE"));
        }
        return;
    }
    if (song.gp[GP_KEYLOCK] && c->kind == CK_G && (c->b == GP_SCALE || c->b == GP_ROOT || c->b == GP_MODALITY)) {
        say("KEY LOCKED");
        return;
    }
    if (c->kind == CK_G && c->b == GP_PROG) {
        engine_prog_mode(nv);
        say("%s", nv == PROG_RECORD ? "RECORDING CHORDS: EACH CHANGE IS KEPT" : nv == PROG_PLAY ? "PLAYING THE KEPT CHORDS"
                                                                                               : "FREE: THE ALGORITHM CHOOSES");
        return;
    }
    if (c->kind == CK_G && c->b == GP_SCALE) {
        if (nv == SCALE_OWN && !song.own.n) {
            say("A MAKES A TUNING OF YOUR OWN");
            return;
        }
        set_scale(nv);
        return;
    }
    *v = nv;
    if (c->kind == CK_G && c->b == GP_BPM)
        engine_set_bpm((float)nv);
    if (c->kind == CK_G && c->b == GP_SYNC)
        engine_set_rate(1.0);
    if (c->kind == CK_G && c->b == GP_PLAYMODE) {
        set_playmode(nv == PLAY_LATCH);
        return;
    }
    if (c->kind == CK_S && c->b == SP_VOICE)
        say("VOICE %d: %s", c->a + 1,
            nv == 0 ? "A STRING: BOW AND PLUCK" : nv <= NEXCITE ? "A WIND: BREATH AND TONGUE"
            : nv < VOICE_SUNG(0) ? "STRUCK: MALLET AND BOW" : "SUNG: BREATH AND VOWEL");
    if (c->kind == CK_G && c->b == GP_MODE)
        say("%s", nv == MODE_MONO ? "MONO: ALL STRINGS FOLLOW STRING 1" : "CHORD: EACH STRING ITS OWN NOTE");
    if (c->kind == CK_G && c->b == GP_OUTPUT)
        say("%s", nv == OUT_MONO_CLOCK ? "MONO AUDIO + CLOCK OUT" : "STEREO OUT");
    if (c->kind == CK_G && c->b == GP_PPQN)
        say("%d PPQN%s", clk_ppqn_value(nv), clk_ppqn_value(nv) == 2 ? ": POCKET OPERATOR / VOLCA" : clk_ppqn_value(nv) == 24 ? ": DIN SYNC" : "");
}

/* the string of the selected cell, or -1 */
int cell_string(void)
{
    const Cell *c = sel();
    return c && c->kind == CK_S ? c->a : -1;
}

/* the rate the selected ring plays at, as a SP_RATE value; set it (the bow ring: its own) */
static int ring_rate_now(void) { return engine_ring_rate(cur_s, ring); }
static void ring_rate_set(int r)
{
    if (ring == RING_BOW) /* (back on the pluck's rate: SAME again, following it) */
        song.sp[cur_s][SP_BRATE] = r == song.sp[cur_s][SP_RATE] ? 0 : r + 1;
    else
        song.sp[cur_s][SP_RATE] = r;
}
static void ring_show(void)
{
    const int *P = song.sp[cur_s];
    char rn[24];
    sparam_format(cur_s, SP_RATE, rn, sizeof rn);
    if (ring == RING_BOW && P[SP_BRATE] > 0) {
        char br[16];
        sparam_format(cur_s, SP_BRATE, br, sizeof br);
        snprintf(rn, sizeof rn, "%s OWN", br);
    }
    if (!P[RING_P(ring, 0)])
        say("%d %s OFF%s", cur_s + 1, ring ? "BOW" : "PLUCK", ring ? " (BOW HOLDS)" : "");
    else
        say("%d %s E(%d,%d) >%d %s", cur_s + 1, ring ? "BOW" : "PLUCK", P[RING_P(ring, 2)], P[RING_P(ring, 1)],
            P[RING_P(ring, 3)], rn);
}

/* the feel each string's rate was last given (L2 + B): kept while L2 + left / right walks the note
 * values, where that value has it */
static int rate_feel_want[NS][NRING] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};

/* L2 + left / right: the note value, one step (dir -1 shorter), in the feel it has where that value has it */
static void rate_value_step(int dir)
{
    int v, f;
    engine_rate_cell(ring_rate_now(), &v, &f);
    if (rate_feel_want[cur_s][ring] >= 0)
        f = rate_feel_want[cur_s][ring];
    int nv = clampi(v + dir, 0, NRATEVAL - 1), r = engine_rate_of(nv, f);
    ring_rate_set(r >= 0 ? r : engine_rate_of(nv, 0)); /* (no such feel there: straight) */
    ring_show();
}

/* L2 + B: the next feel the note value has (straight, triplet, dotted, quintuple) */
static void rate_feel_step(void)
{
    int v, f;
    engine_rate_cell(ring_rate_now(), &v, &f);
    for (int i = 1; i <= NRATEFEEL; i++) {
        int nf = (f + i) % NRATEFEEL, r = engine_rate_of(v, nf);
        if (r >= 0) {
            rate_feel_want[cur_s][ring] = nf;
            ring_rate_set(r);
            break;
        }
    }
    ring_show();
}

/* PLAY: change one field of the selected ring and show the pattern */
static void ring_edit(int field, int dir)
{
    int *P = song.sp[cur_s];
    if (field == SP_RATE)
        P[SP_RATE] = engine_rate_step(P[SP_RATE], dir); /* shortest to longest, triplets and all */
    else {
        int id = RING_P(ring, field);
        const ParamDef *d = sparam_def(id);
        if (field == 3)
            P[id] = wrap(P[id] + dir, P[RING_P(ring, 1)]);
        else
            P[id] = clampi(P[id] + dir, d->min, field == 2 ? P[RING_P(ring, 1)] : d->max);
        if (field == 1 && P[RING_P(ring, 2)] > P[id])
            P[RING_P(ring, 2)] = P[id];
        P[RING_P(ring, 0)] = 1; /* editing a ring switches it on */
    }
    ring_show();
}

static void play_action(int b)
{
    int l2 = held[BTN_L2], r2 = held[BTN_R2];
    if (l2) {
        /* as on RadioScan: steps and step length on the d-pad */
        switch (b) {
        case BTN_UP: ring_edit(1, +1); return;
        case BTN_DOWN: ring_edit(1, -1); return;
        case BTN_RIGHT: rate_value_step(-1); return; /* right = faster: the note value */
        case BTN_LEFT: rate_value_step(+1); return;
        case BTN_B: rate_feel_step(); return; /* straight, triplet, dotted, quintuple */
        case BTN_X: ring_edit(3, +1); return; /* rotate on */
        case BTN_Y: ring_edit(3, -1); return; /* rotate back */
        case BTN_A: /* mute or unmute the string (it fades) */
            song.on[cur_s] = !song.on[cur_s];
            say("STRING %d %s", cur_s + 1, song.on[cur_s] ? "ON" : "MUTED");
            return;
        }
    }
    if (r2) {
        /* R2 held with another button is an edit, not a bow: the bow lifts */
        if (bowing >= 0) {
            hand_bow_ms += now_ms - bow_start_ms;
            engine_bow(bowing, 0);
            engine_overblow(bowing, 0);
            bowing = -1;
            bow_release_ms = 0;
        }
        /* LATCH: R2 bowed on (or let go) as it was pressed; used for an
         * edit, the string goes back as it was */
        if (r2_undo_s >= 0 && (live.latch[r2_undo_s] != LATCH_OFF) != (r2_undo_was != LATCH_OFF))
            engine_latch(r2_undo_s, LATCH_BOW);
        r2_undo_s = -1;
        switch (b) {
        case BTN_LEFT: set_scale(song.gp[GP_SCALE] - 1); return;
        case BTN_RIGHT: set_scale(song.gp[GP_SCALE] + 1); return;
        case BTN_UP: song.gp[GP_CUTOFF] = clampi(song.gp[GP_CUTOFF] + 2, 0, 100); say("TONE %d", song.gp[GP_CUTOFF]); return;
        case BTN_DOWN: song.gp[GP_CUTOFF] = clampi(song.gp[GP_CUTOFF] - 2, 0, 100); say("TONE %d", song.gp[GP_CUTOFF]); return;
        case BTN_X:
        case BTN_Y: { /* the chance each pulse of the selected ring plays */
            int *c = &song.sp[cur_s][ring ? SP_BCHANCE : SP_PCHANCE];
            *c = clampi(*c + (b == BTN_X ? 10 : -10), 0, 100);
            say("%d %s CHANCE %d%%", cur_s + 1, ring ? "BOW" : "PLUCK", *c);
            return;
        }
        case BTN_A: song.fx[FX_BODY] = clampi(song.fx[FX_BODY] + 5, 0, 100); say("BODY %d", song.fx[FX_BODY]); return;
        case BTN_B: song.fx[FX_BODY] = clampi(song.fx[FX_BODY] - 5, 0, 100); say("BODY %d", song.fx[FX_BODY]); return;
        }
    }
    /* the rings play like HI5's pattern cells and RadioScan's rhythms:
     * A on/off, B / X fewer / more pulses, Y a new pattern; the d-pad picks
     * the string and the ring (L2: steps, the rate, rotate) */
    int *P = song.sp[cur_s];
    if (latch_on()) /* LATCH: up / down RELEASE, X / Y bow ATTACK, B (held) a harmonic, A lets all go */
        switch (b) {
        case BTN_X:
        case BTN_Y: {
            char atk[16];
            P[SP_LATK] = clampi(P[SP_LATK] + (b == BTN_X ? 3 : -3), 0, 100);
            sparam_format(cur_s, SP_LATK, atk, sizeof atk);
            say("%d BOW ATTACK %s", cur_s + 1, atk);
            return;
        }
        case BTN_B: /* while held: the next harmonic up (a wind overblows) */
            if (harm_s != cur_s) {
                if (harm_s >= 0)
                    engine_overblow(harm_s, 0);
                harm_s = cur_s;
                engine_overblow(cur_s, 1);
                if (!live.latch[cur_s])
                    say("%d IS NOT DRONING: L2 OR R2 FIRST", cur_s + 1);
            }
            return;
        case BTN_UP:
        case BTN_DOWN: {
            char rel[16];
            P[SP_RELEASE] = clampi(P[SP_RELEASE] + (b == BTN_UP ? 3 : -3), 0, 100);
            sparam_format(cur_s, SP_RELEASE, rel, sizeof rel);
            say("%d RELEASE %s", cur_s + 1, rel);
            return;
        }
        case BTN_A:
            engine_unlatch_all();
            say("ALL LET GO");
            return;
        }
    switch (b) {
    case BTN_LEFT: cur_s = wrap(cur_s - 1, NS); break;
    case BTN_RIGHT: cur_s = wrap(cur_s + 1, NS); break;
    case BTN_UP: ring = RING_PLUCK; ring_show(); break;
    case BTN_DOWN: ring = RING_BOW; ring_show(); break;
    case BTN_A:
        P[RING_P(ring, 0)] = !P[RING_P(ring, 0)];
        ring_show();
        break;
    case BTN_B: ring_edit(2, -1); break; /* fewer pulses */
    case BTN_X: ring_edit(2, +1); break; /* more */
    case BTN_Y:
        engine_euclid_random(cur_s, ring);
        ring_show();
        break;
    }
}

/* LATCH: start or let go of string s, and say so */
static void do_latch(int s, int how)
{
    int st = engine_latch(s, how), wnd = engine_voice_wind(s), prc = engine_voice_perc(s), sng = engine_voice_sung(s);
    char rel[16];
    sparam_format(s, SP_RELEASE, rel, sizeof rel);
    if (st)
        say("%d %s, DRONING", s + 1,
            st == LATCH_HAMMER ? (wnd ? "FLUTTER TONGUED" : sng ? "ROLLED R" : "MALLET DROPPED")
            : st == LATCH_PLUCK ? (wnd ? "TONGUED" : prc ? "STRUCK" : sng ? "SUNG" : "PLUCKED")
                                : (wnd ? "BLOWN" : sng ? "HELD" : "BOWED"));
    else
        say("%d LET GO: %s", s + 1, rel);
    if (jdlog_level() == LOG_DETAIL)
        jdlog("latch voice %d %s", s + 1, st == LATCH_PLUCK ? "pluck" : st == LATCH_HAMMER ? "strike" : st == LATCH_BOW ? "bow" : "let go");
}

/* on PLAY, at once: L2 plucks (a wind: a tongued note), START + L2 drops
 * the dulcimer mallet (a wind: a flutter tongue) */
static void fire_pluck(int tap)
{
    int s = pluck_s;
    if (latch_on()) {
        do_latch(s, tap ? LATCH_HAMMER : LATCH_PLUCK);
        return;
    }
    if (tap)
        engine_hammer(s);
    else
        engine_pluck(s);
    hand_plucks++;
    if (jdlog_level() == LOG_DETAIL)
        jdlog("hand %s voice %d", engine_voice_sung(s) ? (tap ? "rolled R" : "syllable")
                                  : tap ? (engine_voice_wind(s) ? "flutter tongue" : "mallet drop")
                                      : (engine_voice_wind(s) ? "tongue" : "pluck"), s + 1);
}

static void set_playmode(int latch)
{
    song.gp[GP_PLAYMODE] = latch ? PLAY_LATCH : PLAY_RINGS;
    engine_unlatch_all(); /* every string starts silent, or back to its rings */
    changed = 1;
    say("%s", latch ? "LATCH: L2 PLUCKS, R2 BOWS, AGAIN LETS GO" : "RINGS: THE RHYTHMS PLAY");
}

/* START + L1: the tempo from the last six taps, as in HI5 and Columbia Street (whole BPM, as the song keeps it) */
static void tap_tempo(void)
{
    static int taps[6], n;
    if (sync_status()->following || (ui_midi_follows && ui_midi_follows())) {
        say("FOLLOWING %s: ITS TEMPO", sync_status()->following ? "WI-FI SYNC" : "THE MIDI CLOCK");
        return;
    }
    if (n && now_ms - taps[n - 1] > 2000)
        n = 0;
    if (n == 6)
        memmove(taps, taps + 1, 5 * sizeof taps[0]), n = 5;
    taps[n++] = now_ms;
    if (n < 2 || taps[n - 1] == taps[0]) {
        say("TAP...");
        return;
    }
    song.gp[GP_BPM] = clampi((int)lrintf(60000.f * (float)(n - 1) / (float)(taps[n - 1] - taps[0])), gparam_def(GP_BPM)->min,
                             gparam_def(GP_BPM)->max);
    engine_set_bpm((float)song.gp[GP_BPM]);
    say("TAP  %d BPM", song.gp[GP_BPM]);
}

/* START + R1: record, and end it. The engine isn't held: this makes the files */
static void record_toggle(void)
{
    char m[600];
    rec_toggle(m, sizeof m);
    say("%s", m);
    toast_ms = 3000, changed = 1;
}

static void action(int b, int repeats)
{
    switch (b) {
    case BTN_L1:
    case BTN_R1: /* the previous / next page, everywhere */
        page = wrap(page + (b == BTN_R1 ? 1 : -1), PAGE_COUNT);
        return;
    case BTN_L2:
    case BTN_R2:
        /* on PLAY the shoulders below play the selected string: L2 plucks,
         * R2 bows while held; held, they still edit with the other buttons */
        if (held[BTN_START] && page != PAGE_PLAY) { /* START + L2 / R2 off PLAY: store snapshot A / B */
            start_used = 1;
            if (!repeats)
                snap_store(b == BTN_R2);
            return;
        }
        if (page != PAGE_PLAY || repeats)
            return;
        if (held[BTN_START]) { /* START + L2: the mallet; START + R2: the quiet view */
            start_used = 1;
            if (b == BTN_L2)
                pluck_s = cur_s, fire_pluck(1);
            else
                quiet = !quiet;
            return;
        }
        if (latch_on()) { /* LATCH: L2 plucks, R2 bows; again, it lets go */
            if (held[b == BTN_L2 ? BTN_R2 : BTN_L2]) { /* both shoulders, either order: harmonic / overblow */
                if (harm_s >= 0 && harm_s != cur_s)
                    engine_overblow(harm_s, 0);
                harm_s = cur_s, harm_both = 1;
                engine_overblow(cur_s, 1);
                return;
            }
            if (b == BTN_R2) {
                r2_undo_s = cur_s, r2_undo_was = live.latch[cur_s];
                do_latch(cur_s, LATCH_BOW);
            }
            else /* L2: plucks it on at once (on a droning string, lets go) */
                pluck_s = cur_s, fire_pluck(0);
        }
        else if (b == BTN_L2) {
            if (bowing >= 0) /* already bowing: L2 overblows / touches a harmonic */
                engine_overblow(bowing, 1);
            else /* a pluck, at once */
                pluck_s = cur_s, fire_pluck(0);
        }
        else {
            bowing = cur_s;
            bow_start_ms = now_ms;
            if (jdlog_level() == LOG_DETAIL)
                jdlog("hand %s voice %d%s", engine_voice_sung(cur_s) ? "sing" : engine_voice_wind(cur_s) ? "blow" : "bow", cur_s + 1,
                      held[BTN_L2] ? (engine_voice_wind(cur_s) || engine_voice_sung(cur_s) ? ", overblown" : ", harmonic") : "");
            engine_bow(cur_s, 1);
            /* R2 added while L2 is held: overblow (wind) or a harmonic (strings) */
            engine_overblow(cur_s, held[BTN_L2]);
        }
        return;
    case BTN_START: return; /* acts on release, unless used for a page change */
    case BTN_SELECT:
        if (held[BTN_START]) { /* START + SELECT: the log's level */
            start_used = 1;
            jdlog_set_level((jdlog_level_raw() + 1) % NLOGLEVEL);
            say("LOG %s", jdlog_level_name(jdlog_level_raw()));
            return;
        }
        engine_next_chord();
        changed = 1;
        if (!quiet)
            say("%s  %s", engine_scale_name(song.gp[GP_SCALE]), engine_chord_name());
        return;
    case BTN_MENU: quit = 1; return;
    case BTN_B:
        if (held[BTN_START]) { /* START + B: MIDI learn for the selected control (again: cancel) */
            start_used = 1;
            if (!repeats) {
                const Cell *c = NULL;
                if (page != PAGE_PLAY)
                    c = sel_part();
                learn_toggle(c);
            }
            return;
        }
        break;
    case BTN_Y:
        if (held[BTN_START] && page == PAGE_PLAY) { /* START + Y on PLAY: the rings or the lanes */
            start_used = 1;
            if (!repeats) {
                lanes = !lanes;
                say("%s", lanes ? "LANES: EVERY RING IN TIME" : "RINGS");
            }
            return;
        }
        if (held[BTN_START] && page == PAGE_RHYTHM) { /* START + Y on RHYTHM: the ready-made rhythms */
            start_used = 1;
            if (!repeats)
                rhythms_open();
            return;
        }
        break;
    case BTN_UP:
    case BTN_DOWN:
        if (held[BTN_START]) { /* START + UP: copy the string, START + DOWN: paste onto it */
            start_used = 1;
            if (!repeats)
                copy_paste(b == BTN_DOWN);
            return;
        }
        break;
    case BTN_LEFT:
    case BTN_RIGHT:
        if (held[BTN_START]) { /* START + LEFT: undo, START + RIGHT: redo */
            start_used = 1;
            undo_quiet = 1; /* (undo_after lets it go) */
            undo_step(b == BTN_LEFT ? -1 : 1);
            return;
        }
        break;
    case BTN_X:
        if (held[BTN_START]) { /* START + X: help for the control under the cursor and the buttons */
            start_used = 1;
            if (!repeats)
                help_on = 1;
            return;
        }
        break;
    case BTN_A:
        if (held[BTN_START]) { /* START + A: PLAY MODE RINGS or LATCH */
            start_used = 1;
            if (!repeats)
                set_playmode(!latch_on());
            return;
        }
        break;
    }
    changed = 1;
    if (page == PAGE_PLAY) {
        play_action(b);
        return;
    }
    int cs = cell_string();
    if (page == PAGE_MIDI) { /* on the map: A learns its CC again, R2 + Y forgets it */
        const Cell *c = sel();
        if (c && c->kind == CK_MAP && b == BTN_A) {
            if (!repeats)
                learn_toggle(c);
            return;
        }
        if (c && c->kind == CK_MAP && b == BTN_Y && held[BTN_R2]) {
            if (!repeats)
                map_delete(c->a);
            return;
        }
    }
    if (page == PAGE_MIX && b == BTN_A) { /* A on MORPH: crossfade to the other snapshot */
        const Cell *c = sel();
        if (c && c->kind == CK_G && (c->b == GP_MORPH || c->b == GP_FADE)) {
            if (!repeats)
                snap_go();
            return;
        }
    }
    if (page == PAGE_SONG) {
        const Cell *c = sel();
        if (c && c->kind == CK_SLOT && held[BTN_L2] && (b == BTN_A || b == BTN_X || b == BTN_Y)) {
            if (!slots_read)
                read_slots();
            if (b == BTN_A && !repeats)
                chain_toggle(c->a);
            else if (b != BTN_A)
                chain_bars_step(c->a, b == BTN_X ? 1 : -1);
            return;
        }
        if (c && c->kind == CK_SLOT && (b == BTN_A || b == BTN_X || b == BTN_Y)) {
            if (b == BTN_A)
                preset_load(c->a);
            else if (repeats)
                return; /* (a held button isn't a second press) */
            else if (b == BTN_X)
                preset_save_press(c->a);
            else if (held[BTN_R2])
                preset_clear_press(c->a);
            else
                name_open(c->a);
            return;
        }
        if (c && c->kind == CK_G && c->b == GP_PROG && b == BTN_Y && held[BTN_R2]) {
            song.prog_n = song.prog_pos = 0;
            song.gp[GP_PROG] = PROG_FREE;
            say("PROGRESSION CLEARED");
            return;
        }
    }
    switch (b) {
    case BTN_X: adjust(+1, repeats); return; /* X up, B down (held: they keep going) */
    case BTN_B:
        if (page == PAGE_SONG) { /* not on the preset slots */
            const Cell *c = sel();
            if (c && c->kind == CK_SLOT)
                return;
        }
        adjust(-1, repeats);
        return;
    case BTN_Y: /* the dice on the selected setting (R2 + Y is a combo's, above) */
        if (!repeats && (!held[BTN_R2] || (sel() && sel()->b2 >= 0)))
            dice(); /* (R2 + Y: a pair's second) */
        return;
    case BTN_UP: nav(0, -1); return;
    case BTN_DOWN: nav(0, 1); return;
    case BTN_LEFT: nav(-1, 0); return;
    case BTN_RIGHT: nav(1, 0); return;
    case BTN_A: /* on SCALE its TUNING page, on VOICE the voices; else mute the string the cell belongs to (RHYTHM: a ring's rows switch the ring) */
        if (sel() && sel()->kind == CK_G && sel()->b == GP_SCALE) {
            if (!repeats)
                tune_open();
            return;
        }
        if (cs >= 0 && sel()->kind == CK_S && sel()->b == SP_VOICE && !held[BTN_L2]) { /* on VOICE the voices by kind (L2 + A mutes) */
            if (!repeats)
                voices_open(cs);
            return;
        }
        if (page == PAGE_RHYTHM && cs >= 0) {
            const Cell *c = sel();
            int rg = c && c->kind == CK_S ? row_ring(c->b) : -1;
            if (rg >= 0) {
                int *on = &song.sp[cs][RING_P(rg, 0)];
                *on = !*on;
                say("%d %s RING %s", cs + 1, rg ? "BOW" : "PLUCK", *on ? "ON" : "OFF");
                return;
            }
        }
        if (cs >= 0) {
            song.on[cs] = !song.on[cs];
            say("STRING %d %s", cs + 1, song.on[cs] ? "ON" : "MUTED");
        }
        return;
    }
}

/* L2 tapped alone on a settings page: pluck the selected setting's string, or the one selected on PLAY */
static void l2_tap(void)
{
    if (page == PAGE_PLAY)
        return; /* PLAY plucks as L2 goes down */
    int cs = cell_string();
    engine_pluck(cs >= 0 ? cs : cur_s);
    hand_plucks++;
}

static int repeatable(int b)
{
    if (page == PAGE_PLAY && !held[BTN_L2] && !held[BTN_R2] && (b == BTN_UP || b == BTN_DOWN || b == BTN_LEFT || b == BTN_RIGHT))
        return 0;
    return b <= BTN_RIGHT || b == BTN_X || b == BTN_B;
}

static void pad_init(void)
{
    if (pad_ready)
        return;
    pn_init(&pad);
    pad.tap_mods = PN_BIT(PN_L2); /* START's tap is the app's own (start_used) */
    pad_ready = 1;
}

void ui_button(int b, int down)
{
    if (b < 0 || b >= BTN_COUNT || held[b] == down)
        return;
    if (splash_ms > 0) { /* any press only clears the start-up screen */
        if (down)
            splash_ms = 0;
        return;
    }
    held[b] = down;
    pad_init();
    PnAction pa;
    int l2_tapped = b == BTN_L2 && !down && pn_button(&pad, b, down, (unsigned)now_ms, &pa) && pa.kind == PN_TAP;
    if (!(b == BTN_L2 && !down))
        pn_button(&pad, b, down, (unsigned)now_ms, &pa);
    static int help_ate[BTN_COUNT];
    if (down && help_on && b != BTN_START) { /* help is up: any press closes it and does nothing else */
        help_on = 0, help_ate[b] = 1;
        return;
    }
    if (!down && help_ate[b]) {
        help_ate[b] = 0;
        return;
    }
    if (down && upd_open) { /* the prompt takes the press; letting go of what was held still counts */
        upd_ate[b] = 1;
        update_action(b);
        return;
    }
    if (down && np_is_open()) { /* so does the name pop-up */
        upd_ate[b] = 1;
        name_button(b);
        return;
    }
    if (!down && upd_ate[b]) {
        upd_ate[b] = 0;
        return;
    }
    if (down && held[BTN_START] && (b == BTN_L1 || b == BTN_R1)) { /* on every page, ROUTING and TUNING too */
        start_used = 1, presses[b]++;
        if (b == BTN_R1)
            record_toggle();
        else {
            ui_lock();
            undo_before();
            tap_tempo();
            undo_after(UNDO_TAP);
            ui_unlock();
            changed = 1;
        }
        return;
    }
    if (ui_route_is_open() && b != BTN_START && b != BTN_SELECT && !(b == BTN_R2 && !down && bowing >= 0)) {
        if (down && held[BTN_START]) { /* START + X: the help; START's other combos are the pages' */
            start_used = 1;
            help_on = b == BTN_X;
        }
        else if (down)
            route_button(b, 0);
        return;
    }
    if (ui_pick_open() && b != BTN_START && b != BTN_SELECT) {
        if (down && held[BTN_START]) { /* START + X: the help */
            start_used = 1;
            help_on = b == BTN_X;
        }
        else if (down)
            pick_button(b, 0);
        return;
    }
    if (ui_tune_is_open() && b != BTN_START && b != BTN_SELECT) {
        if (down && held[BTN_START]) { /* START + X: the help; START + LEFT / RIGHT: undo and redo */
            start_used = 1;
            help_on = b == BTN_X;
            if (b == BTN_LEFT || b == BTN_RIGHT) {
                ui_lock();
                undo_step(b == BTN_LEFT ? -1 : 1);
                ui_unlock();
            }
        }
        else if (down)
            tune_button(b, 0);
        return;
    }
    if (b == BTN_R2)
        r2_undo_s = -1;
    if (!down && harm_s >= 0 && (b == BTN_B ? !harm_both : harm_both && (b == BTN_L2 || b == BTN_R2))) {
        /* LATCH: letting go of B (or of either shoulder) ends the harmonic */
        harm_both = 0;
        ui_lock();
        engine_overblow(harm_s, 0);
        ui_unlock();
        harm_s = -1;
        return;
    }
    if (b == BTN_R2 && !down && bowing >= 0) {
        bow_release_ms = REPEAT_GAP_MS; /* stops in ui_tick unless R2 comes back */
        return;
    }
    if (b == BTN_R2 && down && bowing >= 0) {
        bow_release_ms = 0; /* still bowing the same string */
        return;
    }
    if (b == BTN_L2 && page == PAGE_PLAY && !held[BTN_START]) {
        if (!down && bowing >= 0) { /* letting go of L2: back to the plain bow */
            ui_lock();
            engine_overblow(bowing, 0);
            ui_unlock();
        }
        if (!down)
            l2_up_ms = now_ms;
        else if (now_ms - l2_up_ms < REPEAT_GAP_MS)
            return; /* a glitch, not a new pluck */
    }
    if (l2_tapped && !upd_open) {
        ui_lock();
        l2_tap();
        ui_unlock();
    }
    if (b == BTN_START) {
        if (down)
            start_used = 0;
        else if (!start_used) { /* a plain tap: start or stop the drone */
            ui_lock();
            int stopping = live.playing;
            engine_set_playing(!live.playing);
            if (stopping) /* stopping lets the latched strings go too, each over its RELEASE */
                for (int s = 0; s < NS; s++)
                    if (live.latch[s] != LATCH_OFF) {
                        if (harm_s == s)
                            engine_overblow(s, 0), harm_s = -1;
                        engine_latch(s, LATCH_OFF);
                    }
            ui_unlock();
            say("%s", live.playing ? "DRONE ON" : "DRONE OFF");
        }
        return;
    }
    if (down) {
        int pg = page;
        presses[b]++;
        if (jdlog_level() == LOG_DETAIL)
            jdlog("press %s%s%s on %s", held[BTN_L2] && b != BTN_L2 ? "L2+" : "", held[BTN_R2] && b != BTN_R2 ? "R2+" : "",
                  btn_names[b], page_names[page]);
        ui_lock();
        undo_before();
        action(b, 0);
        undo_after(b | page << 5 | sel_cell[page] << 8 | cur_s << 16 | ring << 20 | held[BTN_L2] << 28 | held[BTN_R2] << 29);
        ui_unlock();
        if (page != pg)
            jdlog("page %s", page_names[page]);
    }
}

void ui_tick(int ms)
{
    now_ms += ms;
    if (splash_ms > 0)
        splash_ms -= ms;
    page_ms[page] += ms;
    snap_tick(ms);
    chain_tick();
    pick_tick(ms);
    if (pend_ms >= 0 && (pend_ms += ms) > 700)
        flush_param();
    if (live.chords != last_chords) {
        last_chords = live.chords;
        chords_seen++;
        jdlog("chord %s (%s)", engine_chord_name(), engine_scale_name(song.gp[GP_SCALE]));
    }
    if (bow_release_ms > 0 && (bow_release_ms -= ms) <= 0 && bowing >= 0 && !held[BTN_R2]) {
        hand_bow_ms += now_ms - bow_start_ms;
        if (jdlog_level() == LOG_DETAIL)
            jdlog("hand release voice %d after %.1f s", bowing + 1, (now_ms - bow_start_ms) / 1000.0);
        ui_lock();
        engine_bow(bowing, 0);
        engine_overblow(bowing, 0);
        ui_unlock();
        bowing = -1;
    }
    if (toast_ms > 0)
        toast_ms -= ms;
    char ended[600];
    static int rec_s = -1;
    if (rec_poll(ended, sizeof ended))
        say("%s", ended), toast_ms = 5000, changed = 1;
    if (wr_state() != WR_OFF && rec_s != now_ms / 250) /* the header's light and time, on a still screen too */
        rec_s = now_ms / 250, changed = 1;
    if (upd && upd->state == UP_AVAILABLE && !upd_asked && splash_ms <= 0) {
        upd_asked = upd_open = 1;
        jdlog("update: v%s is out, this is v%s", upd->latest, JD_VERSION);
    }
    if (midi_dirty_ms >= 0 && (midi_dirty_ms += ms) > 1000) { /* the MIDI page's settings, a moment after a change */
        midi_dirty_ms = -1;
        midi_save();
    }
    pad_init();
    PnAction r[8];
    int n = pn_tick(&pad, (unsigned)now_ms, r, 8);
    for (int i = 0; i < n; i++) {
        int b = r[i].button;
        if (np_is_open() && !upd_open && held[b] && b >= BTN_UP && b <= BTN_RIGHT)
            name_button(b);
        if (!held[b] || !repeatable(b) || upd_open || upd_ate[b])
            continue;
        if (ui_route_is_open()) {
            route_button(b, 1);
            continue;
        }
        if (ui_pick_open()) {
            if (!held[BTN_START])
                pick_button(b, r[i].repeat);
            continue;
        }
        if (ui_tune_is_open()) {
            if (!held[BTN_START])
                tune_button(b, r[i].repeat);
            continue;
        }
        ui_lock();
        undo_before();
        action(b, r[i].repeat);
        undo_after(b | page << 5 | sel_cell[page] << 8 | cur_s << 16 | ring << 20 | held[BTN_L2] << 28 | held[BTN_R2] << 29);
        ui_unlock();
    }
}


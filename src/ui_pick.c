/* Two pop-ups to choose by ear, over the page they are opened from. VOICES (A on a VOICE cell): the kinds of voice
 * across the top, the chosen kind's few voices under them. RHYTHMS (START + Y on RHYTHM): ready-made rings for all
 * five strings at once. Each choice is heard as you come to it; A keeps it, one step to undo; B puts back what was. */
#include "ui_int.h"

#define NKIND 7
#define KIND_MAX 5
typedef struct {
    int voice;
    const char *what;
} Pick;
static const struct {
    const char *name;
    int n;
    Pick v[KIND_MAX];
} kinds[NKIND] = {
    {"STRING", 1, {{0, "PLUCKED AND BOWED, AS A TANPURA OR A CELLO"}}},
    {"REEDS", 4, {{1 + EX_LIP, "BRASS, A CONCH, A DIDGERIDOO"}, {1 + EX_REED, "A CLARINET: HOLLOW"},
                  {1 + EX_DOUBLE, "AN OBOE, SHEHNAI OR DUDUK: NASAL"}, {1 + EX_FREE, "A SHENG OR HARMONIUM"}}},
    {"FLUTES", 3, {{1 + EX_FLUTE, "A CONCERT FLUTE"}, {1 + EX_RECORDER, "STEADY AND SWEET, WITH A CHIFF"},
                   {1 + EX_BANSURI, "INDIAN BAMBOO: LONGER, BREATHIER"}}},
    {"GONGS", 4, {{VOICE_PERC(PC_GONG), "A LARGE GONG, BEATING SLOWLY"}, {VOICE_PERC(PC_BONANG), "GAMELAN KETTLE GONGS"},
                  {VOICE_PERC(PC_BOWL), "A SINGING BOWL"}, {VOICE_PERC(PC_GLASS), "A RUBBED GLASS"}}},
    {"PANS", 4, {{VOICE_PERC(PC_HANDPAN), "A HANDPAN: PURE AND WARM"}, {VOICE_PERC(PC_STEELPAN), "A STEEL PAN: BRIGHTER"},
                 {VOICE_PERC(PC_TONGUE), "A STEEL TONGUE DRUM"}, {VOICE_PERC(PC_GENDER), "GAMELAN BARS, SHIMMERING"}}},
    {"DRUMS", 4, {{VOICE_PERC(PC_DRUM), "A SKIN DRUM"}, {VOICE_PERC(PC_CYMBAL), "A CYMBAL, STRUCK OR BOWED"},
                  {VOICE_PERC(PC_CHORD), "METAL TUNED TO THE SCALE'S CHORD"}, {VOICE_PERC(PC_ALIEN), "A METAL THERE ISN'T"}}},
    {"SUNG", 5, {{VOICE_SUNG(0), "A LOW VOICE"}, {VOICE_SUNG(1), "A HIGHER MAN'S VOICE"}, {VOICE_SUNG(2), "A HIGH, CLEAR VOICE"},
                 {VOICE_SUNG(3), "MANY VOICES AT ONCE"}, {VOICE_SUNG(4), "OVERTONES OVER A LOW NOTE"}}},
};

/* RHYTHMS: what each string's two rings are. The pulses that aren't a ring's own (chance, accent, the groove, how long
 * the bow holds) stay the string's; the strings' notes and voices do too. Rates are named by their place in SP_RATE */
enum { R16, R8, R4, R2, RBAR, R2BAR };
typedef struct {
    signed char rate, on, steps, pulses, rot, phase, comp; /* the pluck ring */
    signed char bow, bsteps, bpulses, brot, brate;         /* the bow ring; brate: SP_BRATE, 0 the pluck ring's */
} Rings;
#define NRHYTHM 8
static const struct {
    const char *name, *what;
    Rings r[NS];
} rhythms[NRHYTHM] = {
    {"HELD", "NO PLUCKS: EVERY BOW HOLDS",
     {{R4, 0, 4, 1, 0, 0, 0, 0, 4, 1, 0, 0}, {R4, 0, 4, 1, 0, 0, 0, 0, 4, 1, 0, 0}, {R4, 0, 4, 1, 0, 0, 0, 0, 4, 1, 0, 0},
      {R4, 0, 4, 1, 0, 0, 0, 0, 4, 1, 0, 0}, {R4, 0, 4, 1, 0, 0, 0, 0, 4, 1, 0, 0}}},
    {"TIDE", "THE BOWS SWELL ONE AFTER ANOTHER",
     {{R2, 0, 8, 1, 0, 0, 0, 1, 5, 3, 0, 0}, {R2, 0, 8, 1, 0, 0, 0, 1, 5, 2, 1, 0}, {R2, 0, 8, 1, 0, 0, 0, 1, 5, 2, 2, 0},
      {R2, 0, 8, 1, 0, 0, 0, 1, 5, 2, 3, 0}, {R2, 0, 8, 1, 0, 0, 0, 1, 5, 2, 4, 0}}},
    {"ROUND", "PLUCKED IN TURN, AS A TANPURA IS",
     {{R4, 1, 6, 1, 0, 0, 0, 0, 4, 1, 0, 0}, {R4, 1, 6, 1, 1, 0, 0, 0, 4, 1, 0, 0}, {R4, 1, 6, 1, 2, 0, 0, 0, 4, 1, 0, 0},
      {R4, 1, 6, 1, 3, 0, 0, 0, 4, 1, 0, 0}, {R4, 1, 6, 1, 4, 0, 0, 0, 4, 1, 0, 0}}},
    {"FALLING", "FIVE NOTES RUN DOWN, THEN A REST",
     {{R8, 1, 8, 1, 4, 0, 0, 0, 4, 1, 0, 0}, {R8, 1, 8, 1, 3, 0, 0, 0, 4, 1, 0, 0}, {R8, 1, 8, 1, 2, 0, 0, 0, 4, 1, 0, 0},
      {R8, 1, 8, 1, 1, 0, 0, 0, 4, 1, 0, 0}, {R8, 1, 8, 1, 0, 0, 0, 0, 4, 1, 0, 0}}},
    {"INTERLOCK", "EACH PLAYS IN THE OTHER'S GAPS",
     {{RBAR, 1, 2, 1, 0, 0, COMP_OFF, 0, 4, 1, 0, 0}, {R4, 1, 4, 1, 2, 0, COMP_OFF, 0, 4, 1, 0, 0},
      {R8, 1, 8, 3, 0, 0, COMP_OFF, 0, 4, 1, 0, 0}, {R16, 1, 8, 5, 0, 0, COMP_OFF, 0, 4, 1, 0, 0},
      {R16, 1, 8, 3, 0, 0, COMP_FILL, 0, 4, 1, 0, 0}}},
    {"CROSSED", "2, 3, 4, 5 AND 7 AGAINST EACH OTHER",
     {{R4, 1, 7, 1, 0, 0, 0, 0, 4, 1, 0, 0}, {R4, 1, 5, 1, 0, 0, 0, 0, 4, 1, 0, 0}, {R4, 1, 4, 1, 0, 0, 0, 0, 4, 1, 0, 0},
      {R4, 1, 3, 1, 0, 0, 0, 0, 4, 1, 0, 0}, {R4, 1, 2, 1, 0, 0, 0, 0, 4, 1, 0, 0}}},
    {"DRIFT", "ONE PATTERN, SLOWLY PULLED APART",
     {{R8, 1, 8, 3, 0, 0, 0, 0, 4, 1, 0, 0}, {R8, 1, 8, 3, 0, 1, 0, 0, 4, 1, 0, 0}, {R8, 1, 8, 3, 0, 2, 0, 0, 4, 1, 0, 0},
      {R8, 1, 8, 3, 0, 3, 0, 0, 4, 1, 0, 0}, {R8, 1, 8, 3, 0, 4, 0, 0, 4, 1, 0, 0}}},
    {"HEARTBEAT", "LOW BOWS PULSE, A HIGH NOTE ANSWERS",
     {{R8, 0, 8, 2, 0, 0, 0, 1, 8, 2, 0, 0}, {R8, 0, 8, 2, 0, 0, 0, 1, 8, 2, 0, 0}, {R4, 0, 4, 1, 0, 0, 0, 0, 4, 1, 0, 0},
      {R4, 1, 8, 1, 3, 0, 0, 0, 4, 1, 0, 0}, {R4, 1, 8, 1, 7, 0, 0, 0, 4, 1, 0, 0}}},
};

enum { SHUT, VOICES, RHYTHMS };
static int open_, vs, kind, at, rh; /* rh: the rhythm chosen, -1 none yet */
static int was[NS][NSP];    /* the strings as the pop-up opened */
static RingPlaces places;   /* and where their rings were */
static int kept[NS][NKIND]; /* where each string was in each kind, to come back to */
static int hear_ms;         /* the note waits for the old voice to fade out (20 ms), or it would be lost with it */

int ui_voices_open(void) { return open_ == VOICES; }
int ui_rhythms_open(void) { return open_ == RHYTHMS; }
int ui_pick_open(void) { return open_; }
void pick_close(void) { open_ = SHUT, hear_ms = 0; } /* another song: nothing in it is a pop-up's to put back */

/* the settings of a string the open pop-up sets */
static int its(int p)
{
    return open_ == VOICES ? p == SP_VOICE
                           : (p >= SP_PON && p <= SP_RATE) || p == SP_PPHASE || p == SP_BPHASE || p == SP_COMP || p == SP_BRATE;
}

static void set_its(int (*v)[NSP])
{
    for (int s = 0; s < NS; s++)
        for (int p = 0; p < NSP; p++)
            if (its(p))
                song.sp[s][p] = v[s][p];
}

/* the pop-up on string s's voice */
static void find(int s)
{
    vs = s, kind = at = 0;
    for (int k = 0; k < NKIND; k++)
        for (int i = 0; i < kinds[k].n; i++)
            if (kinds[k].v[i].voice == song.sp[s][SP_VOICE])
                kind = k, at = i;
    kept[s][kind] = at;
}

void voices_open(int s)
{
    memset(kept, 0, sizeof kept);
    memcpy(was, song.sp, sizeof was);
    open_ = VOICES, hear_ms = 0;
    find(s);
}

void rhythms_open(void)
{
    memcpy(was, song.sp, sizeof was);
    ui_lock();
    engine_rings_keep(&places);
    ui_unlock();
    open_ = RHYTHMS, hear_ms = 0, rh = -1;
    if (latch_on())
        say("LATCH RESTS THE RINGS: START + A FOR RINGS");
    else if (!live.playing)
        say("START PLAYS THEM");
}

static void choose(int k, int i)
{
    kind = k, at = kept[vs][k] = i;
    ui_lock();
    song.sp[vs][SP_VOICE] = kinds[k].v[i].voice;
    ui_unlock();
    hear_ms = 60;
    changed = 1;
}

static void choose_rhythm(int i)
{
    rh = i;
    ui_lock();
    for (int s = 0; s < NS; s++) {
        const Rings *r = &rhythms[i].r[s];
        int *P = song.sp[s];
        P[SP_RATE] = r->rate, P[SP_PON] = r->on, P[SP_PSTEPS] = r->steps, P[SP_PPULSES] = r->pulses, P[SP_PROT] = r->rot;
        P[SP_PPHASE] = r->phase, P[SP_COMP] = r->comp, P[SP_BPHASE] = 0;
        P[SP_BON] = r->bow, P[SP_BSTEPS] = r->bsteps, P[SP_BPULSES] = r->bpulses, P[SP_BROT] = r->brot, P[SP_BRATE] = r->brate;
    }
    engine_rings_put(NULL); /* its strings are made to go together */
    ui_unlock();
    changed = 1;
}

/* a press (or its repeat). Takes the lock itself */
void pick_button(int b, int repeat)
{
    int n = kinds[kind].n;
    switch (b) {
    case BTN_LEFT:
    case BTN_RIGHT:
        if (open_ == VOICES) {
            int k = (kind + (b == BTN_RIGHT ? 1 : NKIND - 1)) % NKIND;
            choose(k, kept[vs][k]);
        }
        return;
    case BTN_UP:
    case BTN_DOWN:
        if (open_ == RHYTHMS)
            choose_rhythm(rh < 0 ? (b == BTN_DOWN ? 0 : NRHYTHM - 1) : (rh + (b == BTN_DOWN ? 1 : NRHYTHM - 1)) % NRHYTHM);
        else if (n > 1)
            choose(kind, (at + (b == BTN_DOWN ? 1 : n - 1)) % n);
        return;
    case BTN_L1:
    case BTN_R1: /* another string, the cursor under the pop-up going with it */
        if (open_ != VOICES)
            return;
        find((vs + (b == BTN_R1 ? 1 : NS - 1)) % NS);
        for (int i = 0; i < ncell; i++)
            if (cells[i].kind == CK_S && cells[i].a == vs && cells[i].b == SP_VOICE)
                sel_cell[page] = i;
        hear_ms = 1, changed = 1;
        return;
    case BTN_L2:
        if (!repeat && open_ == VOICES)
            hear_ms = 1;
        return;
    case BTN_A:
    case BTN_MENU: /* kept: from the strings as they were to these, one step */
    case BTN_B: {
        if (repeat)
            return;
        static int now_[NS][NSP];
        ui_lock();
        memcpy(now_, song.sp, sizeof now_);
        set_its(was);
        if (b != BTN_B) {
            undo_before();
            set_its(now_);
            undo_after(-1);
        }
        else if (open_ == RHYTHMS && rh >= 0)
            engine_rings_put(&places);
        ui_unlock();
        const char *as = b == BTN_B ? "AS IT WAS: " : "";
        if (open_ == VOICES)
            say("%s%d %s", as, vs + 1, engine_voice_name(song.sp[vs][SP_VOICE]));
        else
            say("%s", b == BTN_B || rh < 0 ? "THE RHYTHM AS IT WAS" : rhythms[rh].name);
        pick_close();
        changed = 1;
        return;
    }
    }
}

void pick_tick(int ms)
{
    if (!open_ || hear_ms <= 0 || (hear_ms -= ms) > 0)
        return;
    if (!song.on[vs])
        say("STRING %d IS MUTED", vs + 1);
    ui_lock();
    engine_pluck(vs);
    ui_unlock();
}

/* a row of either list: a name, a few words */
static void draw_row(int x, int y, int w, int h, int on, uint32_t col, const char *name, const char *what)
{
    gfx_fill(x, y, w, h, on ? C_PANEL2 : C_BG);
    if (on) {
        gfx_fill(x, y, 5, h, col);
        gfx_rect(x, y, w, h, 2, C_SAND);
    }
    int ty = y + (h - gfx_font_h(FONT_SMALL)) / 2;
    gfx_text(x + 16, ty, name, on ? C_SAND : C_TEXT, FONT_SMALL);
    gfx_text(x + 142, ty, what, on ? C_TEXT : C_DIM, FONT_SMALL);
}

static void draw_frame(int x, int y, int w, int h, const char *head, uint32_t col, const char *right)
{
    gfx_fill_a(0, HEADER_H, SCREEN_W, FOOTER_Y - HEADER_H, 0x000000, 150);
    gfx_fill(x, y, w, h, C_PANEL);
    gfx_rect(x, y, w, h, 2, C_COPPER);
    gfx_text(x + 12, y + 9, head, col, FONT_SMALL);
    gfx_text(x + w - 12 - gfx_text_w(right, FONT_SMALL), y + 9, right, C_DIM, FONT_SMALL);
}

/* RHYTHMS: the list, and under it each string's hits over two bars, plucks as ticks and bows as bars */
static void draw_rhythms(void)
{
    const int x = 20, y = 42, w = SCREEN_W - 2 * x, lh = 30, ly = y + 36 + NRHYTHM * lh + 8, gx = x + 44, gw = w - 56, sh = 23;
    draw_frame(x, y, w, FOOTER_Y - 8 - y, "RHYTHMS FOR ALL FIVE", C_COPPER, rh < 0 ? "YOURS PLAYS" : "B: YOURS");
    for (int i = 0; i < NRHYTHM; i++)
        draw_row(x + 8, y + 36 + i * lh, w - 16, lh - 3, i == rh, C_COPPER, rhythms[i].name, rhythms[i].what);
    const int span = 192; /* two bars, in 24ths of a beat */
    int now_k = live.playing && !latch_on() ? (int)((int64_t)floor(engine_position() * 6.0) % span) : -1;
    for (int s = 0; s < NS; s++) {
        const int *P = song.sp[s];
        int ty = ly + s * sh;
        uint32_t col = song.on[s] ? scol[s] : C_OFF;
        char nm[8];
        snprintf(nm, sizeof nm, "%d", s + 1);
        gfx_text(x + 20, ty, nm, col, FONT_SMALL);
        gfx_fill(gx, ty + 10, gw, 1, C_LINE);
        if (!P[SP_BON])
            gfx_fill(gx, ty + 14, gw, 3, gfx_mix(C_BG, col, 0.35f));
        for (int r = 0; r < NRING; r++) {
            if (!P[RING_P(r, 0)])
                continue;
            int d = engine_rate_t24(engine_ring_rate(s, r));
            for (int k = 0; k < span; k += d) {
                if (engine_lane_hit(s, r, k) != 1)
                    continue;
                int hx = gx + k * gw / span, hw = d * gw / span - 2;
                if (r == RING_BOW)
                    gfx_fill(hx, ty + 13, hw < 2 ? 2 : hw, 5, gfx_mix(C_BG, col, 0.7f));
                else
                    gfx_fill(hx, ty + 3, 4, 10, col);
            }
        }
    }
    for (int k = 0; k <= span; k += 96)
        gfx_fill(gx + k * (gw - 1) / span, ly, 1, NS * sh - 4, C_LINE);
    if (now_k >= 0)
        gfx_fill(gx + now_k * gw / span, ly, 2, NS * sh - 4, C_SAND);
    footer_draw("^v:RHYTHM START:PLAY SEL:CHORD A:KEEP B:CANCEL");
}

static void draw_voices(void)
{
    const int x = 20, y = 76, w = SCREEN_W - 2 * x, tab = (w - 16) / NKIND, vh = 48, h = 88 + KIND_MAX * vh + 10;
    char s[64];
    char head[24];
    snprintf(head, sizeof head, "STRING %d", vs + 1);
    snprintf(s, sizeof s, "WAS %s", engine_voice_name(was[vs][SP_VOICE]));
    draw_frame(x, y, w, h, head, scol[vs], s);
    for (int k = 0; k < NKIND; k++) {
        int tx = x + 8 + k * tab;
        gfx_fill(tx, y + 40, tab - 4, 30, k == kind ? C_COPPER : C_PANEL2);
        gfx_text(tx + (tab - 4 - gfx_text_w(kinds[k].name, FONT_SMALL)) / 2, y + 45, kinds[k].name, k == kind ? C_BG : C_TEXT,
                 FONT_SMALL);
    }
    for (int i = 0; i < kinds[kind].n; i++) {
        const Pick *p = &kinds[kind].v[i];
        draw_row(x + 8, y + 84 + i * vh, w - 16, vh - 6, i == at, scol[vs], engine_voice_name(p->voice), p->what);
    }
    footer_draw("<>:KIND ^v:VOICE L2:HEAR L1/R1:STRING A:KEEP B:CANCEL");
}

/* over the page */
void pick_draw(void)
{
    if (open_ == VOICES)
        draw_voices();
    else if (open_ == RHYTHMS)
        draw_rhythms();
}

const char *pick_help(char *name, int n)
{
    if (open_ == RHYTHMS) {
        snprintf(name, (size_t)n, "RHYTHM: %s", rh < 0 ? "YOURS" : rhythms[rh].name);
        return "Ready-made rings for all five strings at once, heard as you come to them. They set each string's RATE, its two "
               "rings, their PHASE, COMP and B RATE; its note, voice, chance and groove stay. A keeps it (START + LEFT on the page "
               "undoes it), B puts yours back.";
    }
    snprintf(name, (size_t)n, "%d VOICE: %s", vs + 1, engine_voice_name(song.sp[vs][SP_VOICE]));
    return "What the voice is, by kind. Each is plucked as you come to it, with the string's settings as they are. "
           "A keeps it (START + LEFT on the page undoes it), B puts back the voice it was.";
}

/* The MIDI page: each voice's channel, the keys, the clock settings, and the CC map (the defaults, learning
 * and midi.cfg). */
#include "ui_int.h"
#include "midi.h"
#include "safefile.h" /* lib/brickio: saved whole, or the old file kept */

/* ------------------------------------------------------------- MIDI page
 * Which channel each voice listens on, the keys' channel, velocity,
 * aftertouch, the mod wheel and bend (midi.h), then the CC map: a setting
 * for each CC, the defaults below or learned (START + B on any control,
 * then move a knob). All of it belongs to the Brick: kept in midi.cfg, not
 * in songs or presets. */
MidiCfg midi_cfg = {{0, 0, 0, 0, 0}, 0, 100, MT_BOW, MT_BOW, 2, KP_BOTH, KH_SONG, 0, 0, 4, 1, CLKDIV_X1, CLKDIV_X1};
const char *const kp_names[NKP] = {"BOTH", "PLUCK", "BOW", "STRIKE"};
const char *const kh_names[NKH] = {"SONG", "GATE", "LATCH"};
static const char *const mt_names[NMT] = {"OFF", "BOW", "TONE", "SWELL", "VIBRATO", "PITCH", "HARM", "FOLD", "BUZZ"};
const char *midi_target_name(int t) { return t >= 0 && t < NMT ? mt_names[t] : "?"; }
/* the clock divisions (midi.h), here with the rest of the MIDI page's
 * settings so every build that has the page has them */
static const int clkdiv_r[NCLKDIV][2] = {{1, 4}, {1, 3}, {1, 2}, {2, 3}, {1, 1}, {3, 2}, {2, 1}, {3, 1}, {4, 1}};
static const char *const clkdiv_n[NCLKDIV] = {"1/4", "1/3", "1/2", "2/3", "x1", "3/2", "x2", "x3", "x4"};
double midi_clkdiv_ratio(int i)
{
    i = i < 0 || i >= NCLKDIV ? CLKDIV_X1 : i;
    return (double)clkdiv_r[i][0] / clkdiv_r[i][1];
}
const char *midi_clkdiv_name(int i) { return i < 0 || i >= NCLKDIV ? "?" : clkdiv_n[i]; }
int midi_channel_voice(int ch)
{
    for (int s = 0; s < NS; s++)
        if (midi_cfg.vch[s] == ch + 1)
            return s;
    if (midi_cfg.keys_ch == 0 || midi_cfg.keys_ch == ch + 1)
        return cur_s;
    return -1;
}

/* the MIDI CLOCK rows, in above out: each way switched on its own, and its
 * division. CLOCK IN and CLOCK OUT are GP_MIDI's two halves, START IN is
 * GP_MIDISTART (kept in the song, and kept when a preset loads); START OUT,
 * IN DIV and OUT DIV are the Brick's, in midi.cfg. */
const ParamDef m_defs[NM] = {{"CH", 0, 16}, {"CH", 0, 16}, {"CH", 0, 16}, {"CH", 0, 16}, {"CH", 0, 16},
                                    {"KEYS", 0, 16}, {"VEL", 0, 100}, {"TOUCH", 0, NMT - 1},
                                    {"MOD", 0, NMT - 1}, {"BEND", 1, 24}, {"PLAY", 0, NKP - 1},
                                    {"HOLD", 0, NKH - 1}, {"SHIFT", -24, 24}, {"SNAP", 0, 1}, {"POLY", 1, 4},
                                    {"CLOCK IN", 0, 1}, {"START IN", 0, 1}, {"IN DIV", 0, NCLKDIV - 1},
                                    {"CLOCK OUT", 0, 1}, {"START OUT", 0, 1}, {"OUT DIV", 0, NCLKDIV - 1},
                                    {"OUT", 0, 16}, {"OUT", 0, 16}, {"OUT", 0, 16}, {"OUT", 0, 16}, {"OUT", 0, 16}};
int clk_in(void) { return song.gp[GP_MIDI] == MIDI_AUTO || song.gp[GP_MIDI] == MIDI_FOLLOW; }
int clk_out(void) { return song.gp[GP_MIDI] == MIDI_AUTO || song.gp[GP_MIDI] == MIDI_SEND; }
void set_clk(int in, int out)
{
    song.gp[GP_MIDI] = in && out ? MIDI_AUTO : out ? MIDI_SEND : in ? MIDI_FOLLOW : MIDI_OFF;
}
int *m_ref(int b)
{
    static int clk_v; /* CLOCK IN, CLOCK OUT and START IN as a switch, read from the song */
    switch (b) {
    case M_CLKIN: clk_v = clk_in(); return &clk_v;
    case M_CLKOUT: clk_v = clk_out(); return &clk_v;
    case M_STARTIN: clk_v = !song.gp[GP_MIDISTART]; return &clk_v;
    case M_STARTOUT: return &midi_cfg.start_out;
    case M_INDIV: return &midi_cfg.in_div;
    case M_OUTDIV: return &midi_cfg.out_div;
    case M_KEYS: return &midi_cfg.keys_ch;
    case M_VEL: return &midi_cfg.vel;
    case M_AT: return &midi_cfg.at_to;
    case M_MOD: return &midi_cfg.mod_to;
    case M_BEND: return &midi_cfg.bend;
    case M_PLAY: return &midi_cfg.play;
    case M_HOLD: return &midi_cfg.hold;
    case M_SHIFT: return &midi_cfg.shift;
    case M_SNAP: return &midi_cfg.snap;
    case M_POLY: return &midi_cfg.poly;
    default: return b >= M_OCH ? &midi_cfg.out_ch[b - M_OCH] : &midi_cfg.vch[b - M_VCH];
    }
}
int map_top; /* the first row of the map shown */

/* the CC map; CK_S settings act on the voice of the channel the CC comes on */
/* the defaults: numbers MIDI leaves free, in blocks: 14-29 the voice,
 * 85-90 the engine, 102-112 the rings, 113-119 the play; CC 2 chooses the
 * string. The fixed CCs keep their meaning: 1 the mod wheel, 64 sustain,
 * 74 tone, 91 space, 120 / 123 all off; they can't be learned. */
static const CcMap cc_default[] = {
    {2, CCK_STRING, 0, 0},
    {3, CK_G, 0, GP_MODE},        {9, CK_G, 0, GP_SUB},
    /* the voice */
    {14, CK_S, 0, SP_NOTE},       {15, CK_S, 0, SP_FINE},     {16, CK_S, 0, SP_LEVEL},    {17, CK_S, 0, SP_BOW},
    {18, CK_S, 0, SP_DECAY},      {19, CK_S, 0, SP_BRIGHT},   {20, CK_S, 0, SP_FOLD},     {21, CK_S, 0, SP_STIFF},
    {22, CK_S, 0, SP_POS},        {23, CK_S, 0, SP_BUZZ},     {24, CK_S, 0, SP_HARM},     {25, CK_S, 0, SP_VOICE},
    {26, CK_S, 0, SP_PAN},        {27, CK_S, 0, SP_LATK},     {28, CK_S, 0, SP_RELEASE},  {29, CCK_ON, 0, 0},
    /* the engine */
    {85, CK_G, 0, GP_ENGINE},     {86, CK_G, 0, GP_EXCITE},   {87, CK_G, 0, GP_MATERIAL}, {88, CK_G, 0, GP_SCALE},
    {89, CK_G, 0, GP_ROOT},       {90, CK_G, 0, GP_BPM},
    /* the voice's rings */
    {102, CK_S, 0, RING_P(RING_PLUCK, 0)}, {103, CK_S, 0, RING_P(RING_PLUCK, 1)}, {104, CK_S, 0, RING_P(RING_PLUCK, 2)},
    {105, CK_S, 0, RING_P(RING_PLUCK, 3)}, {106, CK_S, 0, RING_P(RING_BOW, 0)},   {107, CK_S, 0, RING_P(RING_BOW, 1)},
    {108, CK_S, 0, RING_P(RING_BOW, 2)},   {109, CK_S, 0, RING_P(RING_BOW, 3)},   {110, CK_S, 0, SP_RATE},
    {111, CK_S, 0, SP_PCHANCE},   {112, CK_S, 0, SP_BCHANCE},
    /* the play */
    {113, CK_G, 0, GP_PLAYMODE},  {114, CK_G, 0, GP_CHANGES}, {115, CK_G, 0, GP_DRIFT},   {116, CK_G, 0, GP_GLIDE},
    {117, CK_G, 0, GP_CUTOFF},    {118, CK_G, 0, GP_MOTION},  {119, CK_G, 0, GP_MASTER},
};
CcMap ccm[NCCM];
int nccm = -1; /* -1: not set up yet */
int midi_dirty_ms = -1; /* changed: written this long after */
int learn_on, learn_idx = -1; /* learning: a new entry, or entry learn_idx again */
static CcMap learn_t;
const ParamDef map_def = {"CC", 0, 127};

void ccm_ready(void)
{
    if (nccm >= 0)
        return;
    memcpy(ccm, cc_default, sizeof cc_default);
    nccm = NCC_DEFAULT;
}

int cc_fixed(int cc) { return cc == 1 || cc == 64 || cc == 74 || cc == 91 || cc == 120 || cc == 123; }

/* what a map entry (or a cell) sets, in a few words */
void target_name(int kind, int a, int b, char *n, int sz)
{
    static const char *const fx_pre[9] = {"DELAY ", "DELAY ", "DELAY ", "VERB ", "VERB ", "VERB ", "", "BIN ", "BIN "};
    switch (kind) {
    case CCK_STRING: snprintf(n, sz, "STRING"); break;
    case CCK_ON: snprintf(n, sz, "STRING ON"); break;
    case CK_S: snprintf(n, sz, "%s", sparam_def(b)->name); break;
    case CK_G: snprintf(n, sz, "%s", gparam_def(b)->name); break;
    case CK_L: snprintf(n, sz, "LFO%d %s", a + 1, lparam_def(b)->name); break;
    case CK_F: snprintf(n, sz, "%s%s", b < 9 ? fx_pre[b] : "", fparam_def(b)->name); break;
    default: snprintf(n, sz, "?"); break;
    }
}

/* START + B on a control: learn it; again, or on the MIDI page's map, as below */
void learn_toggle(const Cell *c)
{
    char nm[32];
    if (learn_on) {
        learn_on = 0, learn_idx = -1;
        say("LEARN CANCELLED");
        return;
    }
    if (c && c->kind == CK_MAP) {
        learn_on = 1, learn_idx = c->a;
        target_name(ccm[(int)c->a].kind, ccm[(int)c->a].a, ccm[(int)c->a].b, nm, sizeof nm);
    }
    else if (c && (c->kind == CK_S || c->kind == CK_G || c->kind == CK_L || c->kind == CK_F)) {
        learn_on = 1, learn_idx = -1;
        learn_t = (CcMap){0, c->kind, c->kind == CK_L ? c->a : 0, c->b};
        target_name(c->kind, learn_t.a, c->b, nm, sizeof nm);
    }
    else {
        say("PICK A CONTROL TO LEARN");
        return;
    }
    say("LEARN %s: MOVE A KNOB", nm);
}

int ui_midi_learning(void) { return learn_on; }

/* a CC came while learning: it now sets the control (a CC sets one thing) */
static void learn_cc(int cc)
{
    char nm[32];
    learn_on = 0;
    ccm_ready();
    if (cc_fixed(cc)) {
        say("CC %d IS FIXED: LEARN ANOTHER", cc);
        learn_idx = -1;
        return;
    }
    int k = learn_idx;
    if (k < 0) /* the control already mapped: its CC moves */
        for (int i = 0; i < nccm; i++)
            if (ccm[i].kind == learn_t.kind && ccm[i].a == learn_t.a && ccm[i].b == learn_t.b)
                k = i;
    for (int i = 0; i < nccm; i++) /* the CC leaves whatever it set before */
        if (i != k && ccm[i].cc == cc) {
            memmove(&ccm[i], &ccm[i + 1], (size_t)(nccm - i - 1) * sizeof ccm[0]);
            nccm--;
            if (k > i)
                k--;
            i--;
        }
    if (k < 0) {
        if (nccm >= NCCM) {
            say("MIDI MAP FULL: DELETE ONE ON MIDI");
            learn_idx = -1;
            return;
        }
        k = nccm++;
        ccm[k] = learn_t;
    }
    ccm[k].cc = cc;
    learn_idx = -1;
    target_name(ccm[k].kind, ccm[k].a, ccm[k].b, nm, sizeof nm);
    say("CC %d: %s", cc, nm);
    midi_dirty_ms = 0;
}

void map_delete(int k)
{
    if (k < 0 || k >= nccm)
        return;
    say("CC %d FORGOTTEN", ccm[k].cc);
    memmove(&ccm[k], &ccm[k + 1], (size_t)(nccm - k - 1) * sizeof ccm[0]);
    nccm--;
    midi_dirty_ms = 0;
}

static void midi_cfg_path(char *b, int n) { snprintf(b, n, "%s/midi.cfg", preset_dir); }

void midi_save(void)
{
    char p[512];
    midi_cfg_path(p, sizeof p);
    SafeFile sf;
    FILE *f = safe_open(&sf, p);
    if (!f)
        return;
    ccm_ready();
    fprintf(f, "%s %d %d %d %d\n", MIDI_CFG_MAGIC, NSP, NGP, NLP, NFX);
    fprintf(f, "vch");
    for (int s = 0; s < NS; s++)
        fprintf(f, " %d", midi_cfg.vch[s]);
    fprintf(f, "\noch");
    for (int s = 0; s < NS; s++)
        fprintf(f, " %d", midi_cfg.out_ch[s]);
    fprintf(f, "\nkeys %d\nvel %d\nat %d\nmod %d\nbend %d\nplay %d\nhold %d\nshift %d\nsnap %d\npoly %d\nstartout %d\nindiv %d\noutdiv %d\nmaps %d\n",
            midi_cfg.keys_ch, midi_cfg.vel, midi_cfg.at_to, midi_cfg.mod_to, midi_cfg.bend, midi_cfg.play, midi_cfg.hold,
            midi_cfg.shift, midi_cfg.snap, midi_cfg.poly, midi_cfg.start_out, midi_cfg.in_div, midi_cfg.out_div, nccm);
    for (int i = 0; i < nccm; i++)
        fprintf(f, "map %d %d %d %d\n", ccm[i].cc, ccm[i].kind, ccm[i].a, ccm[i].b);
    if (!safe_close(&sf, 0))
        say("MIDI SETTINGS NOT SAVED: CARD FULL?");
}

void ui_midi_load(void)
{
    char p[512], ln[128];
    midi_cfg_path(p, sizeof p);
    ccm_ready();
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    int nsp, ngp, nlp, nfx, same = 0, n = 0, maps = -1;
    CcMap m[NCCM];
    if (fgets(ln, sizeof ln, f) && sscanf(ln, "jdmidi 1 %d %d %d %d", &nsp, &ngp, &nlp, &nfx) == 4)
        same = nsp <= NSP && ngp == NGP && nlp == NLP && nfx <= NFX; /* the map's numbers mean the same (new string and effect params come last) */
    while (fgets(ln, sizeof ln, f)) {
        int a[5];
        if (sscanf(ln, "vch %d %d %d %d %d", &a[0], &a[1], &a[2], &a[3], &a[4]) == 5)
            for (int s = 0; s < NS; s++)
                midi_cfg.vch[s] = clampi(a[s], 0, 16);
        else if (sscanf(ln, "och %d %d %d %d %d", &a[0], &a[1], &a[2], &a[3], &a[4]) == 5)
            for (int s = 0; s < NS; s++)
                midi_cfg.out_ch[s] = clampi(a[s], 0, 16);
        else if (sscanf(ln, "keys %d", &a[0]) == 1)
            midi_cfg.keys_ch = clampi(a[0], 0, 16);
        else if (sscanf(ln, "vel %d", &a[0]) == 1)
            midi_cfg.vel = clampi(a[0], 0, 100);
        else if (sscanf(ln, "at %d", &a[0]) == 1)
            midi_cfg.at_to = clampi(a[0], 0, NMT - 1);
        else if (sscanf(ln, "mod %d", &a[0]) == 1)
            midi_cfg.mod_to = clampi(a[0], 0, NMT - 1);
        else if (sscanf(ln, "bend %d", &a[0]) == 1)
            midi_cfg.bend = clampi(a[0], 1, 24);
        else if (sscanf(ln, "play %d", &a[0]) == 1)
            midi_cfg.play = clampi(a[0], 0, NKP - 1);
        else if (sscanf(ln, "hold %d", &a[0]) == 1)
            midi_cfg.hold = clampi(a[0], 0, NKH - 1);
        else if (sscanf(ln, "shift %d", &a[0]) == 1)
            midi_cfg.shift = clampi(a[0], -24, 24);
        else if (sscanf(ln, "snap %d", &a[0]) == 1)
            midi_cfg.snap = clampi(a[0], 0, 1);
        else if (sscanf(ln, "poly %d", &a[0]) == 1)
            midi_cfg.poly = clampi(a[0], 1, 4);
        else if (sscanf(ln, "startout %d", &a[0]) == 1)
            midi_cfg.start_out = clampi(a[0], 0, 1);
        else if (sscanf(ln, "indiv %d", &a[0]) == 1)
            midi_cfg.in_div = clampi(a[0], 0, NCLKDIV - 1);
        else if (sscanf(ln, "outdiv %d", &a[0]) == 1)
            midi_cfg.out_div = clampi(a[0], 0, NCLKDIV - 1);
        else if (sscanf(ln, "maps %d", &a[0]) == 1)
            maps = a[0];
        else if (same && n < NCCM && sscanf(ln, "map %d %d %d %d", &a[0], &a[1], &a[2], &a[3]) == 4 && a[0] >= 0 &&
                 a[0] < 128 && !cc_fixed(a[0]))
            m[n++] = (CcMap){a[0], a[1], a[2], a[3]};
    }
    fclose(f);
    if (same && maps >= 0) {
        memcpy(ccm, m, sizeof m[0] * (size_t)n);
        nccm = n;
    }
}

/* ------------------------------------------------------------- MIDI CC */

/* the most a CC sets: the built in scales, so a knob set up before there were others finds each where it was */
static int cc_max(const Cell *c, const ParamDef *d) { return c->kind == CK_G && c->b == GP_SCALE ? SCALE_OWN - 1 : d->max; }

static int midi_cc_apply(int ch, int cc, int v);
/* a knob turned is a step to undo, as a press is (one step while it keeps turning) */
int ui_midi_cc(int ch, int cc, int v)
{
    if (cc == CC_PROGRAM) { /* A on a preset of the SONG page: 1-10. The rest are for something else on the cable */
        if (v >= NPRESET)
            return 0;
        ui_lock();
        undo_before();
        preset_load(v);
        undo_after(1000 + cc);
        ui_unlock();
        changed = 1;
        return 1;
    }
    undo_before();
    int r = midi_cc_apply(ch, cc, v);
    undo_after(1000 + cc);
    return r;
}

static int midi_cc_apply(int ch, int cc, int v)
{
    ccm_ready();
    if (learn_on) {
        learn_cc(cc);
        return 1;
    }
    const CcMap *m = NULL;
    for (int i = 0; i < nccm && !m; i++)
        if (ccm[i].cc == cc)
            m = &ccm[i];
    if (!m)
        return 0;
    int vs = midi_channel_voice(ch), s = vs >= 0 ? vs : cur_s; /* the voice of the channel */
    v = v < 0 ? 0 : v > 127 ? 127 : v;
    if (m->kind == CCK_STRING) {
        int s = v * NS / 128;
        if (s != cur_s) {
            cur_s = s;
            say("STRING %d", s + 1);
        }
        return 1;
    }
    if (m->kind == CCK_ON) {
        int on = v >= 64;
        if (song.on[s] != on) {
            song.on[s] = on;
            changed = 1;
            say("STRING %d %s", s + 1, on ? "ON" : "MUTED");
        }
        return 1;
    }
    Cell c;
    memset(&c, 0, sizeof c);
    c.kind = (short)m->kind, c.a = (short)(m->kind == CK_S ? s : m->a), c.b = (short)m->b;
    const ParamDef *d;
    int *p = cell_ref(&c, &d);
    if (c.kind == CK_S && c.b == SP_RATE) /* the rates by length, not by number */
        set_cell(&c, d, p, engine_rate_at(((NRATE - 1) * v + 63) / 127));
    else if (c.kind == CK_S && c.b == SP_BRATE) { /* SAME at the bottom, then by length */
        int x = (NRATE * v + 63) / 127;
        set_cell(&c, d, p, x ? engine_rate_at(x - 1) + 1 : 0);
    }
    else
        set_cell(&c, d, p, d->min + ((cc_max(&c, d) - d->min) * v + 63) / 127);
    return 1;
}

/* the implementation chart's CC table, as Markdown */
void ui_midi_chart(FILE *f)
{
    fprintf(f, "| CC | Setting | Range |\n|---|---|---|\n");
    for (int i = 0; i < NCC_DEFAULT; i++) {
        const CcMap *m = &cc_default[i];
        if (m->kind == CCK_STRING) {
            fprintf(f, "| %d | STRING: the one the string CCs act on | 0-25 1, 26-50 2, 51-76 3, 77-101 4, "
                       "102-127 5 |\n", m->cc);
            continue;
        }
        if (m->kind == CCK_ON) {
            fprintf(f, "| %d | String ON | 0-63 muted, 64-127 on |\n", m->cc);
            continue;
        }
        Cell c;
        memset(&c, 0, sizeof c);
        c.kind = (short)m->kind, c.b = (short)m->b;
        const ParamDef *d;
        cell_ref(&c, &d);
        if (m->kind == CK_S && m->b == SP_RATE)
            fprintf(f, "| %d | String RATE | 1/32 to 2 BARS, shortest to longest (triplets, dotted and quintuple between) |\n",
                    m->cc);
        else
            fprintf(f, "| %d | %s%s | %d to %d |\n", m->cc, m->kind == CK_S ? "String " : "", d->name, d->min, cc_max(&c, d));
    }
}


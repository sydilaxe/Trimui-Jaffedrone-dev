/* The scales, and every setting's name, range, default and how it is shown. */
#include "engine_int.h"

/* ------------------------------------------------------------ scales
 *
 * A scale is one octave of degrees in cents. SP_NOTE counts degrees above
 * the root, so a five-tone scale spans an octave in five steps. The style
 * decides what SELECT (and CHANGES) does next:
 *   ST_CHORD    chords stacked from the scale, moving by fourths, fifths,
 *               steps and thirds, drifting away and coming home, with smooth
 *               voice leading (common tones stay, the rest move least);
 *   ST_RAGA     a tanpura below (Sa and Pa, or Ma when the raga has no Pa)
 *               while the upper strings wander a step or two at a time;
 *   ST_GAMELAN  a gong tone, a kempyung pair, and a shimmering unison pair
 *               (ombak), the whole block moving in parallel. */

/* just ratios in cents: 16/15 111.73, 9/8 203.91, 7/6 266.87, 6/5 315.64,
 * 5/4 386.31, 4/3 498.04, 11/8 551.32, 45/32 590.22, 3/2 701.96, 8/5 813.69,
 * 13/8 840.53, 5/3 884.36, 27/16 905.87, 7/4 968.83, 9/5 1017.60, 15/8 1088.27 */
const Scale scales[NSCALE] = {
    {"EQUAL", 12, {0, 100, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 1100}, ST_CHORD, {0}, 7, {0, 2, 3, 5, 7, 9, 10}},
    {"JUST MAJOR", 7, {0, 203.91f, 386.31f, 498.04f, 701.96f, 884.36f, 1088.27f}, ST_CHORD, {0}, 0, {0}},
    {"JUST MINOR", 7, {0, 203.91f, 315.64f, 498.04f, 701.96f, 813.69f, 1017.60f}, ST_CHORD, {0}, 0, {0}},
    {"HARMONICS", 8, {0, 203.91f, 386.31f, 551.32f, 701.96f, 840.53f, 968.83f, 1088.27f}, ST_CHORD, {0}, 0, {0}},
    {"PENTA JUST", 5, {0, 203.91f, 386.31f, 701.96f, 884.36f}, ST_CHORD, {0}, 0, {0}},
    {"SEPTIMAL", 5, {0, 266.87f, 498.04f, 701.96f, 968.83f}, ST_CHORD, {0}, 0, {0}},
    {"YAMAN", 7, {0, 203.91f, 386.31f, 590.22f, 701.96f, 905.87f, 1088.27f}, ST_RAGA,
     {"Sa", "Re", "Ga", "MA", "Pa", "Dha", "Ni"}, 0, {0}},
    {"BHAIRAV", 7, {0, 111.73f, 386.31f, 498.04f, 701.96f, 813.69f, 1088.27f}, ST_RAGA,
     {"Sa", "re", "Ga", "Ma", "Pa", "dha", "Ni"}, 0, {0}},
    {"KAFI", 7, {0, 203.91f, 315.64f, 498.04f, 701.96f, 884.36f, 1017.60f}, ST_RAGA,
     {"Sa", "Re", "ga", "Ma", "Pa", "Dha", "ni"}, 0, {0}},
    {"BHUPALI", 5, {0, 203.91f, 386.31f, 701.96f, 884.36f}, ST_RAGA, {"Sa", "Re", "Ga", "Pa", "Dha"}, 0, {0}},
    {"MALKAUNS", 5, {0, 315.64f, 498.04f, 813.69f, 1017.60f}, ST_RAGA, {"Sa", "ga", "Ma", "dha", "ni"}, 0, {0}},
    {"SLENDRO", 5, {0, 231, 474, 717, 955}, ST_GAMELAN, {"ji", "ro", "lu", "mo", "nem"}, 0, {0}},
    {"PELOG", 7, {0, 120, 270, 540, 670, 785, 950}, ST_GAMELAN, {"ji", "ro", "lu", "pat", "mo", "nem", "pi"}, 0, {0}},
    {"SELISIR", 5, {0, 128, 262, 668, 792}, ST_GAMELAN, {"ding", "dong", "deng", "dung", "dang"}, 0, {0}},
    /* Balinese gong kebyar: Toth's three tuning profiles from 49 gamelan
     * (as reproduced by Vitale and Sethares 2021), from the close small
     * steps of BEGBEG to the wide ones of TIRUS */
    {"BEGBEG", 5, {0, 120, 234, 666, 747}, ST_GAMELAN, {"ding", "dong", "deng", "dung", "dang"}, 0, {0}},
    {"SEDANG", 5, {0, 136, 291, 670, 804}, ST_GAMELAN, {"ding", "dong", "deng", "dung", "dang"}, 0, {0}},
    {"TIRUS", 5, {0, 197, 377, 724, 828}, ST_GAMELAN, {"ding", "dong", "deng", "dung", "dang"}, 0, {0}},
};

const ParamDef sparams[NSP] = {
    {"NOTE", -24, 24},  {"FINE", -50, 50}, {"LEVEL", 0, 100}, {"BOW", 0, 100},  {"DECAY", 0, 100},
    {"BRIGHT", 0, 100}, {"FOLD", 0, 100},  {"STIFF", 0, 100}, {"POS", 0, 100},  {"BUZZ", 0, 100},
    {"PLUCK", 0, 1},    {"P STEPS", 1, 16}, {"P PULSES", 1, 16}, {"P ROTATE", 0, 15},
    {"BOW RING", 0, 1}, {"B STEPS", 1, 16}, {"B PULSES", 1, 16}, {"B ROTATE", 0, 15}, {"RATE", 0, NRATE - 1},
    {"PAN", -50, 50},   {"P CHANCE", 0, 100}, {"B CHANCE", 0, 100}, {"HARM", 0, 4}, {"GATE", 0, 100},
    {"VOICE", 0, NEXCITE + NPERC + NSUNG}, {"RELEASE", 0, 100}, {"ATTACK", 0, 100}, {"AURA", 0, 3},
    {"ACCENT", 0, 100}, {"P PHASE", 0, NPHASE - 1}, {"B PHASE", 0, NPHASE - 1}, {"SWING", 0, 100},
    {"FEEL", 0, NFEEL - 1}, {"LOOSE", 0, 100}, {"COMP", 0, NCOMP - 1}, {"B RATE", 0, NRATE},
    {"B LEN", 0, NBLEN - 1}};
const ParamDef gparams[NGP] = {{"VOICING", 0, 1},   {"SCALE", 0, SCALE_OWN}, {"ROOT", 24, 72},
                                      {"CHANGES", 0, 5},   {"BPM", 40, 200},         {"DRIFT", 0, 100},
                                      {"GLIDE", 0, 7},     {"CUTOFF", 0, 100},       {"MASTER", 0, 100},
                                      {"WIFI SYNC", 0, NSYNCMODE - 1}, {"MOTION", 0, 100},
                                      {"HOME", 0, 100},    {"COLOR", 0, 100},        {"EVOLVE", 0, 100},
                                      {"CHANCE", 0, 100},  {"RELATE", 0, 2},          {"ENGINE", 0, NENGINE - 1},
                                      {"EXCITER", 0, NEXCITE - 1}, {"BORE", 0, NMATERIAL - 1},
                                      {"SUB", 0, 100},     {"SUB DIV", 0, NSUBDIV - 1}, {"SUB RES", 0, 100},
                                      {"ATTACK", 0, 100},  {"RELEASE", 0, 100},     {"KEY LOCK", 0, 1},
                                      {"MODE", 0, NMODAL - 1}, {"PROG", 0, NPROGMODE - 1},
                                      {"PLAY MODE", 0, NPLAYMODE - 1}, {"OUTPUT", 0, 1},
                                      {"CLOCK ON", 0, 1},  {"PPQN", 0, NPPQN - 1},    {"PULSE", 1, 20},
                                      {"MIDI", 0, NMIDIMODE - 1}, {"START", 0, 1},
                                      {"MORPH", 0, 100},   {"FADE", 0, NFADE - 1}};
const ParamDef lparams[NLP] = {{"RATE", 0, 6}, {"SHAPE", 0, NSH - 1}, {"TO", 0, NLT - 1}, {"DEPTH", 0, 100}};
const ParamDef fparams[NFX] = {{"TIME", 0, 7},   {"FEEDBK", 0, 95}, {"MIX", 0, 100},
                                      {"SEND", 0, 100}, {"TIME", 0, 100},  {"TONE", 0, 100},
                                      {"BEAT", 0, NBEAT - 1}, {"DEPTH", 0, 100}, {"MODE", 0, NBINMODE - 1},
                                      {"COUPLE", 0, 100}, {"BODY", 0, 100}, {"TYPE", 0, NBODY - 1},
                                      {"SYMP", 0, NSYMP}, {"S TUNE", 0, NSTUNE - 1}, {"S OCT", -1, 2},
                                      {"S LEVEL", 0, 100}, {"S RING", 0, 100}, {"AMOUNT", 0, 100},
                                      {"TYPE 2", 0, NBODY - 1}, {"BLEND", 0, 100}};
/* rhythm step lengths in 16ths */
/* ring step lengths, in 24ths of a beat: the first six are the old ones
 * (their numbers are in saved songs), then the triplets, dotted and
 * quintuple ones; rate_order walks them shortest to longest */
const int rate_t24[NRATE] = {6, 12, 24, 48, 96, 192, 3, 4, 8, 16, 18, 30, 36, 60,
                                    2, 32, 9, 72, 15}; /* (and these fill the grid below: 0.10) */
static const char *const rate_names[NRATE] = {"1/16", "1/8", "1/4",  "1/2",  "1 BAR", "2 BARS", "1/32",
                                              "1/16T", "1/8T", "1/4T", "1/8.", "5/16", "1/4.", "5/8",
                                              "1/32T", "1/2T", "1/16.", "1/2.", "5/32"};
static const int rate_order[NRATE] = {14, 6, 7, 0, 8, 16, 1, 18, 9, 10, 2, 11, 15, 12, 3, 13, 17, 4, 5};
/* the rates as a grid: a note value (1/32 .. 2 BARS) by a feel (straight, triplet, dotted, quintuple);
 * -1 where there is none */
static const int rate_grid[NRATEFEEL][NRATEVAL] = {
    {6, 0, 1, 2, 3, 4, 5},       /* straight */
    {14, 7, 8, 9, 15, -1, -1},   /* triplet: two thirds */
    {-1, 16, 10, 12, 17, -1, -1}, /* dotted: half again */
    {-1, -1, 18, 11, 13, -1, -1}, /* quintuple: five quarters */
};
void engine_rate_cell(int r, int *value, int *feel)
{
    for (int f = 0; f < NRATEFEEL; f++)
        for (int v = 0; v < NRATEVAL; v++)
            if (rate_grid[f][v] == r) {
                *value = v, *feel = f;
                return;
            }
    *value = 1, *feel = 0;
}
int engine_rate_of(int value, int feel)
{
    if (value < 0 || value >= NRATEVAL || feel < 0 || feel >= NRATEFEEL)
        return -1;
    return rate_grid[feel][value];
}
int engine_rate_t24(int r) { return rate_t24[r < 0 || r >= NRATE ? 0 : r]; }
int engine_rate_rank(int r)
{
    for (int i = 0; i < NRATE; i++)
        if (rate_order[i] == r)
            return i;
    return 0;
}
int engine_rate_at(int rank) { return rate_order[rank < 0 ? 0 : rank >= NRATE ? NRATE - 1 : rank]; }
int engine_rate_step(int r, int dir) { return engine_rate_at(engine_rate_rank(r) + dir); }
const int change_bars[6] = {0, 1, 2, 4, 8, 16};
static const char *const change_names[6] = {"OFF", "1 BAR", "2 BARS", "4 BARS", "8 BARS", "16 BARS"};
static const char *const body_names[NBODY] = {"WOOD", "GOURD", "BRONZE", "TUNED", "METAL", "CERAMIC", "GLASS"};
/* binaural beats, Hz: fine steps through delta and theta (where sleep and
 * meditation work is done: about 3 Hz for deep sleep, 6 Hz for meditation),
 * the 7.83 Hz Schumann resonance, alpha, beta and 40 Hz gamma */
const float beat_hz[NBEAT] = {0.f, 0.1f, 0.2f, 0.3f, 0.5f, 0.75f, 1.f, 1.5f, 2.f, 2.5f, 3.f,
                                     3.5f, 4.f, 4.5f, 5.f, 5.5f, 6.f, 6.5f, 7.f, 7.5f, 7.83f, 8.f,
                                     9.f, 10.f, 10.5f, 11.f, 12.f, 14.f, 16.f, 20.f, 25.f, 30.f, 40.f};
static const char *const binmode_names[NBINMODE] = {"FREE", "TEMPO", "A>T 10M", "T>D 15M", "OMBAK"};
int beat_index(float hz)
{
    int best = 0;
    for (int i = 1; i < NBEAT; i++)
        if (fabsf(beat_hz[i] - hz) < fabsf(beat_hz[best] - hz))
            best = i;
    return hz > 0.f ? (best ? best : 1) : 0;
}
static const char *const stune_names[NSTUNE] = {"SCALE", "CHORD", "CHORD+", "DRONE", "FIFTHS"};
const char *const note_names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const sync_names[NSYNCMODE] = {"OFF", "AUTO", "LEAD", "FOLLOW"};
const float lfo_div16[7] = {64.f, 32.f, 16.f, 8.f, 4.f, 2.f, 1.f};
static const char *const lfo_rate_names[7] = {"4 BARS", "2 BARS", "1 BAR", "1/2", "1/4", "1/8", "1/16"};
static const char *const shape_names[NSH] = {"SINE", "TRI", "SAW", "SQUARE", "RANDOM"};
static const char *const target_names[NLT] = {"CUTOFF", "LEVEL", "PITCH", "BOW", "DELAY", "REVERB",
                                                   "SWING", "LOOSE", "PULSES", "ROTATE", "BODY", "VOWEL"};
const float dly_div16[8] = {1.f, 2.f, 3.f, 4.f, 6.f, 8.f, 12.f, 16.f};
static const char *const dly_names[8] = {"1/16", "1/8", "3/16", "1/4", "3/8", "1/2", "3/4", "1 BAR"};
/* GLIDE: how long a note change takes to settle, in 16ths of the tempo */
const float glide_div16[8] = {0.f, 0.5f, 1.f, 2.f, 4.f, 8.f, 16.f, 32.f};
static const char *const glide_names[8] = {"OFF", "1/32", "1/16", "1/8", "1/4", "1/2", "1 BAR", "2 BARS"};
/* {note, fine, level, bow, decay, bright, fold, stiff, pos, buzz,
 *  pluck on, steps, pulses, rotate, bow ring on, steps, pulses, rotate, rate, pan,
 *  pluck chance, bow chance, harm, gate, voice, release, latch bow attack}
 * Notes are JUST MAJOR degrees: root, fifth, octave, twelfth, two octaves.
 * Each string has its own sparse pluck rhythm; the top string's bow ring
 * breathes in and out, the other bows play continuously. */
/* the default rings: a steady pulse and two rhythms across it, gently. String
 * 1 plucks every half note, 2 plucks 3 in 8 on eighths, 3 plucks 2 in 3 on
 * quarter triplets (three against two, slowly), 4 only drones and 5 plucks
 * 2 in 5 on 5/16ths, now and then. They move a little (JDR20): string 2's
 * pluck ring turns a step every 8 bars, and string 5 lilts, loosely */
const int def_sp[NS][NSP] = {{0, 0, 80, 30, 85, 45, 0, 0, 0, 0, 1, 2, 1, 0, 0, 4, 2, 0, 2, 0, 100, 100, 0, 0, 0, 55, 68, 0, 35, 0, 0, 0, 0, 0, 0, 0, 0},
                                    {4, -4, 65, 40, 90, 40, 0, 0, 0, 0, 1, 8, 3, 0, 0, 5, 3, 0, 1, -22, 100, 100, 0, 0, 0, 55, 68, 0, 30, 2, 0, 0, 0, 0, 0, 0, 0},
                                    {7, 3, 55, 35, 90, 55, 0, 0, 0, 0, 1, 3, 2, 0, 0, 3, 2, 0, 9, 22, 100, 100, 0, 0, 0, 55, 68, 0, 30, 0, 0, 0, 0, 0, 0, 0, 0},
                                    {11, 0, 40, 50, 90, 65, 0, 0, 0, 0, 0, 5, 3, 0, 0, 7, 3, 0, 2, -12, 100, 100, 0, 0, 0, 55, 68, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                                    {14, 2, 30, 50, 93, 70, 0, 0, 0, 0, 1, 5, 2, 0, 0, 5, 3, 0, 11, 12, 75, 100, 0, 0, 0, 55, 68, 0, 25, 0, 0, 35, 1, 20, 0, 0, 0}};
const int def_gp[NGP] = {MODE_CHORD, 1, 45, 4, 72, 30, 3, 70, 80, SYNC_OFF, 50, 50, 45, 30, 75, 1,
                                ENG_STRINGS, EX_FLUTE, MAT_WOOD, 0, SUB_OCT, 60, 20, 45, 0, MODAL_AUTO, PROG_FREE, PLAY_RINGS,
                                OUT_STEREO, 0, 1, 5, MIDI_AUTO, 0, 0, 2};
static const char *const engine_names[NENGINE] = {"STRINGS", "WIND"};
static const char *const excite_names[NEXCITE] = {"LIP", "REED", "DOUBLE", "FLUTE", "FREE", "RECORDER", "BANSURI"};
static const char *const material_names[NMATERIAL] = {"WOOD", "METAL", "CERAMIC", "GLASS"};
const int def_lfo[NLFO][NLP] = {{2, SH_SINE, LT_CUTOFF, 35}, {4, SH_TRI, LT_LEVEL, 0}, {0, SH_SINE, LT_BODY, 0}};
/* delay MIX and reverb SEND start at 0: the effects off until wanted, like binaural */
const int def_fx[NFX] = {5, 45, 0, 0, 60, 55, 0, 100, 0, 30, 35, BODY_WOOD, 7, STUNE_CHORD, 1, 45, 70, 0, BODY_BRONZE, 0};

const ParamDef *sparam_def(int p) { return &sparams[p]; }
/* in WIND the string controls take on their wind meanings */
int engine_voice_wind(int s) { return vkind(song.sp[s][SP_VOICE]) == 1; }
int engine_voice_perc(int s) { return vkind(song.sp[s][SP_VOICE]) == 2; }
int engine_voice_sung(int s) { return vkind(song.sp[s][SP_VOICE]) == 3; }
int engine_wind_count(const Song *g)
{
    int n = 0;
    for (int s = 0; s < NS; s++)
        n += vkind(g->sp[s][SP_VOICE]) == 1;
    return n;
}
int engine_perc_count(const Song *g)
{
    int n = 0;
    for (int s = 0; s < NS; s++)
        n += vkind(g->sp[s][SP_VOICE]) == 2;
    return n;
}
static const char *const perc_names[NPERC] = {"GENDER", "BONANG", "GONG",  "BOWL",  "HANDPAN", "STEELPAN",
                                              "TONGUE", "CYMBAL", "DRUM",  "GLASS", "CHORD",   "ALIEN"};
static const char *const sung_names[NSUNG] = {"BASS", "TENOR", "SOPRANO", "CHOIR", "THROAT"};
const char *engine_voice_name(int v)
{
    if (vkind(v) == 3)
        return sung_names[v - VOICE_SUNG(0)];
    return v == 0 ? "STRING" : v <= NEXCITE ? excite_names[v - 1] : perc_names[v - 1 - NEXCITE];
}
const char *sparam_name(int s, int p)
{
    if (engine_voice_perc(s))
        switch (p) {
        case SP_DECAY: return "RING";
        case SP_BRIGHT: return "MALLET";
        case SP_STIFF: return "STRETCH";
        case SP_POS: return "SPOT";
        case SP_BUZZ: return "SIZZLE";
        case SP_HARM: return "SING";
        case SP_PON: return "STRIKE";
        }
    if (engine_voice_sung(s))
        switch (p) {
        case SP_BOW: return "BREATH";
        case SP_DECAY: return "AIR";
        case SP_STIFF: return "HEAD";
        case SP_POS: return song.sp[s][SP_VOICE] == VOICE_SUNG(SG_THROAT) ? "HARM" : "VOWEL";
        case SP_BUZZ: return "RASP";
        case SP_HARM: return "REG";
        case SP_PON: return "SYLLABLE";
        case SP_BON: return "BREATH RING";
        }
    if (engine_voice_wind(s))
        switch (p) {
        case SP_BOW: return "BREATH";
        case SP_DECAY: return "AIR";
        case SP_STIFF: return "EMBOUCH";
        case SP_POS: return "VIBRATO";
        case SP_BUZZ: return "GROWL";
        case SP_HARM: return "REG";
        case SP_PON: return "TONGUE";
        case SP_BON: return "BREATH RING";
        }
    return sparams[p].name;
}
const ParamDef *gparam_def(int p) { return &gparams[p]; }
const ParamDef *lparam_def(int p) { return &lparams[p]; }
const ParamDef *fparam_def(int p) { return &fparams[p]; }
const int ppqn_values[NPPQN] = {1, 2, 4, 8, 16, 24, 32};
int clk_ppqn_value(int i) { return ppqn_values[i]; }
int engine_nscales(void) { return NSCALE; }
const char *engine_scale_name(int sc) { return sc == SCALE_OWN ? (song.own.name[0] ? song.own.name : "OWN") : scales[sc].name; }

void note_name(int midi, char *b, int n) { snprintf(b, n, "%s%d", note_names[midi % 12], midi / 12 - 1); }


void engine_degree_name(int d, char *b, int n)
{
    const Scale *sc = cur_scale();
    int o = fdiv(d, sc->n), i = d - o * sc->n;
    if (sc->deg[0]) {
        /* sargam / gamelan names, octave marks: ' above, , below */
        char marks[4] = {0};
        for (int k = 0; k < 3 && k < abs(o); k++)
            marks[k] = o > 0 ? '\'' : ',';
        snprintf(b, n, "%s%s", sc->deg[i], marks);
        return;
    }
    float m = song.gp[GP_ROOT] + deg_cents(sc, d) / 100.f;
    int mi = (int)floorf(m + 0.5f), dev = (int)lrintf((m - mi) * 100.f);
    char nm[16];
    note_name(mi < 0 ? 0 : mi, nm, sizeof nm);
    if (dev)
        snprintf(b, n, "%s%+d", nm, dev);
    else
        snprintf(b, n, "%s", nm);
}

float engine_perc_ring(int voice, int d);
void sparam_format(int s, int p, char *b, int n)
{
    int x = engine_param_played(s, p); /* the song's, or the right stick's while it moves it */
    if (p == SP_DECAY && engine_voice_perc(s)) { /* RING, in seconds; at the top a drone */
        float t = engine_perc_ring(song.sp[s][SP_VOICE], x);
        if (x >= 100)
            snprintf(b, n, "DRONE");
        else
            snprintf(b, n, t < 10.f ? "%.1f s" : t < 120.f ? "%.0f s" : "%.0f m", t < 120.f ? t : t / 60.f);
        return;
    }
    if (p == SP_POS && engine_voice_sung(s)) {
        static const char *const vn[5] = {"OO", "OH", "AH", "EH", "EE"};
        if (song.sp[s][SP_VOICE] == VOICE_SUNG(SG_THROAT))
            snprintf(b, n, "%dTH", sung_overtone(x / 100.f, 0.f));
        else
            snprintf(b, n, "%s %d", vn[(x + 12) / 25 > 4 ? 4 : (x + 12) / 25], x);
        return;
    }
    switch (p) {
    case SP_NOTE: {
        char nm[12];
        if (song.gp[GP_MODE] == MODE_MONO && s > 0) {
            snprintf(b, n, "= 1");
            return;
        }
        engine_degree_name(x, nm, sizeof nm);
        snprintf(b, n, "%s", nm);
        return;
    }
    case SP_FINE: snprintf(b, n, "%+dc", x); return;
    case SP_RATE: snprintf(b, n, "%s", rate_names[x < 0 || x >= NRATE ? 0 : x]); return;
    case SP_PPHASE:
    case SP_BPHASE: {
        static const char *const pn[NPHASE] = {"OFF", "16 BARS", "8 BARS", "4 BARS", "2 BARS", "1 BAR"};
        snprintf(b, n, "%s", pn[x < 0 || x >= NPHASE ? 0 : x]);
        return;
    }
    case SP_FEEL: {
        static const char *const fn[NFEEL] = {"SWING", "LILT", "DRAG", "LIMP"};
        snprintf(b, n, "%s", fn[x < 0 || x >= NFEEL ? 0 : x]);
        return;
    }
    case SP_SWING:
    case SP_LOOSE: snprintf(b, n, x ? "%d%%" : "OFF", x); return;
    case SP_COMP: {
        static const char *const cn[NCOMP] = {"OFF", "AVOID", "FILL"};
        if (x > 0 && x < NCOMP)
            snprintf(b, n, "%s %d", cn[x], (s + NS - 1) % NS + 1);
        else
            snprintf(b, n, "OFF");
        return;
    }
    case SP_BRATE: snprintf(b, n, "%s", x <= 0 || x > NRATE ? "SAME" : rate_names[x - 1]); return;
    case SP_BLEN: {
        static const char *const ln[NBLEN] = {"STEP", "1/4 STEP", "1/2 STEP", "3/4 STEP", "2 STEPS", "3 STEPS", "4 STEPS", "8 STEPS"};
        snprintf(b, n, "%s", ln[x < 0 || x >= NBLEN ? 0 : x]);
        return;
    }
    case SP_HARM: {
        static const char *const hn[5] = {"OFF", "2ND", "3RD", "4TH", "5TH"};
        static const char *const rn[5] = {"1ST", "2ND", "3RD", "4TH", "5TH"};
        snprintf(b, n, "%s", vkind(song.sp[s][SP_VOICE]) ? rn[x] : hn[x]);
        return;
    }
    case SP_PCHANCE:
    case SP_BCHANCE:
    case SP_GATE:
        snprintf(b, n, x == 0 && p == SP_GATE ? "OFF" : "%d%%", x);
        return;
    case SP_PAN:
        if (x == 0)
            snprintf(b, n, "C");
        else
            snprintf(b, n, "%c%d", x < 0 ? 'L' : 'R', abs(x));
        return;
    case SP_PON:
    case SP_BON: snprintf(b, n, "%s", x ? "ON" : "OFF"); return;
    case SP_VOICE: snprintf(b, n, "%s", engine_voice_name(x)); return;
    case SP_RELEASE: snprintf(b, n, "%.*f s", rel_secs(x) < 10.f ? 1 : 0, rel_secs(x)); return;
    case SP_LISTEN: snprintf(b, n, "%s", x == AIR_LISTENS ? "LISTEN" : x == AIR_OUT ? "OFF" : x == AIR_BOTH ? "BOTH" : "SEND"); return;
    case SP_LATK: snprintf(b, n, "%.*f s", atk_secs(x) < 10.f ? (atk_secs(x) < 0.1f ? 2 : 1) : 0, atk_secs(x)); return;
    case SP_FOLD:
    case SP_STIFF:
    case SP_POS:
    case SP_BUZZ:
        if (x == 0)
            snprintf(b, n, "OFF");
        else
            snprintf(b, n, "%d", x);
        return;
    default: snprintf(b, n, "%d", x); return;
    }
}

void gparam_format(int p, char *b, int n)
{
    int x = song.gp[p];
    switch (p) {
    case GP_MODE: snprintf(b, n, "%s", x == MODE_MONO ? "MONO" : "CHORD"); return;
    case GP_SCALE: snprintf(b, n, "%s", engine_scale_name(x)); return;
    case GP_ROOT: note_name(x, b, n); return;
    case GP_CHANGES: snprintf(b, n, "%s", change_names[x]); return;
    case GP_GLIDE: snprintf(b, n, "%s", glide_names[x]); return;
    case GP_SYNC: snprintf(b, n, "%s", sync_names[x]); return;
    case GP_CHANCE: snprintf(b, n, "%d%%", x); return;
    case GP_ENGINE: snprintf(b, n, "%s", engine_names[x]); return;
    case GP_EXCITE: snprintf(b, n, "%s", excite_names[x]); return;
    case GP_MATERIAL: snprintf(b, n, "%s", material_names[x]); return;
    case GP_SUB: snprintf(b, n, x ? "%d" : "OFF", x); return;
    case GP_ATTACK:
    case GP_RELEASE: snprintf(b, n, "%.1f s", fade_secs(x)); return;
    case GP_KEYLOCK: snprintf(b, n, "%s", x ? "LOCKED" : "OFF"); return;
    case GP_PLAYMODE: snprintf(b, n, "%s", x == PLAY_LATCH ? "LATCH" : "RINGS"); return;
    case GP_OUTPUT: snprintf(b, n, "%s", x == OUT_MONO_CLOCK ? "MONO+CLK" : "STEREO"); return;
    case GP_CLKSIDE: snprintf(b, n, "%s", x ? "LEFT" : "RIGHT"); return;
    case GP_PPQN: snprintf(b, n, "%d", ppqn_values[x]); return;
    case GP_PULSE: snprintf(b, n, "%d ms", x); return;
    case GP_MIDI: {
        static const char *const mn[NMIDIMODE] = {"AUTO", "SEND", "FOLLOW", "OFF"};
        snprintf(b, n, "%s", mn[x]);
        return;
    }
    case GP_MIDISTART: snprintf(b, n, "%s", x ? "IGNORE" : "FOLLOW"); return;
    case GP_MORPH:
        if (!song.snap_has[0] || !song.snap_has[1])
            snprintf(b, n, "%s", song.snap_has[0] ? "A ONLY" : song.snap_has[1] ? "B ONLY" : "-");
        else
            snprintf(b, n, x == 0 ? "A" : x == 100 ? "B" : "%d", x);
        return;
    case GP_FADE: {
        static const char *const fn[NFADE] = {"NOW", "1 BEAT", "1 BAR", "2 BARS", "4 BARS", "8 BARS", "16 BARS"};
        snprintf(b, n, "%s", fn[x]);
        return;
    }
    case GP_MODALITY: {
        static const char *const mn[NMODAL] = {"AUTO", "IONIAN", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYD", "AEOLIAN", "LOCRIAN"};
        snprintf(b, n, "%s", engine_scale_modal() ? mn[x] : "SCALE");
        return;
    }
    case GP_PROG: {
        static const char *const pn[NPROGMODE] = {"FREE", "RECORD", "PLAY"};
        snprintf(b, n, "%s", pn[x]);
        return;
    }
    case GP_SUBDIV: {
        static const char *const dn[NSUBDIV] = {"OCT", "12TH", "2 OCT", "OCT+12"};
        snprintf(b, n, "%s", dn[x]);
        return;
    }
    case GP_RELATE: {
        static const char *const rn[3] = {"FREE", "1 TONE", "2 TONES"};
        snprintf(b, n, "%s", rn[x]);
        return;
    }
    default: snprintf(b, n, "%d", x); return;
    }
}

void lparam_format(int l, int p, char *b, int n)
{
    int x = song.lfo[l][p];
    switch (p) {
    case LP_RATE: snprintf(b, n, "%s", lfo_rate_names[x]); return;
    case LP_SHAPE: snprintf(b, n, "%s", shape_names[x]); return;
    case LP_TARGET: snprintf(b, n, "%s", target_names[x]); return;
    default: snprintf(b, n, "%d", x); return;
    }
}

void fparam_format(int p, char *b, int n)
{
    int x = song.fx[p];
    if (p == FX_AIR && x == 0)
        snprintf(b, n, "OFF");
    else if (p == FX_DTIME)
        snprintf(b, n, "%s", dly_names[x]);
    else if (p == FX_BINBEAT) {
        /* the band the beat falls in, and the well-known settings by name */
        float hz = beat_hz[x];
        const char *band = hz < 4.f ? "DELTA" : hz < 8.f ? "THETA" : hz < 13.f ? "ALPHA" : hz < 30.f ? "BETA" : "GAMMA";
        if (x == 0)
            snprintf(b, n, "OFF");
        else if (hz == 3.f)
            snprintf(b, n, "3 SLEEP");
        else if (hz == 6.f)
            snprintf(b, n, "6 MEDITATE");
        else if (hz > 7.8f && hz < 7.9f)
            snprintf(b, n, "7.83 SCHUMANN");
        else
            snprintf(b, n, "%g %s", hz, band);
    }
    else if (p == FX_BINLOCK)
        snprintf(b, n, "%s", binmode_names[x]);
    else if (p == FX_BTYPE || p == FX_BTYPE2)
        snprintf(b, n, "%s", body_names[x]);
    else if (p == FX_STUNE)
        snprintf(b, n, "%s", stune_names[x]);
    else if (p == FX_SOCT)
        snprintf(b, n, "%+d", x);
    else if (p == FX_SCOUNT && x == 0)
        snprintf(b, n, "OFF");
    else if (p == FX_DFB || p == FX_DMIX || p == FX_VSEND)
        snprintf(b, n, "%d%%", x);
    else if ((p == FX_SYMP || p == FX_BODY || p == FX_BBLEND) && x == 0)
        snprintf(b, n, "OFF");
    else
        snprintf(b, n, "%d", x);
}


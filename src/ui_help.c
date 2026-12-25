/* Help (START + X): the control under the cursor, what it does and its range, then the buttons of the page
 * and those that work anywhere. Any button closes it. It stands still, so it costs next to nothing on
 * screen (a picture the same as the last isn't sent again). */
#include "ui_int.h"

int help_on;
int ui_help_open(void) { return help_on; }

/* each setting in a line or two; a voice's sound controls say what they are on the other kinds too */
static const char *const help_sp[NSP] = {
    [SP_NOTE] = "The string's note: scale degrees above the root (in EQUAL, semitones). The chords move it.",
    [SP_FINE] = "Fine tuning in cents, for a slow beating against the other strings.",
    [SP_LEVEL] = "How loud the voice is in the mix.",
    [SP_BOW] = "How hard the bow (a wind's or a singer's BREATH) keeps the voice sounding between plucks.",
    [SP_DECAY] = "How long a pluck rings. Wind, sung: AIR, the breath noise. Struck: RING, how long it rings.",
    [SP_BRIGHT] = "How bright the tone is. Struck: MALLET, soft felt to hard metal. Sung: soft to pressed.",
    [SP_FOLD] = "Wavefolding: more overtones, growling at the top.",
    [SP_STIFF] = "A stiff string's stretched overtones, towards a bell. Wind: EMBOUCH. Struck: STRETCH. Sung: HEAD, up to a giant's.",
    [SP_POS] = "Where the string is plucked and bowed. Wind: VIBRATO. Struck: SPOT. Sung: VOWEL (THROAT: the overtone).",
    [SP_BUZZ] = "A sitar's jawari buzz. Wind: GROWL. Struck: SIZZLE, a rattle. Sung: RASP, an octave below.",
    [SP_PON] = "The pluck ring on or off (A on RHYTHM or PLAY).",
    [SP_PSTEPS] = "The pluck ring's steps: the length of its pattern.",
    [SP_PPULSES] = "The pluck ring's pulses, spread as evenly as they go over its steps.",
    [SP_PROT] = "Turns the pluck ring's pattern round by this many steps.",
    [SP_BON] = "The bow ring on or off: on, the bow swells on its pulses; off, it bows steadily.",
    [SP_BSTEPS] = "The bow ring's steps.",
    [SP_BPULSES] = "The bow ring's pulses.",
    [SP_BROT] = "Turns the bow ring's pattern round.",
    [SP_RATE] = "How long each step is: 1/32 to 2 bars, straight, triplet, dotted or quintuple.",
    [SP_PAN] = "Where the voice sits, left to right.",
    [SP_PCHANCE] = "The chance each pulse of the pluck ring plays (R2 + X / Y on PLAY).",
    [SP_BCHANCE] = "The chance each pulse of the bow ring plays.",
    [SP_HARM] = "A light touch at a node: the 2nd to 5th harmonic. Wind, sung: REG, the register. Struck: SING.",
    [SP_GATE] = "How far the voice's sound follows its own bow ring, from a drone to a pulse.",
    [SP_VOICE] = "What the voice is: a string, a wind (lip, reed ...), a struck body (gong, bowl ...) or a singer. "
                 "A opens them by kind, each heard as you come to it; L2 + A mutes.",
    [SP_RELEASE] = "LATCH: how long the string takes to fade when you let it go.",
    [SP_LATK] = "LATCH: how long a bowed or blown string takes to swell in.",
    [SP_LISTEN] = "AURA: plays into the air, LISTEN only hears the others, BOTH plays and hears, OFF stays out.",
    [SP_ACCENT] = "How hard each pluck ring hit stands out: the bow lifts for a moment and the hit is louder.",
    [SP_PPHASE] = "The pluck ring turns on a step every 16 to 1 bars, drifting against the others (Reich).",
    [SP_BPHASE] = "The bow ring turns on a step every 16 to 1 bars.",
    [SP_SWING] = "Each step's hit held back by this much of half a step, as FEEL lays it out.",
    [SP_FEEL] = "How SWING falls over four steps: SWING, LILT, DRAG or LIMP.",
    [SP_LOOSE] = "The hits a little late at random, their strength more varied: a human hand.",
    [SP_COMP] = "Interlock with the string before: AVOID leaves out hits that land on its, FILL plays its gaps.",
    [SP_BRATE] = "The bow ring's own step length (SAME: the pluck ring's RATE).",
    [SP_BLEN] = "How long each bow ring pulse holds the bow open: a step, part of one, or several.",
};
static const char *const help_gp[NGP] = {
    [GP_MODE] = "VOICING: one note, or the strings as a chord.",
    [GP_SCALE] = "The scale the strings are tuned to: equal, just, raga, gamelan (R2 + LEFT / RIGHT on PLAY). "
                 "A opens TUNING: change its notes, or play a Scala file; then the song's own comes last.",
    [GP_ROOT] = "The root note everything is tuned from.",
    [GP_CHANGES] = "How often the chord changes by itself (OFF: only SELECT changes it).",
    [GP_BPM] = "The tempo, for the rings, the LFOs, the delay and the clock out.",
    [GP_DRIFT] = "How far the strings drift out of tune and back, slowly.",
    [GP_GLIDE] = "How long a note change takes to settle.",
    [GP_CUTOFF] = "TONE: the whole drone darker or brighter (R2 + UP / DOWN on PLAY).",
    [GP_MASTER] = "The overall level.",
    [GP_SYNC] = "Wi-Fi sync with other Bricks and HI5: AUTO, LEAD or FOLLOW the tempo and the bar.",
    [GP_MOTION] = "How far the chords move: small steps to bold leaps.",
    [GP_HOME] = "How strongly the chords pull back to the tonic.",
    [GP_COLOR] = "Sevenths and suspensions in the chords.",
    [GP_EVOLVE] = "The chance a chord change also nudges a string's rhythm.",
    [GP_CHANCE] = "The chance a scheduled chord change happens.",
    [GP_RELATE] = "How many notes the next chord must share with the last.",
    [GP_MATERIAL] = "BORE: what the wind voices are made of: wood, metal, ceramic, glass.",
    [GP_SUB] = "Undertones under every voice, as a resonance below it.",
    [GP_SUBDIV] = "Which undertones: an octave, a twelfth, two octaves, or octave and twelfth.",
    [GP_SUBRES] = "How long the undertones ring.",
    [GP_ATTACK] = "How long the drone takes to fade in at START.",
    [GP_RELEASE] = "How long the drone takes to fade out at STOP.",
    [GP_KEYLOCK] = "For playing with others: root, scale and mode stay put and chords are tuned exactly.",
    [GP_MODALITY] = "The mode chords are drawn from in EQUAL and tunings of 12 notes (AUTO is Dorian).",
    [GP_PROG] = "Chord memory: FREE (the algorithm), RECORD each chord, or PLAY the kept ones round.",
    [GP_PLAYMODE] = "RINGS: the rhythms play the strings. LATCH: you start and stop each one (START + A).",
    [GP_OUTPUT] = "STEREO, or MONO + CLOCK: the sound on one side, clock pulses on the other.",
    [GP_CLKSIDE] = "Which side the clock pulses come out of.",
    [GP_PPQN] = "Clock pulses per quarter note.",
    [GP_PULSE] = "How long each clock pulse is, in ms.",
    [GP_MIDI] = "The MIDI clock: send it, follow one coming in, both (AUTO) or neither.",
    [GP_MIDISTART] = "START IN: follow a MIDI START / STOP, or keep only its tempo.",
    [GP_MORPH] = "MORPH: the sound between snapshot A and B (START+L2 stores A, START+R2 B). A: crossfade to the other.",
    [GP_FADE] = "FADE: how long A on MORPH takes to cross from one snapshot to the other.",
};
static const char *const help_fx[NFX] = {
    [FX_DTIME] = "The delay's time, a note value of the tempo.",
    [FX_DFB] = "How much of the delay comes round again.",
    [FX_DMIX] = "How much delay is heard.",
    [FX_VSEND] = "How much goes into the reverb.",
    [FX_VTIME] = "How long the reverb lasts.",
    [FX_VTONE] = "The reverb darker or brighter.",
    [FX_BINBEAT] = "Binaural: the beat between the ears, 0.1 to 40 Hz (delta to gamma). Headphones.",
    [FX_BINDEPTH] = "How strong the binaural beat is.",
    [FX_BINLOCK] = "Binaural MODE: FREE, locked to the TEMPO, a journey down, or OMBAK in the air.",
    [FX_SYMP] = "COUPLE: how much the strings set each other ringing through the bridge.",
    [FX_BODY] = "How much the resonant body colours the sound.",
    [FX_BTYPE] = "The body: wood, gourd, bronze, tuned, metal, ceramic, glass.",
    [FX_SCOUNT] = "How many sympathetic strings ring under the played ones.",
    [FX_STUNE] = "How the sympathetic strings are tuned: the scale, the chord, a drone, fifths.",
    [FX_SOCT] = "The sympathetic strings' octave.",
    [FX_SLEVEL] = "How loud the sympathetic strings are.",
    [FX_SRING] = "How long the sympathetic strings ring.",
    [FX_AIR] = "AURA: how strongly the listening voices hear the others.",
    [FX_BTYPE2] = "The body BLEND goes to: any of the seven types.",
    [FX_BBLEND] = "The body between its TYPE and TYPE 2: its resonances slide from one to the other. An LFO can move it (TO BODY).",
};
static const char *const help_lp[NLP] = {
    "The LFO's speed, a note value of the tempo (4 bars to 1/16).",
    "Its shape: sine, triangle, saw, square, random.",
    "What it moves: tone, level, pitch, bow, delay, reverb, swing, loose, pulses, rotate, body.",
    "How far it moves it.",
};
static const char *const help_m[NM] = {
    [M_VCH] = "The MIDI channel this voice listens on (OFF: the keys' channel plays the selected voice).",
    [M_KEYS] = "The channel the keyboard plays the selected voice on (ALL: any channel no voice has).",
    [M_VEL] = "How much a key's velocity matters.",
    [M_AT] = "TOUCH: what aftertouch moves.",
    [M_MOD] = "What the mod wheel (CC 1) moves.",
    [M_BEND] = "The pitch bend's range in semitones.",
    [M_PLAY] = "What a key does: pluck and bow, pluck, bow, or strike.",
    [M_HOLD] = "How long a key sounds: as the song plays, while held, or latched.",
    [M_SHIFT] = "Moves the keys up or down, in semitones.",
    [M_SNAP] = "Snap the keys to the song's scale.",
    [M_POLY] = "How many keys a voice plays at once.",
    [M_CLKIN] = "CLOCK IN: follow a MIDI clock coming in.",
    [M_STARTIN] = "START IN: follow its START / STOP, or only its tempo.",
    [M_INDIV] = "IN DIV: run at a ratio of the clock coming in.",
    [M_CLKOUT] = "CLOCK OUT: send a MIDI clock while the drone plays.",
    [M_STARTOUT] = "START OUT: send START and STOP with the drone.",
    [M_OUTDIV] = "OUT DIV: send the clock at a ratio of the tempo.",
    [M_OCH] = "NOTE OUT: send this voice's ring hits as notes on this channel, timed to when they are heard (OFF: none sent).",
};

/* the buttons of each page, then those anywhere: "keys|what", NULL ends a list */
static const char *const help_play[] = {"LEFT RIGHT|string", "UP DOWN|ring", "A|ring on / off", "B X|fewer / more pulses",
                                        "Y|new pattern", "L2|pluck", "R2 held|bow", "L2+R2|harmonic", "START+L2|mallet",
                                        "START+R2|quiet view", "START+Y|lanes", "L2+UP DOWN|steps",
                                        "L2+LEFT RIGHT|note value", "L2+B|feel", "L2+X Y|rotate", "L2+A|mute",
                                        "R2+LEFT RIGHT|scale", "R2+UP DOWN|tone", "R2+X Y|chance", "R2+A B|body", NULL};
static const char *const help_latch[] = {"LEFT RIGHT|string", "L2|pluck it on / let go", "R2|bow it on / let go",
                                         "L2+R2|harmonic", "B held|harmonic", "UP DOWN|RELEASE", "X Y|bow ATTACK",
                                         "A|let them all go", "START+L2|mallet", "START+A|back to RINGS", NULL};
static const char *const help_edit[] = {"D-PAD|move", "X B|more / less", "L2+X B|one step", "Y|dice", "A|mute the string",
                                        "L2|pluck it", "R2+X B Y|a pair's second", "A on VOICE|the voices by kind", "R2+X B on VOICE|family", NULL};
static const char *const help_rhythm[] = {"D-PAD|move", "X B|more / less", "Y|dice", "A|the ring on / off", "L2|pluck",
                                          "R2+X B Y|a pair's second", "L2+X B|one step", "START+Y|ready-made rhythms", NULL};
static const char *const help_mix[] = {"D-PAD|move", "X B|more / less", "Y|dice", "A|mute the string", "L2|pluck it",
                                       "START+L2|store snapshot A", "START+R2|store snapshot B",
                                       "A on MORPH|crossfade", NULL};
static const char *const help_compose[] = {"D-PAD|move", "X B|more / less", "Y|dice", "L2|pluck", NULL};
static const char *const help_song[] = {"D-PAD|move", "X B|more / less", "A|load the preset", "X|save to it", "Y|name it",
                                        "R2+Y|clear it / bring it back", "R2+Y on PROG|clear the chords", "L2+X Y|its bars in the chain",
                                        "L2+A|the chain from it / stop", NULL};
static const char *const help_midi[] = {"D-PAD|move", "X B|more / less", "A on the map|learn again", "R2+Y|forget it",
                                        NULL};
static const char *const *const help_page[PAGE_COUNT] = {help_play, help_rhythm, help_edit, help_compose, help_mix,
                                                         help_song, help_midi};
static const char *const help_route[] = {"D-PAD|move", "X B|more / less", "R2+X B|an effect's amount", "L1 R1|drone, inputs, strings",
                                         "L2+X B|one step", "MENU|back", "START|start / stop", "SELECT|next chord", NULL};
static const char *const help_tune[] = {"D-PAD|move", "X B|a cent up / down", "L2+X B|a tenth of a cent", "Y|the nearest pure interval",
                                        "A|hear it on the string", "L1 R1|which string", "R2+A|a note more, above", "R2+Y|take the note away",
                                        "START+LEFT|undo", "START+RIGHT|redo", "SELECT|next chord", "MENU|back", NULL};
static const char *const help_voices[] = {"LEFT RIGHT|the kind", "UP DOWN|the voice", "L2|hear it", "L1 R1|which string",
                                          "A|keep it", "B|as it was", "START|start / stop", "SELECT|next chord", NULL};
static const char *const help_rhythms[] = {"UP DOWN|the rhythm", "START|start / stop", "A|keep it", "SELECT|next chord", "B|yours back", NULL};
static const char *const help_any[] = {"START|start / stop", "L1 R1|page", "SELECT|next chord", "START+A|RINGS/LATCH",
                                       "START+<>|undo/redo", "START+^v|copy/paste",
                                       "START+B|MIDI learn", "START+L1|tap tempo", "START+R1|record", "START+X|this help", "START+SEL|the log",
                                       "hold MENU|audio", NULL};

/* a list of "keys|what" in cols columns, rows 19 apart; returns the y below it */
static int key_list(int y, const char *const *items, int cols)
{
    int n = 0;
    while (items[n])
        n++;
    int rows = (n + cols - 1) / cols, cw = (SCREEN_W - 24) / cols;
    for (int k = 0; k < n; k++) {
        int x = 16 + (k / rows) * cw, yy = y + (k % rows) * 19;
        const char *bar = strchr(items[k], '|');
        char key[32];
        snprintf(key, sizeof key, "%.*s", (int)(bar - items[k]), items[k]);
        int kx = gfx_text(x, yy, key, C_SAND, FONT_SMALL);
        gfx_text(kx + 9, yy, bar + 1, C_TEXT, FONT_SMALL);
    }
    return y + rows * 19;
}

/* text in lines of at most w characters, split at spaces (and at \n); returns the y below it */
static int wrap_text(int x, int y, const char *t, int w, uint32_t c)
{
    char line[96];
    while (*t) {
        int n = 0, cut = -1;
        while (t[n] && t[n] != '\n' && n < w) {
            if (t[n] == ' ')
                cut = n;
            n++;
        }
        if (t[n] && t[n] != '\n' && cut > 0)
            n = cut;
        snprintf(line, sizeof line, "%.*s", n, t);
        gfx_text(x, y, line, c, FONT_SMALL);
        y += 21;
        t += n;
        while (*t == ' ' || *t == '\n')
            t++;
    }
    return y;
}

/* what a cell's setting does */
static const char *cell_help(const Cell *c)
{
    return c->kind == CK_S ? help_sp[c->b] : c->kind == CK_G ? help_gp[c->b]
         : c->kind == CK_F ? help_fx[c->b] : c->kind == CK_L ? help_lp[c->b]
         : c->kind == CK_M ? help_m[c->b >= M_VCH && c->b < M_KEYS ? M_VCH : c->b >= M_OCH ? M_OCH : c->b]
         : c->kind == CK_SLOT ? "A ten-song memory: sound, rings, tuning and chord memory. The Wi-Fi, "
                                "output and MIDI clock settings stay as they are when one loads."
                              : "A CC and the setting it moves. A learns it again, R2 + Y forgets it.";
}

void help_draw(void)
{
    gfx_fill(0, BODY_Y - 4, SCREEN_W, SCREEN_H - BODY_Y + 4, C_BG);
    int y = BODY_Y + 2;
    char hd[64];
    snprintf(hd, sizeof hd, "HELP: %s", ui_route_is_open() ? "ROUTING" : ui_tune_is_open() ? "TUNING" : ui_voices_open() ? "VOICES" : ui_rhythms_open() ? "RHYTHMS" : page_names[page]);
    gfx_text(12, y, hd, C_COPPER, FONT_SMALL);
    gfx_text(SCREEN_W - 12 - gfx_text_w("ANY BUTTON CLOSES", FONT_SMALL), y, "ANY BUTTON CLOSES", C_DIM, FONT_SMALL);
    y += 30;
    /* the control under the cursor */
    const char *what = NULL;
    char name[64] = "";
    if (ui_route_is_open())
        what = route_help(name, sizeof name);
    else if (ui_tune_is_open())
        what = tune_help(name, sizeof name);
    else if (ui_pick_open())
        what = pick_help(name, sizeof name);
    else if (page == PAGE_PLAY) {
        snprintf(name, sizeof name, "STRING %d, %s RING", cur_s + 1, ring ? "BOW" : "PLUCK");
        what = ring ? help_sp[SP_BON] : help_sp[SP_PON];
    }
    else {
        const Cell *c = sel();
        if (c) {
            char v[32];
            cell_format(c, v, sizeof v);
            const char *nm = cell_name(c);
            if (c->kind == CK_S)
                snprintf(name, sizeof name, "%d %s: %s", c->a + 1, ring_words(nm), v);
            else if (c->kind == CK_SLOT)
                snprintf(name, sizeof name, "PRESET %d", c->a + 1);
            else if (c->kind == CK_MAP)
                snprintf(name, sizeof name, "CC MAP: %s", v);
            else
                snprintf(name, sizeof name, "%s: %s", nm, v);
            what = cell_help(c);
            if (c->b2 >= 0) { /* a pair: what both are (the page shows one at a time) */
                Cell c2 = cell_half(c, 1);
                cell_format(&c2, v, sizeof v);
                size_t l = strlen(name);
                snprintf(name + l, sizeof name - l, "   %s: %s", ring_words(cell_name(&c2)), v);
                static char both[400];
                snprintf(both, sizeof both, "B / X: %s  R2 + B / X, %s: %s", what, ring_words(cell_name(&c2)), cell_help(&c2));
                what = both;
            }
        }
    }
    gfx_fill(8, y - 4, SCREEN_W - 16, 26, C_PANEL2);
    gfx_text(16, y, name, C_SAND, FONT_SMALL);
    y += 30;
    if (what)
        y = wrap_text(16, y, what, 66, C_TEXT);
    y += 6;
    gfx_text(12, y, "BUTTONS HERE", C_COPPER, FONT_SMALL);
    y = key_list(y + 22, ui_route_is_open() ? help_route : ui_tune_is_open() ? help_tune : ui_voices_open() ? help_voices : ui_rhythms_open() ? help_rhythms : page == PAGE_PLAY && latch_on() ? help_latch : help_page[page], 2) + 6;
    if (ui_route_is_open() || ui_tune_is_open() || ui_pick_open())
        return;
    gfx_text(12, y, "ANYWHERE", C_COPPER, FONT_SMALL);
    key_list(y + 22, help_any, 3);
}

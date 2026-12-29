/* Jaffedrone audio engine: five Karplus-Strong strings kept ringing by a
 * noise bow and plucked by a Euclidean rhythm each, tuned to a scale (equal,
 * just, raga, gamelan), coupled through a shared bridge (sympathetic
 * resonance) into a resonant body, with three beat-synced LFOs, a tempo-synced
 * delay, a reverb, and Wi-Fi tempo sync compatible with HI5. Chord changes
 * follow a progression that fits the scale. */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* shown on the info screen and the manual; a release build sets it from the tag
   (`make JD_VERSION=0.8.0`), so this is only the version of a local build */
#ifndef JD_VERSION
#define JD_VERSION "1.6.1"
#endif

#define NS 5
/* the MIDI keyboard's voices: eight more, after the strings (NS .. NV - 1),
 * each sounding like the string it was given (engine_key_voice) at the key
 * played. They have no rings, are not in the song, and while silent take
 * no time and leave the sound as it would be without them. */
#define NKEY 8
#define NV (NS + NKEY)
#define NSP 37 /* params per string */
#define NGP 36 /* global params */
#define NPROG 16 /* chords in the progression memory */
#define NPRESET 10
#define NLFO 3
#define NLP 4  /* params per LFO */
#define NFX 20 /* effect params */
#define NSYMP 12 /* most sympathetic strings */

/* SP_NOTE is a scale degree above the root (in EQUAL, a semitone). Each
 * string has two Euclidean rings sharing one step length (SP_RATE): the
 * pluck ring plucks on its pulses, the bow ring swells the bow on its pulses
 * (off: the bow plays continuously). Ring fields: on, steps, pulses, rotate. */
enum { SP_NOTE, SP_FINE, SP_LEVEL, SP_BOW, SP_DECAY, SP_BRIGHT, SP_FOLD, SP_STIFF, SP_POS, SP_BUZZ,
       SP_PON, SP_PSTEPS, SP_PPULSES, SP_PROT, SP_BON, SP_BSTEPS, SP_BPULSES, SP_BROT, SP_RATE, SP_PAN,
       SP_PCHANCE, SP_BCHANCE, SP_HARM, SP_GATE, SP_VOICE, SP_RELEASE, SP_LATK, SP_LISTEN, SP_ACCENT,
       SP_PPHASE, SP_BPHASE, SP_SWING, SP_FEEL, SP_LOOSE, SP_COMP, SP_BRATE, SP_BLEN };
/* The rings' motion (JDR20, as AmbleLite's percussion lanes move; 0 everywhere in an older song):
 * SP_PPHASE / SP_BPHASE: each ring turns on one step every 16, 8, 4, 2 or 1 bars (OFF: it stays), back
 * where it was at START, so the strings drift against each other and come back in line (Reich).
 * SP_SWING with SP_FEEL: each step's hit held back by SWING x the feel's share of half a step, over
 * four steps (SWING 0 1 0 1, LILT 0 .5 .25 .75, DRAG 0 .25 .5 .75, LIMP 0 0 1 0).
 * SP_LOOSE: the hits a little late at random (up to about 15 ms) and their strength more varied. */
#define NPHASE 6
/* SP_COMP (interlock, as a gamelan's paired parts): the pluck ring listens to the previous string's pluck
 * ring (string 1 to string 5), as set, its pulses where it's on and the string isn't muted (not its own
 * COMP or CHANCE). AVOID: a hit that lands with one of that ring's is left out; FILL: this ring plays
 * each of its own steps on which that ring is silent (its own pulses aside).
 * SP_BRATE: the bow ring's own step length (0: SAME as RATE, else rate + 1).
 * SP_BLEN: how long each bow ring pulse holds the bow open (0: STEP, open until the next step as
 * before; then 1/4, 1/2, 3/4 of a step, 2, 3, 4, 8 steps, through the rests). */
enum { COMP_OFF, COMP_AVOID, COMP_FILL, NCOMP };
#define NBLEN 8
enum { FEEL_SWING, FEEL_LILT, FEEL_DRAG, FEEL_LIMP, NFEEL };
/* SP_RATE: the rings' step length, straight, triplet, dotted or quintuple
 * (engine_rate_step walks them shortest to longest), so strings can play
 * three against four, five against four ...
 * SP_ACCENT: how hard each pluck ring hit stands out of the drone: the bow
 * lifts for a moment and the hit is louder (0: as before). */
/* SP_PCHANCE / SP_BCHANCE: the chance each pulse of the ring plays.
 * SP_HARM: a light touch at a node (OFF, or the 2nd .. 5th harmonic).
 * SP_GATE: how far the string's sound follows its own bow ring.
 * SP_VOICE: what the voice is: a string (0) or a wind voice (1 + its
 * exciter), so strings and winds can play side by side.
 * SP_RELEASE: in LATCH, how long the string takes to fade when let go.
 * SP_LATK: in LATCH, how long a bowed (or blown) string takes to swell in. */
enum { RING_PLUCK, RING_BOW, NRING };
#define RING_P(ring, field) (SP_PON + (ring) * 4 + (field)) /* field 0 on, 1 steps, 2 pulses, 3 rotate */
/* MOTION: small steps .. bold leaps; HOME: pull back to the tonic; COLOR:
 * sevenths and suspensions; EVOLVE: chance a chord change also nudges a
 * string's rhythm */
enum { GP_MODE, GP_SCALE, GP_ROOT, GP_CHANGES, GP_BPM, GP_DRIFT, GP_GLIDE, GP_CUTOFF, GP_MASTER, GP_SYNC,
       GP_MOTION, GP_HOME, GP_COLOR, GP_EVOLVE, GP_CHANCE, GP_RELATE, GP_ENGINE, GP_EXCITE, GP_MATERIAL,
       GP_SUB, GP_SUBDIV, GP_SUBRES, GP_ATTACK, GP_RELEASE, GP_KEYLOCK, GP_MODALITY, GP_PROG, GP_PLAYMODE,
       GP_OUTPUT, GP_CLKSIDE, GP_PPQN, GP_PULSE, GP_MIDI, GP_MIDISTART, GP_MORPH, GP_FADE };
/* GP_MORPH: where the sound sits between the song's snapshots A (0) and B (100); GP_FADE: how long
 * a crossfade from one to the other takes (NOW, 1 BEAT, 1 .. 16 BARS). The UI moves the settings. */
#define NFADE 7
/* GP_ATTACK / GP_RELEASE: how the drone fades in and out with START.
 * GP_KEYLOCK: for playing with others: the root, scale and mode stay put and
 * chords are tuned exactly. GP_MODALITY: the mode chords are drawn from in
 * EQUAL (AUTO is Dorian). GP_PROG: FREE (the algorithm), RECORD (each chord
 * is kept, up to NPROG) or PLAY (the kept chords, in turn, round and round).
 * GP_OUTPUT: STEREO, or MONO + CLOCK: the sound in mono on one side and
 * clock pulses on the other (GP_CLKSIDE: 0 = clock on the right), GP_PPQN
 * pulses per quarter note (an index into 1, 2, 4, 8, 16, 24, 32), GP_PULSE
 * the pulse width in ms. In MONO + CLOCK every pan and stereo spread plays
 * from the centre (the settings are kept). */
enum { OUT_STEREO, OUT_MONO_CLOCK };
#define NPPQN 7
enum { MODAL_AUTO, MODAL_IONIAN, MODAL_DORIAN, MODAL_PHRYGIAN, MODAL_LYDIAN, MODAL_MIXOLYDIAN, MODAL_AEOLIAN,
       MODAL_LOCRIAN, NMODAL };
enum { PROG_FREE, PROG_RECORD, PROG_PLAY, NPROGMODE };
/* GP_PLAYMODE: RINGS (the Euclidean rings play the strings) or LATCH (the
 * rings rest; each string sounds when plucked or bowed by hand and drones
 * until it is played again, then fades over its SP_RELEASE) */
enum { PLAY_RINGS, PLAY_LATCH, NPLAYMODE };
enum { LATCH_OFF, LATCH_PLUCK, LATCH_BOW, LATCH_HAMMER }; /* HAMMER: started by a tap */
/* GP_SUB*: every voice can sound undertones: its pitch divided (an octave,
 * a twelfth or two octaves below, or both octave and twelfth), as a
 * resonance that rings (SUB RES) under the voice. */
enum { SUB_OCT, SUB_TWELFTH, SUB_TWO_OCT, SUB_OCT_TWELFTH, NSUBDIV };
/* A wind voice (SP_VOICE > 0) is a bore (a waveguide) driven by its exciter
 * and made of GP_MATERIAL (the BORE); its BOW, DECAY, STIFF, POS, BUZZ and
 * HARM slots become BREATH, AIR, EMBOUCH, VIBRATO, GROWL and REGISTER, the
 * pluck ring tongues and the bow ring breathes. GP_ENGINE and GP_EXCITE
 * are no longer used; they are kept so older songs load. */
#include "sung.h"
enum { ENG_STRINGS, ENG_WIND, NENGINE };
enum { EX_LIP, EX_REED, EX_DOUBLE, EX_FLUTE, EX_FREE, EX_RECORDER, EX_BANSURI, NEXCITE };
/* A struck voice (SP_VOICE > NEXCITE) is a vibrating body of resonant
 * modes, struck by a mallet (a mass on a spring that meets the surface and
 * bounces off) or bowed (stick-slip friction). Its STIFF, POS, BUZZ, DECAY,
 * BRIGHT and HARM become STRETCH, SPOT, SIZZLE, RING, MALLET and SING. */
enum { PC_GENDER, PC_BONANG, PC_GONG, PC_BOWL, PC_HANDPAN, PC_STEELPAN, PC_TONGUE, PC_CYMBAL, PC_DRUM,
       PC_GLASS, PC_CHORD, PC_ALIEN, NPERC };
#define VOICE_PERC(p) (1 + NEXCITE + (p)) /* the SP_VOICE of struck model p */
/* A sung voice (after the struck ones) is a pair of vocal folds and a throat (sung.h): BREATH, AIR and REG
 * as a wind's, STIFF, POS and BUZZ become HEAD, VOWEL (in THROAT, the overtone) and RASP. The pluck ring
 * sings a syllable, the bow ring holds the note. */
#define VOICE_SUNG(k) (1 + NEXCITE + NPERC + (k))
enum { MAT_WOOD, MAT_METAL, MAT_CERAMIC, MAT_GLASS, NMATERIAL };
/* GP_CHANCE: the chance a scheduled change happens. GP_RELATE: how many
 * notes the next chord must share with the last (0 .. 2). */
enum { LP_RATE, LP_SHAPE, LP_TARGET, LP_DEPTH };
/* FX_S*: the sympathetic strings: how many, how they are tuned, their
 * octave, level and ring time */
/* FX_BIN*: binaural. The strings are shifted down in the left ear and up
 * in the right by half the beat each, so every partial beats between the
 * ears. BEAT in half hertz (0 = off), DEPTH, LOCK (beat locked to tempo). */
enum { FX_DTIME, FX_DFB, FX_DMIX, FX_VSEND, FX_VTIME, FX_VTONE, FX_BINBEAT, FX_BINDEPTH, FX_BINLOCK, FX_SYMP, FX_BODY,
       FX_BTYPE, FX_SCOUNT, FX_STUNE, FX_SOCT, FX_SLEVEL, FX_SRING, FX_AIR,
       FX_BTYPE2, FX_BBLEND };
/* FX_BBLEND: the body between its TYPE (0) and TYPE 2 (100): each mode slides from the one's pitch and ring to the
 * other's, so in between it is a body of neither kind. */
/* FX_BINLOCK (MODE): FREE, TEMPO (locked to the beat), two journeys, and
 * OMBAK, the beat played in the air for both ears, as Balinese paired
 * instruments beat (pengumbang and pengisep) */
enum { BIN_FREE, BIN_TEMPO, BIN_AT, BIN_TD, BIN_OMBAK, NBINMODE };
enum { STUNE_SCALE, STUNE_CHORD, STUNE_CHORD9, STUNE_DRONE, STUNE_FIFTHS, NSTUNE };
/* body TYPE: METAL, CERAMIC and GLASS are the bore materials as a body */
enum { BODY_WOOD, BODY_GOURD, BODY_BRONZE, BODY_TUNED, BODY_METAL, BODY_CERAMIC, BODY_GLASS, NBODY };
enum { MODE_MONO, MODE_CHORD };
#include "sync.h" /* brickio's Wi-Fi sync (HI5S): SYNC_OFF, SYNC_AUTO, SYNC_LEAD, SYNC_FOLLOW */
#define NSYNCMODE 4
/* GP_MIDI, the MIDI clock over USB (TrimUI; the MIDI page's CLOCK IN and
 * CLOCK OUT switches, both on AUTO): AUTO sends it and follows one
 * that comes in, SEND always sends it and ignores one coming in, FOLLOW only
 * follows, OFF neither (notes and CCs still come in). GP_MIDISTART (START IN, on
 * when 0): FOLLOW (0) the clock's START, STOP, CONTINUE and song position, or IGNORE (1)
 * them and keep its tempo only (over the Brick link, its bar too). Both
 * belong to the unit, like WIFI SYNC: loading a preset keeps them. */
enum { MIDI_AUTO, MIDI_SEND, MIDI_FOLLOW, MIDI_OFF, NMIDIMODE };
/* LT_SWING .. LT_ROTATE move the rings: SWING and LOOSE up or down by half the depth, each ring's pulses
 * and rotation up to half its steps either way (every string alike; the song's values in the middle).
 * LT_BODY moves the body's BLEND, half the depth either way of where it is set; LT_VOWEL the sung voices' VOWEL the same way */
enum { LT_CUTOFF, LT_LEVEL, LT_PITCH, LT_BOW, LT_DELAY, LT_VERB, LT_SWING, LT_LOOSE, LT_PULSES, LT_ROTATE, LT_BODY,
       LT_VOWEL,
       NLT };
enum { SH_SINE, SH_TRI, SH_SAW, SH_SQUARE, SH_RANDOM, NSH };

typedef struct {
    const char *name;
    int min, max;
} ParamDef;

/* a tuning: n notes to its octave (period: 2/1, or whatever it repeats at), each c hundredths of a cent above
 * the root, rising from c[0] = 0; style: what SELECT and CHANGES play in it */
enum { ST_CHORD, ST_RAGA, ST_GAMELAN, NSTYLE };
#define TUNING_MAX 12
#define TUNING_GAP 10     /* no two notes closer than a tenth of a cent */
#define TUNING_PMIN 60000 /* the octave: 600 to 3600 cents */
#define TUNING_PMAX 360000
typedef struct {
    int n, period, style, c[TUNING_MAX];
    char name[20];
} Tuning;
#define SCALE_OWN 17 /* GP_SCALE: the song's own tuning, after the built in ones */

typedef struct {
    uint32_t magic;
    int on[NS];
    int sp[NS][NSP];
    int gp[NGP];
    int lfo[NLFO][NLP];
    int fx[NFX];
    /* the progression memory: each chord's notes, fine tuning and name */
    int prog_n, prog_pos;
    int prog_note[NPROG][NS], prog_fine[NPROG][NS];
    char prog_name[NPROG][24];
    /* the sound snapshots A and B (MIX: START + L2 / R2): each string's sound and mix (not its
     * note or rings) and the effects; GP_MORPH moves between them */
    int snap_has[2];
    int snap_sp[2][NS][NSP];
    int snap_fx[2][NFX];
    Tuning own; /* the song's own tuning (tuning.c); n 0: none */
} Song;
int snap_param(int p); /* 1 if string setting p is in a snapshot */

/* shared with the UI; the audio thread publishes meters and the beat */
typedef struct {
    int playing;
    volatile float meter[NS];
    volatile float master_meter;
    volatile uint32_t beat;
    volatile float phase[NS];  /* string animation phase */
    volatile float lfo_val[NLFO]; /* 0..1 for the display */
    volatile float bin_hz;        /* the binaural beat now, in Hz */
    volatile int step[NS][NRING];   /* current step of each ring */
    volatile int phase_rot[NS][NRING]; /* the steps PHASE has turned each ring on since START */
    volatile int rot_mod[NS][NRING];   /* the rotation the LFOs and the stick add now */
    volatile int pulse_mod[NS][NRING]; /* the pulses the LFOs add (or take) now */
    volatile float flash[NS][NRING]; /* 1 on a hit, fading (display) */
    volatile float bow_env[NS];     /* how open each bow is now */
    volatile float hand_env[NS];    /* the hand bow alone */
    volatile float symp_meter;      /* sympathetic strings, all together */
    volatile uint32_t chords;     /* counts chord changes (manual and CHANGES) */
    volatile int latch[NS];        /* LATCH: how each string was started (LATCH_OFF when let go) */
    volatile int rate;
} Live;

/* counters for the log, filled by the audio thread and read (and reset)
 * by the main thread; a torn read only blurs one status line */
typedef struct {
    volatile uint32_t frames, clips;
    volatile float peak, rms_acc, lev_min, lev_acc;
    volatile float f_target[NS], f_meas[NS], meter[NS], breath[NS], corr[NS];
    volatile int detail; /* measure each voice's pitch */
} EngineStats;

extern Song song;
extern Live live;
extern EngineStats stats;
void engine_stats_reset(void);
float engine_voice_pitch(int v); /* from its recent sound (log DETAIL only) */

const ParamDef *sparam_def(int p);
const char *sparam_name(int s, int p); /* the name for voice s's engine */
int engine_voice_wind(int s);          /* 1 if voice s is a wind voice */
int engine_voice_perc(int s);          /* 1 if voice s is a struck voice */
int engine_voice_sung(int s);          /* 1 if voice s is a sung voice */
extern int engine_mallet_lands; /* the dropped mallets' landings after the strike (tests) */
int engine_perc_count(const Song *g);  /* how many voices are struck */
extern int engine_perc_skip;  /* skip struck modes that have died away (on; off only in tests) */
extern float engine_air; /* AIR: how strongly listeners hear (0 .. 1, from FX_AIR) */
extern int engine_listen;           /* AIR: a bit for each listening voice (from SP_LISTEN) */
/* SP_LISTEN: a voice plays into the air, only listens, stays out, or plays and hears the others too */
enum { AIR_SENDS, AIR_LISTENS, AIR_OUT, AIR_BOTH };
int engine_air_hears(int a, int b); /* AURA: voice a hears voice b (by their settings; one way only) */
extern int engine_perc_cache; /* keep struck modes between sub-blocks (on; off only in tests) */
int engine_wind_count(const Song *g);  /* how many voices are winds */
const char *engine_voice_name(int v);  /* an SP_VOICE value: STRING, LIP .. */
const ParamDef *gparam_def(int p);
const ParamDef *lparam_def(int p);
const ParamDef *fparam_def(int p);
void sparam_format(int s, int p, char *b, int n);
void gparam_format(int p, char *b, int n);
int clk_ppqn_value(int i); /* GP_PPQN index -> pulses per quarter note */
void lparam_format(int l, int p, char *b, int n);
void fparam_format(int p, char *b, int n);
void note_name(int midi, char *b, int n);

void engine_init(int sample_rate);
void engine_render(int16_t *out, int frames);
/* The same sound in two stages, for two cores: engine_voices makes a block
 * of the voices (everything tied together sample by sample) and
 * engine_effects finishes it (sympathetic strings, body, binaural, TONE,
 * delay, reverb, leveller, master) into out. Each stage must be called by
 * one thread at a time, in order, block after block; the stages may
 * overlap, each on its own block. engine_render is the two in a row. */
typedef struct EngineBlock EngineBlock;
EngineBlock *engine_block_new(int max_frames);
void engine_block_free(EngineBlock *b);
void engine_voices(EngineBlock *b, int frames);
void engine_effects(const EngineBlock *b, int16_t *out);
/* Each string on its own as well (a multichannel interface's outputs 3-7): lanes gets NS floats a frame,
 * string 1 first, each dry (no sympathetic strings, body, delay or reverb; those stay in the mix) but
 * through the mix's loudness, leveller and MASTER and lined up with it. The mix in out is the same
 * sample for sample with or without them. lanes may be NULL. */
void engine_effects_lanes(const EngineBlock *b, int16_t *out, float *lanes);
void engine_render_lanes(int16_t *out, float *lanes, int frames);
void engine_set_playing(int on);
void engine_pluck(int s);
void engine_pluck_amp(int s, float amp);  /* a pluck this strong (0 .. 1; engine_pluck is 0.9) */
float engine_string_pitch(int s);          /* where string s is tuned now, as a MIDI note (with cents) */
/* a tap: a string is struck like a hammered dulcimer (a bright hammer hit
 * with a light bounce), a wind voice gets a hard overblown attack */
void engine_hammer(int s);
void engine_bow(int s, int on); /* bow by hand while held, over the rings */
int engine_bowing(int s);        /* bowed by hand now */
void engine_overblow(int s, int on); /* while bowing: overblow (wind) or touch a harmonic (strings) */
/* live expression (the Brick Pro's sticks, MIDI), on top of the song and
 * never saved: how hard the hand bows string s (1 = as R2, 0 .. 1.5), its
 * pitch bend in semitones, TONE moved in octaves, and the reverb's send
 * from none (-1) through as set (0) to double (1) */
void engine_bow_pressure(int s, float p);
void engine_express_bend(int s, float semitones);
void engine_express_tone(float octaves);
void engine_express_space(float amt);
/* a voice's sound control (NOTE .. BUZZ, HARM) played live: on, voice s
 * plays value in place of the song's control p; off, the song's again.
 * engine_param_played is what the voice plays now. */
void engine_express_param(int s, int p, int on, int value);
int engine_param_played(int s, int p);
/* LATCH: a pluck or bow (LATCH_PLUCK, LATCH_BOW) starts string s droning;
 * played again, it fades over its RELEASE. Returns the new state. */
int engine_latch(int s, int how);
void engine_unlatch_all(void); /* every string lets go */
/* a key voice v (NS .. NV - 1) readied to sound like string src at MIDI
 * note `note`: then engine_pluck_amp, engine_bow, engine_bow_pressure,
 * engine_express_bend and engine_latch play it as they play a string (a
 * key voice is never muted, and lights no ring). engine_string_pitch(v) is
 * its note. engine_key_sounding: it is held or still ringing. */
void engine_key_voice(int v, int src, float note);
int engine_key_sounding(int v);
void engine_key_vibrato(int v, float semitones); /* MIDI vibrato on key voice v, this deep */
void engine_hammer_amp(int s, float amp); /* engine_hammer this hard (0 .. 1), strings and key voices */
/* SP_RATE values from shortest to longest: the one dir steps on from r */
int engine_rate_step(int r, int dir);
int engine_rate_t24(int r); /* a step of rate r, in 24ths of a beat */
int engine_rate_rank(int r);  /* r's place, 0 shortest .. NRATE - 1 */
int engine_rate_at(int rank); /* the rate at that place */
/* the rates as a grid of note values (1/32, 1/16, 1/8, 1/4, 1/2, 1 BAR, 2 BARS) by feels (straight,
 * triplet, dotted, quintuple), for editing a value and a feel apart. engine_rate_of: -1 where there's none */
#define NRATEVAL 7
#define NRATEFEEL 4
void engine_rate_cell(int r, int *value, int *feel);
int engine_rate_of(int value, int feel);
#define NRATE 19
float engine_scale_snap(float note);      /* the nearest note of the song's scale (root and tuning) */
int engine_latch_state(int v); /* LATCH: how voice v (a string or a key voice) drones now */
void engine_next_chord(void);  /* the next chord of the progression */
void engine_set_scale(int sc); /* retune: each string moves to the nearest degree */
void engine_euclid_random(int s, int ring); /* a new simple rhythm for one ring */
/* where every ring is in its pattern (a ring keeps its own place through a rate change): kept, and put back, or with
 * NULL all lined up on the bar, as START does. With the sound held (ui_lock) */
typedef struct {
    int64_t off[NS][NRING];
    int div[NS][NRING], phase[NS][NRING];
} RingPlaces;
void engine_rings_keep(RingPlaces *p);
void engine_rings_put(const RingPlaces *p);
int engine_ring_rate(int s, int ring); /* the rate ring plays at (the bow's own, or RATE) */
/* the Brick Pro's stick, scrubbing: ring turned on (or back) this many steps while held; 0 lets it spring back */
void engine_scrub(int s, int ring, int steps);
/* the lanes: whether ring of string s hits on 24th k (k: engine_position() * 6), as the ring is now (its
 * PHASE, the LFOs, the stick and COMP; not CHANCE, nor a rate change to come): 1 a pulse, 0 a rest, 2 a
 * pulse COMP leaves out, -1 no step of that ring starts there */
int engine_lane_hit(int s, int ring, int64_t k);
int euclid_hit(int steps, int pulses, int rot, int step);
/* NOTE OUT: each pluck ring hit, for MIDI (midi.c sends it when it is heard). The voices' thread puts it in a
 * queue of its own, without a lock and only while engine_hits_on is set, and takes nothing else for it (no
 * random numbers), so the sound is the same with it on. One reader: engine_take_hit, 0 when there's none. */
typedef struct {
    int s;          /* the string */
    float note;     /* its pitch then, as a MIDI note with cents */
    int vel;        /* 1 .. 127, as hard as the hit (its ACCENT and LOOSE) */
    double pos;     /* where it falls, in 16th steps of engine_position (its SWING and LOOSE included) */
    float len;      /* how long the note lasts, in 16ths (most of a step) */
} EngineHit;
extern volatile int engine_hits_on;
/* audio in through the effects (the TrimUI's INPUT): each block, the effects stage asks engine_input for
 * that many frames of mono input (it returns how many it had; the rest is silence) and feeds them, times
 * engine_input_gain, to the sympathetic strings, the delay and the reverb: never to the voices, never dry.
 * With engine_input NULL or the gain 0 nothing is asked and the sound is as without it, sample for sample */
extern int (*engine_input)(float *mono, int frames);
extern volatile float engine_input_gain;
int engine_take_hit(EngineHit *h);
/* the order the drone's effects come in, a permutation of these (anything else: the usual, as listed) */
enum { DFX_SYMP, DFX_BODY, DFX_BINAURAL, DFX_DELAY, DFX_REVERB, NDFX };
void engine_set_fx_order(const unsigned char *order);
int engine_fx_order_ok(const unsigned char *order); /* each of them once */
int engine_nscales(void); /* the built in ones; SCALE_OWN comes after them */
int engine_scale_modal(void);     /* MODE chooses its chords: EQUAL, or a tuning of 12 notes */
float engine_scale_period(void);  /* its octave, in cents */
/* the song's own tuning (tuning.c). Under the lock, but engine_tuning_scl, which only reads the file's bytes: NULL, or
 * why it can't. engine_tuning_get: the scale playing, whichever it is, to change; engine_tuning_set plays t (0: it
 * isn't one) - by_pitch: its degrees are others, so the strings and the kept chords go to the nearest pitch.
 * engine_tuning_changed: song.own was put there by hand */
int engine_tuning_ok(const Tuning *t);
const char *engine_tuning_scl(const char *text, size_t len, Tuning *t);
void engine_tuning_get(Tuning *t);
int engine_tuning_set(const Tuning *t, int by_pitch);
void engine_tuning_changed(void);
const char *engine_scale_name(int sc);
const char *engine_chord_name(void); /* the current chord, in the scale's own names */
void engine_degree_name(int degree, char *b, int n); /* e.g. "Pa'" or "E3-14" */
const char *engine_chord_history(int i);  /* i chords ago (0 = now), "" if none */
int engine_scale_n(void);                 /* degrees per octave */
float engine_scale_cents(int i);          /* degree i (0..n-1) in cents */
void engine_pc_name(int pc, char *b, int n); /* degree name without octave */
int engine_symp_degree(int k);            /* where sympathetic string k is tuned */
float engine_symp_meter(int k);

/* transport for wifi sync: position in 16th steps with fraction, a hard
 * jump, a playback speed trim (1.0 = none) and a float tempo */
double engine_position(void);
void engine_set_position(double steps);
void engine_set_rate(double r);
double engine_steps_per_frame(void); /* how far the position moves each frame */
int engine_lookahead(void); /* frames the leveller holds the sound back: it leaves that much after its place */
float engine_bpm(void);
void engine_set_bpm(float bpm);

void song_default(void);
int song_peek(const char *path, Song *out); /* read a song without playing it */
void engine_prog_mode(int mode);           /* RECORD starts afresh from the chord now */
int song_save(const char *path); /* JDS2 (engine_song.c), on the card before it replaces the old */
/* a song to and from bytes: song_to_mem returns the length (0: cap too small); song_from_mem reads JDS2
 * or any older raw song, brought up to now with every value in range (0: neither) */
size_t song_to_mem(const Song *g, void *buf, size_t cap);
int song_from_mem(const void *data, size_t n, Song *out);
int song_load(const char *path);

/* The UI's own declarations, shared by its files (ui.c: the buttons, the cells and the presets; ui_midi.c:
 * the MIDI page and the CC map; ui_draw.c: the pages drawn). The platform uses ui.h. */
#pragma once
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "engine.h"
#include "gfx.h"
#include "log.h"
#include "midi.h"
#include "sync.h"
#include "update.h"
#include "ui.h"

#define C_BG 0x14161b
#define C_PANEL 0x1c1f27
#define C_PANEL2 0x282c37
#define C_LINE 0x3a3f4c
#define C_TEXT 0xf2ebdd
#define C_DIM 0x9294a0
#define C_COPPER 0xb3875c
#define C_CEDAR 0x7f6553
#define C_SAND 0xd9c3a0
#define C_SEA 0x7fd1a8
#define C_RED 0xff5a50
#define C_OFF 0x3a3f4c
#define C_SLATE 0x4a525e      /* the wordmark */
#define C_SLATE_D 0x2c323c
#define HEADER_H 30
#define BODY_Y 40
#define FOOTER_Y 456
static inline int latch_on(void) { return song.gp[GP_PLAYMODE] == PLAY_LATCH; }
#define REPEAT_GAP_MS 70
static inline int clampi(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
#define NADJ 48
#include "namepop.h" /* brickio's */
typedef struct {
    char name[32];
    int n;
} Adj;
enum { CK_S, CK_G, CK_L, CK_F, CK_SLOT, CK_M, CK_MAP }; /* string, global, LFO, effect, preset slot,
                                                           MIDI page setting, MIDI map entry */
typedef struct {
    short x, y, w, h;
    short kind, a, b; /* (not char: it is unsigned on the Brick, and b2 can be -1) */
    short b2; /* a pair's second setting (R2 + B / X edits it), or -1 */
} Cell;
/* ui_draw.c's parts the ROUTING page uses, and that page's (ui_route.c) */
void param_row(int x, int y, int w, int h, int sel, int on, const char *name, const char *val, float t, int bipolar,
               uint32_t col, int part);
void footer_draw(const char *hint); /* the footer: a hint, or the message showing */
void route_button(int b, int repeat);
void route_draw(void);
const char *route_help(char *name, int n);
/* the TUNING page (ui_tune.c); the scale round its octave, one note marked (ui_draw.c); undo's two halves (ui.c) */
void tune_open(void);
void tune_button(int b, int repeat);
void tune_draw(void);
const char *tune_help(char *name, int n);
/* the VOICES and RHYTHMS pop-ups (ui_pick.c) */
void voices_open(int s);
void rhythms_open(void);
void pick_close(void);
void pick_button(int b, int repeat);
void pick_tick(int ms);
void pick_draw(void);
const char *pick_help(char *name, int n);
void scale_wheel(float cx, float cy, float r, int mark);
void undo_before(void);
void undo_after(int key);
int cell_second(const Cell *c); /* a pair shows its second setting now (ui_draw.c) */
Cell cell_half(const Cell *c, int second); /* the cell as one setting: a pair's first, or its second */
const char *cell_name(const Cell *c); /* its setting's name, as the voice calls it */
extern const int rhy_heads[3], rhy_head_h[3]; /* RHYTHM's rows that begin a group (the pluck ring, the bow ring, the groove), and
                                                 the height of the heading over each */
const char *ring_words(const char *nm); /* P STEPS as PLUCK STEPS */
const char *ring_short(const char *nm); /* on RHYTHM, STEPS */
const Cell *sel(void); /* the selected cell (the page laid out), or NULL */
const Cell *sel_part(void); /* the selected cell as the buttons edit it: a pair's second while R2 is held */
#define MAXC 96
#define NRHY 9 /* RATE, P PATTERN, P TURN, COMP, B TIME, B PATTERN, B TURN, GROOVE, LOOSE */
#define RHY_Y (BODY_Y + 24)
#define RHY_RH 33
#define SOUND_Y (BODY_Y + 60)
#define SOUND_RH 46
#define NSOUNDR 6 /* its rows of the voices' settings */
#define ENGINE_Y (BODY_Y + 26)
#define BAND_Y (SOUND_Y + NSOUNDR * SOUND_RH + 1)
#define COMP_X 268
#define COMP_CW 184
#define LFO_Y (BODY_Y + 260)
#define LFO_CW 123 /* three across, under the two columns */
#define MIX_FX_Y (BODY_Y + 236)
#define MIX_FXC_Y (BODY_Y + 304)
#define MIX_FXW 160
typedef struct {
    int used, scale, winds, percs, bpm, prog_n;
    char own[20]; /* its own tuning's name */
} SlotInfo;
#define SLOT_Y (BODY_Y + 24)
#define PROGT_Y (BODY_Y + 172)
#define SONGC_Y (BODY_Y + 246)
enum { M_VCH, M_KEYS = M_VCH + NS, M_VEL, M_AT, M_MOD, M_BEND, M_PLAY, M_HOLD, M_SHIFT, M_SNAP, M_POLY,
       M_CLKIN, M_STARTIN, M_INDIV, M_CLKOUT, M_STARTOUT, M_OUTDIV, M_OCH, NM = M_OCH + NS };
#define MIDI_Y (BODY_Y + 20)
#define MIDI_RH 33 /* a row of MIDI settings; a heading has a whole line of text over its rows */
#define KEYS_Y (MIDI_Y + 86)
#define CLK_Y (MIDI_Y + 172) /* the MIDI CLOCK rows */
#define MAP_Y (BODY_Y + 280)
#define MAP_COLS 3
#define MAP_ROWS ((FOOTER_Y - MAP_Y) / MAP_RH)
#define MAP_CW 213
#define MAP_RH 24
enum { CCK_STRING = 100, CCK_ON }; /* kinds beyond the cells' */
typedef struct {
    int cc, kind, a, b;
} CcMap;
#define NCC_DEFAULT ((int)(sizeof cc_default / sizeof cc_default[0]))
#define NCCM 64
#define MIDI_CFG_MAGIC "jdmidi 1"

extern const uint32_t scol[NS];
extern const char *const page_names[PAGE_COUNT];
extern int page, cur_s;
extern int ring;
extern int quiet;
extern int lanes;
extern int harm_s;
extern int held[BTN_COUNT];
extern int quit, changed, now_ms, toast_ms;
extern char toast[64];
void say(const char *fmt, ...);
extern int splash_ms;
extern const UpdateStatus *upd;
extern int upd_open, upd_asked, upd_ate[BTN_COUNT];
extern int sticks_on, stick_p;
extern Cell cells[MAXC];
extern int ncell, sel_cell[PAGE_COUNT];
int row_ring(int p);
int rhy_y(int r);
extern char preset_dir[400];
extern SlotInfo slot_info[NPRESET];
extern int slots_read;
#define PRESET_NAME (NP_NAME_MAX + 1)
extern char preset_name[NPRESET][PRESET_NAME]; /* "" for none */
void preset_load(int i);
void preset_save(int i);
extern int chain_bars[NPRESET], chain_on, chain_cur; /* the preset chain (ui.c) */
int chain_bar_count(int k);
int chain_bar_now(void);
void read_slots(void);
void layout(int pg);
int *cell_ref(const Cell *c, const ParamDef **d);
void cell_format(const Cell *c, char *v, int n);
void set_cell(const Cell *c, const ParamDef *d, int *v, int nv);
int cell_string(void);
extern const char *const kp_names[NKP];
extern const char *const kh_names[NKH];
extern const ParamDef m_defs[NM];
int clk_in(void);
int clk_out(void);
void set_clk(int in, int out);
int *m_ref(int b);
extern int map_top;
extern CcMap ccm[NCCM];
extern int nccm;
extern int midi_dirty_ms;
extern int learn_on, learn_idx;
extern const ParamDef map_def;
void ccm_ready(void);
int cc_fixed(int cc);
void target_name(int kind, int a, int b, char *n, int sz);
void learn_toggle(const Cell *c);
void map_delete(int k);
void midi_save(void);
extern int bat_pct, bat_chg; /* the battery (ui_set_battery): -1 none */
/* undo (ui.c): the song before a change, then the change as a step (key: what made it; the same key at once
 * is the same step) */
void undo_before(void);
void undo_after(int key);
/* help (ui_help.c): START + X opens it, any button closes it */
extern int help_on;
void help_draw(void);

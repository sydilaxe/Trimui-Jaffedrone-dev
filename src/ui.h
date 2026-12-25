/* Pages, controls and drawing. Platform code feeds button edges and time. */
#pragma once
#include <stdint.h>
#include <stdio.h>

enum {
    BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT,
    BTN_A, BTN_B, BTN_X, BTN_Y,
    BTN_L1, BTN_R1, BTN_L2, BTN_R2,
    BTN_SELECT, BTN_START, BTN_MENU,
    BTN_COUNT
};

enum { PAGE_PLAY, PAGE_RHYTHM, PAGE_SOUND, PAGE_COMPOSE, PAGE_MIX, PAGE_SONG, PAGE_MIDI, PAGE_COUNT };

/* Set by the platform to serialise UI edits against the audio callback. */
extern void (*ui_lock)(void);
extern void (*ui_unlock)(void);

/* The self-update prompt (update.h): the platform passes the updater's status and a
 * function that starts the install. Without it the prompt never shows. While it is up
 * (ui_update_open) it takes the buttons; the sound goes on. */
struct UpdateStatus;
void ui_set_update(const struct UpdateStatus *status, void (*install)(void));
int ui_update_open(void);

void ui_init(void);
void ui_set_dir(const char *dir); /* where presets are kept (default: here) */
void ui_button(int btn, int down);
void ui_tick(int ms);
void ui_draw(uint32_t *fb);
int ui_quit_requested(void);
int ui_splash_showing(void); /* the start-up screen is up */
int ui_take_changed(void);
int ui_keeps_time(void); /* a crossfade or the preset chain runs: tick every frame (33 ms), even on a still screen */
int ui_selected_string(void);      /* the string hand playing plays (the sticks, too) */
/* START held on PLAY: the selected ring (the right stick turns it while held, springing back), else -1;
 * moved: the stick did, so START let go doesn't start or stop */
int ui_scrub_ring(int moved);
int ui_lanes(void); /* PLAY shows the lanes (START + Y) */
int ui_page(void); /* the page shown (PAGE_PLAY ..) */
/* the ROUTING page (ui_route.c), over whatever page shows until MENU */
typedef struct {
    int in_ch, out_ch, in_pair; /* the interface now (0: none) and the pop-up's IN CH pair */
    int opened;                 /* its input was opened at the start */
    float load;                 /* the inputs' share of the audio thread's time */
} UiRouteNow;
void ui_route_open(int on);
int ui_route_is_open(void);
int ui_voices_open(void);  /* the pop-ups that choose by ear (ui_pick.c): VOICES over SOUND, */
int ui_rhythms_open(void); /* RHYTHMS over RHYTHM, */
int ui_pick_open(void);    /* either */
int ui_tune_is_open(void); /* the TUNING page (ui_tune.c), over whatever page shows until MENU */
void ui_route_now(const UiRouteNow *n);
const char *ui_route_preset_name(void); /* or CUSTOM */
void ui_route_preset_step(int dir);
extern void (*ui_route_changed)(void); /* after every change: publish and save */
int ui_help_open(void); /* START + X: the help is up */
extern int (*ui_midi_follows)(void); /* a MIDI clock sets the tempo (the platform's): it isn't tapped */
void ui_notice(const char *msg);
void ui_set_battery(int pct, int charging); /* the header's gauge (-1: no battery); a word at 15% and 5% */
/* MIDI CC: a setting by its CC number, as the MIDI page maps them (learned,
 * or the defaults); a voice's settings act on the voice of the channel
 * (midi_channel_voice). 1 if it was one. Main thread. ui_midi_chart writes
 * the default CC table of the MIDI chart. ui_midi_load reads the MIDI page's
 * settings and map from the preset folder (midi.cfg); they are written there
 * a moment after each change. */
int ui_midi_cc(int ch, int cc, int v);
void ui_midi_chart(FILE *f);
void ui_midi_load(void);
int ui_midi_learning(void); /* waiting for a CC to learn */
/* the Brick Pro's right stick: left / right plays a SOUND control of the
 * selected string (BRIGHT at first); ui_stick_map, on R3, maps the SOUND row
 * under the cursor and returns 1, or returns 0 off SOUND (R3: next chord) */
void ui_set_sticks(int on);        /* mark the stick's rows on SOUND */
int ui_stick_param(void);
void ui_set_stick_param(int p);
int ui_stick_map(void);
/* the session in a few lines (presses, pages, adjustments), for the log */
void ui_summary(void (*out)(const char *line));

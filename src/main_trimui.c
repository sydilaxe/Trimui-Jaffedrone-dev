/* TrimUI Brick, Brick Hammer and Brick Pro front-end: SDL2 as shipped with
 * MustardOS (Allwinner A133P: four Cortex-A53 cores, 1 GB, a 1024x768
 * screen), reading the buttons of MustardOS's controller. The 640x480 pages are drawn as
 * on the Miyoo and scaled 1.6x to fill the screen.
 *
 * The four cores: the voices and the effects are made on cores 2 and 3, a
 * block apart (ahead.c); the screen and the system have cores 0 and 1, and
 * MIDI runs on core 1. Memory is locked, so the sound never waits for a page
 * to be read back in.
 *
 * Built twice: JD_BRICKPRO adds the Brick Pro's two analog sticks. */
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "aclock.h"
#include "blocktime.h"
#include "ahead.h"
#include "engine.h"
#include "gfx.h"
#include "log.h"
#include "perflog.h"
#include "power.h"
#include "safefile.h"
#include "usbaudio.h"
#include "uapanel.h"
#include "inputs.h"
#include "blinkauto.h"
#include "midi.h"
#include "rec.h"
#include "wavrec.h"
#include "route.h"
#include "sticks.h"
#include "sync.h"
#include "ui.h"
#include "https.h"
#include "update.h"

#ifdef JD_BRICKPRO
#define DEVICE_NAME "TrimUI Brick Pro"
#else
#define DEVICE_NAME "TrimUI Brick"
#endif

static uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + ts.tv_nsec / 1000;
}

#define SAVE_PATH "jaffedrone.sav"
#define CA_BUNDLE "cacert.pem" /* the certificates the updater checks GitHub with */

static volatile sig_atomic_t got_signal;
static void on_signal(int s) { got_signal = s; }
static int sdl_quit; /* the system asked SDL to close the app */

static int env_int(const char *name, int def)
{
    const char *v = getenv(name);
    return v && *v ? atoi(v) : def;
}

/* ------------------------------------------------------------- audio */

/* Two paths. brickio (lib/brickio, the default): a USB interface straight
 * through ALSA from one real-time thread (PLAYBACK: playback only, Jaffedrone
 * being a synth), the speaker through SDL otherwise; the device, buffer and
 * latency its, kept in audio.txt. SDL (JD_AUDIO_PATH=sdl): as before brickio.
 * The engine makes 16-bit stereo either way (render ahead or not), so it
 * sounds the same. */
static int use_bio;
static volatile int bio_ready; /* the render (ahead or not) is chosen: brickio's thread may make sound */
static pthread_mutex_t bio_mx;
static SDL_AudioDeviceID dev;
static char dev_name[128]; /* "" is the system's own output */
/* a device that would not open (on MustardOS PipeWire can hold a USB card):
 * not tried again until it is unplugged, as each try stops the sound */
static char failed_out[128];
static int rate, bufsz;
static void lock(void)
{
    if (use_bio)
        pthread_mutex_lock(&bio_mx);
    else
        SDL_LockAudioDevice(dev);
}
static void unlock(void)
{
    if (use_bio)
        pthread_mutex_unlock(&bio_mx);
    else
        SDL_UnlockAudioDevice(dev);
}

/* the audio callback's timing for the log, as on the Miyoo */
static AudioTiming timing;
static uint64_t clock0_us, made_us;
static int use_ahead;

/* make sound, and note where the music is after it for Wi-Fi sync */
static void render_marked(int16_t *out, int frames)
{
    engine_render(out, frames);
    aclock_made(frames, engine_position(), engine_steps_per_frame());
}
/* the same, with the strings' own lanes (NS floats a frame; lanes may be NULL): the mix is the same */
static void render_marked_lanes(int16_t *out, float *lanes, int frames)
{
    engine_render_lanes(out, lanes, frames);
    aclock_made(frames, engine_position(), engine_steps_per_frame());
}

/* made in the device's request: cut where a MIDI key is due, so each sounds on its own frame (the lock held) */
static void render_keys(int16_t *out, float *lanes, int frames, uint64_t t0_ns, double npf)
{
    midi_block(t0_ns, npf, frames);
    for (int at = 0, to; at < frames; at = to) {
        to = midi_block_next(at);
        render_marked_lanes(out + 2 * at, lanes ? lanes + NS * at : NULL, to - at);
    }
}

/* the output's peak on each channel since the main thread last took it, for
 * the top bar's level meter (bits of a float, kept with an atomic max) */
static volatile uint32_t out_peak[2];
static void track_peak(const int16_t *o, int frames)
{
    int m[2] = {0, 0};
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < 2; c++) {
            int a = o[i * 2 + c] < 0 ? -o[i * 2 + c] : o[i * 2 + c];
            if (a > m[c])
                m[c] = a;
        }
    for (int c = 0; c < 2; c++) {
        uint32_t want = (uint32_t)m[c], was = __atomic_load_n(&out_peak[c], __ATOMIC_RELAXED);
        while (want > was && !__atomic_compare_exchange_n(&out_peak[c], &was, want, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            ;
    }
}

/* The sound to the Bricks on this one's hub, over the Brick link's data channel
 * (blinkauto: each that offers it, found as it is plugged in): every block,
 * with the music's position of its first frame, the heard position plus the
 * output's latency, so a Brick sampling it lines it up on the beat.
 * JD_LINK_AUDIO=0: not sent */
static int link_audio;
static volatile int out_lat_frames; /* the output's latency, frames (the audio clock's) */
static void link_send(const float *stereo, int frames, uint64_t t0, int done)
{
    double h, pos = -1.0;
    if (live.playing && aclock_position(t0, &h))
        pos = h + (out_lat_frames + done) * engine_steps_per_frame();
    bla_send(0, stereo, frames, pos);
}

/* the SDL path's blocks, as float, to the Bricks on the hub */
static void link_send_s16(const int16_t *s, int frames, uint64_t t0)
{
    static float f[2 * 1024];
    for (int done = 0; done < frames;) {
        int n = frames - done < 1024 ? frames - done : 1024;
        for (int i = 0; i < 2 * n; i++)
            f[i] = s[2 * done + i] * (1.f / 32768.f);
        link_send(f, n, t0, done);
        done += n;
    }
}

static void audio_cb(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    uint64_t t0 = now_us(), perf_t0 = perf_audio_begin(len / 4); /* log.txt's STAT, PROC and JUMP lines */
    static uint64_t prev_t0;
    if (prev_t0 && t0 - prev_t0 > timing.gap_max_us)
        timing.gap_max_us = (uint32_t)(t0 - prev_t0);
    prev_t0 = t0;
    if (!clock0_us)
        clock0_us = t0;
    else if (timing.buffer_us) {
        uint64_t real = t0 - clock0_us;
        if (real > made_us + 3ULL * timing.buffer_us) {
            timing.late++;
            clock0_us = t0 - made_us;
        }
    }
    made_us += timing.buffer_us;
    timing.calls++;
    aclock_request(t0, len / 4);
    static BlockTime bt; /* the time this block stands for: the MIDI keys on their own frames */
    bt_update(&bt, t0 * 1000, len / 4, rate);
    static float lanes_buf[NS * REC_MAX]; /* the strings on their own: only for a recording that has them */
    int want = rec_begin();
    float *lanes = want & REC_LANES && len / 4 <= REC_MAX ? lanes_buf : NULL;
    double pos, per;
    if (use_ahead) {
        ahead_clock(bt.t0, bt.npf, len / 4);
        int got = ahead_read_lanes((int16_t *)stream, lanes, len / 4);
        pos = ahead_place(&per);
        rec_block(want, (const int16_t *)stream, NULL, lanes, len / 4, rate, pos + (len / 4 - got) * per, per);
        if (got < len / 4)
            aclock_silence(len / 4 - got);
        if (link_audio)
            link_send_s16((const int16_t *)stream, len / 4, t0);
        perf_audio_output((const int16_t *)stream, len / 4); /* JUMP: a click made here */
        track_peak((const int16_t *)stream, len / 4);
        perf_audio_end(perf_t0);
        return;
    }
    render_keys((int16_t *)stream, lanes, len / 4, bt.t0, bt.npf);
    pos = engine_position(), per = engine_steps_per_frame();
    rec_block(want, (const int16_t *)stream, NULL, lanes, len / 4, rate, pos, per);
    if (link_audio)
        link_send_s16((const int16_t *)stream, len / 4, t0);
    perf_audio_output((const int16_t *)stream, len / 4);
    track_peak((const int16_t *)stream, len / 4);
    perf_audio_end(perf_t0);
    uint32_t spent = (uint32_t)(now_us() - t0);
    timing.us_sum += spent;
    if (spent > timing.us_max)
        timing.us_max = spent;
}

/* brickio's audio thread (process_mc: every channel the interface has, out_ch of them, zeroed by brickio).
 * The engine's 16-bit stereo blocks (from the render ahead, or made here under bio_mx) turned to float at
 * the very end, and the strings' own lanes beside them; route.c puts them on the channels (the table the
 * main thread handed over, read once a callback). Nothing here allocates, logs or waits on the screen */
/* The inputs (inputs.h, set on the ROUTING page, kept in jaffedrone_inputs.cfg) are made in that callback, after
 * the drone is on its channels, so they come back with the interface's own latency. One sent into the drone's
 * effects (engine_input) goes the longer way: the callback copies it into this ring; the effects stage (the
 * render ahead's thread, or this audio thread when nothing is made ahead) takes it out, a cushion of IN_KEEP
 * frames behind, so a render running a little ahead never runs dry. The interface's input is asked for at start
 * only: brickio opens none while every input is OFF, and the output keeps its direct path. */
#define INQ 16384
#define IN_KEEP 512
static float inq[INQ];
static unsigned inq_w, inq_r;
static int input_open;                      /* the input opened at start */
static volatile int in_pair_now;            /* the input pair (main thread to the audio thread) */
static uint32_t rt_in_us, rt_all_us;        /* (atomic) the inputs' time in the callback, and the time it stands for */
static volatile unsigned in_short, in_over; /* counted here, logged by the main thread */
static void input_push(const float *mono, int frames)
{
    unsigned w = inq_w, r = __atomic_load_n(&inq_r, __ATOMIC_ACQUIRE);
    for (int i = 0; i < frames; i++, w++) {
        if (w - r >= INQ) { /* the effects stage has stopped taking it: the rest dropped */
            in_over++;
            break;
        }
        inq[w % INQ] = mono[i];
    }
    __atomic_store_n(&inq_w, w, __ATOMIC_RELEASE);
}
static int input_pull(float *mono, int frames)
{
    static int primed;
    unsigned w = __atomic_load_n(&inq_w, __ATOMIC_ACQUIRE), r = inq_r, have = w - r;
    if (!primed) { /* the cushion first */
        if (have < IN_KEEP)
            return 0;
        primed = 1;
    }
    if (have > 4 * IN_KEEP + (unsigned)frames) { /* fallen behind (a stall): back to the cushion */
        r = w - IN_KEEP - (unsigned)frames;
        have = w - r;
        in_over++;
    }
    int n = have < (unsigned)frames ? (int)have : frames;
    for (int i = 0; i < n; i++)
        mono[i] = inq[(r + (unsigned)i) % INQ];
    if (n < frames) /* run dry: the cushion again before more */
        in_short++, primed = 0;
    __atomic_store_n(&inq_r, r + (unsigned)n, __ATOMIC_RELEASE);
    return n;
}

#define BIO_MAX 2048
static int rt_out_pair; /* (atomic) the pop-up's OUT CH, for the audio thread */
static int rt_live;     /* (atomic) the strings with an output of their own, + 16 the mix sent (the test's) */
static void bio_process_mc(const float *in, int in_ch, float *out, int out_ch, int frames, int have_input, void *ud)
{
    (void)ud;
    static int16_t s[2 * BIO_MAX];
    static float lanes_buf[NS * BIO_MAX], stereo[2 * BIO_MAX];
    uint64_t t0 = now_us(), perf_t0 = perf_audio_begin(frames);
    static UarFollow fol;
    float g0, g1;
    uar_follow(&fol, &route_box, frames, rate, &g0, &g1);
    Route rt;
    int out_pair = __atomic_load_n(&rt_out_pair, __ATOMIC_RELAXED);
    route_make(&rt, &fol.cur, out_ch, out_pair);
    const Route *r = &rt;
    __atomic_store_n(&rt_live, route_lanes_on(r) | (r->mix_ch >= 0) << 4, __ATOMIC_RELAXED);
    if (!bio_ready || out_ch <= 0) {
        perf_audio_end(perf_t0);
        return; /* (out is already silence) */
    }
    /* the lanes only when a string has a channel on this interface, or is recorded on its own */
    int want = rec_begin();
    float *lanes = route_lanes_on(r) || want & REC_LANES ? lanes_buf : NULL;
    double pos = 0., per = 0.;
    timing.calls++;
    aclock_request(t0, frames);
    uint64_t bt0; /* the time this block stands for: the MIDI keys on their own frames */
    double npf;
    ua_block_time(&bt0, &npf);
    if (use_ahead)
        ahead_clock(bt0, npf, frames);
    for (int done = 0; done < frames;) {
        int n = frames - done < BIO_MAX ? frames - done : BIO_MAX;
        if (use_ahead) {
            int got = ahead_read_lanes(s, lanes, n);
            if (got < n)
                aclock_silence(n - got);
            pos = ahead_place(&per), pos += (n - got) * per;
        }
        else {
            pthread_mutex_lock(&bio_mx);
            render_keys(s, lanes, n, bt0 + (uint64_t)(done * npf), npf);
            pos = engine_position(), per = engine_steps_per_frame();
            pthread_mutex_unlock(&bio_mx);
        }
        route_apply(r, s, lanes, out + (size_t)done * (size_t)out_ch, out_ch, n);
        if (link_audio) {
            for (int i = 0; i < 2 * n; i++)
                stereo[i] = s[i] * (1.f / 32768.f);
            link_send(stereo, n, t0, done);
        }
        perf_audio_gain(g0 + (g1 - g0) * (float)done / (float)frames, g0 + (g1 - g0) * (float)(done + n) / (float)frames, n); /* (the dip below) */
        perf_audio_output(s, n); /* JUMP: a click made here */
        track_peak(s, n);
        done += n;
        if (!input_open)
            rec_block(want, s, NULL, lanes, n, rate, pos, per);
    }
    if (g0 != 1.f || g1 != 1.f) /* a routing change: the 10 ms dip */
        for (int i = 0; i < frames; i++) {
            float g = g0 + (g1 - g0) * (float)i / (float)frames;
            for (int c = 0; c < out_ch; c++)
                out[(size_t)i * (size_t)out_ch + c] *= g;
        }
    if (input_open) { /* the inputs, through their own effects, on top */
        uint64_t t1 = now_us();
        static float heard[2 * BIO_MAX]; /* what they add, for a recording (a period is BIO_MAX frames at most) */
        int rec = want && frames <= BIO_MAX;
        if (rec)
            memset(heard, 0, sizeof(float) * 2 * (size_t)frames);
        inputs_tap(rec ? heard : NULL);
        inputs_process(have_input && in_ch > 0 ? in : NULL, in_ch, out, out_ch, frames, in_pair_now, out_pair, input_push);
        if (rec)
            rec_block(want, s, heard, lanes, frames, rate, pos, per);
        __atomic_fetch_add(&rt_in_us, (uint32_t)(now_us() - t1), __ATOMIC_RELAXED);
        __atomic_fetch_add(&rt_all_us, (uint32_t)((uint64_t)frames * 1000000u / (uint32_t)rate), __ATOMIC_RELAXED);
    }
    perf_audio_end(perf_t0);
    uint32_t spent = (uint32_t)(now_us() - t0);
    timing.us_sum += spent;
    if (spent > timing.us_max)
        timing.us_max = spent;
}

/* main thread, each frame: the pop-up's OUT CH for the audio thread */
static void route_update(void)
{
    UaStatus st;
    ua_status(&st);
    __atomic_store_n(&rt_out_pair, st.out_pair, __ATOMIC_RELAXED);
    in_pair_now = st.in_pair;
    /* the inputs' load, over a second: on the page, and in the log every half minute */
    static float load, load_max;
    static Uint32 load_at, log_at;
    Uint32 t = SDL_GetTicks();
    if (input_open && t - load_at >= 1000) {
        uint32_t in_us = __atomic_exchange_n(&rt_in_us, 0, __ATOMIC_RELAXED), all = __atomic_exchange_n(&rt_all_us, 0, __ATOMIC_RELAXED);
        load = all ? (float)in_us / (float)all : 0.f;
        load_max = load > load_max ? load : load_max;
        load_at = t;
        if (t - log_at >= 30000 && inputs_wanted(&in_cfg)) {
            perf_log("AUDIO", "inputs: %s, load %.1f%% of the audio thread's time, %.1f%% at most", ui_route_preset_name(),
                     load * 100.f, load_max * 100.f);
            log_at = t, load_max = 0.f;
        }
    }
    UiRouteNow n = {input_open ? st.in_ch : 0, st.out_ch, st.in_pair, input_open, load};
    ui_route_now(&n);
}

/* the routing page's: logged, published, saved in jaffedrone_routing.cfg (a .cfg: the updater keeps it) */
#define AUDIO_CFG "jaffedrone_audio.cfg"
#define ROUTING_CFG "jaffedrone_routing.cfg"
#define INPUTS_CFG "jaffedrone_inputs.cfg"
static void mc_cfg_save(void);
static void route_log(void)
{
    char t[160];
    int l = snprintf(t, sizeof t, "routing %s:", ui_route_preset_name());
    for (int k = 0; k < ROUTE_LANES && l < (int)sizeof t - 1; k++)
        l += snprintf(t + l, sizeof t - (size_t)l, " S%d>%s", k + 1, uar_out_name(route_r.l[k].out));
    perf_log("AUDIO", "%s", t);
    for (int i = 0; i < inputs_count(&in_cfg); i++) {
        const InChain *h = &in_cfg.c[i];
        if (h->in == UAR_IN_OFF)
            continue;
        l = snprintf(t, sizeof t, "input %d: %s", i + 1, uar_in_name(h->in));
        for (int k = 0; k < inputs_slots(&in_cfg); k++)
            if (h->fx[k])
                l += snprintf(t + l, sizeof t - (size_t)l, " > %s %d", inputs_fx_name(h->fx[k]), h->amt[k]);
        snprintf(t + l, sizeof t - (size_t)l, " > %s%s", h->out == ROUTE_OUT_DRONE ? "the drone's effects" : uar_out_name(h->out),
                 h->wet ? " (wet only)" : "");
        perf_log("AUDIO", "%s", t);
    }
}
/* all of the ROUTING page, to the audio threads: the strings' and the drone's outputs together, behind one dip */
static void route_publish(void)
{
    UarRouting r = route_r;
    r.l[ROUTE_DRONE].out = in_cfg.drone_out;
    uar_box_publish(&route_box, &r);
    inputs_publish(&in_cfg);
    engine_set_fx_order(in_cfg.order);
    engine_input_gain = input_open && inputs_to_drone(&in_cfg) ? 1.f : 0.f;
}
static int route_unsaved; /* changed: saved and logged a moment after the last press, not at every step */
static Uint32 route_at;
static void route_changed(void)
{
    route_publish();
    route_unsaved = 1, route_at = SDL_GetTicks();
}
static void route_save(int at_once)
{
    if (!route_unsaved || (!at_once && SDL_GetTicks() - route_at < 1000))
        return;
    route_unsaved = 0;
    uar_save(&route_page, ROUTING_CFG);
    inputs_save(&in_cfg, INPUTS_CFG);
    mc_cfg_save();
    route_log();
}
static int any_own(void)
{
    for (int k = 0; k < ROUTE_LANES; k++)
        if (route_r.l[k].out >= UAR_OUT_PAIR)
            return 1;
    return 0;
}

/* The strings' outputs in jaffedrone_routing.cfg, or, the first time, an older Jaffedrone's multichannel=1 as STEMS;
 * the inputs in jaffedrone_inputs.cfg, or, the first time, the old INPUT level as input 1 into the drone's effects.
 * jaffedrone_audio.cfg has the pop-up's RECORD row; the rest of it is still written for going back to an older version */
static void mc_cfg_load(void)
{
    FILE *f = fopen(AUDIO_CFG, "r");
    int v, multichannel = 0, input_level = 0;
    if (f) {
        if (fscanf(f, "multichannel=%d", &v) == 1)
            multichannel = v != 0;
        if (fscanf(f, " input=%d", &v) == 1)
            input_level = v < 0 ? 0 : v > 10 ? 10 : v;
        if (fscanf(f, " rec_strings=%d", &v) == 1)
            rec_strings = v != 0;
        fclose(f);
    }
    ui_route_changed = route_changed;
    route_default(&route_r);
    if (!uar_load(&route_page, ROUTING_CFG)) {
        if (multichannel)
            uar_fill_stems(&route_r, ROUTE_LANES);
        uar_page_fix(&route_page);
        if (multichannel) {
            uar_save(&route_page, ROUTING_CFG);
            perf_log("AUDIO", "routing: MULTICHANNEL on, now the STEMS preset in %s", ROUTING_CFG);
        }
    }
    inputs_default(&in_cfg);
    if (!inputs_load(&in_cfg, INPUTS_CFG) && input_level) { /* the INPUT row as it was: as loud, mono, in the drone's effects */
        in_cfg.c[0].in = UAR_IN_MAIN, in_cfg.c[0].out = ROUTE_OUT_DRONE;
        in_cfg.c[0].level = (unsigned char)lrintf(80.f * sqrtf(input_level * 0.1f));
        inputs_save(&in_cfg, INPUTS_CFG);
    }
    route_publish();
}
static void mc_cfg_save(void)
{
    SafeFile sf;
    FILE *f = safe_open(&sf, AUDIO_CFG);
    if (f)
        fprintf(f, "multichannel=%d\ninput=%d\nrec_strings=%d\n", any_own(), inputs_to_drone(&in_cfg) ? 10 : 0, rec_strings);
    safe_close(&sf, 0);
}
static void rt_row_value(char *b, int n, void *ud)
{
    (void)ud;
    snprintf(b, (size_t)n, "%s  (A: open)", ui_route_preset_name());
}
static void rt_row_adjust(int dir, void *ud)
{
    (void)ud;
    ui_route_preset_step(dir);
}
static void rt_row_press(void *ud)
{
    (void)ud;
    uap_open(0);
    ui_route_open(1);
}
/* RECORD: what START + R1 keeps (as HI5's row) */
static void rec_row_value(char *b, int n, void *ud)
{
    (void)ud;
    snprintf(b, (size_t)n, "%s", rec_strings ? "MIX + EACH STRING" : "MIX");
}
static void rec_row_adjust(int dir, void *ud)
{
    (void)dir, (void)ud;
    rec_strings = !rec_strings;
    mc_cfg_save();
}
static const UapRow app_rows[] = {{"ROUTING", rt_row_value, rt_row_adjust, rt_row_press, NULL},
                                  {"RECORD", rec_row_value, rec_row_adjust, NULL, NULL}};

static void bio_opened(int frames, const char *device)
{
    timing.buffer_us = (uint32_t)(1000000.0 * frames / rate);
    perf_audio_open(rate, frames, device);
    jdlog("audio out (brickio): %s, %d Hz, %d frames a period", device, rate, frames);
}

/* what the sound takes to be heard: brickio's figure for the interface open,
 * JD_SYNC_LATENCY (frames) over it. The clock out, the link and Wi-Fi sync are
 * timed to the sound as heard, so Bricks on different interfaces meet at
 * their outputs. The render ahead is the audio clock's own (made, then asked
 * for); MIDI's fallback counts it too */
static float bio_lat_ms = -1.f;
static int ahead_frames;
static void bio_latency(void)
{
    UaStatus st;
    ua_status(&st);
    if (fabsf(st.latency_ms - bio_lat_ms) < 0.5f)
        return;
    bio_lat_ms = st.latency_ms;
    int lat = env_int("JD_SYNC_LATENCY", (int)(st.latency_ms * rate / 1000.f));
    /* taken gradually, the audio clock not started over (it was set up at the start, and starts its loop
     * over by itself when the sound stops or the buffer changes): starting it over at each change (about
     * 12 a second with two streams on the bluebox) made the clock out follow the callbacks' raw jitter */
    aclock_set_latency(lat);
    out_lat_frames = lat;
    midi_set_latency((float)(lat + (use_ahead ? ahead_frames : 0)) / rate);
    perf_log("AUDIO", "latency %.1f ms (%s): the clock out and the link timed to it", st.latency_ms,
             st.duplex ? "measured, direct" : "the buffers");
}

static int is_usb_name(const char *n)
{
    return n && (strcasestr(n, "usb") || strcasestr(n, "uac") || strcasestr(n, "dac"));
}

/* JD_AUDIO picks the output: "auto" (a USB device when one is plugged in,
 * else the speaker and headphones), "internal", or part of a device's name */
static const char *pick_output(void)
{
    const char *want = getenv("JD_AUDIO");
    if (want && !strcasecmp(want, "internal"))
        return NULL;
    int n = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < n; i++) {
        const char *name = SDL_GetAudioDeviceName(i, 0);
        if (!name)
            continue;
        if (want && *want && strcasecmp(want, "auto") ? strcasestr(name, want) != NULL : is_usb_name(name))
            return name;
    }
    return NULL;
}

/* the device opens paused; start: let it run at once (a device that comes
 * later, while the sound is already being made) */
static int open_output(const char *name, int start)
{
    if (dev) {
        SDL_CloseAudioDevice(dev);
        dev = 0;
    }
    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof want);
    want.freq = rate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = (Uint16)bufsz;
    want.callback = audio_cb;
    /* the engine always makes 16-bit stereo at its own rate: SDL converts
     * for a device that wants something else */
    dev = SDL_OpenAudioDevice(name, 0, &want, &have, 0);
    if (!dev && name) {
        const char *err = SDL_GetError();
        jdlog("audio: could not open %s (%s), using the speaker%s", name, err,
              strcasestr(err, "busy") ? "; something else has it (PipeWire, on MustardOS: see sysinfo.txt), "
                                        "it is tried again once unplugged and plugged in"
                                      : "");
        snprintf(failed_out, sizeof failed_out, "%s", name);
        name = NULL;
        dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    }
    if (!dev) {
        fprintf(stderr, "jaffedrone: audio: %s\n", SDL_GetError());
        return 0;
    }
    snprintf(dev_name, sizeof dev_name, "%s", name ? name : "");
    if (name)
        failed_out[0] = 0;
    clock0_us = made_us = 0;
    /* which way the sound goes (on MustardOS: pipewire, or alsa through
     * PipeWire's ALSA plugin), and what the device took */
    jdlog("audio out: %s, %d Hz, %d frames a buffer (SDL %s driver: %d Hz, %d channels, format 0x%x, %d frames)",
          name ? name : "speaker / headphones", rate, bufsz, SDL_GetCurrentAudioDriver(), have.freq,
          (int)have.channels, (unsigned)have.format, (int)have.samples);
    perf_audio_open(rate, have.samples, name);
    perf_log("AUDIO", "SDL %s driver: %d Hz, %d channels, format 0x%x, %d frames a buffer", SDL_GetCurrentAudioDriver(),
             have.freq, (int)have.channels, (unsigned)have.format, (int)have.samples);
    if (start)
        SDL_PauseAudioDevice(dev, 0);
    return 1;
}

static int output_listed(const char *name)
{
    int n = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < n; i++) {
        const char *dn = SDL_GetAudioDeviceName(i, 0);
        if (dn && !strcmp(dn, name))
            return 1;
    }
    return 0;
}

/* a USB device came or went: follow it (unless JD_AUDIO names one). SDL
 * sends an event for each device at the start too: a device that would not
 * open is left alone until it has gone from the list. */
static void audio_hotplug(void)
{
    const char *want = getenv("JD_AUDIO");
    if (want && *want && strcasecmp(want, "auto"))
        return;
    if (failed_out[0] && !output_listed(failed_out))
        failed_out[0] = 0;
    const char *name = pick_output();
    if (!strcmp(name ? name : "", dev_name) || (name && !strcmp(name, failed_out)))
        return;
    open_output(name, 1);
    char msg[48];
    snprintf(msg, sizeof msg, "AUDIO: %.38s", dev_name[0] ? dev_name : "SPEAKER");
    ui_notice(msg);
}

/* ------------------------------------------------------------- screen */

/* The window, its renderer and the texture the 640x480 page is drawn into.
 * A display that is switched off and on (wake_screen.sh does that, as
 * waking from sleep does) can take the renderer's picture with it: SDL then
 * reports a reset, or drawing fails, and the screen stays black while the
 * app runs on. So the texture (or the renderer and texture) is made again
 * when SDL says so, when drawing fails, and once after the screen wake has
 * had time to finish. Each is logged.
 * The picture is sent opaque (alpha 255): on MustardOS the display shows
 * the screen's alpha, and the page's colours have none of their own. */
static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex;
static int screen_reset; /* 1: the texture, 2: the renderer and texture */
static int draw_fails;
static uint32_t last_rebuild;
static int tex_whole = 1; /* the texture is new: its next upload is the whole picture */

static void make_renderer(void)
{
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!ren)
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
}
static void make_texture(void)
{
    tex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, SCREEN_W, SCREEN_H)
              : NULL;
    if (tex) /* copied as it is, alpha and all (the pixels are opaque) */
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
}

static void screen_rebuild(int renderer, const char *why)
{
    if (tex)
        SDL_DestroyTexture(tex);
    tex = NULL;
    if (renderer) {
        if (ren)
            SDL_DestroyRenderer(ren);
        ren = NULL;
        make_renderer();
    }
    make_texture();
    tex_whole = 1;
    last_rebuild = SDL_GetTicks();
    jdlog("screen: %s made again (%s)%s%s", renderer ? "renderer and picture" : "picture", why,
          tex ? "" : ": failed, ", tex ? "" : SDL_GetError());
}

/* the picture's rows y0 .. y1 (what changed since the last one) into the texture, then the whole texture
 * onto the screen, scaled */
static void present(uint32_t *fb, const SDL_Rect *dst, int rot, int y0, int y1)
{
    if (screen_reset) {
        screen_rebuild(screen_reset == 2, "SDL reset it");
        screen_reset = 0;
    }
    if (tex_whole)
        y0 = 0, y1 = SCREEN_H - 1;
    /* opaque: the page is drawn with the alpha byte left at 0, and SDL copies
     * it to the screen as it is. MustardOS's display shows the screen's
     * alpha, so a picture with alpha 0 is black there (other firmwares ignore it). */
    for (int i = y0 * SCREEN_W; i < (y1 + 1) * SCREEN_W; i++)
        fb[i] |= 0xff000000u;
    SDL_Rect rows = {0, y0, SCREEN_W, y1 - y0 + 1};
    int bad = !tex || SDL_UpdateTexture(tex, &rows, fb + y0 * SCREEN_W, SCREEN_W * 4) < 0;
    if (!bad)
        tex_whole = 0;
    if (ren) {
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        bad |= !tex || SDL_RenderCopyEx(ren, tex, NULL, dst, rot, NULL, SDL_FLIP_NONE) < 0;
        SDL_RenderPresent(ren);
    }
    else
        bad = 1;
    if (bad) {
        if (draw_fails++ < 5)
            jdlog("screen: drawing failed: %s", SDL_GetError());
        /* at most once a second: the texture first, then everything */
        if (SDL_GetTicks() - last_rebuild > 1000)
            screen_rebuild(draw_fails > 2 || !ren, "drawing failed");
    }
}

static const char *window_event_name(int e)
{
    switch (e) {
    case SDL_WINDOWEVENT_SHOWN: return "shown";
    case SDL_WINDOWEVENT_HIDDEN: return "hidden";
    case SDL_WINDOWEVENT_EXPOSED: return "exposed";
    case SDL_WINDOWEVENT_MINIMIZED: return "minimized";
    case SDL_WINDOWEVENT_RESTORED: return "restored";
    case SDL_WINDOWEVENT_FOCUS_GAINED: return "focus gained";
    case SDL_WINDOWEVENT_FOCUS_LOST: return "focus lost";
    case SDL_WINDOWEVENT_SIZE_CHANGED: return "size changed";
    }
    return NULL;
}

/* ------------------------------------------------------------- input */

/* The buttons, as SDL sees them: MustardOS's "muOS-Keys" controller,
 * numbered as in MustardOS's own controller maps (device/tui-brick*), which
 * differ between the Brick and the Brick Pro. The d-pad is hat 0, L2 and R2
 * are buttons, the Brick Pro's sticks are axes 0, 1 and 2, 3. Any other
 * controller (the TrimUI's own one underneath it) is not read, so a press
 * can't arrive twice. As in Columbia Street and HI5. */
enum { PAD_MUOS_BRICK, PAD_MUOS_BRICKPRO, PAD_KINDS };
static const char *const pad_names[PAD_KINDS] = {"MustardOS (Brick)", "MustardOS (Brick Pro)"};

/* each pad's button numbers, in the order of the BTN_ enum, then L3 and R3 */
#define JB_L3 BTN_COUNT
#define JB_R3 (BTN_COUNT + 1)
#define JB_COUNT (BTN_COUNT + 2)
static const signed char pad_buttons[PAD_KINDS][JB_COUNT] = {
    /*                     UP  DN  LT  RT  A  B  X  Y  L1  R1  L2  R2  SEL STA MENU L3  R3 */
    [PAD_MUOS_BRICK]    = {-1, -1, -1, -1, 5, 4, 6, 7, 8,  9,  10, 11, 12, 13, 14,  15, 16},
    [PAD_MUOS_BRICKPRO] = {-1, -1, -1, -1, 6, 5, 7, 8, 9,  10, 11, 12, 13, 14, 15,  16, 17},
};
static const char *const jb_names[JB_COUNT] = {"UP", "DOWN", "LEFT",  "RIGHT", "A",    "B",  "X", "Y", "L1",
                                               "R1", "L2",   "R2",    "SELECT", "START", "MENU", "L3", "R3"};

#ifdef JD_BRICKPRO
/* what each pad's axes do: the Brick Pro's sticks */
enum { AX_NONE, AX_LX, AX_LY, AX_RX, AX_RY };
#define PAD_AXES 4
static const unsigned char pad_axes[PAD_KINDS][PAD_AXES] = {
    [PAD_MUOS_BRICK] = {AX_NONE},
    [PAD_MUOS_BRICKPRO] = {AX_LX, AX_LY, AX_RX, AX_RY},
};
#endif

/* joy_map[pad][SDL button]: a BTN_, JB_L3 / JB_R3, or -1 */
static int joy_map[PAD_KINDS][32];

static void joy_map_default(void)
{
    for (int p = 0; p < PAD_KINDS; p++) {
        for (int i = 0; i < 32; i++)
            joy_map[p][i] = -1;
        for (int b = 0; b < JB_COUNT; b++)
            if (pad_buttons[p][b] >= 0)
                joy_map[p][(int)pad_buttons[p][b]] = b;
    }
    /* JD_JOYMAP=A=1,B=0,...: another firmware's numbering (for every pad) */
    const char *m = getenv("JD_JOYMAP");
    while (m && *m) {
        char key[16];
        int num;
        if (sscanf(m, "%15[^=]=%d", key, &num) == 2 && num >= 0 && num < 32)
            for (int b = 0; b < JB_COUNT; b++)
                if (!strcasecmp(key, jb_names[b]))
                    for (int p = 0; p < PAD_KINDS; p++) {
                        for (int i = 0; i < 32; i++)
                            if (joy_map[p][i] == b)
                                joy_map[p][i] = -1;
                        joy_map[p][num] = b;
                    }
        m = strchr(m, ',');
        if (m)
            m++;
    }
}

/* the open controllers, by SDL instance id, and which kind each is */
#define MAX_PADS 8
static struct {
    SDL_JoystickID id;
    int kind;
} pads[MAX_PADS];
static int npads;

/* vendor and product from the GUID (Linux: bytes 4-5 and 8-9, little-endian),
 * which every SDL2 has, unlike SDL_JoystickGetVendor */
static int pad_vendor(SDL_Joystick *j)
{
    SDL_JoystickGUID g = SDL_JoystickGetGUID(j);
    return g.data[4] | g.data[5] << 8;
}
static int pad_product(SDL_Joystick *j)
{
    SDL_JoystickGUID g = SDL_JoystickGetGUID(j);
    return g.data[8] | g.data[9] << 8;
}

/* MustardOS's controller: named muOS-Keys, vendor 0x756d ("mu"); product 2 on
 * the Brick and Brick Hammer, 3 on the Brick Pro. -1 for any other. */
static int pad_kind(SDL_Joystick *j)
{
    const char *name = SDL_JoystickName(j);
    if (!(name && strcasestr(name, "muos")) && pad_vendor(j) != 0x756d)
        return -1;
    switch (pad_product(j)) {
    case 2: return PAD_MUOS_BRICK;
    case 3: return PAD_MUOS_BRICKPRO;
    }
#ifdef JD_BRICKPRO
    return PAD_MUOS_BRICKPRO;
#else
    return PAD_MUOS_BRICK;
#endif
}

/* which map an event uses, or -1 to ignore it (not MustardOS's controller) */
static int event_pad(SDL_JoystickID id)
{
    for (int i = 0; i < npads; i++)
        if (pads[i].id == id)
            return pads[i].kind;
    return -1;
}

static int map_key(SDL_Keycode k)
{
    switch (k) { /* a keyboard, for trying it on a computer */
    case SDLK_UP: return BTN_UP;
    case SDLK_DOWN: return BTN_DOWN;
    case SDLK_LEFT: return BTN_LEFT;
    case SDLK_RIGHT: return BTN_RIGHT;
    case SDLK_SPACE: return BTN_A;
    case SDLK_LCTRL: return BTN_B;
    case SDLK_LSHIFT: return BTN_X;
    case SDLK_LALT: return BTN_Y;
    case SDLK_e: return BTN_L1;
    case SDLK_t: return BTN_R1;
    case SDLK_TAB: return BTN_L2;
    case SDLK_BACKSPACE: return BTN_R2;
    case SDLK_RCTRL: return BTN_SELECT;
    case SDLK_RETURN: return BTN_START;
    case SDLK_ESCAPE: return BTN_MENU;
    default: return -1;
    }
}

/* ---- brickio's audio pop-up (uapanel): hold MENU over any page for the sound settings, the same in every app.
 * A tap of MENU is still the page's (quit, or closing the update prompt), now on release. While the pop-up is up
 * the buttons are its own, but START still starts and stops, and a button let go always reaches the page */
static int pop_held_menu;
static int draw_now;            /* a press: draw the next frame at once */
static int woke_by[BTN_COUNT];  /* the press that woke the dimmed screen: it and its release go no further */
static void pop_ui_button(int b, int down)
{
    if (b < 0 || b >= BTN_COUNT)
        return;
    Uint32 now = SDL_GetTicks();
    draw_now = 1;
    if (down && power_press((int)now)) {
        woke_by[b] = 1;
        return;
    }
    if (!down && woke_by[b]) {
        woke_by[b] = 0;
        return;
    }
    if (b == BTN_MENU) {
        if (down == pop_held_menu)
            return;
        pop_held_menu = down;
        if (down)
            uap_menu_press(now);
        else if (uap_menu_release(now) == UAP_MENU_QUIT)
            ui_button(BTN_MENU, 1), ui_button(BTN_MENU, 0); /* the tap, as the page has always had it */
        return;
    }
    if (down && pop_held_menu)
        uap_menu_combo();
    if (down && uap_is_open() && b != BTN_START) {
        static const int map[BTN_COUNT] = {[BTN_UP] = UAP_UP + 1, [BTN_DOWN] = UAP_DOWN + 1, [BTN_LEFT] = UAP_LEFT + 1,
                                           [BTN_RIGHT] = UAP_RIGHT + 1, [BTN_A] = UAP_A + 1, [BTN_B] = UAP_B + 1,
                                           [BTN_X] = UAP_X + 1, [BTN_Y] = UAP_Y + 1, [BTN_L1] = UAP_L1 + 1,
                                           [BTN_R1] = UAP_R1 + 1};
        if (map[b])
            uap_button(map[b] - 1);
        return;
    }
    ui_button(b, down);
}

static void pop_fill(int x, int y, int w, int h, unsigned rgb, void *ud) { (void)ud, gfx_fill(x, y, w, h, rgb); }
static void pop_text(int x, int y, const char *t, unsigned rgb, void *ud) { (void)ud, gfx_text(x, y, t, rgb, FONT_SMALL); }
static void pop_draw(uint32_t *frame)
{
    /* Jaffedrone's colours (ui.c): panel, line, copper, text, dim, panel 2, sea, red */
    const UapDraw d = {pop_fill, pop_text, gfx_text_w("M", FONT_SMALL), gfx_font_h(FONT_SMALL), 0, 0x1c1f27, 0x3a3f4c,
                       0xb3875c, 0xf2ebdd, 0x9294a0, 0x282c37, 0x7fd1a8, 0xff5a50, NULL};
    gfx_target(frame);
    gfx_fill_a(0, 0, SCREEN_W, SCREEN_H, 0x000000, 150);
    uap_draw(&d, 8, 8, SCREEN_W - 16, SCREEN_H - 16);
}

static int hat_was;
static void on_hat(int v)
{
    static const int bits[4] = {SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT};
    static const int btn[4] = {BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT};
    for (int i = 0; i < 4; i++)
        if ((v ^ hat_was) & bits[i])
            pop_ui_button(btn[i], (v & bits[i]) != 0);
    hat_was = v;
}

#ifdef JD_BRICKPRO
/* The Brick Pro's sticks: live expression, springing back when let go.
 *   left stick   up: bow the selected string by hand, from a light touch to
 *                the engine's hardest (a wind: blow); left / right: bend
 *                it, up to two semitones (JD_BEND sets the range)
 *   right stick  up / down: HARM, the harmonic touched (a wind: its
 *                register; struck: the mode the bow sings), up to the
 *                highest / down to none; left / right: the SOUND control
 *                mapped to it (BRIGHT at first; R3 on a SOUND row maps
 *                that row), down to its least / up to its most
 *   L3           pluck the selected string;  R3  the next chord (on
 *                SOUND: map the row under the cursor to the right stick)
 * Each stick's light shows how far its controls are pushed.
 * Axes: pad_axes above; sticks.c reads them (reach, dead zone). */
#define STICK_CFG "jaffedrone_stick.cfg"
static int stick_bowing = -1, stick_bent = -1;
static int rs_s = -1, rs_p = -1, rs_harm = -1000, rs_val = -1000; /* what the right stick plays now */
static int scrub_s = -1, scrub_r = -1; /* the ring the right stick turns (START held on PLAY) */
static float bend_range = 2.f;
static float stk[STK_AXES];
static int leds;

static int stick_of(int role)
{
    switch (role) {
    case AX_LX: return STK_LX;
    case AX_LY: return STK_LY;
    case AX_RX: return STK_RX;
    case AX_RY: return STK_RY;
    }
    return -1;
}

/* the right stick lets go of what it plays */
static void right_release(void)
{
    if (rs_s >= 0 && rs_p >= 0)
        engine_express_param(rs_s, rs_p, 0, 0);
    if (rs_s >= 0)
        engine_express_param(rs_s, SP_HARM, 0, 0);
    rs_s = rs_p = -1;
    rs_harm = rs_val = -1000;
}

static void sticks_apply(void)
{
    sticks_read(stk);
    int s = ui_selected_string();
    float up = -stk[STK_LY];
    ui_lock();
    if (up > 0.f) {
        if (stick_bowing != s) {
            if (stick_bowing >= 0)
                engine_bow(stick_bowing, 0), engine_bow_pressure(stick_bowing, 1.f);
            stick_bowing = s;
            engine_bow(s, 1);
            if (jdlog_level() == LOG_DETAIL)
                jdlog("input: left stick bows string %d", s + 1);
        }
        engine_bow_pressure(s, stick_bow_pressure(up));
    }
    else if (stick_bowing >= 0) {
        engine_bow(stick_bowing, 0);
        engine_bow_pressure(stick_bowing, 1.f);
        stick_bowing = -1;
        if (jdlog_level() == LOG_DETAIL)
            jdlog("input: left stick let go (reach up %.2f)", sticks_reach(STK_LY, 0));
    }
    if (stick_bent >= 0 && stick_bent != s)
        engine_express_bend(stick_bent, 0.f);
    engine_express_bend(s, stk[STK_LX] * bend_range);
    stick_bent = s;

    /* START held on PLAY: the right stick left / right turns the selected ring back or on, up to half its
     * steps, springing back when let go (or START is) */
    int sr_ = ui_scrub_ring(stk[STK_RX] != 0.f);
    if (scrub_s >= 0 && (sr_ != scrub_r || s != scrub_s)) {
        engine_scrub(scrub_s, scrub_r, 0);
        scrub_s = scrub_r = -1;
    }
    if (sr_ >= 0) {
        int steps = song.sp[s][RING_P(sr_, 1)];
        engine_scrub(s, sr_, (int)lrintf(stk[STK_RX] * steps * 0.5f));
        scrub_s = s, scrub_r = sr_;
        right_release();
        ui_unlock();
        return;
    }
    /* the right stick: HARM up / down, the mapped control left / right */
    int p = ui_stick_param();
    if (rs_s != s || rs_p != p) {
        right_release();
        rs_s = s, rs_p = p;
    }
    const ParamDef *dh = sparam_def(SP_HARM), *dp = sparam_def(p);
    if (stk[STK_RY] != 0.f)
        engine_express_param(s, SP_HARM, 1,
                             stick_control(&rs_harm, song.sp[s][SP_HARM], dh->min, dh->max, -stk[STK_RY]));
    else if (rs_harm != -1000) {
        engine_express_param(s, SP_HARM, 0, 0);
        rs_harm = -1000;
    }
    if (stk[STK_RX] != 0.f)
        engine_express_param(s, p, 1, stick_control(&rs_val, song.sp[s][p], dp->min, dp->max, stk[STK_RX]));
    else if (rs_val != -1000) {
        engine_express_param(s, p, 0, 0);
        rs_val = -1000;
    }
    ui_unlock();
}

/* the lights: the left stick's amber as it bows, rose as it bends; the
 * right's green for the harmonics, gold for the mapped control. On the Brick
 * Pro each stick has its own ring, whose corners light toward where the stick
 * points, as bright as it is pushed that way */
static uint32_t mix_rgb(uint32_t a, uint32_t b, float t)
{
    uint32_t o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        float x = ((a >> sh) & 255) + (((float)((b >> sh) & 255)) - ((a >> sh) & 255)) * t;
        o |= (uint32_t)lrintf(x) << sh;
    }
    return o;
}
static void leds_update(void)
{
    if (!leds)
        return;
    float bow = -stk[STK_LY] > 0.f ? -stk[STK_LY] : 0.f, bend = fabsf(stk[STK_LX]);
    float harm = fabsf(stk[STK_RY]), ctl = fabsf(stk[STK_RX]);
    uint32_t lc = mix_rgb(0xff8018, 0xff2a60, bow + bend > 0.f ? bend / (bow + bend) : 0.f);
    uint32_t rc = mix_rgb(0x18e8a0, 0xffb020, harm + ctl > 0.f ? ctl / (harm + ctl) : 0.f);
    /* the top bar: the output's level, each channel from the centre out; it
     * falls back over about a third of a second */
    static float lev[2];
    uint32_t bar[8];
    for (int c = 0; c < 2; c++) {
        float p = __atomic_exchange_n(&out_peak[c], 0, __ATOMIC_RELAXED) / 32000.f;
        lev[c] = p > lev[c] ? p : lev[c] * 0.82f; /* called about every 33 ms */
    }
    level_bar(lev[0], lev[1], bar);
    static int bar_on = -1; /* JD_LED_BAR=0: the bar left dark */
    if (bar_on < 0)
        bar_on = env_int("JD_LED_BAR", 1) != 0;
    leds_set_bar(bar_on ? bar : NULL);
    uint32_t lring[4], rring[4];
    stick_ring(stk[STK_LX], -stk[STK_LY], lc, lring); /* up is negative from SDL */
    stick_ring(stk[STK_RX], -stk[STK_RY], rc, rring);
    leds_show_rings(lring, rring);
}

static void stick_cfg_load(void)
{
    FILE *f = fopen(STICK_CFG, "r");
    int p;
    if (f) {
        if (fscanf(f, "right=%d", &p) == 1)
            ui_set_stick_param(p);
        fclose(f);
    }
}
static void stick_cfg_save(void)
{
    static int saved = -1;
    int p = ui_stick_param();
    if (p == saved)
        return;
    if (saved >= 0) {
        SafeFile sf;
        FILE *f = safe_open(&sf, STICK_CFG);
        if (f)
            fprintf(f, "right=%d\n", p);
        safe_close(&sf, 0);
    }
    saved = p;
}
#endif

static void open_joysticks(void)
{
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_Joystick *j = SDL_JoystickOpen(i);
        if (!j)
            continue;
        SDL_JoystickID id = SDL_JoystickInstanceID(j);
        int known = 0;
        for (int k = 0; k < npads; k++)
            known |= pads[k].id == id;
        if (known) {
            SDL_JoystickClose(j); /* already open: drop the extra reference */
            continue;
        }
        int kind = pad_kind(j);
        if (npads < MAX_PADS)
            pads[npads].id = id, pads[npads].kind = kind, npads++;
        const char *read_as = kind >= 0 ? pad_names[kind] : "not read";
        jdlog("controller %d: %s (%04x:%04x), %d buttons, %d axes, %d hats: %s", i, SDL_JoystickName(j),
              pad_vendor(j), pad_product(j), SDL_JoystickNumButtons(j), SDL_JoystickNumAxes(j),
              SDL_JoystickNumHats(j), read_as);
        fprintf(stderr, "controller %d: %s (%04x:%04x): %s\n", i, SDL_JoystickName(j), pad_vendor(j),
                pad_product(j), read_as);
    }
}

static void on_event(const SDL_Event *e)
{
    switch (e->type) {
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        if (!e->key.repeat)
            pop_ui_button(map_key(e->key.keysym.sym), e->type == SDL_KEYDOWN);
        break;
    case SDL_JOYBUTTONDOWN:
    case SDL_JOYBUTTONUP: {
        int pad = event_pad(e->jbutton.which);
        int b = e->jbutton.button, down = e->type == SDL_JOYBUTTONDOWN;
        int m = pad >= 0 && b < 32 ? joy_map[pad][b] : -1;
        /* every press, raw and as read: for checking a firmware's numbering */
        if (jdlog_level() == LOG_DETAIL)
            jdlog("input: controller %d button %d %s: %s", (int)e->jbutton.which, b, down ? "down" : "up",
                  pad < 0 ? "ignored (not MustardOS's controller)" : m >= 0 ? jb_names[m] : "not used");
        if (pad < 0)
            break;
        if (m >= 0 && m < BTN_COUNT)
            pop_ui_button(m, down);
#ifdef JD_BRICKPRO
        else if ((m == JB_L3 || m == JB_R3) && down && power_press((int)SDL_GetTicks()))
            draw_now = 1; /* only woke the screen */
        else if (m == JB_L3) {
            if (down) {
                ui_lock();
                engine_pluck(ui_selected_string());
                ui_unlock();
            }
        }
        else if (m == JB_R3) {
            if (down && !ui_stick_map())
                ui_button(BTN_SELECT, 1), ui_button(BTN_SELECT, 0);
        }
#endif
        else if (down && jdlog_level() != LOG_DETAIL) /* worth knowing on a new firmware */
            jdlog("button %d (not used)", b);
        break;
    }
    case SDL_JOYHATMOTION:
        if (jdlog_level() == LOG_DETAIL)
            jdlog("input: controller %d hat %d: %d", (int)e->jhat.which, e->jhat.hat, e->jhat.value);
        if (e->jhat.hat == 0 && event_pad(e->jhat.which) >= 0)
            on_hat(e->jhat.value);
        break;
#ifdef JD_BRICKPRO
    case SDL_JOYAXISMOTION: {
        int pad = event_pad(e->jaxis.which);
        int role = pad >= 0 && e->jaxis.axis < PAD_AXES ? pad_axes[pad][e->jaxis.axis] : AX_NONE;
        if (role != AX_NONE) {
            if (abs(e->jaxis.value) > 8000) /* held over: the screen stays up (the sound comes either way) */
                power_press((int)SDL_GetTicks());
            sticks_axis(stick_of(role), e->jaxis.value);
            sticks_apply();
        }
        break;
    }
#endif
    case SDL_JOYDEVICEADDED:
        open_joysticks();
        break;
    case SDL_JOYDEVICEREMOVED:
        for (int i = 0; i < npads; i++)
            if (pads[i].id == e->jdevice.which) {
                pads[i] = pads[--npads];
                break;
            }
        break;
    case SDL_AUDIODEVICEADDED:
    case SDL_AUDIODEVICEREMOVED:
        if (use_bio)
            ua_event(e); /* brickio follows the interfaces itself */
        else if (!e->adevice.iscapture)
            audio_hotplug();
        break;
    case SDL_RENDER_TARGETS_RESET:
    case SDL_RENDER_DEVICE_RESET:
        jdlog("screen: SDL says the %s was reset", e->type == SDL_RENDER_DEVICE_RESET ? "renderer" : "picture");
        screen_reset = e->type == SDL_RENDER_DEVICE_RESET ? 2 : (screen_reset ? screen_reset : 1);
        break;
    case SDL_WINDOWEVENT: {
        static int logged; /* the first few: a driver can send many at start */
        const char *n = window_event_name(e->window.event);
        if (n && logged < 12)
            jdlog("screen: window %s%s", n, ++logged == 12 ? " (no more window events logged)" : "");
        break;
    }
    case SDL_QUIT:
        sdl_quit = 1;
        break;
    }
}

/* ------------------------------------------------------------- screen */

/* JD_SCREEN_WAKE: a command to run once the window is on show. MustardOS's
 * mux_launch.sh points it at wake_screen.sh: on the Brick Pro the screen can
 * stay dark when an app opens its window there, until waking from sleep sets
 * the display up again, so the script does what waking does. Run in the
 * background (a double fork, so nothing is left to reap), never waited for.
 * As in Columbia Street and HI5. */
#define SCREEN_WAKE_FRAME 10 /* about a third of a second of frames */
#define SCREEN_REBUILD_AFTER 75 /* frames after the wake: 2.5 s, past its second pass */
static void screen_wake(void)
{
    const char *cmd = getenv("JD_SCREEN_WAKE");
    if (!cmd || !*cmd)
        return;
    jdlog("screen: waking it: %s", cmd);
    fflush(stderr);
    pid_t p = fork();
    if (p == 0) {
        if (fork() == 0) {
            execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0)
        waitpid(p, NULL, 0);
}

/* ------------------------------------------------------------- the dim
 * After JD_DIM minutes without a press (5; 0: never) the screen dims to an eighth of MustardOS's
 * brightness, through its own bright.sh (transient: the setting isn't rewritten), or the backlight's
 * sysfs file where there's no bright.sh; the sound goes on. The first press brings it back and does
 * nothing else. Quitting brings it back too. */
#define BRIGHT_SH "/opt/muos/script/device/bright.sh"
#define BRIGHT_CFG "/opt/muos/config/settings/general/brightness"
static int bl_saved = -1;          /* the sysfs backlight's brightness before the dim */
static char bl_path[300];

static int read_int(const char *path, int def)
{
    FILE *f = fopen(path, "r");
    int v = def;
    if (f) {
        if (fscanf(f, "%d", &v) != 1)
            v = def;
        fclose(f);
    }
    return v;
}

static void run_bg(const char *cmd) /* as screen_wake: a double fork, nothing to reap, never waited on */
{
    pid_t p = fork();
    if (p == 0) {
        if (fork() == 0) {
            execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0)
        waitpid(p, NULL, 0);
}

static void backlight(int dim)
{
    int b = read_int(BRIGHT_CFG, -1);
    if (access(BRIGHT_SH, X_OK) == 0 && b > 0) {
        char cmd[160];
        snprintf(cmd, sizeof cmd, "%s %d transient", BRIGHT_SH, dim ? (b / 8 > 1 ? b / 8 : 1) : b);
        run_bg(cmd);
        jdlog("screen: %s (bright.sh %d of %d)", dim ? "dimmed, no press for a while" : "back", dim ? (b / 8 > 1 ? b / 8 : 1) : b, b);
        return;
    }
    if (!bl_path[0]) { /* the first backlight there is */
        DIR *d = opendir("/sys/class/backlight");
        struct dirent *e;
        while (d && (e = readdir(d)))
            if (e->d_name[0] != '.') {
                snprintf(bl_path, sizeof bl_path, "/sys/class/backlight/%s/brightness", e->d_name);
                break;
            }
        if (d)
            closedir(d);
    }
    if (!bl_path[0])
        return;
    if (dim)
        bl_saved = read_int(bl_path, -1);
    int v = dim ? (bl_saved / 8 > 1 ? bl_saved / 8 : 1) : bl_saved;
    FILE *f = bl_saved > 0 ? fopen(bl_path, "w") : NULL;
    if (f) {
        fprintf(f, "%d\n", v);
        fclose(f);
    }
    jdlog("screen: %s (%s %d)", dim ? "dimmed, no press for a while" : "back", bl_path, v);
}

/* ------------------------------------------------------------- sleep */

/* The time the system has spent asleep: CLOCK_MONOTONIC stops while it
 * sleeps, CLOCK_BOOTTIME doesn't. A sleep leaves a gap in the sound that
 * the logs count as a dropout; the SLEEP line says it was the sleep. */
static int64_t slept_us(void)
{
    struct timespec b, m;
    clock_gettime(CLOCK_BOOTTIME, &b);
    clock_gettime(CLOCK_MONOTONIC, &m);
    return (int64_t)(b.tv_sec - m.tv_sec) * 1000000 + (b.tv_nsec - m.tv_nsec) / 1000;
}

static void check_sleep(void)
{
    static int64_t was = -1;
    int64_t s = slept_us();
    if (was >= 0 && s - was > 1000000) {
        jdlog_set_clock(now_us() / 1000);
        jdlog("system: slept %.0f s (a dropout logged now is the sleep, not a crackle)", (s - was) / 1e6);
        perf_log("SLEEP", "the system slept %.0f s: a dropout logged now is the sleep, not a crackle", (s - was) / 1e6);
    }
    was = s;
}

/* ------------------------------------------------------------ system */

/* What MustardOS does around the app, in the log, once a second: its idle state (two
 * minutes without a press it dims the screen, slows the processor and, with Idle Mute on,
 * mutes the sound; mux_launch.sh asks it not to) and the headphone jack. */
static int jack_fd = -2;
/* from linux/input.h, which can't be included here (its BTN_A and friends are ui.h's) */
#define JD_EVIOCGNAME(len) _IOC(_IOC_READ, 'E', 0x06, len)
#define JD_EVIOCGSW(len) _IOC(_IOC_READ, 'E', 0x1b, len)
#define JD_SW_HEADPHONE 0x02
#define JD_SW_LINEOUT 0x06

static int jack_open(void)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (strncmp(e->d_name, "event", 5))
            continue;
        char path[300], name[128] = "";
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        if (ioctl(fd, JD_EVIOCGNAME(sizeof name), name) > 0 && strstr(name, "Jack")) {
            closedir(d);
            return fd;
        }
        close(fd);
    }
    if (d)
        closedir(d);
    return -1;
}

static void system_watch(void)
{
    static int idle_was = -1, jack_was = -1;
    char b[8] = "";
    FILE *f = fopen("/run/muos/idle_state", "r");
    if (f) {
        int idle = fgets(b, sizeof b, f) && b[0] == '1';
        fclose(f);
        if (idle != idle_was && (idle_was >= 0 || idle)) {
            jdlog_set_clock(now_us() / 1000);
            jdlog("system: MustardOS %s", idle ? "went idle: screen dimmed, processor slowed, the sound muted if its Idle "
                                                 "Mute is on (mux_launch.sh should have stopped this)"
                                               : "is active again");
        }
        idle_was = idle;
    }
    if (jack_fd == -2)
        jack_fd = jack_open();
    if (jack_fd >= 0) {
        unsigned char sw[8] = {0};
        if (ioctl(jack_fd, JD_EVIOCGSW(sizeof sw), sw) >= 0) {
            int hp = !!(sw[0] & 1 << JD_SW_HEADPHONE),
                lo = !!(sw[0] & 1 << JD_SW_LINEOUT), j = hp | lo << 1;
            if (j != jack_was) {
                jdlog_set_clock(now_us() / 1000);
                jdlog("system: headphone jack %s%s", hp ? "in" : "out", lo ? " (line out)" : "");
            }
            jack_was = j;
        }
    }
}

/* ------------------------------------------------------------- cores */

static int ncores(void) { return (int)sysconf(_SC_NPROCESSORS_ONLN); }

static void pin_self(int lo, int hi)
{
    cpu_set_t cs;
    CPU_ZERO(&cs);
    for (int c = lo; c <= hi; c++)
        CPU_SET(c, &cs);
    pthread_setaffinity_np(pthread_self(), sizeof cs, &cs);
}

/* ------------------------------------------------------------- update */

static void install_update(void) { update_install_start("."); }

/* Ask GitHub for the latest release 5 s after starting (so Wi-Fi is up), then
 * every minute until it answers, five tries in all. */
static void update_watch(Uint32 now, Uint32 *next_check, int *tries)
{
    static int logged;
    UpdateStatus *u = update_status();
    if ((u->state == UP_CURRENT || u->state == UP_AVAILABLE) && !logged) {
        logged = 1;
        jdlog("update: the latest release is v%s, this is v%s", u->latest, JD_VERSION);
    }
    if ((u->state == UP_IDLE || u->state == UP_CHECK_FAILED) && *tries < 5 && (Sint32)(now - *next_check) >= 0) {
        if (u->state == UP_CHECK_FAILED)
            jdlog("%s", u->err);
        ++*tries;
        *next_check = now + 60000;
        update_check_start();
    }
}

/* ---- starting up, in the order main calls them ---- */

static uint64_t t_start;

/* the log and the saved song */
static void log_and_song_start(void)
{
    t_start = now_us();
    fprintf(stderr, "jaffedrone v%s for %s\n", JD_VERSION, DEVICE_NAME);
    jdlog_set_clock(now_us() / 1000);
    jdlog_open("jaffedrone_log.txt", "jaffedrone.cfg");
#ifdef JD_BRICKPRO
    perf_init("JD", "brickpro"); /* log.txt's performance lines, as in the other TrimUI apps (JD_LOG) */
#else
    perf_init("JD", "brick");
#endif
    song_default();
    if (song_load(SAVE_PATH))
        fprintf(stderr, "jaffedrone: restored %s\n", SAVE_PATH);
    ui_midi_load(); /* the MIDI page's channels and CC map (midi.cfg) */
    power_init(env_int("JD_DIM", 5) * 60 * 1000);
}

/* the sound's settings, and its lock: before SDL starts */
static void sound_settings(void)
{
    rate = env_int("JD_RATE", 48000);
    bufsz = env_int("JD_BUFFER", 512); /* the SDL path's, and the render ahead's; the A53s have the time */
    const char *path = getenv("JD_AUDIO_PATH");
    use_bio = !(path && !strcasecmp(path, "sdl"));
    /* the Wi-Fi sync (HI5S) needs Wi-Fi: brickio's audio mode leaves it on (JD_WIFI=0 still turns it off) */
    setenv("JD_WIFI", "1", 0);
    if (use_bio) {
        uap_set_title("Jaffedrone");
        ua_settings("audio.txt"); /* the pop-up's audio mode and driver, read before they start */
        mc_cfg_load();
        uap_set_rows("JAFFEDRONE", app_rows, (int)(sizeof app_rows / sizeof app_rows[0]));
        route_log();
        ua_pin("JD"); /* brickio's output thread a core of its own: before SDL's threads and MIDI's */
    }
    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT); /* the screen holding it lends the sound its priority */
    pthread_mutex_init(&bio_mx, &ma);
    pthread_mutexattr_destroy(&ma);
}

/* the system's SDL and its sound, logged: for a device that plays silence */
static void log_outputs(void)
{
    SDL_version v;
    SDL_GetVersion(&v);
    char outs[400] = "";
    int n = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < n && i < 8; i++) {
        const char *dn = SDL_GetAudioDeviceName(i, 0);
        size_t l = strlen(outs);
        snprintf(outs + l, sizeof outs - l, "%s%s", i ? "; " : "", dn ? dn : "?");
    }
    jdlog("sound: SDL %d.%d.%d, driver %s, %d outputs: %s", v.major, v.minor, v.patch,
          SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "none", n, n > 0 ? outs : "-");
}

static SDL_Rect view; /* where the picture goes on the screen, before it is turned */
static int view_rot;  /* JD_ROTATE=90/180/270, for a firmware whose screen is turned */

/* SDL and the window: 0 if there is no screen to draw on */
static int video_start(void)
{
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, getenv("JD_SCALE") ? getenv("JD_SCALE") : "linear");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK) < 0) {
        fprintf(stderr, "jaffedrone: SDL_Init: %s\n", SDL_GetError());
        return 0;
    }
    SDL_ShowCursor(SDL_DISABLE);
    log_outputs();
    SDL_DisplayMode dm;
    int sw = 1024, sh = 768;
    if (SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0)
        sw = dm.w, sh = dm.h;
    win = SDL_CreateWindow("Jaffedrone", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, sw, sh,
                           SDL_WINDOW_SHOWN | (env_int("JD_WINDOWED", 0) ? 0 : SDL_WINDOW_FULLSCREEN));
    if (win)
        make_renderer();
    make_texture();
    if (!tex) {
        fprintf(stderr, "jaffedrone: video: %s\n", SDL_GetError());
        SDL_Quit();
        return 0;
    }
    SDL_RendererInfo ri;
    SDL_GetRendererInfo(ren, &ri);
    SDL_GetRendererOutputSize(ren, &sw, &sh);
    jdlog("%s: screen %dx%d, drawn by %s, %d cores", DEVICE_NAME, sw, sh, ri.name, ncores());
    view_rot = env_int("JD_ROTATE", 0);
    int side = view_rot == 90 || view_rot == 270;
    float scale = side ? fminf((float)sw / SCREEN_H, (float)sh / SCREEN_W) : fminf((float)sw / SCREEN_W, (float)sh / SCREEN_H);
    view = (SDL_Rect){0, 0, (int)(SCREEN_W * scale + 0.5f), (int)(SCREEN_H * scale + 0.5f)};
    view.x = (sw - view.w) / 2, view.y = (sh - view.h) / 2;
    return 1;
}

/* the buttons, and the Brick Pro's sticks and lights */
static void pads_start(void)
{
    joy_map_default();
    open_joysticks();
#ifdef JD_BRICKPRO
    bend_range = (float)env_int("JD_BEND", 2);
    /* JD_STICK_REACH: how far (percent) a stick is first taken to go, until it
     * shows it goes further */
    sticks_reset(env_int("JD_STICK_REACH", 60) / 100.f);
    stick_cfg_load();
    ui_set_sticks(1);
    if (env_int("JD_LEDS", 1))
        leds = leds_open(getenv("JD_LED_DIR"));
#endif
}

/* the output opened, brickio's or SDL's, silent until the render is chosen (sound_start): 0 if there is none */
static int output_start(void)
{
    if (!use_bio) {
        int opened = open_output(pick_output(), 0);
        perf_log("AUDIO", "path: SDL (JD_AUDIO_PATH=sdl)");
        return opened;
    }
    UaConfig ac = {.app = "JD", .process_mc = bio_process_mc, .log = perf_log, .settings = "audio.txt",
                   .opened = bio_opened, .rate = rate, .no_input = !inputs_wanted(&in_cfg)};
    inputs_init(rate);
    input_open = inputs_wanted(&in_cfg); /* an input in use at start: the interface's input opened */
    if (input_open) {
        engine_input = input_pull;
        route_publish();
        perf_log("AUDIO", "inputs: on, the interface's input opened");
    }
    ua_start(&ac); /* silent until the render is chosen (bio_ready) */
    perf_log("AUDIO", "path: brickio (lib/brickio %s); JD_AUDIO_PATH=sdl for the old one", JD_BRICKIO);
    return 1;
}

/* the engine and its threads, then the sound let through */
static void sound_start(void)
{
    int cores = ncores();
    /* JD_SPLIT=0: one thread makes all the sound, as on the Miyoo */
    int split = env_int("JD_SPLIT", 1) && cores >= 2;
    int pin = env_int("JD_PIN", 1) && cores >= 4;

    engine_init(rate); /* stopped: only START (or a clock's START) starts the drone */
    /* JD_AHEAD: frames made ahead of the device (0: made in its request);
     * JD_CHUNK: the pieces they are made in */
    int ahead = env_int("JD_AHEAD", bufsz);
    int chunk = env_int("JD_CHUNK", 128);
    /* the driver holds about a buffer before it's heard; JD_SYNC_LATENCY
     * (frames) lines this unit up with other apps by ear if needed. Set once:
     * a USB device plugged in later keeps the frames already made ahead. */
    aclock_init(rate, env_int("JD_SYNC_LATENCY", bufsz));
    ahead_frames = ahead;
    int have_audio = output_start();
    ahead_keys(midi_block, midi_block_next);
    if (have_audio && ahead > 0) {
        if (split)
            use_ahead = ahead_start_split(rate, chunk, ahead, 1, pin ? 2 : -1, pin ? 3 : -1);
        if (!use_ahead)
            use_ahead = use_bio ? ahead_start_lanes(render_marked_lanes, rate, chunk, ahead, 1)
                                : ahead_start(render_marked, rate, chunk, ahead, 1);
        /* the first buffer made before the device asks for it */
        for (int i = 0; use_ahead && i < 100 && ahead_ready() < ahead; i++)
            SDL_Delay(2);
    }
    if (have_audio) {
        timing.buffer_us = (uint32_t)(1000000.0 * bufsz / rate);
        jdlog("sound made %s; voices %s %s %s %s %s, scale %s",
              !use_ahead ? "in the device's request"
              : ahead_split() ? (pin ? "on two cores (voices on 2, effects on 3)" : "on two threads")
                              : "ahead by its own thread",
              engine_voice_name(song.sp[0][SP_VOICE]), engine_voice_name(song.sp[1][SP_VOICE]),
              engine_voice_name(song.sp[2][SP_VOICE]), engine_voice_name(song.sp[3][SP_VOICE]),
              engine_voice_name(song.sp[4][SP_VOICE]), engine_scale_name(song.gp[GP_SCALE]));
        ui_lock = use_ahead ? ahead_lock : lock;
        ui_unlock = use_ahead ? ahead_unlock : unlock;
        ui_midi_follows = midi_following;
        timing.rt = use_ahead ? ahead_rt() : 0;
        if (use_bio)
            bio_ready = 1;
        else
            SDL_PauseAudioDevice(dev, 0);
    }
    else
        fprintf(stderr, "jaffedrone: no audio: %s\n", SDL_GetError());
    /* the screen and the system keep cores 0 and 1, below the sound */
    if (pin)
        pin_self(0, 1);
    if (setpriority(PRIO_PROCESS, 0, 10) != 0)
        fprintf(stderr, "jaffedrone: could not lower the screen's priority\n");
}

/* the clocks and MIDI, and the link to other Bricks */
static void sync_start(void)
{
    sync_init(wifi_clock()); /* brickio's Wi-Fi sync, on the drone */
    /* the clock out leaves as the sound is heard: the engine runs the render
     * ahead and the device's buffer ahead of it */
    midi_set_latency((float)((use_ahead ? ahead_frames : 0) + bufsz) / rate);
    if (use_bio)
        bio_latency(); /* brickio's own figure for the interface */
    if (env_int("JD_MIDI", 1))
        midi_io_start(); /* brickio's reader, the clock thread, and the Brick link on the bottom port */
    if (!use_bio)
        out_lat_frames = env_int("JD_SYNC_LATENCY", bufsz);
    if (env_int("JD_LINK_AUDIO", 1)) {
        /* the sound to every Brick on the hub that takes it (Columbia Street samples it) */
        BlConfig bc = {.app = "JD", .name = "Jaffedrone", .rate = rate, .nports = 1};
        bc.ports[0] = (BlinkPort){BLINK_PORT_AUDIO_OUT, 0, 2, "OUT"};
        link_audio = bla_lead_start(&bc, NULL) == 0;
    }
}

static int update_auto;
static Uint32 update_next; /* when the next check is due */

/* the update check */
static void updates_start(void)
{
    update_auto = env_int("JD_UPDATE", 1) != 0;
    if (update_auto) {
        update_setup(&jd_release);
        https_init("Jaffedrone/" JD_VERSION " (TrimUI Brick)", CA_BUNDLE);
        ui_set_update(update_status(), install_update);
        jdlog("update check on: from %s", update_asset());
    }
    else
        jdlog("update check off");
}

/* ---- while it runs: the main loop's parts ---- */

/* the buttons, and what MIDI brought */
static void events_tick(void)
{
    SDL_Event e;
    while (SDL_PollEvent(&e))
        on_event(&e);
    char note[48];
    while (midi_take_notice(note, sizeof note))
        ui_notice(note);
    int mch, mcc, mv;
    while (midi_take_cc(&mch, &mcc, &mv))
        ui_midi_cc(mch, mcc, mv);
}

/* brickio's output, the routing and the inputs, looked after */
static void bio_tick(Uint32 now)
{
    int notes = ua_tick(); /* the watchdog, hot-plug, the buffer */
    char nb[96];
    for (int bit = 1; bit <= UA_NOTE_LAST; bit <<= 1) /* CLOCK ... NOT LOCKED and any later notes */
        if ((notes & bit) && ua_note_text(bit, nb, sizeof nb))
            ui_notice(nb);
    bio_latency();
    route_update(); /* OUT CH for the audio thread (the routing itself goes over in route_box) */
    route_save(0);
    if (input_open) { /* the ring's troubles, logged */
        static unsigned l_short, l_over;
        static Uint32 l_ms;
        if ((in_short != l_short || in_over != l_over) && (Sint32)(now - l_ms) >= 10000) {
            jdlog("input: %u times short, %u times over (the cushion restarted)", in_short, in_over);
            l_short = in_short, l_over = in_over, l_ms = now;
        }
    }
}

/* a Brick taking the sound, or no longer */
static void link_tick(void)
{
    static int peers_was;
    BlinkHello hh;
    int np = bla_peers(&hh);
    if (np > peers_was) {
        char msg[48];
        snprintf(msg, sizeof msg, "LINK AUDIO: TO %.24s", hh.name);
        ui_notice(msg);
        perf_log("LINK", "the sound goes to %s over the Brick link (%d Brick%s)", hh.name, np, np > 1 ? "s" : "");
    }
    peers_was = np;
}

/* the render ahead's times, for the log */
static void ahead_times(void)
{
    AheadStats as;
    ahead_take_stats(&as);
    timing.us_sum += as.us_sum;
    if (as.us_max_buf > timing.us_max)
        timing.us_max = as.us_max_buf;
    timing.late += as.short_calls;
}

/* the log, the jack and the outputs each second, the battery every 30 s */
static void device_tick(Uint32 now)
{
    jdlog_tick(now_us() / 1000, &timing);
    static Uint32 sys_next, bat_next;
    if ((Sint32)(now - sys_next) >= 0) {
        sys_next = now + 1000;
        system_watch();
    }
    if ((Sint32)(now - bat_next) >= 0) { /* the battery, every 30 s */
        static int bat_was = -2;
        int chg, pct = power_battery("/sys/class/power_supply", &chg);
        bat_next = now + 30000;
        ui_set_battery(pct, chg);
        if (pct / 10 != bat_was / 10 || bat_was == -2)
            jdlog("battery: %d%%%s", pct, pct < 0 ? " (none found)" : chg ? ", charging" : "");
        bat_was = pct;
    }
}

static Uint32 relaunch_at; /* an update is in: the time to start it, or 0 */

/* the update check, and an update that has been installed: 1 when it is time to start it */
static int update_tick(Uint32 now)
{
    static int tries;
    if (update_auto)
        update_watch(now, &update_next, &tries);
    if (update_status()->state == UP_INSTALLED && !relaunch_at) {
        jdlog("update: v%s installed, relaunching", update_status()->latest);
        relaunch_at = now + 1200; /* long enough to read "restarting" */
    }
    return relaunch_at && (Sint32)(now - relaunch_at) >= 0;
}

static int frames;      /* drawn since the start */
static int same_frames; /* the last ones that were the same picture */

/* still in the start-up's screen wake, or its rebuild */
static int waking(void) { return frames < SCREEN_WAKE_FRAME + SCREEN_REBUILD_AFTER + 10; }

/* the same picture as last time isn't sent again (the scale-up and the upload are most of a frame's
 * work), except through the screen wake and its rebuild, and every 2 s in case the display lost it */
static void send_picture(uint32_t *fb, Uint32 now)
{
    static uint32_t shown[SCREEN_W * SCREEN_H];
    static Uint32 shown_at;
    int force = waking() || screen_reset || now - shown_at > 2000;
    int y0 = SCREEN_H, y1 = -1; /* the rows that changed: only they go up to the texture */
    for (int y = 0; y < SCREEN_H; y++)
        if (memcmp(fb + y * SCREEN_W, shown + y * SCREEN_W, SCREEN_W * 4)) {
            if (y0 == SCREEN_H)
                y0 = y;
            y1 = y;
        }
    if (force)
        y0 = 0, y1 = SCREEN_H - 1;
    if (y1 < 0)
        same_frames++;
    else {
        memcpy(shown + y0 * SCREEN_W, fb + y0 * SCREEN_W, (size_t)(y1 - y0 + 1) * SCREEN_W * 4);
        present(fb, &view, view_rot, y0, y1);
        same_frames = 0;
        shown_at = now;
    }
}

/* the renderer is made again once the screen wake has finished, if one runs */
static int wake_rebuilds(void)
{
    const char *wake_cmd = getenv("JD_SCREEN_WAKE");
    return env_int("JD_SCREEN_REBUILD", 1) && wake_cmd && *wake_cmd;
}

/* a frame: the page and the pop-up, and the start-up's screen wake */
static void draw_frame(Uint32 now)
{
    static uint32_t fb[SCREEN_W * SCREEN_H];
    static int splash_was = 1;
    int splash = ui_splash_showing();
    uint64_t f0 = now_us();
    ui_draw(fb);
    if (uap_is_open())
        pop_draw(fb);
    send_picture(fb, now);
    perf_frame(now_us() - f0);
    perf_tick();
    if (++frames == SCREEN_WAKE_FRAME)
        screen_wake();
    /* the wake has finished (it runs twice, a second apart): the
     * renderer is made again in case the display took its picture with
     * it (JD_SCREEN_REBUILD=0: not) */
    if (frames == SCREEN_WAKE_FRAME + SCREEN_REBUILD_AFTER && wake_rebuilds())
        screen_rebuild(1, "after the screen wake");
    if (frames == 1 || frames == SCREEN_WAKE_FRAME || (splash_was && !splash))
        jdlog("screen: %s at frame %d, %.1f s in, window%s%s", frames == 1 ? "first frame" : splash ? "frame"
              : "first page", frames, (now_us() - t_start) / 1e6,
              SDL_GetWindowFlags(win) & SDL_WINDOW_SHOWN ? " shown" : " not shown",
              SDL_GetWindowFlags(win) & SDL_WINDOW_MINIMIZED ? ", minimized" : "");
    splash_was = splash;
}

/* the frame's time counted, and when the next one is due */
static Uint32 next_frame(Uint32 now)
{
    Uint32 spent = SDL_GetTicks() - now;
    timing.ui_frames++;
    timing.ui_ms_sum += spent;
    if (spent > timing.ui_ms_max)
        timing.ui_ms_max = spent;
    /* 30 frames a second while anything moves (the screen has cores of its own here), fewer when the picture
     * stands still or the screen is dimmed; a press draws at once. 30 through the start-up's screen wake. */
    Uint32 frame = waking() ? 33 : (Uint32)power_frame_ms(same_frames);
    if (ui_keeps_time() && frame > 33)
        frame = 33; /* the chain's bar line and a crossfade's steps: the screen may stand still, they don't */
    return now + (spent + 2 < frame ? frame : spent + 2);
}

/* ---- closing ---- */

/* why it closed: MENU, or the system (a signal, or SDL told to quit) */
static void log_quit(void)
{
    jdlog_set_clock(now_us() / 1000);
    char why[64];
    if (relaunch_at)
        snprintf(why, sizeof why, "updated to v%s, restarting", update_status()->latest);
    else if (ui_quit_requested())
        snprintf(why, sizeof why, "MENU");
    else if (got_signal)
        snprintf(why, sizeof why, "the system sent signal %d (%s)", (int)got_signal, strsignal(got_signal));
    else
        snprintf(why, sizeof why, "the system closed the app (SDL quit)");
    jdlog("quit: %s", why);
    perf_log("QUIT", "%s", why);
}

/* the song saved and everything given back */
static void shut_down(void)
{
    route_save(1);
    song_save(SAVE_PATH);
    if (power_dimmed())
        backlight(0);
#ifdef JD_BRICKPRO
    leds_close();
#endif
    if (link_audio)
        bla_stop();
    midi_io_stop(); /* STOP out, the bottom port given back */
    jdlog_close();
    perf_close();
    sync_close();
    if (use_bio)
        ua_stop();
    else if (dev)
        SDL_CloseAudioDevice(dev);
    ahead_stop();
    wr_close(); /* a recording under way ends here, whole */
    SDL_Quit();
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    log_and_song_start();
    sound_settings();
    /* 1 GB: the whole program stays in memory, so the sound never waits for
     * a page (the engine's buffers are a few megabytes) */
    if (env_int("JD_MLOCK", 1) && mlockall(MCL_CURRENT | MCL_FUTURE) != 0)
        fprintf(stderr, "jaffedrone: could not lock memory\n");
    if (!video_start())
        return 1;
    pads_start();
    sound_start();
    ui_init();
    sync_start();
    updates_start();
    jdlog("startup: running after %.2f s", (now_us() - t_start) / 1e6);

    Uint32 last = SDL_GetTicks(), last_save = last, next_draw = last;
    update_next = last + 5000;
    check_sleep();
    while (!ui_quit_requested() && !got_signal && !sdl_quit) {
        check_sleep();
        events_tick();
        midi_tick();
        Uint32 now = SDL_GetTicks();
        ui_tick((int)(now - last));
        last = now;
        if (draw_now) {
            draw_now = 0;
            next_draw = now;
        }
        int pw = power_tick((int)now);
        if (pw)
            backlight(pw > 0);
        if (uap_menu_tick(now) == UAP_MENU_OPEN && !use_bio) {
            uap_open(0);
            ui_notice("THE AUDIO POP-UP NEEDS BRICKIO");
        }
        if ((Sint32)(now - next_draw) < 0) {
            SDL_Delay(2);
            continue;
        }
        sync_poll(now_us());
        if (use_bio)
            bio_tick(now);
#ifdef JD_BRICKPRO
        if (scrub_s >= 0 && ui_scrub_ring(0) < 0) /* START let go with the stick still over: it springs back */
            sticks_apply();
#endif
        if (link_audio)
            link_tick();
        if (use_ahead)
            ahead_times();
        device_tick(now);
        if (update_tick(now))
            break;
#ifdef JD_BRICKPRO
        leds_update();
        stick_cfg_save();
#endif
        draw_frame(now);
        if (now - last_save > 15000) {
            last_save = now;
            if (ui_take_changed())
                song_save(SAVE_PATH);
        }
        next_draw = next_frame(now);
        SDL_Delay(2);
    }

    log_quit();
    shut_down();
    return relaunch_at ? RELAUNCH_STATUS : 0; /* launch.sh starts the new version */
}

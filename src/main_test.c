/* Headless host harness: renders the default drone to a WAV, screenshots
 * every page, checks tuning, gate and wifi sync, and times the DSP.
 *
 * usage: jd_test OUTDIR */
#include <math.h>
#include <stddef.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "aclock.h"
#include "link.h"
#include "ahead.h"
#include "midi.h"
#include "route.h"
#include "inputs.h"
#include "sticks.h"
#include "engine.h"
#include "gfx.h"
#include "log.h"
#include "perflog.h"
#include "power.h"
#include "rec.h"
#include "sync.h"
#include "ui.h"
#include "ui_int.h" /* the cells, for the tests that pick one */
#include "update.h"
#include "wavrec.h"

#define RATE 48000

static const char *test_dir = "."; /* where the results go, for blocks that use out for bytes */
static const char *out_dir = "."; /* where the results go (out is shadowed in places) */

static void put32(FILE *f, uint32_t v) { fwrite(&v, 4, 1, f); }
static void put16(FILE *f, uint16_t v) { fwrite(&v, 2, 1, f); }

static void write_wav(const char *path, const int16_t *pcm, int frames)
{
    FILE *f = fopen(path, "wb");
    fwrite("RIFF", 1, 4, f);
    put32(f, 36 + frames * 4);
    fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1);
    put16(f, 2);
    put32(f, RATE);
    put32(f, RATE * 4);
    put16(f, 4);
    put16(f, 16);
    fwrite("data", 1, 4, f);
    put32(f, frames * 4);
    fwrite(pcm, 4, frames, f);
    fclose(f);
}

static void write_ppm(const char *path, const uint32_t *fb)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        uint8_t rgb[3] = {fb[i] >> 16, fb[i] >> 8, fb[i]};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void shot(const char *out, const char *name, uint32_t *fb)
{
    char path[512];
    ui_draw(fb);
    snprintf(path, sizeof path, "%s/%s.ppm", out, name);
    write_ppm(path, fb);
}

/* a song as the raw JDR20 file it was saved as before JDS2: the Song as it was then (34 globals, no
 * snapshots) */
static size_t jdr20(const Song *g, unsigned char *out)
{
    size_t gp = offsetof(Song, gp), n = gp + 34 * sizeof(int); /* 34 globals, 2 LFOs, 18 effect settings, no snapshots */
    memcpy(out, g, n);
    memcpy(out + n, g->lfo, 2 * NLP * sizeof(int)), n += 2 * NLP * sizeof(int);
    memcpy(out + n, g->fx, 18 * sizeof(int)), n += 18 * sizeof(int);
    size_t prog = offsetof(Song, prog_n), len = offsetof(Song, snap_has) - prog;
    memcpy(out + n, (const unsigned char *)g + prog, len);
    return n + len;
}

/* INPUT's test source: a 330 Hz tone (or nothing), counting the frames asked for */
static int in_tone_on = 1;
static long in_asked;
static int in_tone(float *mono, int frames)
{
    static double ph;
    in_asked += frames;
    if (!in_tone_on)
        return 0;
    for (int i = 0; i < frames; i++, ph += 330.0 / RATE)
        mono[i] = 0.5f * (float)sin(6.283185307 * ph);
    return frames;
}

/* the hand plucks so far, from ui_summary's "hand:" line */
static int plucks_seen;
static void plucks_line(const char *line) { if (!strncmp(line, "hand: ", 6)) plucks_seen = atoi(line + 6); }
static int hand_plucks_now(void) { ui_summary(plucks_line); return plucks_seen; }

static void press(int b)
{
    ui_button(b, 1);
    ui_button(b, 0);
}

/* the update prompt, as if v9.9.9 were out: A "installs" (halfway through) */
static UpdateStatus fake_update;
static void fake_install(void)
{
    fake_update.state = UP_INSTALLING;
    fake_update.progress = 42;
}

/* R1: the next page */
static void next_page(void) { press(BTN_R1); }


/* rendering ahead (ahead.c), as on the Miyoo: an engine slowed to a given
 * share of real time, and the driver's habit of asking for two buffers back
 * to back, then waiting two buffers' time */
static double slow_share;
static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}
static void key_render(int16_t *out, int frames) { engine_render(out, frames); }
static void slow_render(int16_t *out, int frames)
{
    double t0 = mono_s();
    engine_render(out, frames);
    while (mono_s() - t0 < slow_share * frames / RATE)
        ;
}
static void sleep_until(double t)
{
    double d = t - mono_s();
    if (d > 0) {
        struct timespec ts = {(time_t)d, (long)((d - (time_t)d) * 1e9)};
        nanosleep(&ts, NULL);
    }
}
/* seconds of paired requests; returns how many second buffers of a pair
 * came later than one buffer after the pair began (the device ran dry) */
static int paired_requests(int use_ahead, double secs, int16_t *dst)
{
    const int B = 1024;
    const double per = (double)B / RATE;
    static int16_t buf[1024 * 2];
    int late = 0, n = (int)(secs / (2 * per));
    double start = mono_s() + 0.05;
    for (int k = 0; k < n; k++) {
        double t = start + k * 2 * per;
        sleep_until(t);
        for (int j = 0; j < 2; j++) {
            if (use_ahead)
                ahead_read(buf, B);
            else
                slow_render(buf, B);
            if (dst)
                memcpy(dst + (size_t)(2 * k + j) * B * 2, buf, sizeof buf);
        }
        late += mono_s() > t + per;
    }
    return late;
}

static double rms_of(const int16_t *pcm, int from, int n)
{
    double r = 0;
    for (int i = from; i < from + n; i++)
        r += (double)pcm[2 * i] * pcm[2 * i];
    return sqrt(r / n);
}

/* pitch of the left channel by autocorrelation near an expected pitch,
 * with a parabolic peak for sub-sample accuracy */
static double hz_near(const int16_t *pcm, int from, int n, double expect)
{
    int lo = (int)(RATE / expect * 0.85), hi = (int)(RATE / expect * 1.18), best = lo;
    double *c = malloc(sizeof(double) * (hi - lo + 1)), bc = -1e30;
    for (int lag = lo; lag <= hi; lag++) {
        double acc = 0;
        for (int i = from; i < from + n; i++)
            acc += (double)pcm[2 * i] * pcm[2 * (i + lag)];
        c[lag - lo] = acc;
        if (acc > bc)
            bc = acc, best = lag;
    }
    double off = 0;
    if (best > lo && best < hi) {
        double y0 = c[best - lo - 1], y1 = c[best - lo], y2 = c[best - lo + 1];
        off = 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2);
    }
    free(c);
    return RATE / (best + off);
}

/* YIN pitch over 40 .. 1500 Hz (no expected pitch needed) */
static double hz_yin(const int16_t *pcm, int from, int n)
{
    static double d[RATE / 40 + 2];
    int maxlag = RATE / 40, minlag = RATE / 1500, best = -1;
    double run = 0;
    for (int lag = 1; lag <= maxlag; lag++) {
        double acc = 0;
        for (int i = from; i < from + n; i++) {
            double x = pcm[2 * i] - pcm[2 * (i + lag)];
            acc += x * x;
        }
        run += acc;
        d[lag] = run > 0 ? acc * lag / run : 1;
    }
    for (int lag = minlag; lag < maxlag; lag++)
        if (d[lag] < 0.15) {
            while (lag + 1 < maxlag && d[lag + 1] < d[lag])
                lag++;
            best = lag;
            break;
        }
    if (best < 0) {
        double mn = 1e9;
        for (int lag = minlag; lag < maxlag; lag++)
            if (d[lag] < mn)
                mn = d[lag], best = lag;
    }
    double y0 = d[best - 1], y1 = d[best], y2 = d[best + 1], off = 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2);
    if (!(off > -1 && off < 1))
        off = 0;
    return RATE / (best + off);
}

/* one wind (or string) voice alone: string 3 at a JUST MAJOR degree */
static void solo(int engine, int ex, int mat, int note, int breath)
{
    song_default();
    for (int s = 0; s < NS; s++)
        song.sp[s][SP_VOICE] = engine == ENG_WIND ? 1 + ex : 0;
    song.gp[GP_MATERIAL] = mat;
    engine_init(RATE);
    engine_set_playing(1);
    song.gp[GP_CHANGES] = 0;
    song.fx[FX_SCOUNT] = 0;
    song.fx[FX_DMIX] = song.fx[FX_VSEND] = song.fx[FX_BODY] = 0;
    song.gp[GP_DRIFT] = 0;
    song.lfo[0][LP_DEPTH] = 0;
    song.gp[GP_CUTOFF] = 100;
    song.gp[GP_GLIDE] = 0;
    for (int s = 0; s < NS; s++)
        song.on[s] = s == 2, song.sp[s][SP_PON] = song.sp[s][SP_BON] = song.sp[s][SP_FINE] = 0;
    song.sp[2][SP_BOW] = breath;
    song.sp[2][SP_NOTE] = note;
}

/* one sung voice on its own */
extern float engine_vout_pk[NS];
static void sung_solo(int kind, int note, int vowel)
{
    solo(ENG_STRINGS, 0, 0, note, 50);
    for (int s = 0; s < NS; s++)
        song.sp[s][SP_VOICE] = VOICE_SUNG(kind);
    song.sp[2][SP_POS] = vowel;
    engine_init(RATE);
    engine_set_playing(1);
}
/* how much of harmonics a to b of f is in half a second of sound */
static double band_mag(const int16_t *x, double f, int a, int b)
{
    double sum = 0;
    for (int h = a; h <= b; h++) {
        double c = 0, s = 0, w = 6.283185307 * f * h / RATE;
        for (int i = 0; i < RATE / 2; i++) {
            double win = 0.5 - 0.5 * cos(6.283185307 * i / (RATE / 2));
            c += win * x[2 * i] * cos(w * i), s += win * x[2 * i] * sin(w * i);
        }
        sum += c * c + s * s;
    }
    return sqrt(sum) / (RATE / 8);
}

/* Wi-Fi sync over a simulated network: a leader 1.7 steps ahead whose
 * packets arrive 3 ms late at best and up to 40 ms later at random (one in
 * twenty held 100 ms, as for a power-saving unit), read only every 33 ms,
 * with the audio made in 1024-frame buffers. echo: the leader echoes our
 * packets (a current unit), or not (an older one). Returns how far the
 * follower is heard from the leader over the last 4 of 20 s, in ms. */
static unsigned sim_rand = 12345;
static double sim_jitter(void)
{
    sim_rand = sim_rand * 1103515245u + 12345u;
    double u = (sim_rand >> 8) / 16777216.0;
    return 3000.0 + (u < 0.05 ? 100000.0 : u * 40000.0);
}

typedef struct {
    uint8_t b[SYNC_PKT_LEN];
    uint64_t at;
    int live;
} SimPkt;

static void sim_sync(int echo, double *mean_ms, double *worst_ms, float *delay)
{
    const double bpm = 120.0, spu = bpm / 15e6; /* 16ths per us */
    const uint64_t off = 987654321ULL;           /* the leader's clock runs elsewhere */
    const int buf = 1024;
    song_default();
    engine_init(RATE);
    engine_set_bpm(97.f);
    song.gp[GP_SYNC] = SYNC_FOLLOW;
    sync_core_init(wifi_clock(), 100);
    aclock_init(RATE, 0);
    static int16_t pcm[2 * 1024];
    SimPkt q[64];
    memset(q, 0, sizeof q);
    uint64_t heard_mine = 0, heard_mine_at = 0;
    double sum = 0, worst = 0;
    int n = 0;
    uint64_t next_cb = 0, next_poll = 0, next_lead = 7000, next_mine = 57000;
    for (uint64_t t = 0; t < 20000000ULL; t += 250) {
        double lead_pos = 1.7 + spu * (double)t, wire_pos = lead_pos + SYNC_WIRE_LEAD_US * spu;
        if (t >= next_cb) { /* the audio device asks for a buffer */
            aclock_request(t, buf);
            engine_render(pcm, buf);
            aclock_made(buf, engine_position(), engine_steps_per_frame());
            next_cb += (uint64_t)(buf * 1e6 / RATE);
        }
        if (t >= next_lead) { /* the leader sends */
            next_lead += 100000;
            for (int i = 0; i < 64; i++)
                if (!q[i].live) {
                    uint8_t *b = q[i].b;
                    uint64_t ts = t + off;
                    float fb = (float)bpm;
                    uint32_t id = 7;
                    memset(b, 0, sizeof q[i].b);
                    memcpy(b, "HI5S", 4);
                    b[4] = 1, b[5] = 1, b[6] = SYNC_LEAD;
                    memcpy(b + 8, &id, 4);
                    memcpy(b + 12, &fb, 4);
                    memcpy(b + 16, &wire_pos, 8);
                    memcpy(b + 24, &ts, 8);
                    if (echo && heard_mine_at && t - heard_mine_at < 1000000) {
                        uint32_t me = 100, hold = (uint32_t)(t - heard_mine_at);
                        b[7] = 1;
                        memcpy(b + 32, &me, 4);
                        memcpy(b + 36, &heard_mine, 8);
                        memcpy(b + 44, &hold, 4);
                    }
                    q[i].at = t + (uint64_t)sim_jitter();
                    q[i].live = 1;
                    break;
                }
        }
        if (t >= next_mine) { /* we send; the leader hears it a trip later */
            next_mine += 100000;
            uint8_t b[SYNC_PKT_LEN];
            sync_make_packet(b, t);
            memcpy(&heard_mine, b + 24, 8);
            heard_mine_at = t + (uint64_t)sim_jitter();
        }
        if (t >= next_poll) { /* the screen's frame reads what has come in */
            next_poll += 33000;
            for (int i = 0; i < 64; i++)
                if (q[i].live && q[i].at <= t) {
                    sync_handle_packet(q[i].b, SYNC_PKT_LEN, q[i].at);
                    q[i].live = 0;
                }
        }
        if (t >= 16000000ULL && t % 10000 == 0) {
            double mine;
            if (aclock_position(t, &mine)) {
                double e = fmod(lead_pos - mine, 16.0);
                if (e > 8)
                    e -= 16;
                if (e <= -8)
                    e += 16;
                e = fabs(e / spu / 1000.0);
                sum += e;
                worst = e > worst ? e : worst;
                n++;
            }
        }
    }
    *mean_ms = n ? sum / n : 1e9;
    *worst_ms = worst;
    *delay = sync_status()->delay_ms;
    engine_set_rate(1.0);
    sync_core_init(wifi_clock(), 1);
}

/* the inputs' chains: secs of a test sound (plucked notes, the first half only) through in_cfg, in blocks of an odd size */
static float in_drone_e;
static void in_drone(const float *mono, int frames)
{
    for (int i = 0; i < frames; i++)
        in_drone_e += mono[i] * mono[i];
}
static void in_run(const float *in, float *o, int ich, int och, int frames, int blk)
{
    memset(o, 0, sizeof(float) * (size_t)och * (size_t)frames);
    inputs_publish(&in_cfg);
    for (int i = 0; i < frames; i += blk) {
        int n = frames - i < blk ? frames - i : blk;
        inputs_process(in + (size_t)i * ich, ich, o + (size_t)i * och, och, n, 0, 0, in_drone);
    }
}
static double in_rms(const float *x, int ch, int nch, int a, int b, float *peak)
{
    double e = 0;
    float p = 0;
    for (int i = a; i < b; i++) {
        float v = x[(size_t)i * nch + ch];
        if (!isfinite(v))
            v = 1e6f; /* fails whatever is wanted */
        e += v * v, p = fmaxf(p, fabsf(v));
    }
    if (peak)
        *peak = p;
    return sqrt(e / (b - a));
}
static void route_press(int b, int n)
{
    while (n-- > 0)
        press(b);
}
static void test_inputs(const char *out, uint32_t *fb)
{
    enum { ICH = 8, OCH = 8, N = RATE * 12 };
    float *in = calloc((size_t)N * ICH, sizeof(float)), *o = malloc(sizeof(float) * (size_t)N * OCH);
    song_default();
    engine_init(RATE);
    for (int i = 0; i < N / 2; i++) /* a note of the drone's a quarter second, a little different on each channel */
        for (int c = 0; c < ICH; c++) {
            static const int nt[4] = {45, 52, 57, 64};
            float t = (i % (RATE / 4)) / (float)RATE, w = 6.2831853f * 440.f * exp2f((nt[i / (RATE / 4) % 4] + c - 69) / 12.f) * t;
            in[(size_t)i * ICH + c] = 0.3f * expf(-6.f * t) * (sinf(w) + 0.5f * sinf(2.f * w) + 0.3f * sinf(3.f * w));
        }
    /* plain stereo: the input's own samples; its pair and no other; all OFF: nothing touched */
    inputs_default(&in_cfg);
    inputs_init(RATE);
    in_run(in, o, ICH, OCH, RATE, 100);
    int off = in_rms(o, 0, OCH, 0, RATE, NULL) == 0;
    in_cfg.c[0].in = UAR_IN_PAIR + 1, in_cfg.c[0].out = UAR_OUT_PAIR + 2;
    in_run(in, o, ICH, OCH, RATE * 2, 100);
    int through = 1, alone = 1;
    for (int i = RATE; i < RATE * 2; i++)
        for (int c = 0; c < OCH; c++) {
            float v = o[(size_t)i * OCH + c];
            if (c == 4 || c == 5)
                through &= v == in[(size_t)i * ICH + c - 2];
            else
                alone &= v == 0.f;
        }
    /* the recorder's tap has what they add, whatever pair it goes to */
    static float tapd[2 * 100];
    inputs_tap(tapd);
    int tapped = 1, some = 0;
    for (int i = RATE; i < RATE + 1000; i += 100) {
        static float o1[100 * OCH];
        memset(o1, 0, sizeof o1), memset(tapd, 0, sizeof tapd);
        inputs_process(in + (size_t)i * ICH, ICH, o1, OCH, 100, 0, 0, in_drone);
        for (int k = 0; k < 100; k++)
            tapped &= tapd[2 * k] == o1[k * OCH + 4] && tapd[2 * k + 1] == o1[k * OCH + 5], some |= tapd[2 * k] != 0.f;
    }
    inputs_tap(NULL);
    printf("inputs, the recorder's tap: the same sound: %d\n", tapped && some);
    /* every effect alone, all up, wet only: it sounds, never runs away, rings out, is silent in the end */
    int fine = 1;
    for (int f = IF_BODY; f < NIF; f++) {
        float p1;
        inputs_default(&in_cfg);
        in_cfg.c[0].in = UAR_IN_MAIN, in_cfg.c[0].wet = 1, in_cfg.c[0].fx[2] = (unsigned char)f, in_cfg.c[0].amt[2] = 100;
        inputs_init(RATE);
        in_run(in, o, ICH, OCH, N, 128);
        double on = in_rms(o, 0, OCH, RATE, N / 2, &p1), end = in_rms(o, 0, OCH, N - RATE, N, NULL);
        int ok = on > 0.01 && on < 0.5 && p1 <= 1.f && end < on * 0.5;
        if (!ok)
            printf("input effect %s: rms %.4f peak %.2f, at the end %.5f\n", inputs_fx_name(f), on, p1, end);
        fine &= ok;
    }
    /* WET ONLY: an echo without the sound itself, and with no effect silence; ON: both */
    inputs_default(&in_cfg);
    in_cfg.c[0].in = UAR_IN_MAIN, in_cfg.c[0].wet = 1, in_cfg.c[0].fx[0] = IF_DELAY, in_cfg.c[0].amt[0] = 100;
    inputs_init(RATE);
    in_run(in, o, ICH, OCH, RATE / 4, 64); /* before the first echo */
    int wet = in_rms(o, 0, OCH, 0, RATE / 4, NULL) == 0;
    in_cfg.c[0].fx[0] = IF_NONE;
    inputs_init(RATE);
    in_run(in, o, ICH, OCH, RATE, 64);
    wet &= in_rms(o, 0, OCH, 0, RATE, NULL) == 0;
    /* MULTI: five inputs, one channel each, to a channel each; three effects each; the block's size changes nothing */
    inputs_default(&in_cfg);
    in_cfg.multi = 1;
    for (int i = 0; i < NIN; i++) {
        InChain *h = &in_cfg.c[i];
        h->in = (unsigned char)(UAR_IN_CH + i), h->out = (unsigned char)(UAR_OUT_CH + i);
        h->fx[0] = IF_SYMP, h->fx[1] = IF_GONG, h->fx[2] = IF_REVERB, h->fx[3] = IF_BODY;
    }
    inputs_init(RATE);
    clock_t t0 = clock();
    in_run(in, o, ICH, OCH, RATE * 4, 128);
    double cost = (double)(clock() - t0) / CLOCKS_PER_SEC / 4;
    int five = 1;
    for (int c = 0; c < OCH; c++)
        five &= (in_rms(o, c, OCH, RATE, RATE * 4, NULL) > 0.02) == (c < NIN);
    in_cfg.c[2].in = UAR_IN_CH + 7; /* a change while it plays: no jump past what the sound itself has */
    in_run(in + (size_t)RATE * ICH, o, ICH, OCH, RATE / 2, 128);
    five &= in_rms(o, 2, OCH, RATE / 4, RATE / 2, NULL) > 0.02;
    /* into the drone's effects: handed over, on no output */
    inputs_default(&in_cfg);
    in_cfg.c[0].in = UAR_IN_MAIN, in_cfg.c[0].out = ROUTE_OUT_DRONE;
    inputs_init(RATE);
    in_drone_e = 0;
    in_run(in, o, ICH, OCH, RATE, 128);
    int todrone = in_drone_e > 1.f;
    for (int c = 0; c < OCH; c++)
        todrone &= in_rms(o, c, OCH, 0, RATE, NULL) == 0;
    /* MONO+CLK: the clock's side of the main pair is left alone, whichever it is */
    int clock_ok = 1;
    song.gp[GP_OUTPUT] = OUT_MONO_CLOCK;
    in_cfg.c[0].out = UAR_OUT_MAIN;
    for (int side = 0; side < 2; side++) {
        song.gp[GP_CLKSIDE] = side;
        inputs_init(RATE);
        in_run(in, o, ICH, OCH, RATE, 128);
        clock_ok &= in_rms(o, side ? 0 : 1, OCH, 0, RATE, NULL) == 0 && in_rms(o, side ? 1 : 0, OCH, 0, RATE, NULL) > 0.01;
    }
    song.gp[GP_OUTPUT] = OUT_STEREO;
    /* two channels, one, none: nothing written past them; a missing output goes to the main mix */
    in_cfg.c[0].out = UAR_OUT_CH + 6, in_cfg.c[0].in = UAR_IN_CH + 5;
    int small = 1;
    for (int och = 1; och <= 2; och++) {
        inputs_init(RATE);
        o[och * 512] = 77.f;
        inputs_publish(&in_cfg);
        memset(o, 0, sizeof(float) * (size_t)och * 512);
        inputs_process(in, 1, o, och, 512, 3, 3, NULL);
        inputs_process(NULL, 0, o, och, 512, 0, 0, NULL);
        small &= o[och * 512] == 77.f;
    }
    /* kept in the file; nonsense in it put right */
    InputsCfg was;
    inputs_default(&in_cfg);
    in_cfg.multi = 1, in_cfg.drone_out = UAR_OUT_PAIR + 1, in_cfg.order[0] = 3, in_cfg.order[3] = 0;
    in_cfg.c[4] = (InChain){UAR_IN_CH + 6, ROUTE_OUT_DRONE, 33, 1, {IF_GLASS, 0, IF_DELAY, 0, 0}, {1, 2, 3, 4, 5}};
    was = in_cfg;
    char cfg[1100];
    snprintf(cfg, sizeof cfg, "%s/inputs_test.cfg", out);
    int kept = inputs_save(&in_cfg, cfg);
    inputs_default(&in_cfg);
    kept &= inputs_load(&in_cfg, cfg) && !memcmp(&was, &in_cfg, sizeof was);
    FILE *bad = fopen(cfg, "w");
    fprintf(bad, "jdinputs 1\ndrone=99 1 1 1 1 1\ninput=1 200 900 7 5:50 4:50 99:50 2:50 2:50\n");
    fclose(bad);
    kept &= inputs_load(&in_cfg, cfg) && in_cfg.drone_out == UAR_OUT_MAIN && in_cfg.order[4] == 4 &&
            in_cfg.c[0].in == UAR_IN_OFF && in_cfg.c[0].out == UAR_OUT_MAIN && in_cfg.c[0].level == 100;
    int one_each = 1;
    for (int k = 0; k < NSLOT; k++)
        one_each &= inputs_fx_free(&in_cfg.c[0], k, in_cfg.c[0].fx[k]);
    remove(cfg);
    printf("inputs: OFF adds nothing %d, plain stereo the same samples %d on its own pair only %d, every effect sounds and dies "
           "away %d, WET ONLY %d, five at once %d, into the drone's effects %d, few channels %d, kept in the file %d, beside the clock %d (want 1s)\n",
           off, through, alone, fine, wet, five, todrone, small, kept && one_each, clock_ok);
    printf("inputs: five with three effects each take %.1f%% of this machine's core\n", cost * 100);

    /* the drone's effects in another order: heard, back to the usual the same as ever */
    static int16_t a[3][RATE * 2 * 2], pcm[2 * 480];
    static const unsigned char usual[NDFX] = {0, 1, 2, 3, 4}, turned[NDFX] = {4, 3, 2, 1, 0};
    int loud = 0;
    for (int k = 0; k < 3; k++) {
        song_default();
        song.fx[FX_DMIX] = 60, song.fx[FX_VSEND] = 60, song.fx[FX_BODY] = 60, song.fx[FX_SCOUNT] = 8;
        engine_set_fx_order(k == 1 ? turned : usual);
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < RATE; i += 480) /* the change's dip, and time to settle */
            engine_render(pcm, 480);
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < RATE * 2; i += 480)
            engine_render(a[k] + 2 * i, 480);
        for (int i = 0; i < RATE * 4; i++)
            loud |= abs(a[k][i]) > 32700;
    }
    printf("drone's effects: turned round it changes %d, turned back the same %d, never clipping %d (want 1s)\n",
           memcmp(a[0], a[1], sizeof a[0]) != 0, memcmp(a[0], a[2], sizeof a[0]) == 0, !loud);
    engine_set_fx_order(usual);

    /* the page: the presets, a chain made by hand, MULTI, back */
    song_default();
    while (ui_page() != PAGE_PLAY)
        press(BTN_R1);
    inputs_default(&in_cfg);
    route_default(&route_r);
    ui_route_now(&(UiRouteNow){.in_ch = 8, .out_ch = 8, .opened = 1, .load = 0.12f});
    ui_route_open(1);
    for (int i = 0; i < 5; i++)
        ui_tick(1000); /* any message has gone */
    int pg = !strcmp(ui_route_preset_name(), "MIX ONLY");
    press(BTN_RIGHT); /* PRESET */
    route_press(BTN_X, 6);
    pg &= !strcmp(ui_route_preset_name(), "RESONATOR") && in_cfg.c[0].fx[0] == IF_BODY && in_cfg.c[0].in == UAR_IN_MAIN;
    press(BTN_R1);
    route_press(BTN_DOWN, 3); /* IN, LEVEL, EFFECT 1 */
    in_run(in, o, ICH, OCH, RATE, 128);
    shot(out, "routing", fb);
    ui_button(BTN_R2, 1);
    press(BTN_X);
    shot(out, "routing_amount", fb);
    ui_button(BTN_R2, 0);
    pg &= in_cfg.c[0].amt[0] == 45 && in_cfg.c[0].fx[0] == IF_BODY && !strcmp(ui_route_preset_name(), "CUSTOM");
    press(BTN_X); /* the next effect no other slot has */
    pg &= in_cfg.c[0].fx[0] == IF_DELAY;
    ui_button(BTN_START, 1), press(BTN_X), ui_button(BTN_START, 0);
    pg &= ui_help_open();
    shot(out, "routing_help", fb);
    press(BTN_A);
    pg &= !ui_help_open() && ui_route_is_open() && in_cfg.c[0].fx[0] == IF_DELAY;
    ui_route_preset_step(1), ui_route_preset_step(-1);
    pg &= !strcmp(ui_route_preset_name(), "CUSTOM") && in_cfg.c[0].fx[0] == IF_DELAY; /* made by hand: not lost */
    press(BTN_L1);
    shot(out, "routing_drone", fb);
    press(BTN_UP);
    press(BTN_X); /* EFFECT 2: BODY to BINAURAL, which takes the third place */
    pg &= in_cfg.order[1] == DFX_BINAURAL && in_cfg.order[2] == DFX_BODY;
    in_cfg = was;
    in_cfg.order[0] = 0, in_cfg.order[3] = 3;
    for (int i = 0; i < 4; i++) {
        in_cfg.c[i].in = (unsigned char)(i == 1 ? UAR_IN_PAIR + 1 : UAR_IN_CH + (i ? i + 2 : 0));
        in_cfg.c[i].fx[0] = (unsigned char)(IF_SYMP + i), in_cfg.c[i].fx[1] = IF_BINAURAL, in_cfg.c[i].fx[2] = IF_REVERB;
    }
    route_press(BTN_R1, 2);
    in_run(in, o, ICH, OCH, RATE, 128);
    shot(out, "routing_multi", fb);
    route_press(BTN_R1, 9);
    shot(out, "routing_strings", fb);
    press(BTN_X);
    pg &= route_r.l[1].out == UAR_OUT_PAIR || route_r.l[0].out == UAR_OUT_PAIR || route_r.l[2].out == UAR_OUT_PAIR ||
          route_r.l[3].out == UAR_OUT_PAIR || route_r.l[4].out == UAR_OUT_PAIR;
    route_press(BTN_UP, 9);
    press(BTN_LEFT), press(BTN_B);
    pg &= !in_cfg.multi;
    press(BTN_MENU);
    pg &= !ui_route_is_open() && !ui_quit_requested() && ui_page() == PAGE_PLAY;
    printf("routing page of its own: presets, effects and amounts, help, a routing by hand kept, the drone's order, MULTI, back: %d\n", pg);
    inputs_default(&in_cfg);
    route_default(&route_r);
    song_default();
    engine_init(RATE);
    free(in), free(o);
}

/* RHYTHM: the patterns drawn in the headings are the ones the rings play (every length, pulses and turn, PHASE's
 * turn too), a ring that is off is grey, the rows fit the page, and the names say which ring where no heading does */
static uint32_t px_at(const uint32_t *fb, int x, int y) { return fb[y * SCREEN_W + x] & 0xffffff; }
static void test_rhythm(uint32_t *fb)
{
    song_default();
    engine_init(RATE);
    engine_set_playing(0);
    while (ui_page() != PAGE_RHYTHM)
        press(BTN_R1);
    const int cw = SCREEN_W / NS;
    int shown = 1, grey = 1, seen = 0;
    for (int n = 1; n <= 16; n++)
        for (int p = 1; p <= n; p++) {
            for (int s = 0; s < NS; s++)
                for (int r = 0; r < NRING; r++) {
                    int *P = song.sp[s];
                    P[RING_P(r, 0)] = (s + r) % 4 != 3, P[RING_P(r, 1)] = n, P[RING_P(r, 2)] = p, P[RING_P(r, 3)] = (s * 3 + r) % n;
                    live.phase_rot[s][r] = (s + p) % n;
                }
            ui_draw(fb);
            for (int s = 0; s < NS; s++)
                for (int r = 0; r < NRING; r++) {
                    int y = rhy_y(rhy_heads[r]) - rhy_head_h[r] + 22, w = cw - 14; /* (over a rest's line) */
                    for (int i = 0; i < n; i++) {
                        uint32_t c = px_at(fb, s * cw + 8 + (2 * i + 1) * w / (2 * n) - 1, y);
                        int hit = euclid_hit(n, p, song.sp[s][RING_P(r, 3)] + live.phase_rot[s][r], i);
                        shown &= (c != C_BG) == hit;
                        grey &= !hit || (c == C_OFF) == ((s + r) % 4 == 3);
                        seen += hit;
                    }
                }
        }
    memset((void *)live.phase_rot, 0, sizeof live.phase_rot);
    layout(PAGE_RHYTHM);
    int fit = ncell == NRHY * NS;
    for (int i = 0; i < ncell; i++) {
        fit &= cells[i].y + cells[i].h <= FOOTER_Y && cells[i].y >= RHY_Y;
        for (int h = 0; h < 3; h++) { /* none over a heading */
            int y1 = rhy_y(rhy_heads[h]), y0 = y1 - rhy_head_h[h];
            fit &= cells[i].y >= y1 || cells[i].y + cells[i].h <= y0;
        }
    }
    int names = !strcmp(ring_short("P STEPS"), "STEPS") && !strcmp(ring_short("PAN"), "PAN");
    press(BTN_R1); /* SOUND: no heading */
    names &= !strcmp(ring_short("B LEN"), "B LEN") && !strcmp(ring_words("B LEN"), "BOW LEN") &&
             !strcmp(ring_words("P STEPS"), "PLUCK STEPS") && !strcmp(ring_words("BRIGHT"), "BRIGHT");
    printf("rhythm page: the patterns as they play %d (%d pulses), off is grey %d, the rows fit %d, names %d: %d\n", shown,
           seen, grey, fit, names, shown && seen > 5000 && grey && fit && names);
    song_default();
    engine_init(RATE);
}

/* the song's own tuning: Scala files read (and refused), a built in scale copied that sounds the same, songs saved
 * and read back, damaged ones refused, every kind of move in any tuning, and the TUNING page */
static int scl(const char *t, Tuning *o) { return engine_tuning_scl(t, strlen(t), o) == NULL; }
static uint32_t render_sum(int own)
{
    static int16_t pcm[RATE / 10 * 2];
    uint32_t h = 2166136261u;
    engine_init(RATE);
    engine_set_playing(1);
    if (own) {
        Tuning t;
        engine_tuning_get(&t);
        engine_tuning_set(&t, 0);
    }
    for (int i = 0; i < 40; i++) {
        engine_render(pcm, RATE / 10);
        if (i == 10 || i == 25)
            engine_next_chord();
        for (int k = 0; k < RATE / 10 * 2; k++)
            h = (h ^ (uint16_t)pcm[k]) * 16777619u;
    }
    return h;
}
static void put_file(const char *dir, const char *name, const char *text)
{
    char p[600];
    snprintf(p, sizeof p, "%s/scales", dir);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/scales/%s", dir, name);
    FILE *f = fopen(p, "wb");
    if (f)
        fputs(text, f), fclose(f);
}
static void combo(int hold, int b) { ui_button(hold, 1), press(b), ui_button(hold, 0); }
static void test_tuning(const char *out, uint32_t *fb)
{
    /* the files */
    Tuning t, u;
    int ok = scl("! a.scl\n!\nFive notes\n 5\n!\n 9/8\n 5/4 third\n 701.955 cents\n 5/3\n 2/1\n", &t);
    ok &= t.n == 5 && t.period == 120000 && t.c[1] == 20391 && t.c[2] == 38631 && t.c[3] == 70196 && t.c[4] == 88436;
    ok &= scl("\r\n3\r\n400.\r\n800.0\r\n2", &t) && t.n == 3 && t.c[2] == 80000 && t.period == 120000; /* no description, CRLF, no last line end */
    ok &= scl("bp\n3\n3/2\n1.0\n3/1\n", &t) && t.n == 3 && t.period == 190196 && t.c[1] == 100 && t.c[2] == 70196; /* put in order */
    ok &= scl("two alike\n4\n0.0\n500.\n500.01\n1200.\n", &t) && t.n == 2 && t.c[1] == 50000;
    static const char *const bad[] = {"", "x", "x\n", "x\nfive\n9/8\n2/1\n", "x\n0\n", "x\n-3\n", "x\n13\n1.\n2.\n", "x\n3\n9/8\n5/4\n",
                                      "x\n2\n-9/8\n2/1\n", "x\n2\nabc\n2/1\n", "x\n2\n9/0\n2/1\n", "x\n1\n2/1\n", "x\n2\n9/8\n100.0\n",
                                      "x\n2\n9/8\n5000.0\n", "x\n2\n.\n2/1\n", "x\n2\n1e9\n2/1\n"};
    int no = 0, nbad = (int)(sizeof bad / sizeof bad[0]);
    for (int i = 0; i < nbad; i++)
        no += !scl(bad[i], &t);
    printf("tuning files: ratios, cents, order, line ends %d; %d of %d that aren't one refused: %d\n", ok, no, nbad,
           ok && no == nbad);

    /* a scale copied sounds as it did, to the last bit (CHANGES in a scale of each kind) */
    static const int kinds[4] = {0, 1, 6, 12};
    int same = 1;
    for (int k = 0; k < 4; k++) {
        uint32_t h[2];
        for (int own = 0; own < 2; own++) {
            song_default();
            engine_set_scale(kinds[k]);
            h[own] = render_sum(own);
            same &= song.gp[GP_SCALE] == (own ? SCALE_OWN : kinds[k]);
        }
        same &= h[0] == h[1];
    }

    /* the song file: there and back; a damaged tuning is none, and the song still loads */
    static unsigned char buf[sizeof(Song) * 2];
    Song g;
    size_t plain, n;
    song_default();
    plain = song_to_mem(&song, buf, sizeof buf);
    scl("s\n6\n150.5\n9/8\n5/4\n3/2\n7/4\n1210.\n", &t);
    t.style = ST_RAGA;
    strcpy(t.name, "STRETCHED");
    engine_tuning_set(&t, 1);
    n = song_to_mem(&song, buf, sizeof buf);
    int saved = n > plain && song_from_mem(buf, n, &g) && !memcmp(&g, &song, sizeof g);
    static const int hurt[5] = {0, 1, 2, 4, 6}; /* n, the octave, the style, two notes */
    for (int k = 0; k < 5; k++)
        for (int v = 0; v < 2; v++) {
            static unsigned char b2[sizeof buf];
            memcpy(b2, buf, n);
            size_t at = plain + 8 + 4 * (size_t)hurt[k]; /* TUNE comes last, but its name */
            memset(b2 + at, v ? 0xff : 0x7f, 4);
            saved &= song_from_mem(b2, n, &g) && !g.own.n && g.gp[GP_SCALE] == 0 && g.gp[GP_BPM] == song.gp[GP_BPM];
        }

    /* any tuning, any kind of move: the notes stay in range, the sound sound */
    int sound = 1, runs = 0;
    static int16_t pcm[RATE / 20 * 2];
    uint32_t r = 7;
    for (int notes = 2; notes <= TUNING_MAX; notes++)
        for (int st = 0; st < NSTYLE; st++) {
            song_default();
            engine_init(RATE);
            engine_set_playing(1);
            memset(&u, 0, sizeof u);
            u.n = notes, u.style = st;
            u.period = st == 0 ? TUNING_PMIN : st == 1 ? 190196 : TUNING_PMAX;
            for (int i = 1; i < notes; i++)
                r = r * 1664525u + 1013904223u, u.c[i] = u.c[i - 1] + TUNING_GAP + (int)(r >> 8) % (u.period / notes - TUNING_GAP - 1);
            sound &= engine_tuning_set(&u, 1);
            song.gp[GP_EVOLVE] = 100, song.fx[FX_SCOUNT] = 8;
            for (int k = 0; k < 60; k++) {
                song.gp[GP_RELATE] = k % 4, song.fx[FX_STUNE] = k % NSTUNE, song.gp[GP_HOME] = k * 37 % 101;
                engine_next_chord();
                if (k % 20 == 0)
                    engine_render(pcm, RATE / 20);
                for (int s = 0; s < NS; s++)
                    sound &= abs(song.sp[s][SP_NOTE]) <= 24 && isfinite(engine_string_pitch(s));
                float want = 40.f + k, got = engine_scale_snap(want);
                sound &= fabsf(got - want) <= u.period / 100.f / 200.f + 0.001f; /* never further than half an octave */
            }
            runs++;
        }
    printf("own tuning: a scale copied sounds the same %d, saved and read back and damage refused %d, %d tunings through "
           "every kind of move %d: %d\n", same, saved, runs, sound, same && saved && sound);

    /* the page */
    put_file(out, "a_five.scl", "five\n5\n9/8\n5/4\n3/2\n5/3\n2/1\n");
    put_file(out, "b_broken.scl", "no\n99\n");
    put_file(out, "C_Pelog.SCL", "stretched\n7\n120.\n270.\n540.\n670.\n785.\n950.\n1206.\n");
    put_file(out, "notes.txt", "not one of them");
    song_default();
    engine_init(RATE);
    ui_set_dir(out);
    while (ui_page() != PAGE_COMPOSE)
        press(BTN_R1);
    engine_set_scale(1); /* JUST MAJOR */
    layout(PAGE_COMPOSE);
    for (int i = 0; i < ncell; i++)
        if (cells[i].kind == CK_G && cells[i].b == GP_SCALE)
            sel_cell[PAGE_COMPOSE] = i;
    Song was = song;
    press(BTN_A);
    int pg = ui_tune_is_open() && !memcmp(&was, &song, sizeof was); /* looking changes nothing */
    press(BTN_X); /* note 2, a cent up: the song's own now, the rest as it was */
    pg &= song.gp[GP_SCALE] == SCALE_OWN && song.own.c[1] == 20491 && song.own.n == 7 && song.own.c[2] == 38631 &&
          !strcmp(engine_scale_name(SCALE_OWN), "JUST MAJOR*") && !memcmp(was.sp, song.sp, sizeof was.sp);
    combo(BTN_L2, BTN_B);
    pg &= song.own.c[1] == 20481;
    press(BTN_Y); /* the nearest pure: 9/8 */
    pg &= song.own.c[1] == 20391;
    for (int i = 0; i < 5; i++)
        ui_tick(1000);
    shot(out, "tuning", fb);
    float before[NS], after[NS];
    for (int s = 0; s < NS; s++)
        before[s] = engine_string_pitch(s);
    combo(BTN_R2, BTN_A); /* a note between it and the next */
    pg &= song.own.n == 8 && song.own.c[2] == (20391 + 38631) / 2;
    for (int s = 0; s < NS; s++)
        after[s] = engine_string_pitch(s), pg &= fabsf(after[s] - before[s]) < 0.001f;
    combo(BTN_R2, BTN_Y); /* and away */
    pg &= song.own.n == 7 && song.own.c[2] == 38631;
    for (int s = 0; s < NS; s++)
        pg &= fabsf(engine_string_pitch(s) - before[s]) < 0.001f;
    int undone = 1;
    combo(BTN_START, BTN_LEFT);
    undone &= song.own.n == 8 && engine_scale_n() == 8;
    combo(BTN_START, BTN_RIGHT);
    undone &= song.own.n == 7 && engine_scale_n() == 7;
    for (int i = 0; i < 5; i++) /* the five changes */
        combo(BTN_START, BTN_LEFT);
    undone &= song.gp[GP_SCALE] == 1 && !memcmp(was.sp, song.sp, sizeof was.sp) && ui_tune_is_open();
    /* A: the note on the string */
    press(BTN_R1), press(BTN_A);
    int hear = 0;
    for (int s = 0; s < NS; s++)
        hear += was.sp[s][SP_NOTE] != song.sp[s][SP_NOTE] && ((song.sp[s][SP_NOTE] % 7) + 7) % 7 >= 1;
    pg &= hear == 1;
    combo(BTN_START, BTN_LEFT);
    /* the files: FILE is two rows over the octave */
    while (engine_scale_n() != 5 && hear++ < 20)
        press(BTN_UP), press(BTN_X);
    int fl = song.own.n == 5 && !strcmp(song.own.name, "A_FIVE") && song.own.c[3] == 70196;
    Tuning five = song.own;
    press(BTN_X); /* the broken one: said, and nothing changed */
    fl &= !memcmp(&five, &song.own, sizeof five);
    press(BTN_X);
    fl &= song.own.n == 7 && song.own.period == 120600 && !strcmp(song.own.name, "C_PELOG");
    for (int i = 0; i < 5; i++)
        ui_tick(1000);
    shot(out, "tuning_file", fb);
    press(BTN_X); /* round again */
    fl &= !memcmp(&five, &song.own, sizeof five);
    combo(BTN_START, BTN_X);
    fl &= ui_help_open();
    shot(out, "tuning_help", fb);
    press(BTN_A);
    /* key lock holds it */
    song.gp[GP_KEYLOCK] = 1;
    was = song;
    press(BTN_X), press(BTN_DOWN), press(BTN_DOWN), press(BTN_DOWN), press(BTN_X), press(BTN_Y), press(BTN_A);
    int locked = !memcmp(&was, &song, sizeof was);
    song.gp[GP_KEYLOCK] = 0;
    press(BTN_MENU);
    int back = !ui_tune_is_open() && !ui_quit_requested() && ui_page() == PAGE_COMPOSE;
    shot(out, "compose_own", fb);
    printf("tuning page: notes moved, pure, added and taken away %d, undone %d, the files %d, KEY LOCK %d, back %d: %d\n", pg,
           undone, fl, locked, back, pg && undone && fl && locked && back);
    song_default();
    engine_init(RATE);
}

/* START + L1: the tempo tapped, on every page, one step to undo, and left alone while a clock sets it */
static int followed(void) { return 1; }
static void test_tap(void)
{
    song_default();
    engine_set_bpm((float)song.gp[GP_BPM]);
    ui_tick(3000);
    while (ui_page() != PAGE_MIX)
        next_page();
    int was = song.gp[GP_BPM], playing = live.playing;
    ui_button(BTN_START, 1);
    for (int i = 0; i < 9; i++)
        press(BTN_L1), ui_tick(i < 3 ? 700 : 500); /* the last six count */
    ui_button(BTN_START, 0);
    int bpm = song.gp[GP_BPM], set = fabsf(engine_bpm() - 120.f) < 0.01f, here = ui_page() == PAGE_MIX && live.playing == playing;
    ui_tick(3000);
    combo(BTN_START, BTN_LEFT);
    int undone = song.gp[GP_BPM] == was;
    ui_tick(3000);
    ui_route_open(1);
    combo(BTN_START, BTN_L1), ui_tick(400), combo(BTN_START, BTN_L1); /* on ROUTING too */
    int route = song.gp[GP_BPM] == 150 && ui_route_is_open();
    ui_route_open(0);
    ui_tick(3000);
    combo(BTN_START, BTN_L1), ui_tick(100), combo(BTN_START, BTN_L1);
    int top = song.gp[GP_BPM] == 200;
    ui_midi_follows = followed;
    ui_tick(3000);
    combo(BTN_START, BTN_L1), ui_tick(500), combo(BTN_START, BTN_L1);
    int kept = song.gp[GP_BPM] == 200;
    ui_midi_follows = NULL;
    ui_tick(3000);
    printf("tap tempo: %d BPM (want 120), the engine too %d, the page and the drone kept %d, one step to undo %d, on ROUTING %d, "
           "200 at most %d, a MIDI clock's tempo kept %d: %d\n", bpm, set, here, undone, route, top, kept,
           bpm == 120 && set && here && undone && route && top && kept);
}

/* recording: START + R1, from the bar line to the frame, made ahead on two threads as on the Brick */
static int wav_read(const char *path, int ch, int16_t **d)
{
    FILE *f = fopen(path, "rb");
    uint8_t h[44];
    *d = NULL;
    if (!f)
        return -1;
    int n = fread(h, 1, 44, f) == 44 && h[22] == ch ? (h[40] | h[41] << 8 | h[42] << 16 | h[43] << 24) / (2 * ch) : -1;
    if (n > 0) {
        *d = malloc((size_t)n * 2 * (size_t)ch);
        if (fread(*d, 2 * (size_t)ch, (size_t)n, f) != (size_t)n || fgetc(f) != EOF)
            n = -1;
    }
    fclose(f);
    return n;
}
static void rec_wait(void)
{
    for (int i = 0; i < 400 && wr_state() != WR_OFF; i++)
        ui_tick(10), usleep(5000);
}
static void rec_clean(void)
{
    char p[64];
    for (int i = 1; i < 6; i++)
        for (int k = 0; k <= NS; k++)
            snprintf(p, sizeof p, k ? "rec/JAFFEDRONE_%03d_STRING%d.wav" : "rec/JAFFEDRONE_%03d.wav", i, k), unlink(p);
}
static void test_rec(const char *out, uint32_t *fb)
{
    enum { N = RATE * 7, B = 256, BAR = RATE * 2 };
    char cwd[512];
    if (!getcwd(cwd, sizeof cwd) || chdir(out))
        return;
    rec_clean();
    int16_t *all = malloc(sizeof(int16_t) * 2 * N), *w, *t;
    float *ln = malloc(sizeof(float) * NS * N);
    song_default();
    song.gp[GP_BPM] = 120, song.gp[GP_CHANGES] = 0;
    engine_init(RATE);
    engine_set_bpm(120.f);
    engine_set_playing(1);
    engine_set_position(0);
    while (ui_page() != PAGE_PLAY)
        next_page();
    void (*lk)(void) = ui_lock, (*ul)(void) = ui_unlock;
    int two = ahead_start_split(RATE, 128, 1024, 0, -1, -1);
    ui_lock = ahead_lock, ui_unlock = ahead_unlock;
    rec_strings = 1;
    int armed = 0, on = 0, plays = 1;
    for (int n = 0, k = 0; n + B <= N; n += B, k++) {
        if (k == 200)
            combo(BTN_START, BTN_R1), armed = wr_state() == WR_ARMED && live.playing;
        if (k == 1000) {
            on = wr_state() == WR_ON;
            ui_tick(16), shot(".", "recording", fb);
            combo(BTN_START, BTN_X), shot(".", "help_play", fb), press(BTN_X); /* the longest list of buttons */
        }
        if (k == 1200)
            combo(BTN_START, BTN_R1), plays &= live.playing;
        int want = rec_begin();
        while (ahead_ready() < B)
            usleep(100);
        plays &= ahead_read_lanes(all + 2 * n, ln + NS * n, B) == B;
        double per, pos = ahead_place(&per);
        rec_block(want, all + 2 * n, NULL, ln + NS * n, B, RATE, pos, per);
    }
    ahead_stop();
    ui_lock = lk, ui_unlock = ul;
    rec_wait();
    int n = wav_read("rec/JAFFEDRONE_001.wav", 2, &w), from = BAR + engine_lookahead();
    int same = n == 1200 * B - from && !memcmp(w, all + 2 * from, (size_t)n * 4), strings = n > 0;
    if (!same) { /* where it does start */
        int at = 0;
        while (n > 0 && at + 64 < N && memcmp(w, all + 2 * at, 256))
            at++;
        printf("recording: %d frames from frame %d (want %d from %d)\n", n, at, 1200 * B - from, from);
    }
    for (int k = 0; k < NS && strings; k++) {
        char p[64];
        snprintf(p, sizeof p, "rec/JAFFEDRONE_001_STRING%d.wav", k + 1);
        int m = wav_read(p, 1, &t), loud = 0;
        strings &= m == n;
        for (int i = 0; i < m && strings; i++) {
            float v = ln[NS * (from + i) + k] * 32768.f;
            strings &= t[i] == (int16_t)(v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v), loud |= abs(t[i]) > 100;
        }
        strings &= loud == (song.on[k] != 0);
        free(t);
    }
    free(w);
    /* stopped, it begins at once: the strings played by hand. MONO+CLK: the sound on both sides. An input is in it */
    rec_strings = 0;
    engine_set_playing(0);
    static float in[2 * B];
    static int16_t mix[2 * B];
    for (int i = 0; i < B; i++)
        in[2 * i] = 0.25f, in[2 * i + 1] = -0.5f, mix[2 * i] = 1000, mix[2 * i + 1] = 9;
    combo(BTN_START, BTN_R1);
    int now = !live.playing;
    rec_block(rec_begin(), mix, in, NULL, B, RATE, engine_position(), engine_steps_per_frame());
    song.gp[GP_OUTPUT] = OUT_MONO_CLOCK, song.gp[GP_CLKSIDE] = 0;
    rec_block(rec_begin(), mix, NULL, NULL, B, RATE, engine_position(), engine_steps_per_frame());
    song.gp[GP_CLKSIDE] = 1;
    rec_block(rec_begin(), mix, NULL, NULL, B, RATE, engine_position(), engine_steps_per_frame());
    combo(BTN_START, BTN_R1);
    rec_wait();
    n = wav_read("rec/JAFFEDRONE_002.wav", 2, &w);
    now &= n == 3 * B && access("rec/JAFFEDRONE_002_STRING1.wav", F_OK);
    int inputs = now && w[0] == 1000 + 8192 && w[1] == 9 - 16384;
    int side0 = now ? w[2 * B] : 0, clk = now && w[2 * B + 1] == side0 && w[4 * B] == w[4 * B + 1] && side0 != w[4 * B];
    free(w);
    /* called off before its bar: no file */
    song_default();
    engine_set_playing(1);
    combo(BTN_START, BTN_R1), combo(BTN_START, BTN_R1);
    rec_wait();
    int off = access("rec/JAFFEDRONE_003.wav", F_OK) != 0;
    combo(BTN_START, BTN_R1), wr_close(); /* and closing the app with one waiting */
    off &= access("rec/JAFFEDRONE_003.wav", F_OK) != 0 && wr_state() == WR_OFF;
    printf("recording: on two threads %d, waits for the bar %d, on %d, the drone plays on %d, the sound from the bar's frame %d, "
           "each string %d, stopped at once %d, the inputs %d, MONO+CLK both sides %d, called off %d: %d\n", two, armed, on, plays,
           same, strings, now, inputs, clk, off, two && armed && on && plays && same && strings && now && inputs && clk && off);
    rec_clean(), rmdir("rec");
    free(all), free(ln);
    if (chdir(cwd))
        printf("recording: lost the folder\n");
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--midi-chart")) { /* the CC table of docs/MIDI.md */
        song_default();
        ui_midi_chart(stdout);
        return 0;
    }
    const char *out = argc > 1 ? argv[1] : ".";
    test_dir = out;
    out_dir = out;
    char path[512];
    static uint32_t fb[SCREEN_W * SCREEN_H];
    ui_set_dir(out);
    song_default();
    engine_init(RATE);
    engine_set_playing(1);
    ui_init();
    shot(out, "splash", fb);
    press(BTN_A); /* a press clears the start-up screen and does nothing else */

    const int secs = 12, chunk = RATE / 100;
    int16_t *pcm = malloc(sizeof(int16_t) * 2 * RATE * secs);
    static const char *const pages[PAGE_COUNT] = {"play", "rhythm", "sound", "compose", "mix", "song", "midi"};
    int lanes_on = 0, lanes_off = 0;
    for (int t = 0, f = 0; t < secs * 100; t++, f += chunk) {
        engine_render(pcm + 2 * f, chunk);
        ui_tick(10);
        if (t == 300)
            press(BTN_DOWN), press(BTN_DOWN), press(BTN_X), press(BTN_X), press(BTN_X), press(BTN_SELECT), press(BTN_SELECT),
                press(BTN_SELECT), press(BTN_SELECT);
        if (t >= 320 && t < 320 + PAGE_COUNT * 10 && (t - 320) % 10 == 0) {
            toast_ms = 0; /* the footer's hints, not a message over them: these go in the manual */
            shot(out, pages[(t - 320) / 10], fb);
            next_page();
        }
        if (t == 420) /* back on PLAY: the quiet view (START + R2), then hand-bow string 2 */
            ui_button(BTN_START, 1), press(BTN_R2), ui_button(BTN_START, 0);
        if (t == 470)
            shot(out, "quiet", fb);
        if (t == 480) {
            ui_button(BTN_START, 1), press(BTN_R2), ui_button(BTN_START, 0);
            press(BTN_RIGHT);
            ui_button(BTN_R2, 1); /* bow string 2 by hand */
        }
        if (t == 560) {
            shot(out, "play_bow", fb);
            ui_button(BTN_R2, 0);
        }
        if (t == 570) { /* START + Y: the lanes (string 3 avoiding string 2's pulses, for the picture) */
            song.sp[2][SP_COMP] = COMP_AVOID, song.sp[2][SP_RATE] = 1, song.sp[2][SP_PSTEPS] = 8, song.sp[2][SP_PPULSES] = 5;
            ui_button(BTN_START, 1), press(BTN_Y), ui_button(BTN_START, 0);
            lanes_on = ui_lanes() && live.playing;
        }
        if (t == 640) {
            shot(out, "lanes", fb);
            ui_button(BTN_START, 1), press(BTN_Y), ui_button(BTN_START, 0);
            lanes_off = !ui_lanes() && live.playing;
            song_default();
        }
    }
    printf("lanes view: START + Y on PLAY shows the lanes, the drone going on %d, again the rings %d: %d\n", lanes_on,
           lanes_off, lanes_on && lanes_off);
    /* the Brick Pro's right stick on SOUND: R3 maps FOLD of string 2, and
     * the stick plays it and HARM (the marks light while it moves them) */
    {
        ui_set_sticks(1);
        while (ui_page() != PAGE_SOUND)
            next_page(); /* (past RHYTHM) */
        press(BTN_RIGHT);
        for (int i = 0; i < 6; i++)
            press(BTN_DOWN); /* VOICE, NOTE, HARM, BOW, DECAY, BRIGHT, FOLD */
        int mapped = ui_stick_map() && ui_stick_param() == SP_FOLD;
        ui_lock();
        engine_express_param(1, SP_FOLD, 1, 80);
        engine_express_param(1, SP_HARM, 1, 2);
        ui_unlock();
        engine_render(pcm, RATE / 2);
        ui_tick(10);
        char v[24];
        sparam_format(1, SP_FOLD, v, sizeof v);
        shot(out, "sound_stick", fb);
        printf("R3 on SOUND maps FOLD %d; the row shows the stick's %s (want 80: %d)\n", mapped, v, !strcmp(v, "80"));
        /* NOTE / HARM shows HARM while the stick moves it, on its string only, and NOTE again when let go */
        int harm = 0, others = 0, back = 1;
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < ncell; i++)
                if (cells[i].kind == CK_S && cells[i].b == SP_NOTE) {
                    int sec = cell_second(&cells[i]);
                    if (k)
                        back &= !sec;
                    else if (cells[i].a == 1)
                        harm = sec;
                    else
                        others |= sec;
                }
            engine_express_param(1, SP_HARM, 0, 0);
        }
        printf("stick and pairs: HARM shown while the stick moves it %d, other strings not %d, NOTE again %d: %d\n", harm,
               !others, back, harm && !others && back);
        engine_express_param(1, SP_FOLD, 0, 0);
        engine_express_param(1, SP_HARM, 0, 0);
        for (int i = 0; i < 6; i++)
            press(BTN_UP);
        press(BTN_LEFT);
        while (ui_page() != PAGE_PLAY)
            next_page(); /* back to PLAY */
        ui_set_stick_param(SP_BRIGHT);
        ui_set_sticks(0);
    }
    /* controls on PLAY, as on HI5 and RadioScan: A on/off, B / X fewer / more
     * pulses, L2 + X rotate, Y new pattern; R1 pages without stopping the
     * drone; a plain START tap stops it; L2 plucks */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < PAGE_COUNT; i++)
            next_page(); /* all the way round, back to PLAY */
        int playing_after_pages = live.playing;
        press(BTN_LEFT); /* the screenshots above left string 2 selected */
        int *P = song.sp[0];
        press(BTN_UP); /* the pluck ring of string 1: E(1,4) */
        int on0 = P[SP_PON];
        press(BTN_A);
        int on1 = P[SP_PON];
        press(BTN_A);
        press(BTN_X); /* 1 pulse -> 2 */
        int wrapped = P[SP_PPULSES];
        press(BTN_B);
        int fewer = P[SP_PPULSES];
        ui_button(BTN_L2, 1);
        press(BTN_X); /* L2 + X: rotate on */
        ui_button(BTN_L2, 0);
        int rot = P[SP_PROT];
        press(BTN_L2);
        engine_render(pcm, RATE / 100);
        float m = live.meter[0];
        press(BTN_START);
        printf("controls: pages keep drone %d; A %d->%d; X more 1->%d, B fewer %d; L2 + X rotate ->%d; L2 pluck meter %.3f; START tap -> playing %d\n",
               playing_after_pages, on0, on1, wrapped, fewer, rot, m, live.playing);
        engine_set_playing(1);

        /* hand playing touches only the selected string; a held R2 bows on
         * through a driver's quick release-and-press; an L2 glitch does not
         * pluck twice */
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_SCOUNT] = 0;
        for (int s = 0; s < NS; s++)
            song.sp[s][SP_PON] = song.sp[s][SP_BON] = 0, song.sp[s][SP_BOW] = 0;
        engine_render(pcm, RATE);
        press(BTN_RIGHT), press(BTN_RIGHT); /* string 3 (from string 1) */
        ui_button(BTN_R2, 1);
        float mn = 1, others = 0;
        for (int i = 0; i < 300; i++) { /* 3 s held, with a 20 ms glitch at 1.5 s */
            if (i == 150)
                ui_button(BTN_R2, 0);
            if (i == 152)
                ui_button(BTN_R2, 1);
            engine_render(pcm, RATE / 100);
            ui_tick(10);
            if (i > 60)
                mn = fminf(mn, live.meter[2]);
            for (int s = 0; s < NS; s++)
                if (s != 2)
                    others = fmaxf(others, live.meter[s]);
        }
        ui_button(BTN_R2, 0);
        for (int i = 0; i < 100; i++)
            engine_render(pcm, RATE / 100), ui_tick(10);
        float after = live.meter[2];
        int plucks = 0;
        float last = 0;
        ui_button(BTN_L2, 1);
        ui_button(BTN_L2, 0);
        ui_tick(10);
        ui_button(BTN_L2, 1); /* 10 ms later: a glitch */
        for (int i = 0; i < 30; i++) {
            engine_render(pcm, RATE / 100);
            ui_tick(10);
            float m = live.meter[2];
            if (m > last * 1.5f && m > 0.3f)
                plucks++;
            last = m;
        }
        ui_button(BTN_L2, 0);
        printf("hand: string 3 bowed by R2 stays at least %.3f through a glitch (others at most %.3f), %.3f a second after release; L2 + glitch -> %d pluck\n",
               mn, others, after, plucks);
    }

    /* the log: a short DETAIL session with presses, edits, chords, hand
     * playing and a simulated slow audio callback, then its summary */
    {
        char lp[512], cp[512];
        snprintf(lp, sizeof lp, "%s/session_log.txt", out);
        snprintf(cp, sizeof cp, "%s/session.cfg", out);
        remove(lp);
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        uint64_t ms = 1000;
        jdlog_set_clock(ms);
        jdlog_open(lp, cp);
        jdlog_set_level(LOG_DETAIL);
        AudioTiming at = {0};
        at.buffer_us = 21333;
        for (int i = 0; i < 300; i++) { /* 3 s */
            engine_render(pcm, RATE / 100);
            ui_tick(10);
            ms += 10;
            at.calls++;
            at.us_sum += i == 150 ? 30000 : 300; /* one slow callback */
            at.us_max = at.us_max > (i == 150 ? 30000u : 300u) ? at.us_max : (i == 150 ? 30000u : 300u);
            at.late += i == 150;
            jdlog_tick(ms, &at);
            if (i == 20)
                press(BTN_RIGHT), press(BTN_X), press(BTN_B);
            if (i == 40)
                press(BTN_R1); /* to SOUND */
            if (i >= 60 && i < 70)
                press(BTN_X); /* one parameter, ten times: one merged line */
            if (i == 120)
                press(BTN_SELECT);
            if (i == 140)
                press(BTN_L1); /* back to PLAY */
            if (i == 160)
                ui_button(BTN_R2, 1);
            if (i == 220)
                ui_button(BTN_R2, 0);
        }
        jdlog_set_clock(ms);
        jdlog_close();
        FILE *lf = fopen(lp, "r");
        int lines = 0, stat = 0, ev = 0, hint = 0, sum = 0, voice = 0, param = 0;
        char ln[256];
        while (lf && fgets(ln, sizeof ln, lf)) {
            lines++;
            stat += strstr(ln, " STAT ") != NULL;
            ev += strstr(ln, " EVENT ") != NULL;
            hint += strstr(ln, " HINT ") != NULL;
            sum += strstr(ln, " SUM ") != NULL;
            voice += strstr(ln, " VOICE ") != NULL;
            param += strstr(ln, "param ") != NULL;
        }
        if (lf)
            fclose(lf);
        printf("log: %d lines (%d status, %d voice, %d events incl. %d merged param lines, %d hints, %d summary)\n", lines, stat,
               voice, ev, param, hint, sum);
    }

    snprintf(path, sizeof path, "%s/drone.wav", out);
    write_wav(path, pcm, RATE * secs);
    printf("rms per second:");
    for (int s = 0; s < secs; s++)
        printf(" %.0f", rms_of(pcm, s * RATE, RATE));
    printf("\n");

    /* tuning: string 1 at A2 with a pure pluck, no bow, no drift or fx */
    song_default();
    engine_init(RATE);
    engine_set_playing(1);
    for (int s = 1; s < NS; s++)
        song.on[s] = 0;
    song.sp[0][SP_BOW] = 0;
    song.sp[0][SP_PON] = 0;
    song.gp[GP_CHANGES] = 0;
    song.gp[GP_GLIDE] = 0;
    song.fx[FX_SYMP] = song.fx[FX_BODY] = 0;
    song.gp[GP_DRIFT] = 0;
    song.gp[GP_CUTOFF] = 100;
    song.fx[FX_DMIX] = 0;
    song.fx[FX_VSEND] = 0;
    song.lfo[0][LP_DEPTH] = 0;
    engine_render(pcm, RATE / 10);
    engine_pluck(0);
    engine_render(pcm, RATE);
    printf("tuning: string 1 = %.2f Hz (want 110)\n", hz_near(pcm, RATE / 4, RATE / 4, 110));
    /* just intonation: degree 4 of JUST MAJOR is a pure fifth, 165 Hz */
    song.sp[0][SP_NOTE] = 4;
    engine_pluck(0);
    engine_render(pcm, RATE);
    printf("tuning: JUST MAJOR degree 4 = %.2f Hz (want 165.00, a pure 3/2)\n", hz_near(pcm, RATE / 4, RATE / 4, 165));
    song.sp[0][SP_NOTE] = 0;
    engine_pluck(0);
    engine_render(pcm, RATE / 2);

    /* glide: an octave up with GLIDE = 1 BAR (3.3 s at 72) slides, no pluck */
    song.sp[0][SP_BOW] = 50; /* keep it ringing without a pluck */
    engine_render(pcm, RATE);
    song.gp[GP_GLIDE] = 6;
    song.sp[0][SP_NOTE] = 7; /* an octave: seven degrees of JUST MAJOR */
    engine_render(pcm, RATE / 2);
    double g1 = hz_near(pcm, RATE / 4, RATE / 8, 150);
    engine_render(pcm, RATE * 5);
    double g2 = hz_near(pcm, RATE * 4, RATE / 2, 220);
    printf("glide 1 BAR: 0.4 s after the change %.1f Hz (between 110 and 220), after 5.5 s %.1f Hz (220), rms %.0f\n", g1, g2,
           rms_of(pcm, RATE * 4, RATE));
    song.gp[GP_GLIDE] = 0;
    song.sp[0][SP_NOTE] = 0;
    engine_render(pcm, RATE / 4);
    printf("glide OFF: 0.1 s after the change %.1f Hz (110)\n", hz_near(pcm, RATE / 8, RATE / 8, 110));

    /* mono voicing: every string sits on string 1's note */
    song_default();
    song.gp[GP_MODE] = MODE_MONO;
    char v[20];
    sparam_format(NS - 1, SP_NOTE, v, sizeof v);
    printf("mono: string %d note shows '%s'\n", NS, v);

    /* save compatibility: a v0.0.1 four-string file loads, string 5 gets defaults */
    {
        enum { NGP_OLD = 7, NSPO = 10, LEVELO = 2 }; /* before GLIDE; v0.0.3 string layout */
        int32_t old[1 + 4 + 4 * NSPO + NGP_OLD + 2 * NLP + 9];
        memset(old, 0, sizeof old);
        old[0] = 0x4a445203; /* JDR3 */
        for (int s = 0; s < 4; s++)
            old[1 + s] = s != 1;
        old[1 + 4 + 1 * NSPO + 0] = 5;
        old[1 + 4 + 3 * NSPO + LEVELO] = 77;
        old[1 + 4 + 4 * NSPO + 2] = 99; /* bpm */
        old[1 + 4 + 4 * NSPO + 4] = 33; /* cutoff, which GLIDE now sits before */
        old[1 + 4 + 4 * NSPO + NGP_OLD + 2 * NLP + FX_DMIX] = 66;
        snprintf(path, sizeof path, "%s/old_v3.sav", out);
        FILE *f = fopen(path, "wb");
        fwrite(old, 1, sizeof old, f);
        fclose(f);
        song_default();
        int ok = song_load(path);
        printf("save compat v0.0.1: load=%d on2=%d note2=%d level4=%d bpm=%d cutoff=%d glide=%d dmix=%d string5 level=%d on=%d\n",
               ok, song.on[1], song.sp[1][SP_NOTE], song.sp[3][SP_LEVEL], song.gp[GP_BPM], song.gp[GP_CUTOFF],
               song.gp[GP_GLIDE], song.fx[FX_DMIX], song.sp[4][SP_LEVEL], song.on[4]);
        /* a v0.0.2 file: five strings, seven globals */
        int32_t old4[1 + NS + NS * NSPO + NGP_OLD + 2 * NLP + 9];
        memset(old4, 0, sizeof old4);
        old4[0] = 0x4a445204; /* JDR4 */
        for (int s = 0; s < NS; s++)
            old4[1 + s] = 1;
        old4[1 + NS + 4 * NSPO + 0] = 9;
        old4[1 + NS + NS * NSPO + 4] = 44; /* cutoff */
        old4[1 + NS + NS * NSPO + 6] = 2;  /* sync LEAD */
        snprintf(path, sizeof path, "%s/old_v4.sav", out);
        f = fopen(path, "wb");
        fwrite(old4, 1, sizeof old4, f);
        fclose(f);
        song_default();
        ok = song_load(path);
        printf("save compat v0.0.2: load=%d note5=%d cutoff=%d sync=%d glide=%d\n", ok, song.sp[4][SP_NOTE],
               song.gp[GP_CUTOFF], song.gp[GP_SYNC], song.gp[GP_GLIDE]);
        /* a v0.0.3 file: PLUCK 1 BAR on string 1 becomes a one-pulse ring of one bar */
        int32_t old5[1 + NS + NS * NSPO + 8 + 2 * NLP + 9];
        memset(old5, 0, sizeof old5);
        old5[0] = 0x4a445205; /* JDR5 */
        for (int s = 0; s < NS; s++)
            old5[1 + s] = 1;
        old5[1 + NS + 0 * NSPO + 4] = 3; /* PLUCK 1 BAR */
        old5[1 + NS + 2 * NSPO + 0] = 7; /* note */
        old5[1 + NS + NS * NSPO + 1] = 50; /* root */
        old5[1 + NS + NS * NSPO + 4] = 6;  /* glide */
        snprintf(path, sizeof path, "%s/old_v5.sav", out);
        f = fopen(path, "wb");
        fwrite(old5, 1, sizeof old5, f);
        fclose(f);
        song_default();
        ok = song_load(path);
        printf("save compat v0.0.3: load=%d scale=%d root=%d glide=%d note3=%d s1 pluck on=%d E(%d,%d) rate=%d s2 pluck=%d couple=%d body=%d changes=%d\n",
               ok, song.gp[GP_SCALE], song.gp[GP_ROOT], song.gp[GP_GLIDE], song.sp[2][SP_NOTE], song.sp[0][SP_PON],
               song.sp[0][SP_PPULSES], song.sp[0][SP_PSTEPS], song.sp[0][SP_RATE], song.sp[1][SP_PON], song.fx[FX_SYMP],
               song.fx[FX_BODY], song.gp[GP_CHANGES]);
    }

    /* a v0.1 save (JDR6): loads as it was, with nothing new switched on */
    {
        enum { NSP6 = 19, NGP6 = 10, NFX6 = 12 };
        int32_t v6[1 + NS + NS * NSP6 + NGP6 + 2 * NLP + NFX6];
        song_default();
        memset(v6, 0, sizeof v6);
        v6[0] = 0x4a445206;
        int k = 1;
        for (int s = 0; s < NS; s++)
            v6[k++] = 1;
        for (int s = 0; s < NS; s++)
            for (int p = 0; p < NSP6; p++)
                v6[k++] = song.sp[s][p];
        for (int p = 0; p < NGP6; p++)
            v6[k++] = song.gp[p];
        v6[1 + NS + NS * NSP6 + GP_SCALE] = 6; /* YAMAN */
        k += 2 * NLP;
        v6[k + FX_BODY] = 77;
        char p6[512];
        snprintf(p6, sizeof p6, "%s/old_v6.sav", out);
        FILE *f6 = fopen(p6, "wb");
        fwrite(v6, 1, sizeof v6, f6);
        fclose(f6);
        song_default();
        int ok = song_load(p6);
        printf("save compat v0.1: load=%d scale=%d body=%d symp=%d evolve=%d pan1=%d pan5=%d\n", ok, song.gp[GP_SCALE],
               song.fx[FX_BODY], song.fx[FX_SCOUNT], song.gp[GP_EVOLVE], song.sp[0][SP_PAN], song.sp[4][SP_PAN]);
    }

    /* tone shapers: each must change the spectrum, not the level much */
    {
        static const int which[5] = {SP_LEVEL, SP_FOLD, SP_STIFF, SP_POS, SP_BUZZ};
        static const char *const nm[5] = {"(none)", "FOLD", "STIFF", "POS", "BUZZ"};
        for (int k = 0; k < 5; k++) {
            song_default();
            engine_init(RATE);
            engine_set_playing(1);
            for (int s = 1; s < NS; s++)
                song.on[s] = 0;
            if (k)
                song.sp[0][which[k]] = 70;
            song.gp[GP_DRIFT] = 0;
            song.gp[GP_CHANGES] = 0;
            song.fx[FX_SYMP] = song.fx[FX_BODY] = 0;
            song.fx[FX_DMIX] = 0;
            song.fx[FX_VSEND] = 0;
            song.lfo[0][LP_DEPTH] = 0;
            engine_render(pcm, RATE * 3);
            engine_render(pcm, RATE);
            /* crude brightness: zero crossings per second */
            int zc = 0;
            for (int i = 1; i < RATE; i++)
                zc += (pcm[2 * i] >= 0) != (pcm[2 * i - 2] >= 0);
            printf("tone %s=70: rms %.0f, zero crossings %d\n", nm[k], rms_of(pcm, 0, RATE), zc);
        }
    }

    /* sympathetic coupling: string 1 plucked alone; string 3 (an octave up,
     * silent: no bow, no plucks) must start to ring through the bridge */
    for (int c = 0; c <= 100; c += 50) {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.gp[GP_DRIFT] = 0;
        song.fx[FX_BODY] = 0;
        song.fx[FX_SYMP] = c;
        for (int s = 0; s < NS; s++) {
            song.sp[s][SP_BOW] = 0;
            song.sp[s][SP_PON] = 0;
            song.sp[s][SP_FINE] = 0;
            song.on[s] = s == 0 || s == 2;
        }
        engine_render(pcm, RATE / 10);
        engine_pluck(0);
        float peak = 0;
        for (int i = 0; i < 100; i++) {
            engine_render(pcm, RATE / 100);
            if (live.meter[2] > peak)
                peak = live.meter[2];
        }
        printf("couple %3d: string 3 (untouched) peak %.4f, string 1 %.3f\n", c, peak, live.meter[0]);
    }

    /* body: each type colours the default drone; level stays in range */
    for (int b = -1; b < NBODY; b++) {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_BODY] = b < 0 ? 0 : 80;
        song.fx[FX_BTYPE] = b < 0 ? 0 : b;
        engine_render(pcm, RATE * 4);
        int zc = 0;
        for (int i = 1; i < RATE * 4; i++)
            zc += (pcm[2 * i] >= 0) != (pcm[2 * i - 2] >= 0);
        printf("body %-8s: rms %.0f, zero crossings/s %d\n", b < 0 ? "OFF" : (const char *[]){"WOOD", "GOURD", "BRONZE", "TUNED", "METAL", "CERAMIC", "GLASS"}[b],
               rms_of(pcm, RATE, RATE * 3), zc / 4);
    }

    /* the body's BLEND from TYPE to TYPE 2, and the third LFO on it: OFF is TYPE alone whatever TYPE 2 says, 100 is TYPE 2,
     * halfway is neither; the sweep moves the sound with no step in it; at DEPTH 0 the LFO changes nothing, RANDOM too */
    {
        enum { BN = RATE * 3 };
        static int16_t take[6][BN * 2];
        for (int k = 0; k < 6; k++) { /* TYPE wood, TYPE bronze, OFF, 100, 50, the LFO */
            song_default();
            song.gp[GP_CHANGES] = 0;
            song.fx[FX_BODY] = 100, song.fx[FX_BTYPE] = k == 1 ? BODY_BRONZE : BODY_WOOD;
            song.fx[FX_BTYPE2] = k ? BODY_BRONZE : BODY_GLASS;
            song.fx[FX_BBLEND] = k == 3 ? 100 : k >= 4 ? 50 : 0;
            song.lfo[2][LP_SHAPE] = k == 5 ? SH_SQUARE : SH_RANDOM; /* square: the hardest sweep */
            song.lfo[2][LP_RATE] = k ? 5 : 0; /* (the first take: no new cycle in it, so no random number) */
            song.lfo[2][LP_TARGET] = LT_BODY, song.lfo[2][LP_DEPTH] = k == 5 ? 100 : 0;
            engine_init(RATE);
            engine_set_playing(1);
            engine_render(take[k], BN);
        }
        float err[3] = {0}, lev = 0; /* 100 against bronze; 50 against each end */
        int jump[2] = {0}, full = 0; /* the biggest step between samples: at rest, swept */
        for (int i = RATE; i < BN * 2; i++) {
            float d1 = take[3][i] - take[1][i], d2 = take[4][i] - take[0][i], d3 = take[4][i] - take[1][i];
            err[0] += d1 * d1, err[1] += d2 * d2, err[2] += d3 * d3, lev += (float)take[1][i] * take[1][i];
        }
        for (int k = 0; k < 2; k++)
            for (int i = RATE; i < BN * 2; i++) {
                int j = abs(take[k ? 5 : i & 2 ? 0 : 1][i] - take[k ? 5 : i & 2 ? 0 : 1][i - 2]);
                jump[k] = j > jump[k] ? j : jump[k];
                full |= k && abs(take[5][i]) >= 32767;
            }
        for (int k = 0; k < 3; k++)
            err[k] = sqrtf(err[k] / lev);
        int off = !memcmp(take[0], take[2], sizeof take[0]), moved = memcmp(take[4], take[5], sizeof take[4]) != 0;
        printf("body blend: OFF is TYPE alone %d; 100 is TYPE 2 to %.5f, 50 is off each by %.2f %.2f; LFO 3 sweeps it %d, "
               "biggest step %d against %d at rest: %d\n", off, err[0], err[1], err[2], moved, jump[1], jump[0],
               off && err[0] < 0.01f && err[1] > 0.05f && err[2] > 0.05f && moved && !full && jump[1] < jump[0] * 3 / 2);
    }

    /* rings: count plucks and bow openings over 4 bars */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        uint32_t c0 = live.chords;
        int hits[NS][NRING] = {{0}};
        float last[NS][NRING] = {{0}};
        float bmin = 1, bmax = 0;
        int secs4 = (int)(16 * 60.0 / song.gp[GP_BPM] * 100); /* 4 bars in 10 ms blocks */
        for (int i = 0; i < secs4; i++) {
            engine_render(pcm, RATE / 100);
            for (int s = 0; s < NS; s++)
                for (int r = 0; r < NRING; r++) {
                    if (live.flash[s][r] > last[s][r] + 0.3f)
                        hits[s][r]++;
                    last[s][r] = live.flash[s][r];
                }
            if (i > 100) {
                bmin = fminf(bmin, live.bow_env[4]);
                bmax = fmaxf(bmax, live.bow_env[4]);
            }
        }
        printf("rings over 4 bars, plucks per string:");
        for (int s = 0; s < NS; s++) {
            char rn[16];
            sparam_format(s, SP_RATE, rn, sizeof rn);
            printf(" E(%d,%d) %s=%d", song.sp[s][SP_PPULSES], song.sp[s][SP_PSTEPS], rn, hits[s][0]);
        }
        printf("\n  string 5 bow ring E(%d,%d): %d openings, swell %.2f..%.2f; chords changed %u (CHANGES off)\n",
               song.sp[4][SP_BPULSES], song.sp[4][SP_BSTEPS], hits[4][1], bmin, bmax, live.chords - c0);
        /* CHANGES 1 BAR: four bars, four chords (bar 0 is the start) */
        song.gp[GP_CHANGES] = 1;
        c0 = live.chords;
        for (int i = 0; i < secs4; i++)
            engine_render(pcm, RATE / 100);
        printf("  CHANGES 1 BAR: %u chord changes in 4 bars\n", live.chords - c0);
    }

    /* polyrhythm: every rate keeps its own time (a ring hitting on every step
     * over 8 beats: 1/8T 24 times, 5/16 about 6.4, 1/16T 48); ACCENT makes a
     * pluck on a bowed string stand out; the bow ring follows a 1/8 pulse
     * closely; an old song (JDR18) keeps its rates and has no accent */
    {
        int rate_ok = 1;
        char rl[160] = "";
        static const int probe[4] = {8, 11, 7, 0}; /* 1/8T, 5/16, 1/16T, 1/16 */
        static const double per8[4] = {24, 6.4, 48, 32};
        for (int k = 0; k < 4; k++) {
            song_default();
            song.gp[GP_CHANGES] = 0, song.gp[GP_BPM] = 120;
            for (int s = 0; s < NS; s++)
                song.sp[s][SP_PON] = 0, song.sp[s][SP_BON] = 0;
            int *P = song.sp[0];
            P[SP_PON] = 1, P[SP_PSTEPS] = 16, P[SP_PPULSES] = 16, P[SP_PCHANCE] = 100, P[SP_RATE] = probe[k];
            engine_init(RATE);
            engine_set_playing(1);
            int hits = 0, last = -1;
            for (int i = 0; i < 4000; i++) { /* 4 s = 8 beats at 120 BPM, in 1 ms blocks: the steps counted */
                engine_render(pcm, RATE / 1000);
                if (live.step[0][RING_PLUCK] != last)
                    hits += last >= 0, last = live.step[0][RING_PLUCK];
            }
            char rn[16];
            sparam_format(0, SP_RATE, rn, sizeof rn);
            rate_ok &= fabs(hits - per8[k]) <= 1.0;
            snprintf(rl + strlen(rl), sizeof rl - strlen(rl), "%s%s %d", k ? ", " : "", rn, hits);
        }
        /* ACCENT: a quarter-note pluck on a bowed string, its rise over the drone */
        double rise[2];
        for (int a = 0; a < 2; a++) {
            song_default();
            song.gp[GP_CHANGES] = 0, song.gp[GP_BPM] = 120, song.fx[FX_SCOUNT] = 0;
            for (int s = 0; s < NS; s++)
                song.on[s] = s == 0;
            int *P = song.sp[0];
            P[SP_PON] = 1, P[SP_PSTEPS] = 1, P[SP_PPULSES] = 1, P[SP_RATE] = 2, P[SP_BON] = 0, P[SP_BOW] = 60;
            P[SP_ACCENT] = a ? 100 : 0;
            engine_init(RATE);
            engine_set_playing(1);
            engine_render(pcm, RATE * 2);
            engine_render(pcm, RATE * 4);
            double sum = 0;
            int n = 0;
            for (int w = 4; w < 400; w++) { /* 10 ms windows: the rise into each hit */
                double e0 = 0, e1 = 0;
                for (int i = 0; i < 480; i++) {
                    double x0 = pcm[2 * ((w - 3) * 480 + i)], x1 = pcm[2 * (w * 480 + i)];
                    e0 += x0 * x0, e1 += x1 * x1;
                }
                if (w % 50 == 1) /* a beat every 50 windows; the hit lands in its first */
                    sum += 10 * log10((e1 + 1) / (e0 + 1)), n++;
            }
            rise[a] = sum / n;
        }
        /* the bow ring on eighths, every other one: how far the swell follows */
        song_default();
        song.gp[GP_CHANGES] = 0, song.gp[GP_BPM] = 120;
        song.sp[0][SP_BON] = 1, song.sp[0][SP_BSTEPS] = 2, song.sp[0][SP_BPULSES] = 1, song.sp[0][SP_RATE] = 1;
        engine_init(RATE);
        engine_set_playing(1);
        engine_render(pcm, RATE);
        float bmin = 1.f, bmax = 0.f;
        for (int i = 0; i < 200; i++) {
            engine_render(pcm, RATE / 100);
            bmin = fminf(bmin, live.bow_env[0]), bmax = fmaxf(bmax, live.bow_env[0]);
        }
        /* a JDR18 song: rate 1 (1/8) kept, no ACCENT */
        char p18[512];
        snprintf(p18, sizeof p18, "%s/v18.jds", out);
        int old_ok = 0;
        {
            struct {
                uint32_t magic;
                int on[NS], sp[NS][28], gp[34], lfo[2][NLP], fx[18];
                int prog_n, prog_pos, prog_note[NPROG][NS], prog_fine[NPROG][NS];
                char prog_name[NPROG][24];
            } o18;
            song_default();
            memset(&o18, 0, sizeof o18);
            o18.magic = 0x4a445212u;
            for (int v = 0; v < NS; v++)
                o18.on[v] = 1, memcpy(o18.sp[v], song.sp[v], sizeof o18.sp[v]), o18.sp[v][SP_RATE] = 1;
            memcpy(o18.gp, song.gp, sizeof o18.gp);
            memcpy(o18.lfo, song.lfo, sizeof o18.lfo);
            memcpy(o18.fx, song.fx, sizeof o18.fx);
            FILE *f = fopen(p18, "wb");
            if (f) {
                fwrite(&o18, sizeof o18, 1, f);
                fclose(f);
            }
            song_default();
            old_ok = song_load(p18) && song.sp[2][SP_RATE] == 1 && song.sp[2][SP_ACCENT] == 0 && song.sp[0][SP_ACCENT] == 0;
        }
        song_default();
        int acc_ok = rise[1] > rise[0] + 3.0, bow_ok = bmax - bmin > 0.5f;
        printf("polyrhythm: rates over 8 beats %s (1: %d); ACCENT 100 rise %.1f dB against %.1f at 0 (1: %d); bow ring "
               "on 1/8 swings %.2f..%.2f (1: %d); a JDR18 song keeps its rates, no accent (1: %d): %d\n",
               rl, rate_ok, rise[1], rise[0], acc_ok, bmin, bmax, bow_ok, old_ok, rate_ok && acc_ok && bow_ok && old_ok);
    }

    /* the rate as a note value by a feel: every rate in the grid once; and a rate changed while playing
     * goes on from the step after the last one played, instead of jumping */
    {
        int seen[NRATE] = {0}, grid_ok = 1;
        for (int v = 0; v < NRATEVAL; v++)
            for (int f = 0; f < NRATEFEEL; f++) {
                int r = engine_rate_of(v, f);
                if (r >= 0) {
                    int cv, cf;
                    engine_rate_cell(r, &cv, &cf);
                    grid_ok &= r < NRATE && cv == v && cf == f;
                    seen[r < NRATE ? r : 0]++;
                }
            }
        for (int r = 0; r < NRATE; r++)
            grid_ok &= seen[r] == 1;
        int order_ok = 1; /* the ladder (MIDI's RATE CC) reaches every rate once */
        int on_ladder[NRATE] = {0};
        for (int k = 0; k < NRATE; k++)
            on_ladder[engine_rate_at(k)]++;
        for (int r = 0; r < NRATE; r++)
            order_ok &= on_ladder[r] == 1;
        song_default();
        song.gp[GP_CHANGES] = 0, song.gp[GP_BPM] = 120;
        int *P = song.sp[0];
        P[SP_PON] = 1, P[SP_PSTEPS] = 16, P[SP_PPULSES] = 16, P[SP_PCHANCE] = 100, P[SP_RATE] = 1; /* 1/8 */
        engine_init(RATE);
        engine_set_playing(1);
        int last = -1, jumps = 0, steps_seen = 0;
        for (int i = 0; i < 6000; i++) { /* 6 s, the rate changed every 1.3 s or so */
            if (i % 1300 == 650)
                P[SP_RATE] = (i / 1300) % 2 ? 1 : 8; /* 1/8 <-> 1/8T */
            if (i == 3900)
                P[SP_RATE] = 11; /* 5/16 */
            engine_render(pcm, RATE / 1000);
            int st = live.step[0][RING_PLUCK];
            if (st != last) {
                if (last >= 0) {
                    steps_seen++;
                    jumps += st != (last + 1) % 16;
                }
                last = st;
            }
        }
        printf("rate grid: every rate once by value and feel %d, %d rates in order %d; rate changes while playing, "
               "%d steps, jumps %d (want 0): %d\n", grid_ok, NRATE, order_ok, steps_seen, jumps,
               grid_ok && order_ok && steps_seen > 20 && jumps == 0);
    }

    /* the rings' motion (JDR20): PHASE turns a ring a step every so many bars and START brings it back;
     * SWING holds every other hit back by half a step (onsets measured in the sound); LOOSE varies; a
     * JDR19 song loads with no motion */
    {
        /* PHASE 1 BAR on an 8-step ring at 1/8: four bars, four turns */
        song_default();
        song.gp[GP_CHANGES] = 0, song.gp[GP_BPM] = 120;
        song.sp[0][SP_PPHASE] = 5, song.sp[0][SP_BPHASE] = 0; /* 1 BAR */
        song.sp[0][SP_PSTEPS] = 8, song.sp[0][SP_PPULSES] = 3, song.sp[0][SP_RATE] = 1;
        engine_init(RATE);
        engine_set_playing(1);
        engine_render(pcm, RATE * 8 + RATE / 10); /* 4 bars at 120 BPM, and a little */
        int turned = live.phase_rot[0][RING_PLUCK], bow_still = live.phase_rot[0][RING_BOW];
        engine_set_playing(0);
        engine_set_playing(1);
        int back = live.phase_rot[0][RING_PLUCK];
        engine_set_playing(0);
        int phase_ok = turned == 4 && bow_still == 0 && back == 0;

        /* SWING: one string, every step plucked on 1/8 at 120 BPM (a step 0.25 s); the onsets' gaps */
        double gap_even[2] = {0, 0}, gap_odd[2] = {0, 0}; /* onsets on the grid, half a step late */
        for (int sw = 0; sw < 2; sw++) {
            song_default();
            song.gp[GP_CHANGES] = 0, song.gp[GP_BPM] = 120;
            song.fx[FX_SCOUNT] = 0, song.fx[FX_BODY] = 0, song.fx[FX_DMIX] = 0, song.fx[FX_VSEND] = 0;
            for (int k = 0; k < NS; k++)
                song.on[k] = k == 0;
            int *P = song.sp[0];
            P[SP_PON] = 1, P[SP_PSTEPS] = 4, P[SP_PPULSES] = 4, P[SP_PCHANCE] = 100, P[SP_RATE] = 1, P[SP_BON] = 0;
            P[SP_BOW] = 0, P[SP_DECAY] = 20, P[SP_PPHASE] = 0, P[SP_LOOSE] = 0, P[SP_ACCENT] = 0;
            P[SP_SWING] = sw ? 100 : 0, P[SP_FEEL] = FEEL_SWING;
            engine_init(RATE);
            engine_set_playing(1);
            const int win = RATE / 1000, n = RATE * 4 / win; /* 1 ms windows over 4 s */
            static int16_t buf[RATE * 4 * 2];
            engine_render(buf, RATE * 4);
            double prev = 0;
            int last_on = -1000, nons = 0, ons[64];
            for (int w = 0; w < n; w++) {
                double e = 0;
                for (int i = 0; i < win; i++)
                    e += fabs((double)buf[2 * (w * win + i)]);
                if (w > 200 && e > 3.0 * prev + 2000.0 * win && w - last_on > 60 && nons < 64)
                    ons[nons++] = w, last_on = w;
                prev = prev * 0.7 + e * 0.3;
            }
            /* each onset's place in its step (250 ms): on the grid, or half a step late (125 ms); the
             * stray onsets a ringing string makes fall elsewhere and are left out */
            int on_grid = 0, half_late = 0;
            for (int k = 0; k < nons; k++) {
                int ph = ((ons[k] - 16) % 250 + 250) % 250; /* (the first step sounds at about 16 ms) */
                on_grid += ph < 20 || ph > 230;
                half_late += ph > 105 && ph < 145;
            }
            gap_even[sw] = on_grid, gap_odd[sw] = half_late;
            engine_set_playing(0);
        }
        /* straight: every step on the grid; swung: every other one half a step late (16 steps in 4 s, the first 0.2 s not looked at) */
        int swing_ok = gap_even[0] >= 14 && gap_odd[0] == 0 && gap_even[1] >= 6 && gap_odd[1] >= 6;

        /* a JDR19 song: no motion, whatever the defaults now have */
        char p19[512];
        snprintf(p19, sizeof p19, "%s/v19.jds", out);
        struct {
            uint32_t magic;
            int on[NS], sp[NS][29], gp[34], lfo[2][NLP], fx[18];
            int prog_n, prog_pos, prog_note[NPROG][NS], prog_fine[NPROG][NS];
            char prog_name[NPROG][24];
        } o19;
        song_default();
        memset(&o19, 0, sizeof o19);
        o19.magic = 0x4a445213u;
        for (int v = 0; v < NS; v++)
            o19.on[v] = 1, memcpy(o19.sp[v], song.sp[v], sizeof o19.sp[v]);
        memcpy(o19.gp, song.gp, sizeof o19.gp);
        memcpy(o19.lfo, song.lfo, sizeof o19.lfo);
        memcpy(o19.fx, song.fx, sizeof o19.fx);
        FILE *f = fopen(p19, "wb");
        if (f) {
            fwrite(&o19, sizeof o19, 1, f);
            fclose(f);
        }
        int def_moves = song.sp[1][SP_PPHASE] > 0 || song.sp[4][SP_SWING] > 0;
        int old_still = song_load(p19) && song.sp[2][SP_ACCENT] == o19.sp[2][SP_ACCENT];
        for (int v = 0; v < NS; v++)
            old_still &= !song.sp[v][SP_PPHASE] && !song.sp[v][SP_BPHASE] && !song.sp[v][SP_SWING] &&
                         !song.sp[v][SP_LOOSE] && !song.sp[v][SP_FEEL] && !song.sp[v][SP_COMP] &&
                         !song.sp[v][SP_BRATE] && !song.sp[v][SP_BLEN];
        song_default();
        printf("ring motion: PHASE 1 BAR turned %d in 4 bars (want 4), the bow ring %d, back at START %d (1: %d); "
               "SWING onsets on the grid / half a step late: straight %.0f/%.0f, swung %.0f/%.0f (1: %d); the default song moves %d, a JDR19 song "
               "still %d: %d\n", turned, bow_still, back, phase_ok, gap_even[0], gap_odd[0], gap_even[1], gap_odd[1],
               swing_ok, def_moves, old_still, phase_ok && swing_ok && def_moves && old_still);
    }

    /* the rings together: COMP (string 2 avoids or fills string 1's pulses, in the lanes and in what
     * plays), the bow ring on its own rate, B LENGTH, the LFOs on the rings, the stick's scrub */
    {
        song_default();
        song.gp[GP_CHANGES] = 0, song.gp[GP_BPM] = 120;
        for (int l = 0; l < NLFO; l++)
            song.lfo[l][LP_DEPTH] = 0;
        for (int v = 0; v < NS; v++) {
            int *P = song.sp[v];
            P[SP_PPHASE] = P[SP_BPHASE] = P[SP_SWING] = P[SP_LOOSE] = 0, P[SP_PCHANCE] = P[SP_BCHANCE] = 100;
        }
        int *A = song.sp[0], *B = song.sp[1];
        A[SP_PON] = 1, A[SP_PSTEPS] = 8, A[SP_PPULSES] = 3, A[SP_PROT] = 0, A[SP_RATE] = 1; /* E(3,8) on 1/8 */
        B[SP_PON] = 1, B[SP_PSTEPS] = 8, B[SP_PPULSES] = 5, B[SP_PROT] = 0, B[SP_RATE] = 1; /* E(5,8) */
        song.on[0] = song.on[1] = 1;
        engine_init(RATE);
        int both = 0, b_off = 0, b_avoid = 0, b_fill = 0, b_left_out = 0, together = 0;
        for (int c = 0; c < 3; c++) {
            B[SP_COMP] = c;
            for (int64_t k = 0; k < 96; k += 12) { /* a bar of eighths */
                int a = engine_lane_hit(0, RING_PLUCK, k), b = engine_lane_hit(1, RING_PLUCK, k);
                if (c == 0)
                    b_off += b == 1, both += a == 1 && b == 1;
                if (c == 1)
                    b_avoid += b == 1, b_left_out += b == 2, together += a == 1 && b == 1;
                if (c == 2)
                    b_fill += b == 1, together += a == 1 && b == 1;
            }
        }
        /* E(3,8) and E(5,8) from step 0 share 3 pulses: AVOID keeps 2 of 5, FILL plays the 5 gaps */
        int comp_ok = b_off == 5 && both > 0 && b_avoid == 5 - both && b_left_out == both && b_fill == 5 && together == 0;
        /* and in what plays: string 2's plucks over 2 bars, counted by its ring's flashes (pluck counts) */
        int played[3] = {0, 0, 0};
        for (int c = 0; c < 3; c++) {
            B[SP_COMP] = c;
            engine_init(RATE);
            engine_set_playing(1);
            float was = 0.f;
            for (int i = 0; i < 4000; i++) { /* 4 s: 2 bars at 120 */
                engine_render(pcm, RATE / 1000);
                float fl = live.flash[1][RING_PLUCK];
                played[c] += fl > was + 0.5f;
                was = fl;
            }
            engine_set_playing(0);
        }
        int play_ok = played[0] == 10 && played[1] == 2 * (5 - both) && played[2] == 10;
        B[SP_COMP] = 0;

        /* the bow ring on its own rate: 1/4T against the pluck's 1/8, 6 steps a bar against 8 */
        B[SP_BON] = 1, B[SP_BSTEPS] = 16, B[SP_BPULSES] = 4, B[SP_BRATE] = 9 + 1; /* rate 9: 1/4T */
        engine_init(RATE);
        engine_set_playing(1);
        int pl = -1, bl = -1, p_steps = 0, b_steps = 0;
        for (int i = 0; i < 2000; i++) { /* a bar */
            engine_render(pcm, RATE / 1000);
            p_steps += live.step[1][RING_PLUCK] != pl, pl = live.step[1][RING_PLUCK];
            b_steps += live.step[1][RING_BOW] != bl, bl = live.step[1][RING_BOW];
        }
        engine_set_playing(0);
        int own_ok = engine_ring_rate(1, RING_BOW) == 9 && engine_ring_rate(1, RING_PLUCK) == 1 && p_steps >= 8 &&
                     p_steps <= 9 && b_steps >= 6 && b_steps <= 7;
        B[SP_BRATE] = 0;

        /* B LENGTH: a bow pulse on every 4th 1/8 step; the share of the time the bow is open */
        float open_share[3];
        static const int lens[3] = {0, 1, 5}; /* STEP, 1/4 STEP, 3 STEPS */
        for (int t = 0; t < 3; t++) {
            B[SP_BSTEPS] = 4, B[SP_BPULSES] = 1, B[SP_BROT] = 0, B[SP_BLEN] = lens[t];
            engine_init(RATE);
            engine_set_playing(1);
            int open = 0, n = 0;
            for (int i = 0; i < 4000; i++) {
                engine_render(pcm, RATE / 1000);
                if (i > 100)
                    open += live.bow_env[1] > 0.5f, n++;
            }
            engine_set_playing(0);
            open_share[t] = (float)open / n;
        }
        int len_ok = open_share[1] < open_share[0] - 0.05f && open_share[2] > open_share[0] + 0.2f;
        B[SP_BLEN] = 0, B[SP_BON] = 0;

        /* the LFOs on the rings: PULSES and ROTATE move them while it plays */
        song.lfo[0][LP_TARGET] = LT_PULSES, song.lfo[0][LP_DEPTH] = 100, song.lfo[0][LP_RATE] = 2; /* (1 BAR: the rings look at it on their steps) */
        song.lfo[1][LP_TARGET] = LT_ROTATE, song.lfo[1][LP_DEPTH] = 100, song.lfo[1][LP_RATE] = 2;
        engine_init(RATE);
        engine_set_playing(1);
        int pm_lo = 0, pm_hi = 0, rm_moved = 0;
        for (int i = 0; i < 4000; i++) {
            engine_render(pcm, RATE / 1000);
            pm_lo |= live.pulse_mod[1][RING_PLUCK] < 0, pm_hi |= live.pulse_mod[1][RING_PLUCK] > 0;
            rm_moved |= live.rot_mod[1][RING_PLUCK] != 0;
        }
        engine_set_playing(0);
        int lfo_ok = pm_lo && pm_hi && rm_moved;
        song.lfo[0][LP_DEPTH] = song.lfo[1][LP_DEPTH] = 0;
        engine_init(RATE);

        /* the stick's scrub: the ring turned 2 steps on while held, back when let go */
        int before[8], scrubbed[8], after[8], shift_ok = 1;
        for (int i = 0; i < 8; i++)
            before[i] = engine_lane_hit(0, RING_PLUCK, i * 12);
        engine_scrub(0, RING_PLUCK, 2);
        for (int i = 0; i < 8; i++)
            scrubbed[i] = engine_lane_hit(0, RING_PLUCK, i * 12);
        engine_scrub(0, RING_PLUCK, 0);
        for (int i = 0; i < 8; i++) {
            after[i] = engine_lane_hit(0, RING_PLUCK, i * 12);
            shift_ok &= scrubbed[(i + 2) % 8] == before[i] && after[i] == before[i];
        }
        song_default();
        printf("rings together: COMP lanes OFF %d, shared %d, AVOID %d (out %d), FILL %d, together %d (1: %d); "
               "played OFF/AVOID/FILL %d/%d/%d (1: %d); bow on its own rate %d steps to %d (1: %d); B LENGTH open "
               "STEP %.2f 1/4 %.2f 3 STEPS %.2f (1: %d); LFO pulses -%d +%d rotate %d (1: %d); scrub %d: %d\n",
               b_off, both, b_avoid, b_left_out, b_fill, together, comp_ok, played[0], played[1], played[2], play_ok,
               b_steps, p_steps, own_ok, open_share[0], open_share[1], open_share[2], len_ok, pm_lo, pm_hi, rm_moved,
               lfo_ok, shift_ok, comp_ok && play_ok && own_ok && len_ok && lfo_ok && shift_ok);
    }

    /* sympathetic strings: each tuning, and how much they add */
    for (int t = -1; t < NSTUNE; t++) {
        static const char *const tn[NSTUNE] = {"SCALE", "CHORD", "CHORD+", "DRONE", "FIFTHS"};
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_SCOUNT] = t < 0 ? 0 : 7;
        song.fx[FX_STUNE] = t < 0 ? 0 : t;
        double r = 0, sm = 0;
        for (int i = 0; i < 6; i++) {
            engine_render(pcm, RATE);
            if (i >= 2)
                r += rms_of(pcm, 0, RATE) / 4, sm += live.symp_meter / 4;
        }
        printf("symp %-6s: rms %.0f, symp peak %.3f, tuned:", t < 0 ? "OFF" : tn[t], r, sm);
        for (int k = 0; t >= 0 && k < 7; k++) {
            char nm[16];
            engine_degree_name(engine_symp_degree(k), nm, sizeof nm);
            printf(" %s", nm);
        }
        printf("\n");
    }
    /* CHORD tuning follows a chord change */
    {
        song_default();
        song.fx[FX_SCOUNT] = 6;
        engine_init(RATE);
        engine_set_playing(1);
        engine_render(pcm, RATE / 10);
        engine_next_chord();
        engine_render(pcm, RATE / 10);
        printf("symp after a change to [%s]:", engine_chord_name());
        for (int k = 0; k < 6; k++) {
            char nm[16];
            engine_degree_name(engine_symp_degree(k), nm, sizeof nm);
            printf(" %s", nm);
        }
        printf("\n");
    }
    /* MOTION 0 vs 100 (root steps), EVOLVE 100 (rhythm nudges per change) */
    for (int mo = 0; mo <= 100; mo += 100) {
        song_default();
        song.gp[GP_MOTION] = mo;
        song.gp[GP_EVOLVE] = 100;
        int before[NS][NSP];
        memcpy(before, song.sp, sizeof before);
        printf("MOTION %3d:", mo);
        for (int i = 0; i < 10; i++) {
            engine_next_chord();
            printf(" %s", engine_chord_name());
        }
        int nudged = 0;
        for (int s = 0; s < NS; s++)
            for (int p = SP_PON; p <= SP_BROT; p++)
                nudged += before[s][p] != song.sp[s][p];
        printf("  (EVOLVE 100: %d ring settings changed)\n", nudged);
    }

    /* progressions: eight changes in each scale */
    for (int sc = 0; sc < engine_nscales(); sc++) {
        song_default();
        engine_set_scale(sc);
        printf("%-10s:", engine_scale_name(sc));
        for (int i = 0; i < 8; i++) {
            engine_next_chord();
            printf(" [%s]", engine_chord_name());
        }
        printf("\n            last voicing:");
        for (int s = 0; s < NS; s++) {
            char nm[16];
            engine_degree_name(song.sp[s][SP_NOTE], nm, sizeof nm);
            printf(" %s", nm);
        }
        printf("\n");
    }

    /* binaural: left and right drift in and out of phase at the beat; count
     * the sign flips of their correlation in 50 ms windows (two a beat).
     * Indices into the beat table: 0.5 Hz, 4 Hz, 8 Hz */
    static const int beat_idx[3] = {4, 12, 21};
    static const double beat_want[3] = {0.5, 4.0, 8.0};
    for (int k = 0; k < 3; k++) {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_SCOUNT] = 0;
        song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        song.fx[FX_BINBEAT] = beat_idx[k];
        song.lfo[0][LP_DEPTH] = 0;
        song.gp[GP_DRIFT] = 0;
        for (int s = 0; s < NS; s++)
            song.on[s] = s == 2, song.sp[s][SP_PON] = 0, song.sp[s][SP_PAN] = 0;
        engine_render(pcm, RATE * 2);
        int secs8 = 8;
        engine_render(pcm, RATE * secs8);
        /* the beat lives below 1 kHz (only that part is shifted): lowpass both ears */
        static float lo[2][RATE * 8];
        float a0 = 0, a1 = 0, b0 = 0, b1 = 0, lk = 1.f - expf(-6.2831853f * 600.f / RATE);
        for (int i = 0; i < RATE * secs8; i++) {
            a0 += (pcm[2 * i] - a0) * lk, a1 += (a0 - a1) * lk;
            b0 += (pcm[2 * i + 1] - b0) * lk, b1 += (b0 - b1) * lk;
            lo[0][i] = a1, lo[1][i] = b1;
        }
        int flips = 0, prev = 0;
        for (int w = 0; w + 2400 <= RATE * secs8; w += 1200) {
            double c = 0;
            for (int i = w; i < w + 2400; i++)
                c += (double)lo[0][i] * lo[1][i];
            int sg = c > 0 ? 1 : -1;
            if (prev && sg != prev)
                flips++;
            prev = sg;
        }
        printf("binaural %.1f Hz: L/R correlation flips %.1f per s (want about %.1f)\n", beat_want[k], flips / (double)secs8,
               beat_want[k] * 2);
    }
    /* OMBAK: both ears beat together (no flips between them), and the low
     * end swells and fades at the beat rate, 4 Hz here */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_SCOUNT] = 0;
        song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        song.fx[FX_BINBEAT] = 12; /* 4 Hz */
        song.fx[FX_BINLOCK] = BIN_OMBAK;
        song.lfo[0][LP_DEPTH] = 0;
        song.gp[GP_DRIFT] = 0;
        for (int s = 0; s < NS; s++)
            song.on[s] = s == 2, song.sp[s][SP_PON] = 0, song.sp[s][SP_PAN] = 0;
        engine_render(pcm, RATE * 2);
        engine_render(pcm, RATE * 4);
        float a0 = 0, a1 = 0, b0 = 0, b1 = 0, lk = 1.f - expf(-6.2831853f * 600.f / RATE);
        static float env[RATE * 4 / 240];
        int flips = 0, prev = 0, ne = 0;
        double c = 0, e = 0;
        for (int i = 0; i < RATE * 4; i++) {
            a0 += (pcm[2 * i] - a0) * lk, a1 += (a0 - a1) * lk;
            b0 += (pcm[2 * i + 1] - b0) * lk, b1 += (b0 - b1) * lk;
            c += (double)a1 * b1;
            e += (double)a1 * a1;
            if ((i + 1) % 240 == 0) { /* 5 ms windows */
                int sg = c > 0 ? 1 : -1;
                if (prev && sg != prev && fabs(c) > 1e3)
                    flips++;
                prev = sg;
                env[ne++] = (float)sqrt(e / 240);
                c = e = 0;
            }
        }
        /* the swell's period: where the envelope best matches itself, 1.3 .. 20 Hz */
        double mean = 0;
        for (int i = 0; i < ne; i++)
            mean += env[i] / ne;
        /* the envelope's self-match falls from lag 0 and rises again at the
         * period: skip to where it first goes below zero, then take the peak */
        static double cc[160];
        for (int lag = 1; lag < 160; lag++) {
            cc[lag] = 0;
            for (int i = 0; i + lag < ne; i++)
                cc[lag] += (env[i] - mean) * (env[i + lag] - mean);
            cc[lag] /= ne - lag;
        }
        int start = 1, best = 0;
        while (start < 159 && cc[start] > 0)
            start++;
        double bestc = -1e30;
        for (int lag = start; lag < 160; lag++)
            if (cc[lag] > bestc)
                bestc = cc[lag], best = lag;
        double lagf = best; /* between the lags: the peak of a parabola through the three around it */
        if (best > 1 && best < 159) {
            double den = cc[best - 1] - 2 * cc[best] + cc[best + 1];
            if (den < 0)
                lagf += 0.5 * (cc[best - 1] - cc[best + 1]) / den;
        }
        double swell_hz = best ? RATE / 240.0 / lagf : 0;
        printf("ombak 4 Hz: L/R flips %d (want 0), swells %.1f per s (want about 4: %d)\n", flips, swell_hz,
               fabs(swell_hz - 4.0) < 0.25);
    }
    /* the Balinese gong kebyar profiles: each degree where Toth put it */
    {
        static const char *const bal[3] = {"BEGBEG", "SEDANG", "TIRUS"};
        static const float want[3][5] = {{0, 120, 234, 666, 747}, {0, 136, 291, 670, 804}, {0, 197, 377, 724, 828}};
        int ok = 0;
        song_default();
        for (int b = 0; b < 3; b++)
            for (int sc = 0; sc < engine_nscales(); sc++)
                if (!strcmp(engine_scale_name(sc), bal[b])) {
                    engine_set_scale(sc);
                    int good = engine_scale_n() == 5;
                    for (int i = 0; i < 5 && good; i++)
                        good = fabsf(engine_scale_cents(i) - want[b][i]) < 0.5f;
                    ok += good;
                }
        printf("balinese tunings: %d/3 profiles in place\n", ok);
    }
    /* a journey starts from alpha: ALPHA to THETA begins at 10 Hz */
    song_default();
    engine_init(RATE);
    engine_set_playing(1);
    song.fx[FX_BINBEAT] = 16;
    song.fx[FX_BINLOCK] = 2;
    engine_render(pcm, RATE);
    printf("binaural journey A>T: beat now %.2f Hz (starts at 10)\n", live.bin_hz);

    /* HARM: string 1 (A2) touched at 1/2 sounds an octave up: the waveform
     * repeats every half period */
    for (int h = 0; h <= 1; h++) {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_SCOUNT] = 0;
        song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        song.fx[FX_BODY] = 0;
        song.lfo[0][LP_DEPTH] = 0;
        song.gp[GP_DRIFT] = 0;
        for (int s = 0; s < NS; s++)
            song.on[s] = s == 0, song.sp[s][SP_PON] = 0;
        song.sp[0][SP_HARM] = h;
        song.sp[0][SP_BOW] = 60;
        engine_render(pcm, RATE * 3);
        int T = RATE / 110;
        double c0 = 0, ch = 0, cf = 0;
        for (int i = RATE; i < RATE * 2; i++) {
            c0 += (double)pcm[2 * i] * pcm[2 * i];
            ch += (double)pcm[2 * i] * pcm[2 * (i + T / 2)];
            cf += (double)pcm[2 * i] * pcm[2 * (i + T)];
        }
        printf("HARM %s: correlation at half a period %.2f, at a period %.2f\n", h ? "2ND" : "OFF", ch / c0, cf / c0);
    }

    /* chance: string 1 E(4,4) at 1/4 with 50%% chance plucks about half the time */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.sp[0][SP_PPULSES] = 4;
        song.sp[0][SP_PCHANCE] = 50;
        int hits = 0;
        float last = 0;
        int blocks = (int)(64 * 60.0 / song.gp[GP_BPM] * 100); /* 64 beats */
        for (int i = 0; i < blocks; i++) {
            engine_render(pcm, RATE / 100);
            if (live.flash[0][0] > last + 0.3f)
                hits++;
            last = live.flash[0][0];
        }
        printf("chance 50%%: %d plucks of 64 pulses\n", hits);
    }

    /* RELATE: how many notes each chord keeps from the one before */
    for (int rel = 0; rel <= 2; rel++) {
        song_default();
        song.gp[GP_RELATE] = rel;
        int kept = 0, changes = 40;
        for (int i = 0; i < changes; i++) {
            int before[NS], n = engine_scale_n();
            for (int s = 0; s < NS; s++)
                before[s] = ((song.sp[s][SP_NOTE] % n) + n) % n;
            engine_next_chord();
            int common = 0;
            for (int a = 0; a < NS; a++) {
                int pc = ((song.sp[a][SP_NOTE] % n) + n) % n, seen = 0;
                for (int b = 0; b < a; b++)
                    seen |= ((song.sp[b][SP_NOTE] % n) + n) % n == pc;
                if (seen)
                    continue;
                for (int b = 0; b < NS; b++)
                    if (before[b] == pc) {
                        common++;
                        break;
                    }
            }
            kept += common;
        }
        printf("RELATE %d: on average %.2f notes kept per change\n", rel, kept / 40.0);
    }

    /* string GATE: with the bow ring breathing, GATE 100 makes the string's
     * level follow it */
    for (int g = 0; g <= 100; g += 100) {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_SCOUNT] = 0;
        song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        for (int s = 0; s < NS; s++)
            song.on[s] = s == 4, song.sp[s][SP_PON] = 0;
        song.sp[4][SP_BCHANCE] = 100;
        song.sp[4][SP_GATE] = g;
        engine_render(pcm, RATE * 3);
        engine_render(pcm, RATE * 3);
        double lo = 1e9, hi = 0;
        for (int i = 0; i + 2400 <= RATE * 3; i += 2400) {
            double r = rms_of(pcm, i, 2400);
            lo = r < lo ? r : lo;
            hi = r > hi ? r : hi;
        }
        printf("string gate %3d: 50 ms rms ranges %.0f .. %.0f\n", g, lo, hi);
    }

    /* wifi sync: a leader at 128 BPM 5.3 steps ahead; lock tempo and phase */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_SYNC] = SYNC_AUTO;
        sync_core_init(wifi_clock(), 0x80000000u);
        uint8_t pkt[SYNC_PKT_LEN];
        uint64_t t = 0;
        double lpos = 5.3, lbpm = 128.0, err = 0;
        for (int i = 0; i < 400; i++) {
            if (i % 10 == 0) {
                memcpy(pkt, "HI5S", 4);
                pkt[4] = 1, pkt[5] = 1, pkt[6] = SYNC_AUTO, pkt[7] = 0;
                uint32_t id = 7;
                memcpy(pkt + 8, &id, 4);
                float b = (float)lbpm;
                memcpy(pkt + 12, &b, 4);
                double wire = lpos + SYNC_WIRE_LEAD_US * lbpm / 15e6; /* a current unit's position on the wire */
                memcpy(pkt + 16, &wire, 8);
                memcpy(pkt + 24, &t, 8);
                sync_handle_packet(pkt, SYNC_PKT_MIN, t);
            }
            engine_render(pcm, RATE / 100);
            lpos += lbpm / 60.0 * 4.0 * 0.01;
            t += 10000;
            if (i == 399) {
                err = fmod(lpos - engine_position(), 16.0);
                if (err > 8)
                    err -= 16;
                if (err <= -8)
                    err += 16;
            }
        }
        const SyncStatus *ss = sync_status();
        printf("sync: bpm=%.1f peers=%d leader=%d phase err after 4 s = %.3f steps\n", engine_bpm(), ss->peers,
               ss->following, err);
        engine_set_rate(1.0);
    }

    /* wifi sync timing over a slow, uneven network */
    {
        double mean, worst;
        float delay;
        sim_sync(1, &mean, &worst, &delay);
        printf("sync timing: packets 3-43 ms late, read every 33 ms -> off by %.2f ms on average, %.2f at worst, "
               "trip measured %.1f ms (want under 1 and 2: %d)\n",
               mean, worst, delay, mean < 1.0 && worst < 2.0);
        sim_sync(0, &mean, &worst, &delay);
        printf("sync timing, a leader without echo: off by %.2f ms on average (want under 6: %d)\n", mean, mean < 6.0);
    }

    /* pops: in 5 ms windows, the share of energy far above the master
     * lowpass, which only clipping or steps make; and full-scale samples */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        int n = 20 * RATE, worst_i = 0, bad = 0, full = 0;
        double worst = 0;
        int16_t *p = malloc(sizeof(int16_t) * 2 * n);
        for (int i = 0; i < n; i += 1024)
            engine_render(p + 2 * i, n - i < 1024 ? n - i : 1024);
        for (int w = RATE; w + 240 < n; w += 240) {
            double e = 0, h = 0;
            for (int i = w; i < w + 240; i++) {
                double d = p[2 * i] - 3.0 * p[2 * i - 2] + 3.0 * p[2 * i - 4] - p[2 * i - 6];
                e += (double)p[2 * i] * p[2 * i];
                h += d * d;
            }
            if (e < 240 * 1e4)
                continue;
            if (h / e > worst)
                worst = h / e, worst_i = w;
            bad += h / e > 0.05;
        }
        for (int i = 0; i < n; i++)
            full += abs(p[2 * i]) > 31500;
        printf("pops: worst window %.3f at %.2f s (want < 0.5), %d windows over 0.05, %d full-scale samples (want 0)\n", worst,
               (double)worst_i / RATE, bad, full);
        /* mute: string 1 alone (no sympathetic strings), muted, must fade to silence */
        song.fx[FX_SCOUNT] = 0;
        for (int s = 1; s < NS; s++)
            song.on[s] = 0;
        song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        engine_init(RATE); /* no reverb tail left from before */
        engine_render(p, RATE);
        double before = rms_of(p, RATE / 2, RATE / 2);
        song.on[0] = 0;
        engine_render(p, RATE / 2);
        printf("mute: string 1 rms %.0f, 0.4 s after muting %.0f (want 0)\n", before, rms_of(p, RATE * 2 / 5, RATE / 10));
        free(p);
    }

    /* WIND: every exciter in every material, three octaves: in tune within 25 cents */
    {
        static const char *const exn[NEXCITE] = {"LIP", "REED", "DOUBLE", "FLUTE", "FREE", "RECORDER", "BANSURI"};
        for (int ex = 0; ex < NEXCITE; ex++) {
            int ok = 0, tot = 0;
            double worst = 0, lvl = 0;
            for (int mat = 0; mat < NMATERIAL; mat++)
                for (int note = -7; note <= 7; note += 7) {
                    solo(ENG_WIND, ex, mat, note, 50);
                    engine_render(pcm, RATE * 3);
                    engine_render(pcm, RATE);
                    double want = 110.0 * pow(2.0, note / 7.0) * (ex >= EX_FLUTE && ex != EX_FREE ? 2 : 1);
                    double c = 1200 * log2(hz_yin(pcm, RATE / 4, RATE / 4) / want);
                    tot++;
                    ok += fabs(c) < 25;
                    if (fabs(c) >= 25 && getenv("JD_DEBUG"))
                        printf("  off: %s mat %d note %d: %+.0f c\n", exn[ex], mat, note, c);
                    if (fabs(c) > fabs(worst))
                        worst = c;
                    lvl += rms_of(pcm, 0, RATE) / 12;
                }
            printf("wind %-8s: %2d/%d in tune (worst %+.0f cents), rms %.0f\n", exn[ex], ok, tot, worst, lvl);
        }
        /* overblowing by hand (R1 with L1 held): a flute jumps an octave, a reed a twelfth */
        static const int obx[2] = {EX_FLUTE, EX_REED};
        for (int k = 0; k < 2; k++) {
            solo(ENG_WIND, obx[k], MAT_WOOD, 0, 50);
            engine_render(pcm, RATE * 2);
            double f0 = hz_yin(pcm, RATE, RATE / 4);
            engine_bow(2, 1);
            engine_overblow(2, 1);
            engine_render(pcm, RATE * 2);
            double f1 = hz_yin(pcm, RATE, RATE / 4);
            engine_overblow(2, 0);
            engine_bow(2, 0);
            printf("overblow %s: %.1f Hz -> %.1f Hz (x%.2f, want x%d)\n", exn[obx[k]], f0, f1, f1 / f0, k ? 3 : 2);
        }
        /* the same combination on a string touches the 2nd harmonic */
        solo(ENG_STRINGS, 0, 0, 0, 0);
        engine_bow(2, 1);
        engine_render(pcm, RATE * 2);
        double a0 = hz_yin(pcm, RATE, RATE / 4);
        engine_overblow(2, 1);
        engine_render(pcm, RATE * 2);
        double a1 = hz_yin(pcm, RATE, RATE / 4);
        engine_bow(2, 0);
        engine_overblow(2, 0);
        printf("string harmonic by hand: %.1f Hz -> %.1f Hz (want x2)\n", a0, a1);
    }

    /* STRUCK: the pitched models in tune; a drum dies sooner than a gong; a
     * bowed bowl and cymbal sing steadily; a hard mallet brighter than a
     * soft one; a touch (L1 + R1) moves the struck pitch up */
    {
        static const int pitched[7] = {PC_GENDER, PC_GONG, PC_BOWL, PC_HANDPAN, PC_STEELPAN, PC_TONGUE, PC_DRUM};
        int ok = 0;
        double worst = 0;
        for (int k = 0; k < 7; k++) {
            solo(ENG_STRINGS, 0, 0, 0, 0);
            for (int v = 0; v < NS; v++)
                song.sp[v][SP_VOICE] = VOICE_PERC(pitched[k]);
            engine_render(pcm, RATE / 2);
            engine_pluck(2);
            engine_render(pcm, RATE / 2);
            double c = 1200 * log2(hz_yin(pcm, RATE / 10, RATE / 4) / 110.0);
            ok += fabs(c) < 25;
            if (fabs(c) >= 25 && getenv("JD_DEBUG"))
                printf("  off: struck model %d: %+.0f c\n", pitched[k], c);
            if (fabs(c) > fabs(worst))
                worst = c;
        }
        float ring[2];
        static const int rp[2] = {PC_DRUM, PC_GONG};
        for (int k = 0; k < 2; k++) {
            solo(ENG_STRINGS, 0, 0, 0, 0);
            for (int v = 0; v < NS; v++)
                song.sp[v][SP_VOICE] = VOICE_PERC(rp[k]);
            engine_render(pcm, RATE / 2);
            engine_pluck(2);
            engine_render(pcm, RATE * 2 - 2048);
            engine_render(pcm, 2048); /* the meter holds a render's peak: read the last moments */
            ring[k] = live.meter[2];
        }
        float sing[2][2];
        static const int bp[2] = {PC_BOWL, PC_CYMBAL};
        for (int k = 0; k < 2; k++) {
            solo(ENG_STRINGS, 0, 0, 0, 70);
            for (int v = 0; v < NS; v++)
                song.sp[v][SP_VOICE] = VOICE_PERC(bp[k]);
            engine_render(pcm, RATE * 3);
            engine_render(pcm, 2048);
            sing[k][0] = live.meter[2];
            engine_render(pcm, RATE * 3);
            engine_render(pcm, 2048);
            sing[k][1] = live.meter[2];
        }
        double hf[2];
        for (int k = 0; k < 2; k++) {
            solo(ENG_STRINGS, 0, 0, 0, 0);
            for (int v = 0; v < NS; v++)
                song.sp[v][SP_VOICE] = VOICE_PERC(PC_GENDER), song.sp[v][SP_BRIGHT] = k ? 95 : 5;
            engine_render(pcm, RATE / 2);
            engine_pluck(2);
            engine_render(pcm, RATE / 5);
            double e = 0, h = 0;
            for (int i = 600; i < RATE / 10; i++) {
                double d = pcm[2 * i] - 2.0 * pcm[2 * i - 2] + pcm[2 * i - 4];
                e += (double)pcm[2 * i] * pcm[2 * i];
                h += d * d;
            }
            hf[k] = h / (e + 1);
        }
        solo(ENG_STRINGS, 0, 0, 0, 70);
        for (int v = 0; v < NS; v++)
            song.sp[v][SP_VOICE] = VOICE_PERC(PC_BOWL);
        engine_render(pcm, RATE * 3);
        double t0 = hz_yin(pcm, RATE, RATE / 4);
        engine_overblow(2, 1);
        engine_render(pcm, RATE * 3);
        double t1 = hz_yin(pcm, RATE * 2, RATE / 4);
        engine_overblow(2, 0);
        /* a metal drone: RING at the top, the gender still near full 20 s on */
        solo(ENG_STRINGS, 0, 0, 0, 0);
        for (int v = 0; v < NS; v++)
            song.sp[v][SP_VOICE] = VOICE_PERC(PC_GENDER), song.sp[v][SP_DECAY] = 100;
        engine_render(pcm, RATE / 2);
        engine_pluck(2);
        engine_render(pcm, RATE - 2048);
        engine_render(pcm, 2048);
        float d1 = live.meter[2];
        for (int i = 0; i < 19; i++)
            engine_render(pcm, RATE);
        engine_render(pcm, 2048);
        float d20 = live.meter[2];
        /* the unearthly bodies: each sounds, stays finite, CHORD and ALIEN at their note */
        int alive = 0;
        double fc = 0, fa = 0;
        for (int k = PC_GLASS; k <= PC_ALIEN; k++) {
            solo(ENG_STRINGS, 0, 0, 0, 0);
            for (int v = 0; v < NS; v++)
                song.sp[v][SP_VOICE] = VOICE_PERC(k);
            engine_render(pcm, RATE / 2);
            engine_pluck(2);
            engine_render(pcm, RATE);
            double r = rms_of(pcm, RATE / 10, RATE / 4);
            alive += r > 200 && r == r;
            if (k == PC_CHORD)
                fc = hz_yin(pcm, RATE / 10, RATE / 4);
            if (k == PC_ALIEN)
                fa = hz_yin(pcm, RATE / 10, RATE / 4);
        }
        /* the body's limiter: strike after strike on a droning bowl levels off
         * (without it, ten minutes of ring would let forty strikes pile up) */
        solo(ENG_STRINGS, 0, 0, 0, 0);
        for (int v = 0; v < NS; v++)
            song.sp[v][SP_VOICE] = VOICE_PERC(PC_BOWL), song.sp[v][SP_DECAY] = 100;
        float early = 0, late = 0;
        for (int i = 0; i < 40; i++) {
            engine_pluck(2);
            engine_render(pcm, RATE / 8);
            if (i >= 5 && i < 10)
                early = fmaxf(early, live.meter[2]);
            if (i >= 30)
                late = fmaxf(late, live.meter[2]);
        }
        printf("struck limiter: strikes 5-10 reach %.2f, strikes 30-40 %.2f (want it levelled off: %d)\n", early, late,
               late < 1.25f * early);
        printf("metal drone: RING DRONE, level after 1 s %.3f, after 20 s %.3f (want over 70%%: %d); beyond: %d/3 sound, "
               "CHORD %.1f Hz, ALIEN %.1f Hz\n", d1, d20, d20 > 0.7f * d1, alive, fc, fa);
        printf("struck: %d/7 pitched models in tune (worst %+.0f cents); ring after 2 s drum %.3f, gong %.3f; bowed bowl %.3f -> %.3f, "
               "cymbal %.3f -> %.3f; mallet soft %.3g hard %.3g; bowl touched %.0f -> %.0f Hz\n",
               ok, worst, ring[0], ring[1], sing[0][0], sing[0][1], sing[1][0], sing[1][1], hf[0], hf[1], t0, t1);
        printf("struck checks: tune %d, drum shorter %d, bowl sings %d, cymbal sings %d, hard brighter %d, touch higher %d\n",
               ok == 7, ring[0] < 0.3f * ring[1], sing[0][1] > 0.01f && sing[0][1] > 0.6f * sing[0][0],
               sing[1][1] > 0.01f && sing[1][1] > 0.6f * sing[1][0], hf[1] > hf[0], t1 > 1.5 * t0);
    }

    /* SUNG: in tune over three octaves on every vowel; EE's 2nd formant far above OO's, and an LFO on VOWEL moves
     * it; THROAT rings the harmonic it names; RASP an octave below; REG and the falsetto; it stops, and nothing
     * extreme makes it blow up */
    {
        int ok = 0, tot = 0, over = 1, tame = 1;
        double worst = 0, pk[2] = {1e9, 0};
        for (int k = SG_BASS; k <= SG_CHOIR; k++)
            for (int note = -7; note <= 14; note += 7)
                for (int vw = 0; vw <= 100; vw += 25) {
                    sung_solo(k, note, vw);
                    engine_render(pcm, RATE);
                    engine_vout_pk[2] = 0;
                    engine_render(pcm, RATE);
                    double c = 1200 * log2(hz_yin(pcm, RATE / 4, RATE / 4) / (110.0 * pow(2.0, note / 7.0)));
                    c -= 1200 * floor(c / 1200 + 0.5); /* (a strong 2nd harmonic fools the ear by an octave) */
                    tot++, ok += fabs(c) < 25;
                    if (fabs(c) > fabs(worst))
                        worst = c;
                    pk[0] = fmin(pk[0], engine_vout_pk[2]), pk[1] = fmax(pk[1], engine_vout_pk[2]);
                }
        double bright[2], sway[2] = {1e9, 0};
        for (int k = 0; k < 2; k++) {
            sung_solo(SG_TENOR, 0, k ? 100 : 0);
            engine_render(pcm, RATE);
            engine_render(pcm, RATE);
            bright[k] = band_mag(pcm, 110, 14, 20) / band_mag(pcm, 110, 1, 8);
        }
        sung_solo(SG_TENOR, 0, 50);
        song.gp[GP_BPM] = 120;
        song.lfo[0][LP_RATE] = 2, song.lfo[0][LP_SHAPE] = SH_TRI, song.lfo[0][LP_TARGET] = LT_VOWEL, song.lfo[0][LP_DEPTH] = 100;
        engine_render(pcm, RATE);
        for (int i = 0; i < 16; i++) {
            engine_render(pcm, RATE);
            double b = band_mag(pcm, 110, 14, 20) / band_mag(pcm, 110, 1, 8);
            sway[0] = fmin(sway[0], b), sway[1] = fmax(sway[1], b);
        }
        for (int vw = 0; vw <= 100; vw += 25) {
            sung_solo(SG_THROAT, 0, vw);
            engine_render(pcm, RATE);
            engine_render(pcm, RATE);
            int n = sung_overtone(vw / 100.f, 110.f), top = 0;
            char nm[16];
            sparam_format(2, SP_POS, nm, sizeof nm);
            for (int h = 1; h <= 20; h++)
                if (!top || band_mag(pcm, 110, h, h) > band_mag(pcm, 110, top, top))
                    top = h;
            over &= top == n && atoi(nm) == n;
        }
        sung_solo(SG_BASS, 0, 50);
        engine_render(pcm, RATE);
        engine_render(pcm, RATE);
        double below[2] = {band_mag(pcm, 55, 1, 1) + band_mag(pcm, 55, 3, 3) + band_mag(pcm, 55, 9, 9), 0};
        song.sp[2][SP_BUZZ] = 100;
        engine_render(pcm, RATE);
        engine_render(pcm, RATE);
        below[1] = band_mag(pcm, 55, 1, 1) + band_mag(pcm, 55, 3, 3) + band_mag(pcm, 55, 9, 9);
        song.sp[2][SP_BUZZ] = 0;
        engine_bow(2, 1), engine_overblow(2, 1);
        engine_render(pcm, RATE);
        engine_render(pcm, RATE);
        double high = hz_yin(pcm, RATE / 4, RATE / 4);
        engine_bow(2, 0), engine_overblow(2, 0);
        /* a syllable: with no breath of its own, only the pluck sings, and dies away */
        sung_solo(SG_CHOIR, 0, 50);
        song.sp[2][SP_BOW] = 0;
        engine_render(pcm, RATE);
        engine_render(pcm, RATE);
        double none = rms_of(pcm, 0, RATE / 2);
        engine_pluck(2);
        engine_render(pcm, RATE / 4);
        double sang = rms_of(pcm, RATE / 20, RATE / 5);
        for (int i = 0; i < 3; i++)
            engine_render(pcm, RATE);
        double gone = rms_of(pcm, 0, RATE / 2);
        for (int k = 0; k < NSUNG; k++) {
            sung_solo(k, 24, 100);
            song.gp[GP_ROOT] = 72;
            for (int p = SP_BOW; p <= SP_BUZZ; p++)
                song.sp[2][p] = 100;
            song.sp[2][SP_HARM] = 4;
            for (int i = 0; i < 20; i++) {
                song.sp[2][SP_POS] = i % 2 * 100, song.sp[2][SP_NOTE] = i % 3 ? 24 : -24;
                engine_hammer(2);
                engine_vout_pk[2] = 0;
                engine_render(pcm, RATE / 8);
                tame &= engine_vout_pk[2] < 4.f && engine_vout_pk[2] > 0.f;
            }
        }
        printf("sung: %d/%d in tune (worst %+.0f cents), at %.2f to %.2f; EE brighter than OO %.4f %.4f, an LFO between them "
               "%.4f..%.4f; THROAT on its overtone %d; RASP below x%.0f; falsetto %.0f Hz; a syllable %.0f, before %.0f, after %.0f; tame %d "
               "(want 1: %d)\n",
               ok, tot, worst, pk[0], pk[1], bright[0], bright[1], sway[0], sway[1], over, below[1] / below[0], high, sang, none, gone, tame,
               ok == tot && pk[1] < 4 * pk[0] && bright[1] > 4 * bright[0] && sway[1] > 3 * sway[0] && over && below[1] > 5 * below[0] &&
                   fabs(high - 220) < 3 && sang > 300 && none < 5 && gone < 0.02 * sang && tame);
    }

    /* SOUND: R2 + X on a VOICE jumps a family at a time: string -> the first
     * wind -> the first struck voice -> the first sung one -> string */
    {
        song_default();
        engine_init(RATE);
        while (ui_page() != PAGE_SOUND)
            next_page(); /* PLAY -> SOUND */
        for (int i = 0; i < 12; i++)
            press(BTN_UP); /* to the top row: VOICE */
        int seq[4] = {-1, -1, -1, -1}, col = -1;
        for (int k = 0; k < 4; k++) {
            int before[NS];
            for (int v = 0; v < NS; v++)
                before[v] = song.sp[v][SP_VOICE];
            ui_button(BTN_R2, 1);
            press(BTN_X);
            ui_button(BTN_R2, 0);
            for (int v = 0; v < NS; v++)
                if (song.sp[v][SP_VOICE] != before[v])
                    col = v;
            seq[k] = col >= 0 ? song.sp[col][SP_VOICE] : -1;
            ui_tick(50);
        }
        while (ui_page() != PAGE_PLAY)
            next_page(); /* back to PLAY */
        printf("family jump: %s -> %s -> %s -> %s\n", seq[0] >= 0 ? engine_voice_name(seq[0]) : "?",
               seq[1] >= 0 ? engine_voice_name(seq[1]) : "?", seq[2] >= 0 ? engine_voice_name(seq[2]) : "?", seq[3] >= 0 ? engine_voice_name(seq[3]) : "?");
    }

    /* VOICES: A on VOICE opens the voices by kind; each is there once, heard as it is come to; B puts back what
     * was and leaves nothing to undo, A keeps it as one step; the kind left is where it was; L2 + A mutes */
    {
        static uint32_t fb[SCREEN_W * SCREEN_H];
        song_default();
        engine_init(RATE);
        ui_tick(5000);
        while (ui_page() != PAGE_SOUND)
            next_page();
        layout(PAGE_SOUND);
        for (int i = 0; i < ncell; i++)
            if (cells[i].kind == CK_S && cells[i].a == 1 && cells[i].b == SP_VOICE)
                sel_cell[PAGE_SOUND] = i;
        const Song before = song;
        int nv = 1 + NEXCITE + NPERC + NSUNG, seen[64] = {0}, all = 1, loud = 1, opened, back, kept, muted, other;
        press(BTN_A);
        opened = ui_voices_open() && !memcmp(&before, &song, sizeof before);
        for (int k = 0; k < 7; k++) {
            press(BTN_RIGHT);
            int first = song.sp[1][SP_VOICE], v = first;
            do {
                seen[v]++;
                engine_render(pcm, RATE / 10);
                ui_tick(70);
                engine_render(pcm, RATE / 4);
                loud &= rms_of(pcm, 0, RATE / 4) > 20.0;
                press(BTN_DOWN);
                v = song.sp[1][SP_VOICE];
            } while (v != first);
        }
        for (int v = 0; v < nv; v++)
            all &= seen[v] == 1;
        press(BTN_RIGHT), press(BTN_RIGHT), press(BTN_RIGHT), press(BTN_DOWN), press(BTN_DOWN); /* GONGS, BOWL */
        shot(out, "voices", fb);
        combo(BTN_START, BTN_X);
        opened &= ui_help_open();
        shot(out, "voices_help", fb);
        press(BTN_A);
        press(BTN_LEFT), press(BTN_RIGHT);
        other = song.sp[1][SP_VOICE] == VOICE_PERC(PC_BOWL);
        press(BTN_B);
        back = !ui_voices_open() && !memcmp(&before, &song, sizeof before);
        press(BTN_A), press(BTN_RIGHT), press(BTN_DOWN), press(BTN_R1), press(BTN_LEFT), press(BTN_A);
        kept = !ui_voices_open() && song.sp[1][SP_VOICE] == 1 + EX_REED && song.sp[2][SP_VOICE] == VOICE_SUNG(0);
        ui_tick(2000);
        combo(BTN_START, BTN_LEFT); /* both strings' at once */
        kept &= !memcmp(&before, &song, sizeof before);
        combo(BTN_START, BTN_RIGHT);
        kept &= song.sp[1][SP_VOICE] == 1 + EX_REED;
        combo(BTN_L2, BTN_A);
        muted = !ui_voices_open() && !song.on[2];
        while (ui_page() != PAGE_PLAY)
            next_page();
        printf("voices: opened %d, each of %d once %d and heard %d, a kind left as it was %d, B puts back %d, A keeps and undoes in one %d, "
               "L2 + A mutes %d: %d\n", opened, nv, all, loud, other, back, kept, muted,
               opened && all && loud && other && back && kept && muted);
    }

    /* RHYTHMS: START + Y on RHYTHM: ready-made rings for all five; each is its own and plays, sets rings alone, and is
     * a pattern the page could have made; B puts yours back, A keeps it as one step; a preset loading closes it */
    {
        static uint32_t fb[SCREEN_W * SCREEN_H];
        song_default();
        engine_init(RATE);
        ui_tick(5000);
        while (ui_page() != PAGE_RHYTHM)
            next_page();
        const Song before = song;
        combo(BTN_START, BTN_Y);
        int opened = ui_rhythms_open() && !memcmp(&before, &song, sizeof before), own = 1, fits = 1, rest = 1, plays = 1, together = 0, n = 0;
        static Song seen[16];
        engine_set_playing(1);
        do {
            press(BTN_DOWN);
            seen[n] = song;
            if (n == 4) { /* INTERLOCK, at once: string 5 on each 16th string 4 leaves, whatever rates played before */
                int four = 0, gaps = 0;
                for (int k = 0; k < 96; k += 6) {
                    int a = engine_lane_hit(3, RING_PLUCK, k) == 1, b = engine_lane_hit(4, RING_PLUCK, k) == 1;
                    four += a, gaps += a != b;
                }
                together = four == 10 && gaps == 16;
            }
            for (int k = 0; k < n; k++)
                own &= memcmp(seen[k].sp, song.sp, sizeof song.sp) != 0;
            Song like = song;
            int hits = 0, bows = 0;
            for (int s = 0; s < NS; s++) {
                for (int p = 0; p < NSP; p++) {
                    const ParamDef *d = sparam_def(p);
                    fits &= song.sp[s][p] >= d->min && song.sp[s][p] <= d->max;
                    if ((p >= SP_PON && p <= SP_RATE) || p == SP_PPHASE || p == SP_BPHASE || p == SP_COMP || p == SP_BRATE)
                        like.sp[s][p] = before.sp[s][p];
                }
                fits &= song.sp[s][SP_PPULSES] <= song.sp[s][SP_PSTEPS] && song.sp[s][SP_BPULSES] <= song.sp[s][SP_BSTEPS];
                for (int k = 0; k < 192 * 4; k++)
                    hits += engine_lane_hit(s, RING_PLUCK, k) == 1, bows += engine_lane_hit(s, RING_BOW, k) == 1;
            }
            rest &= !memcmp(&like, &before, sizeof like);
            engine_render(pcm, RATE);
            plays &= (hits || bows || n == 0) && rms_of(pcm, RATE / 2, RATE / 2) > 20.0;
        } while (++n < 8);
        press(BTN_DOWN);
        own &= !memcmp(seen[0].sp, song.sp, sizeof song.sp); /* round again: eight */
        for (int k = 0; k < 4; k++)
            press(BTN_DOWN);
        shot(out, "rhythms", fb);
        combo(BTN_START, BTN_X);
        shot(out, "rhythms_help", fb);
        press(BTN_A);
        press(BTN_B);
        int back = !ui_pick_open() && !memcmp(before.sp, song.sp, sizeof before.sp);
        combo(BTN_START, BTN_Y), press(BTN_UP), press(BTN_UP), press(BTN_A);
        int kept = !ui_pick_open() && !memcmp(seen[6].sp, song.sp, sizeof song.sp);
        ui_tick(2000);
        combo(BTN_START, BTN_LEFT);
        kept &= !memcmp(before.sp, song.sp, sizeof before.sp);
        combo(BTN_START, BTN_Y);
        ui_set_dir(out), preset_save(0), preset_load(0);
        int shut = !ui_pick_open();
        engine_set_playing(0);
        while (ui_page() != PAGE_PLAY)
            next_page();
        printf("rhythms: opened %d, each its own %d, in range %d, only the rings %d, all play %d, in step at once %d, B puts back %d, A keeps and undoes in "
               "one %d, a preset closes it %d: %d\n", opened, own, fits, rest, plays, together, back, kept, shut,
               opened && own && fits && rest && plays && together && back && kept && shut);
    }

    /* undertones: energy an octave and a twelfth below a 110 Hz voice */
    for (int eng = 0; eng < NENGINE; eng++)
        for (int sub = 0; sub <= 70; sub += 70) {
            solo(eng, EX_REED, MAT_WOOD, 0, 60);
            song.gp[GP_SUB] = sub;
            song.gp[GP_SUBDIV] = SUB_OCT_TWELFTH;
            engine_render(pcm, RATE * 3);
            engine_render(pcm, RATE);
            double e[3];
            static const double fq[3] = {110.0, 55.0, 110.0 / 3.0};
            for (int k = 0; k < 3; k++) {
                double w = 2 * M_PI * fq[k] / RATE, c = 2 * cos(w), s1 = 0, s2 = 0;
                for (int i = 0; i < RATE; i++) {
                    double s0 = pcm[2 * i] + c * s1 - s2;
                    s2 = s1;
                    s1 = s0;
                }
                e[k] = sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / RATE;
            }
            printf("undertones %s SUB %2d: 110 Hz %.0f, 55 Hz %.0f, 36.7 Hz %.0f\n", eng ? "WIND   " : "STRINGS", sub, e[0], e[1], e[2]);
        }

    /* presets: save YAMAN to slot 3, change, load it back, peek, clear */
    {
        char p3[512];
        Song t;
        snprintf(p3, sizeof p3, "%s/preset_03.jds", out);
        song_default();
        engine_set_scale(6);
        song_save(p3);
        engine_set_scale(11);
        int before = song.gp[GP_SCALE];
        int ok = song_load(p3);
        int peek = song_peek(p3, &t);
        printf("presets: saved YAMAN, changed to %s, loaded back -> %s (load %d, peek %d scale %d)\n", engine_scale_name(before),
               engine_scale_name(song.gp[GP_SCALE]), ok, peek, t.gp[GP_SCALE]);
    }
    /* mixed voices: one voice turned from a string into a reed while it
     * plays stays on its note; a v0.5 WIND song gives every voice its exciter */
    {
        solo(ENG_STRINGS, 0, 0, 0, 0);
        song.sp[2][SP_BOW] = 60;
        engine_render(pcm, RATE * 2);
        double fs = hz_yin(pcm, RATE, RATE / 4);
        song.sp[2][SP_VOICE] = 1 + EX_REED;
        engine_render(pcm, RATE * 3);
        double fw = hz_yin(pcm, RATE, RATE / 4), pk = 0;
        for (int i = 0; i < RATE * 3 * 2; i++)
            pk = fmax(pk, abs(pcm[i]) / 32768.0);
        song_default();
        for (int v = 0; v < NS; v++)
            song.on[v] = 1, song.sp[v][SP_VOICE] = v < 2 ? 0 : 1 + v; /* 2 strings, flute, free, recorder */
        engine_init(RATE);
        engine_set_playing(1);
        engine_render(pcm, RATE * 4);
        double rms = 0;
        for (int i = 0; i < RATE * 4 * 2; i++)
            rms += (double)pcm[i] * pcm[i];
        rms = sqrt(rms / (RATE * 8)) / 32768.0;
        struct {
            uint32_t magic;
            int on[NS], sp[NS][24], gp[27], lfo[2][NLP], fx[17]; /* 17 effect settings before AIR */
            int prog_n, prog_pos, prog_note[NPROG][NS], prog_fine[NPROG][NS];
            char prog_name[NPROG][24];
        } old;
        memset(&old, 0, sizeof old);
        old.magic = 0x4a44520bu; /* JDR11 (v0.5) */
        for (int v = 0; v < NS; v++)
            old.on[v] = 1, old.sp[v][SP_LEVEL] = 50, old.sp[v][SP_PSTEPS] = old.sp[v][SP_PPULSES] = 4;
        old.gp[GP_SCALE] = 1, old.gp[GP_ROOT] = 45, old.gp[GP_BPM] = 80;
        old.gp[GP_ENGINE] = ENG_WIND, old.gp[GP_EXCITE] = EX_DOUBLE, old.gp[GP_MATERIAL] = MAT_GLASS;
        char po[512];
        snprintf(po, sizeof po, "%s/old_wind.jds", out);
        FILE *f = fopen(po, "wb");
        fwrite(&old, sizeof old, 1, f);
        fclose(f);
        int ok = song_load(po);
        printf("mixed voices: string %.1f Hz -> reed %.1f Hz (peak %.2f); 2 strings + 3 winds rms %.3f; v0.5 WIND song load %d"
               " voices %s %s body %d (want GLASS %d)\n",
               fs, fw, pk, rms, ok, engine_voice_name(song.sp[0][SP_VOICE]), engine_voice_name(song.sp[4][SP_VOICE]),
               song.fx[FX_BTYPE], BODY_GLASS);
    }
    /* LATCH: silent until played; a pluck starts at once and keeps droning,
     * a bow swells in, played again it fades over its RELEASE (1.3 s) */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_PLAYMODE] = PLAY_LATCH;
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        song.fx[FX_SCOUNT] = 0;
        for (int v = 0; v < NS; v++)
            song.sp[v][SP_RELEASE] = 55;
        engine_render(pcm, RATE * 2);
        double quiet = rms_of(pcm, RATE, RATE);
        engine_latch(1, LATCH_PLUCK);
        engine_render(pcm, RATE / 20);
        double pk_start = rms_of(pcm, 0, RATE / 20);
        engine_render(pcm, RATE * 6);
        double held = rms_of(pcm, RATE * 5, RATE);
        engine_latch(1, LATCH_PLUCK); /* again: let go */
        engine_render(pcm, RATE * 2);
        double gone = rms_of(pcm, RATE + RATE / 2, RATE / 2);
        engine_latch(3, LATCH_BOW);
        engine_render(pcm, RATE * 3);
        double bow_early = rms_of(pcm, 0, RATE / 10), bow_full = rms_of(pcm, RATE * 2, RATE);
        engine_unlatch_all();
        printf("latch: silent %.0f, pluck at once %.0f, still droning after 6 s %.0f, 1.5 s after letting go %.0f; "
               "bow first 0.1 s %.0f, after 2 s %.0f\n",
               quiet, pk_start, held, gone, bow_early, bow_full);
        song.sp[2][SP_VOICE] = 1 + EX_REED; /* a wind voice latches the same way */
        engine_render(pcm, RATE);
        engine_latch(2, LATCH_PLUCK);
        engine_render(pcm, RATE * 4);
        double w_held = rms_of(pcm, RATE * 3, RATE);
        engine_latch(2, LATCH_BOW);
        engine_render(pcm, RATE * 2);
        double w_gone = rms_of(pcm, RATE + RATE / 2, RATE / 2);
        printf("latch checks: silent %d, starts %d, drones %d, fades %d, bow swells %d, wind drones %d and fades %d\n",
               quiet < 30, pk_start > 300, held > 300, gone < held * 0.1, bow_early < bow_full * 0.5, w_held > 300,
               w_gone < w_held * 0.1);
    }
    /* LATCH: a long RELEASE (12 s) dies away instead of being lifted back up
     * by the leveller */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_PLAYMODE] = PLAY_LATCH;
        song.gp[GP_CHANGES] = 0;
        song.fx[FX_SCOUNT] = 0;
        song.sp[1][SP_RELEASE] = 91; /* about 12 s */
        engine_latch(1, LATCH_BOW);
        engine_render(pcm, RATE * 5);
        engine_latch(1, LATCH_BOW); /* let go */
        double lv[3];
        for (int k = 0; k < 3; k++) { /* 1, 5 and 9 s after letting go */
            engine_render(pcm, RATE * (k ? 4 : 1));
            lv[k] = rms_of(pcm, RATE * (k ? 3 : 0), RATE / 2);
        }
        printf("latch release 12 s: level 1 s after %.0f, 5 s %.0f, 9 s %.0f (want it dying away: 9 s under 3%% of 1 s: "
               "%d)\n", lv[0], lv[1], lv[2], lv[2] < 0.03 * lv[0] && lv[1] < lv[0]);
    }
    /* LATCH: the bow ATTACK sets how fast a bowed string swells in, and B
     * (held) sounds the next harmonic of a droning string */
    {
        double early[2];
        static const int atk[2] = {20, 90}; /* about 0.15 s and 6 s */
        for (int k = 0; k < 2; k++) {
            song_default();
            engine_init(RATE);
            engine_set_playing(1);
            song.gp[GP_PLAYMODE] = PLAY_LATCH;
            song.gp[GP_CHANGES] = 0;
            song.fx[FX_SCOUNT] = 0;
            song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
            song.sp[2][SP_LATK] = atk[k];
            song.gp[GP_DRIFT] = 0, song.lfo[0][LP_DEPTH] = 0;
            for (int v = 0; v < NS; v++)
                song.on[v] = v == 2;
            engine_render(pcm, RATE / 2);
            engine_latch(2, LATCH_BOW);
            engine_render(pcm, RATE / 2);
            early[k] = rms_of(pcm, RATE / 4, RATE / 4);
        }
        engine_render(pcm, RATE * 6); /* the long one, full now */
        song.sp[2][SP_LATK] = 40;
        engine_render(pcm, RATE * 2);
        double f0 = hz_yin(pcm, RATE, RATE / 4);
        engine_overblow(2, 1); /* B held */
        engine_render(pcm, RATE * 2);
        double f1 = hz_yin(pcm, RATE, RATE / 4);
        engine_overblow(2, 0);
        engine_render(pcm, RATE * 2);
        double f2 = hz_yin(pcm, RATE, RATE / 4);
        engine_unlatch_all();
        printf("latch attack: 0.25 .. 0.5 s after bowing on, short attack %.0f, long attack %.0f (want short > 3x long: %d)\n",
               early[0], early[1], early[0] > 3 * early[1]);
        printf("latch harmonic: %.1f Hz, B held %.1f Hz (x%.2f, want x2), let go %.1f Hz\n", f0, f1, f1 / f0, f2);
    }
    /* on PLAY the shoulders act at once: L2 plucks, START + L2 drops the dulcimer
     * mallet (no waiting to tell a tap from a hold); the strike is brighter
     * than a pluck; the dropped mallet lands again, lower and sooner; a wind's
     * mallet is a flutter tongue */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_PLAYMODE] = PLAY_LATCH;
        song.gp[GP_CHANGES] = 0;
        int16_t buf[2 * 480];
        engine_render(buf, 480);
        ui_tick(400);
        ui_button(BTN_L2, 1); /* L2: plucked on at once, no tick needed */
        int sel = -1;
        for (int v = 0; v < NS; v++)
            if (live.latch[v])
                sel = v;
        int l1_state = sel >= 0 ? live.latch[sel] : -1;
        ui_button(BTN_L2, 0);
        if (sel >= 0)
            engine_latch(sel, LATCH_PLUCK); /* let it go */
        ui_tick(400);
        ui_button(BTN_START, 1);
        ui_button(BTN_L2, 1); /* START + L2: the mallet, at once */
        int l2_state = sel >= 0 ? live.latch[sel] : -1;
        ui_button(BTN_L2, 0);
        ui_button(BTN_START, 0);
        engine_unlatch_all();
        ui_tick(400);
        song.gp[GP_PLAYMODE] = PLAY_RINGS;
        /* brightness of the ringing string just after: a strike against a pluck */
        double hf[2];
        for (int k = 0; k < 2; k++) {
            solo(ENG_STRINGS, 0, 0, 0, 0);
            engine_render(pcm, RATE / 2);
            if (k)
                engine_hammer(2);
            else
                engine_pluck(2);
            engine_render(pcm, RATE / 10);
            double e = 0, h = 0;
            for (int i = RATE * 3 / 100; i < RATE * 8 / 100; i++) { /* 30 .. 80 ms: the string ringing */
                double d = pcm[2 * i] - 2.0 * pcm[2 * i - 2] + pcm[2 * i - 4];
                e += (double)pcm[2 * i] * pcm[2 * i];
                h += d * d;
            }
            hf[k] = h / (e + 1);
        }
        /* the dropped mallet lands again after the strike, on a string and on a struck body */
        int lands_k[2];
        for (int k = 0; k < 2; k++) {
            solo(ENG_STRINGS, 0, 0, 0, 0);
            if (k)
                for (int v = 0; v < NS; v++)
                    song.sp[v][SP_VOICE] = VOICE_PERC(PC_GENDER);
            engine_render(pcm, RATE / 2);
            engine_mallet_lands = 0;
            engine_hammer(2);
            engine_render(pcm, RATE / 2);
            lands_k[k] = engine_mallet_lands;
        }
        int lands = lands_k[0] < lands_k[1] ? lands_k[0] : lands_k[1];
        /* a flute's mallet: a flutter tongue, the breath cut about 20-26 times a second */
        double flut[2];
        for (int k = 0; k < 2; k++) {
            solo(ENG_WIND, EX_FLUTE, MAT_WOOD, 0, 40);
            engine_render(pcm, RATE * 2);
            if (k)
                engine_hammer(2);
            else
                engine_pluck(2);
            engine_render(pcm, RATE / 2);
            static double e[250];
            double mu = 0;
            for (int w = 0; w < 200; w++) { /* 2 ms windows over the first 400 ms */
                double s2 = 0;
                for (int q = 0; q < 96; q++) {
                    double x = pcm[2 * (w * 96 + q)];
                    s2 += x * x;
                }
                e[w] = sqrt(s2 / 96);
                mu += e[w] / 200;
            }
            double best = 0;
            for (double f = 16; f <= 28; f += 0.5) {
                double re = 0, im = 0;
                for (int w = 0; w < 200; w++)
                    re += (e[w] - mu) * cos(2 * M_PI * f * w * 0.002), im += (e[w] - mu) * sin(2 * M_PI * f * w * 0.002);
                double m = sqrt(re * re + im * im) / 200 / (mu + 1);
                if (m > best)
                    best = m;
            }
            flut[k] = best;
        }
        printf("buttons: L2 -> %s, START + L2 -> %s (want PLUCK, STRIKE, both at once)\n",
               l1_state == LATCH_PLUCK ? "PLUCK" : l1_state == LATCH_HAMMER ? "STRIKE" : "none",
               l2_state == LATCH_HAMMER ? "STRIKE" : l2_state == LATCH_PLUCK ? "PLUCK" : "none");
        printf("strike: brightness %.3f against a pluck's %.3f (want brighter: %d)\n", hf[1], hf[0], hf[1] > hf[0]);
        printf("mallet drop: string %d landings, struck %d (want 3 or more: %d); flute flutter %.3f against a tongued note's %.3f "
               "(want a flutter: %d)\n", lands_k[0], lands_k[1], lands >= 3, flut[1], flut[0], flut[1] > 3 * flut[0] && flut[1] > 0.05);
    }
    /* a v0.6 / v0.7 song (JDR13) loads: its voices kept, RELEASE and PLAY MODE new */
    {
        struct {
            uint32_t magic;
            int on[NS], sp[NS][25], gp[27], lfo[2][NLP], fx[17]; /* 17 effect settings before AIR */
            int prog_n, prog_pos, prog_note[NPROG][NS], prog_fine[NPROG][NS];
            char prog_name[NPROG][24];
        } o13;
        memset(&o13, 0, sizeof o13);
        o13.magic = 0x4a44520du;
        for (int v = 0; v < NS; v++)
            o13.on[v] = 1, o13.sp[v][SP_LEVEL] = 60, o13.sp[v][SP_PSTEPS] = o13.sp[v][SP_PPULSES] = 4,
            o13.sp[v][SP_VOICE] = v;
        o13.gp[GP_SCALE] = 15, o13.gp[GP_ROOT] = 45, o13.gp[GP_BPM] = 66;
        char p13[512];
        snprintf(p13, sizeof p13, "%s/v07.jds", out);
        FILE *f = fopen(p13, "wb");
        fwrite(&o13, sizeof o13, 1, f);
        fclose(f);
        int ok = song_load(p13);
        printf("save compat v0.7: load=%d scale=%s voice5=%s release=%d playmode=%d bpm=%d\n", ok,
               engine_scale_name(song.gp[GP_SCALE]), engine_voice_name(song.sp[4][SP_VOICE]), song.sp[4][SP_RELEASE],
               song.gp[GP_PLAYMODE], song.gp[GP_BPM]);
    }
    /* switching a voice while it sounds: the old voice fades out before the
     * new one starts, so the change makes no step bigger than playing does
     * (averaged over several moments: a bowed string's level wavers) */
    {
        double sum = 0;
        for (int k = 0; k < 6; k++) {
            song_default();
            engine_init(RATE);
            engine_set_playing(1);
            song.gp[GP_CHANGES] = 0;
            song.fx[FX_DMIX] = song.fx[FX_VSEND] = song.fx[FX_SCOUNT] = song.fx[FX_BODY] = 0;
            for (int v = 0; v < NS; v++)
                song.on[v] = v == 2, song.sp[v][SP_PON] = song.sp[v][SP_BON] = 0;
            song.sp[2][SP_BOW] = 70;
            engine_render(pcm, RATE * 3 + k * 1777);
            /* a cut leaves the moments after the change nearly silent; the fade
             * still holds most of the sound 8 ms later */
            engine_render(pcm, RATE / 2);
            double before = rms_of(pcm, RATE / 2 - 480, 480);
            song.sp[2][SP_VOICE] = 1 + EX_REED; /* string -> reed while it plays */
            engine_render(pcm, RATE / 4);
            sum += rms_of(pcm, 384, 240) / before; /* 8 .. 13 ms: past the limiter's 6 ms look-ahead */
        }
        printf("voice switch: %.0f%% of the sound still there 8 ms after the change (want over 75%%: a fade, not a "
               "cut)\n", 100.0 * sum / 6);
    }
    /* both shoulders, either order, sound the harmonic (or overblow) of the
     * selected string: in LATCH over its drone, in RINGS over the hand bow */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_PLAYMODE] = PLAY_LATCH;
        song.gp[GP_CHANGES] = 0, song.gp[GP_DRIFT] = 0, song.lfo[0][LP_DEPTH] = 0;
        song.fx[FX_SCOUNT] = 0, song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        int16_t buf[2 * 480];
        ui_tick(300); /* well after any earlier L2 (a press within 30 ms of a release is switch bounce) */
        ui_button(BTN_R2, 1); /* R2 down: the selected string bows on */
        engine_render(buf, 480);
        int sel = -1;
        for (int v = 0; v < NS; v++)
            if (live.latch[v])
                sel = v;
        for (int v = 0; v < NS; v++) /* only the selected string sounds, for a clean pitch */
            song.on[v] = v == sel;
        engine_render(pcm, RATE * 3);
        double f0 = hz_yin(pcm, RATE * 2, RATE / 4);
        ui_tick(300);
        ui_button(BTN_L2, 1); /* add L2 */
        engine_render(pcm, RATE * 2);
        double f1 = hz_yin(pcm, RATE, RATE / 4);
        ui_button(BTN_L2, 0);
        ui_button(BTN_R2, 0);
        engine_render(pcm, RATE * 2);
        double f2 = hz_yin(pcm, RATE, RATE / 4);
        int still = sel >= 0 && live.latch[sel] == LATCH_BOW;
        ui_tick(300);
        ui_button(BTN_L2, 1); /* L2 first (held: no tap), then R2 */
        ui_tick(200);
        ui_button(BTN_R2, 1);
        engine_render(pcm, RATE * 2);
        double f3 = hz_yin(pcm, RATE, RATE / 4);
        ui_button(BTN_R2, 0);
        ui_button(BTN_L2, 0);
        engine_unlatch_all();
        song.gp[GP_PLAYMODE] = PLAY_RINGS;
        /* RINGS: hold R2 (a flute blown by hand), then add L2: it overblows */
        for (int v = 0; v < NS; v++)
            song.sp[v][SP_VOICE] = 1 + EX_FLUTE, song.sp[v][SP_PON] = song.sp[v][SP_BON] = 0, song.sp[v][SP_BOW] = 0;
        engine_render(pcm, RATE);
        ui_tick(300);
        ui_button(BTN_R2, 1);
        engine_render(pcm, RATE * 2);
        ui_tick(300);
        double w0 = hz_yin(pcm, RATE, RATE / 4);
        ui_button(BTN_L2, 1);
        engine_render(pcm, RATE * 2);
        double w1 = hz_yin(pcm, RATE, RATE / 4);
        ui_button(BTN_L2, 0);
        ui_button(BTN_R2, 0);
        ui_tick(300);
        printf("both shoulders: LATCH R2 then L2 %.1f -> %.1f Hz (x%.2f), let go %.1f Hz, still droning %d; L2 then R2 x%.2f; "
               "RINGS R2 then L2 %.1f -> %.1f Hz (x%.2f)\n",
               f0, f1, f1 / f0, f2, still, f3 / f0, w0, w1, w1 / w0);
    }
    /* LATCH: R2 bows on as it is pressed; held for an edit (R2 + right: the
     * next scale), the string goes back as it was; L1 / R1 change the page */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_PLAYMODE] = PLAY_LATCH;
        ui_tick(300);
        int sel = ui_selected_string(), sc = song.gp[GP_SCALE];
        ui_button(BTN_R2, 1);
        int on_press = live.latch[sel] == LATCH_BOW;
        press(BTN_RIGHT);
        int undone = live.latch[sel] == LATCH_OFF && song.gp[GP_SCALE] != sc;
        ui_button(BTN_R2, 0);
        press(BTN_R2); /* a plain tap: it drones */
        int tap = live.latch[sel] == LATCH_BOW;
        press(BTN_R2); /* and again: let go */
        int again = live.latch[sel] == LATCH_OFF;
        engine_unlatch_all();
        song.gp[GP_PLAYMODE] = PLAY_RINGS;
        int pg = ui_page();
        press(BTN_R1);
        int next = ui_page();
        press(BTN_L1);
        int back = ui_page();
        /* only START (or a clock) starts the drone: playing by hand with it
         * stopped sounds, and leaves it stopped */
        song_default();
        song.gp[GP_CHANGES] = 0;
        engine_init(RATE);
        engine_set_playing(0);
        engine_render(pcm, RATE / 2);
        double quiet0 = rms_of(pcm, 0, RATE / 2);
        ui_tick(300);
        press(BTN_L2); /* a pluck */
        engine_render(pcm, RATE / 2);
        double pl = rms_of(pcm, 0, RATE / 4);
        int still_stopped = !live.playing;
        song.gp[GP_PLAYMODE] = PLAY_LATCH;
        ui_tick(300);
        press(BTN_R2); /* LATCH: bowed on, droning */
        engine_render(pcm, RATE * 2);
        double dr = rms_of(pcm, RATE, RATE / 2);
        still_stopped &= !live.playing;
        engine_unlatch_all();
        song.gp[GP_PLAYMODE] = PLAY_RINGS;
        engine_render(pcm, RATE * 3);
        /* with the drone playing, a START tap stops it and lets the latched string go */
        song.gp[GP_PLAYMODE] = PLAY_LATCH;
        engine_set_playing(1);
        ui_tick(300);
        press(BTN_R2);
        int was_latched = live.latch[ui_selected_string()] != LATCH_OFF;
        press(BTN_START);
        int start_lets_go = was_latched && live.latch[ui_selected_string()] == LATCH_OFF && !live.playing;
        song.gp[GP_PLAYMODE] = PLAY_RINGS;
        engine_render(pcm, RATE * 3);
        int stopped_ok = quiet0 < 1.0 && pl > 100.0 && dr > 100.0 && still_stopped && start_lets_go;
        /* RINGS: R2 held bows; R2 + up (TONE) is an edit: the bow lifts while R2 is still held */
        engine_set_playing(1);
        ui_tick(300);
        ui_button(BTN_R2, 1);
        engine_render(pcm, RATE);
        float bowing_env = live.hand_env[ui_selected_string()];
        press(BTN_UP);
        engine_render(pcm, RATE);
        float lifted_env = live.hand_env[ui_selected_string()];
        ui_button(BTN_R2, 0);
        int combo_ok = bowing_env > 0.2f && lifted_env < 0.02f;
        engine_set_playing(0);
        printf("stopped: silent %.0f, L2 plucks %.0f, LATCH R2 drones %.0f, START stops the latch %d, the drone still "
               "stopped (1: %d); R2 + up lifts the bow %.2f -> %.2f (1: %d)\n",
               quiet0, pl, dr, start_lets_go, stopped_ok, bowing_env, lifted_env, combo_ok);
        printf("shoulders: LATCH R2 bows at once %d, used for an edit put back %d, a tap drones %d, again lets go %d; "
               "R1 page %d -> %d, L1 back %d: %d\n",
               on_press, undone, tap, again, pg, next, back,
               on_press && undone && tap && again && next == (pg + 1) % PAGE_COUNT && back == pg);
        song_default();
    }
    /* a v0.8 song (JDR14) loads: LATCH and RELEASE kept, the bow ATTACK new */
    {
        struct {
            uint32_t magic;
            int on[NS], sp[NS][26], gp[28], lfo[2][NLP], fx[17]; /* 17 effect settings before AIR */
            int prog_n, prog_pos, prog_note[NPROG][NS], prog_fine[NPROG][NS];
            char prog_name[NPROG][24];
        } o14;
        memset(&o14, 0, sizeof o14);
        o14.magic = 0x4a44520eu;
        for (int v = 0; v < NS; v++)
            o14.on[v] = 1, o14.sp[v][SP_LEVEL] = 60, o14.sp[v][SP_PSTEPS] = o14.sp[v][SP_PPULSES] = 4,
            o14.sp[v][SP_RELEASE] = 80;
        o14.gp[GP_SCALE] = 16, o14.gp[GP_ROOT] = 45, o14.gp[GP_BPM] = 70, o14.gp[GP_PLAYMODE] = PLAY_LATCH;
        char p14[512];
        snprintf(p14, sizeof p14, "%s/v08.jds", out);
        FILE *f = fopen(p14, "wb");
        fwrite(&o14, sizeof o14, 1, f);
        fclose(f);
        int ok = song_load(p14);
        printf("save compat v0.8: load=%d scale=%s playmode=%d release=%d attack=%d\n", ok,
               engine_scale_name(song.gp[GP_SCALE]), song.gp[GP_PLAYMODE], song.sp[0][SP_RELEASE], song.sp[0][SP_LATK]);
    }
    /* a v0.9-0.11 song (JDR15) loads: everything kept, AIR off, every voice playing */
    {
        struct {
            uint32_t magic;
            int on[NS], sp[NS][27], gp[28], lfo[2][NLP], fx[17];
            int prog_n, prog_pos, prog_note[NPROG][NS], prog_fine[NPROG][NS];
            char prog_name[NPROG][24];
        } o15;
        memset(&o15, 0, sizeof o15);
        o15.magic = 0x4a44520fu;
        for (int v = 0; v < NS; v++)
            o15.on[v] = 1, o15.sp[v][SP_LEVEL] = 60, o15.sp[v][SP_PSTEPS] = o15.sp[v][SP_PPULSES] = 4,
            o15.sp[v][SP_LATK] = 42;
        o15.gp[GP_SCALE] = 16, o15.gp[GP_ROOT] = 45, o15.gp[GP_BPM] = 70;
        o15.fx[FX_SRING] = 77;
        char p15[512];
        snprintf(p15, sizeof p15, "%s/v011.jds", out);
        FILE *f = fopen(p15, "wb");
        fwrite(&o15, sizeof o15, 1, f);
        fclose(f);
        int ok = song_load(p15), listening = 0;
        for (int v = 0; v < NS; v++)
            listening += song.sp[v][SP_LISTEN] == AIR_LISTENS;
        printf("save compat v0.11: load=%d attack=%d s ring=%d air=%d listening=%d\n", ok, song.sp[0][SP_LATK],
               song.fx[FX_SRING], song.fx[FX_AIR], listening);
    }
    /* a v0.12 song (JDR16) loads: everything kept, stereo out */
    {
        struct {
            uint32_t magic;
            int on[NS], sp[NS][28], gp[28], lfo[2][NLP], fx[18];
            int prog_n, prog_pos, prog_note[NPROG][NS], prog_fine[NPROG][NS];
            char prog_name[NPROG][24];
        } o16;
        memset(&o16, 0, sizeof o16);
        o16.magic = 0x4a445210u;
        for (int v = 0; v < NS; v++)
            o16.on[v] = 1, o16.sp[v][SP_LEVEL] = 60, o16.sp[v][SP_PSTEPS] = o16.sp[v][SP_PPULSES] = 4;
        o16.gp[GP_SCALE] = 16, o16.gp[GP_ROOT] = 45, o16.gp[GP_BPM] = 70, o16.gp[GP_PLAYMODE] = PLAY_LATCH;
        o16.fx[FX_AIR] = 33;
        char p16[512];
        snprintf(p16, sizeof p16, "%s/v012.jds", out);
        FILE *f = fopen(p16, "wb");
        fwrite(&o16, sizeof o16, 1, f);
        fclose(f);
        int ok = song_load(p16);
        printf("save compat v0.12: load=%d bpm=%d playmode=%d air=%d output=%d\n", ok, song.gp[GP_BPM],
               song.gp[GP_PLAYMODE], song.fx[FX_AIR], song.gp[GP_OUTPUT]);
    }
    /* the battery's saving: the screen dims after the time without a press, the press that wakes it goes
     * no further, frames slow when the picture stands still; the battery read from a power_supply folder */
    {
        power_init(5 * 60 * 1000);
        int ok = power_press(1000) == 0 && power_tick(2000) == 0 && power_frame_ms(0) == 33 && power_frame_ms(20) == 100;
        int dims = power_tick(1000 + 5 * 60 * 1000) == 1 && power_dimmed() && power_frame_ms(0) == 500;
        int woke = power_press(400000) == 1 && power_tick(400001) == -1 && !power_dimmed() && power_press(400100) == 0;
        power_init(0);
        int never = power_tick(100000000) == 0;
        char root[600], d[700], f[800];
        snprintf(root, sizeof root, "%s/power_supply", test_dir);
        mkdir(root, 0755);
        const char *files[][3] = {{"ac", "type", "Mains"}, {"axp2202-battery", "type", "Battery"},
                                  {"axp2202-battery", "capacity", "14"}, {"axp2202-battery", "status", "Discharging"}};
        for (int i = 0; i < 4; i++) {
            snprintf(d, sizeof d, "%s/%s", root, files[i][0]);
            mkdir(d, 0755);
            snprintf(f, sizeof f, "%s/%s", d, files[i][1]);
            FILE *o = fopen(f, "w");
            if (o) {
                fprintf(o, "%s\n", files[i][2]);
                fclose(o);
            }
        }
        int chg = -1, pct = power_battery(root, &chg);
        int none = power_battery("/nonexistent", &chg) == -1;
        ui_set_battery(pct, 0);
        ui_set_battery(-1, 0); /* the screens after this as before: no gauge */
        printf("power: before the time 1, dims after it %d, a press wakes it and goes no further %d, never with 0 %d; "
               "battery %d%% charging %d (want 14 0), none -1 %d: %d\n", dims, woke, never, pct, chg, none,
               ok && dims && woke && never && pct == 14 && chg == 0 && none);
    }
    /* the song file (JDS2): saved and loaded the same; a newer one (more settings a string, a chunk this
     * build doesn't know) and an older one (fewer) load, the rest at their defaults; one cut short doesn't;
     * a raw JDR20 song still loads */
    {
        char pj[600];
        snprintf(pj, sizeof pj, "%s/jds2.jds", test_dir);
        song_default();
        song.on[3] = 0, song.sp[1][SP_NOTE] = -7, song.sp[4][SP_BLEN] = 5, song.gp[GP_BPM] = 133;
        song.lfo[1][LP_DEPTH] = 61, song.fx[FX_AIR] = 44;
        song.prog_n = 2, song.prog_pos = 1, song.prog_note[1][2] = 9, song.prog_fine[0][4] = -13;
        snprintf(song.prog_name[1], sizeof song.prog_name[1], "Pa'");
        Song want = song;
        int saved = song_save(pj);
        FILE *f = fopen(pj, "rb");
        char head[4] = {0};
        if (f) {
            if (fread(head, 1, 4, f) != 4)
                head[0] = 0;
            fclose(f);
        }
        song_default();
        int same = song_load(pj) && !memcmp(&song, &want, sizeof song);
        /* newer: SP carries NSP + 3 a string, and a chunk "ZZZZ" */
        static unsigned char b[sizeof(Song) * 3];
        size_t n = 4;
        memcpy(b, "JDS2", 4);
        #define PUT(v) do { uint32_t u_ = (uint32_t)(v); memcpy(b + n, &u_, 4); n += 4; } while (0)
        memcpy(b + n, "ZZZZ", 4), n += 4; PUT(8); PUT(1); PUT(2);
        memcpy(b + n, "SP  ", 4), n += 4; PUT((1 + NS * (NSP + 3)) * 4); PUT(NSP + 3);
        for (int i = 0; i < NS; i++)
            for (int k = 0; k < NSP + 3; k++)
                PUT(k < NSP ? want.sp[i][k] : 99);
        memcpy(b + n, "GP  ", 4), n += 4; PUT(NGP * 4);
        for (int k = 0; k < NGP; k++)
            PUT(want.gp[k]);
        Song t;
        int newer = song_from_mem(b, n, &t) && !memcmp(t.sp, want.sp, sizeof t.sp) && t.gp[GP_BPM] == 133;
        /* older: SP carries 29 a string (JDR19's), so the motion settings take their defaults */
        song_default();
        Song def = song;
        n = 4;
        memcpy(b + n, "SP  ", 4), n += 4; PUT((1 + NS * 29) * 4); PUT(29);
        for (int i = 0; i < NS; i++)
            for (int k = 0; k < 29; k++)
                PUT(want.sp[i][k]);
        memcpy(b + n, "GP  ", 4), n += 4; PUT(NGP * 4);
        for (int k = 0; k < NGP; k++)
            PUT(want.gp[k]);
        int older = song_from_mem(b, n, &t) && t.sp[1][SP_NOTE] == -7 && t.sp[4][SP_BLEN] == def.sp[4][SP_BLEN] &&
                    t.sp[4][SP_SWING] == def.sp[4][SP_SWING];
        int cut = !song_from_mem(b, n - 6, &t);
        #undef PUT
        /* a raw JDR20 song, as saved before */
        f = fopen(pj, "wb");
        if (f) {
            static unsigned char r20[sizeof(Song)];
            fwrite(r20, jdr20(&want, r20), 1, f);
            fclose(f);
        }
        song_default();
        int raw = song_load(pj) && song.gp[GP_BPM] == 133 && song.sp[4][SP_BLEN] == 5 && song.lfo[1][LP_DEPTH] == 61 &&
                  song.fx[FX_AIR] == 44 && song.lfo[2][LP_DEPTH] == 0 && song.fx[FX_BBLEND] == 0;
        song_default();
        printf("song file: saved %d as JDS2 %d, the same back %d; newer %d, older %d, cut short refused %d, raw "
               "JDR20 %d: %d\n", saved, !memcmp(head, "JDS2", 4), same, newer, older, cut, raw,
               saved && !memcmp(head, "JDS2", 4) && same && newer && older && cut && raw);
    }
    /* mono + clock out: the pulses' count, spacing and width on the clock
     * side, nothing but pulses there, and the sound on the other side */
    {
        static const int idx[3] = {1, 5, 6}; /* 2, 24 and 32 PPQN */
        for (int k = 0; k < 4; k++) {
            song_default();
            for (int v = 0; v < NS; v++)
                song.sp[v][SP_PAN] = v & 1 ? 50 : -50; /* hard pans: played from the centre */
            song.gp[GP_OUTPUT] = OUT_MONO_CLOCK;
            song.gp[GP_PPQN] = idx[k < 3 ? k : 0];
            song.gp[GP_CLKSIDE] = k == 3; /* the last pass: clock on the left */
            engine_init(RATE);
            engine_set_bpm(120.f);
            engine_set_playing(1);
            engine_render(pcm, RATE * 4);
            int cs = k == 3 ? 0 : 1, edges = 0, prev = 0, width = 0, last = -1, other = 0;
            double gaps = 0;
            float apk = 0.f;
            for (int i = 0; i < RATE * 4; i++) {
                int c = pcm[2 * i + cs], hi = c > 16000;
                other += c != 0 && c != 30400;
                if (hi && !prev) {
                    if (last >= 0)
                        gaps += i - last;
                    last = i, edges++;
                }
                if (hi && edges == 1)
                    width++;
                prev = hi;
                if (abs(pcm[2 * i + 1 - cs]) > apk)
                    apk = (float)abs(pcm[2 * i + 1 - cs]);
            }
            printf("clock out: %d PPQN at 120 BPM on the %s -> %d pulses in 4 s, mean gap %.2f ms, width %.2f ms, "
                   "other values %d, sound peak %.2f\n",
                   clk_ppqn_value(song.gp[GP_PPQN]), cs ? "right" : "left", edges, gaps / (edges - 1) * 1000.0 / RATE,
                   width * 1000.0 / RATE, other, apk / 32768.f);
        }
        engine_set_playing(0);
        engine_render(pcm, RATE / 2);
        int any = 0;
        for (int i = 0; i < RATE / 2; i++)
            any += pcm[2 * i] > 16000;
        printf("clock out stopped: pulses %d (want 0)\n", any);
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
    }
    /* the LATCH screen: 1 plucked, 3 bowed, 4 fading, the rest silent */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_PLAYMODE] = PLAY_LATCH;
        song.gp[GP_CHANGES] = 0;
        song.sp[3][SP_RELEASE] = 85;
        engine_latch(0, LATCH_PLUCK);
        engine_latch(2, LATCH_BOW);
        engine_latch(3, LATCH_BOW);
        int16_t buf[2 * 480];
        for (int i = 0; i < 250; i++) {
            engine_render(buf, 480);
            ui_tick(10);
            if (i == 150)
                engine_latch(3, LATCH_BOW); /* let 4 go */
        }
        shot(out, "latch", fb);
        engine_unlatch_all();
        song.gp[GP_PLAYMODE] = PLAY_RINGS;
    }
    /* chord memory: record four chords, then play them back in order */
    {
        song_default();
        engine_prog_mode(PROG_RECORD);
        for (int i = 0; i < 3; i++)
            engine_next_chord();
        int n = song.prog_n, rec[4][NS];
        memcpy(rec, song.prog_note, sizeof rec);
        engine_prog_mode(PROG_PLAY);
        int match = 0;
        for (int i = 0; i < 8; i++) {
            engine_next_chord();
            match += !memcmp(song.sp[0], song.sp[0], 4) && song.sp[1][SP_NOTE] == rec[i % n][1] && song.sp[3][SP_NOTE] == rec[i % n][3];
        }
        printf("chord memory: %d chords kept [%s %s %s %s], 8 changes in PLAY matched the memory %d/8\n", n, song.prog_name[0],
               song.prog_name[1], song.prog_name[2], song.prog_name[3], match);
    }
    /* key lock and mode: EQUAL in D Phrygian, locked; chords stay in mode and in tune */
    {
        song_default();
        engine_set_scale(0);
        song.gp[GP_ROOT] = 50;
        song.gp[GP_MODALITY] = MODAL_PHRYGIAN;
        song.gp[GP_KEYLOCK] = 1;
        static const int phryg[7] = {0, 1, 3, 5, 7, 8, 10};
        int out_of_mode = 0, detuned = 0;
        for (int i = 0; i < 40; i++) {
            engine_next_chord();
            for (int s = 0; s < NS; s++) {
                int pc = ((song.sp[s][SP_NOTE] % 12) + 12) % 12, in = 0;
                for (int k = 0; k < 7; k++)
                    in |= pc == phryg[k];
                out_of_mode += !in;
                detuned += song.sp[s][SP_FINE] != 0;
            }
        }
        printf("key lock, D Phrygian: notes outside the mode %d, detuned notes %d (of 200)\n", out_of_mode, detuned);
    }
    /* drone release: RELEASE 0 vs 100 (10 s), level 1 s after START stops it */
    for (int rel = 0; rel <= 100; rel += 100) {
        song_default();
        song.gp[GP_RELEASE] = rel;
        song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        engine_init(RATE);
        engine_set_playing(1);
        engine_render(pcm, RATE * 3);
        double on = rms_of(pcm, RATE * 2, RATE);
        engine_set_playing(0);
        engine_render(pcm, RATE);
        printf("release %3d: rms playing %.0f, 0.9 s after stop %.0f\n", rel, on, rms_of(pcm, RATE * 9 / 10, RATE / 10));
    }

    /* rendering ahead: at 60% of real time (heavier than any patch measured
     * on the Miyoo), made in the driver's paired requests the second buffer
     * of each pair comes late; made ahead it comes in time. And the sound is
     * the same, sample for sample, as made directly in the same pieces. */
    {
        slow_share = 0.6;
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        int late_direct = paired_requests(0, 1.0, NULL);
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        ahead_start(slow_render, RATE, 256, 1024, 0);
        int late_ahead = paired_requests(1, 1.0, NULL);
        ahead_stop();
        slow_share = 0;
        static int16_t direct[RATE * 2 * 2], via[RATE * 2 * 2];
        const int frames = RATE * 2;
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        ahead_start(slow_render, RATE, 256, 1024, 0);
        for (int i = 0; i < frames; i += 1024) {
            int n = frames - i < 1024 ? frames - i : 1024; /* (frames isn't a whole number of reads) */
            while (ahead_ready() < n) /* no deadline here: this compares the sound only */
                sleep_until(mono_s() + 0.001);
            ahead_read(via + 2 * i, n);
        }
        AheadStats as;
        ahead_take_stats(&as);
        ahead_stop();
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < frames; i += 256)
            engine_render(direct + 2 * i, 256);
        int same = as.short_frames == 0 && memcmp(direct, via, (size_t)frames * 4) == 0;
        printf("render ahead: at 60%% load, late pairs made in the request %d of 23, made ahead %d (want under 2); "
               "same sound %d\n", late_direct, late_ahead, same);

        /* the TrimUI's split: the voices and the effects on two threads, a
         * block apart, and still the same sound, sample for sample, through
         * a busy patch (every voice family, every effect up, a chord change) */
        song_default();
        for (int p = 0; p < NFX; p++)
            song.fx[p] = fparam_def(p)->max;
        song.sp[1][SP_VOICE] = 4, song.sp[2][SP_VOICE] = VOICE_PERC(PC_BOWL);
        song.gp[GP_CHANGES] = 1;
        engine_init(RATE);
        engine_set_playing(1);
        int split_ok = ahead_start_split(RATE, 256, 1024, 0, -1, -1);
        for (int i = 0; i < frames; i += 1024) {
            int n = frames - i < 1024 ? frames - i : 1024;
            while (ahead_ready() < n)
                sleep_until(mono_s() + 0.001);
            ahead_read(via + 2 * i, n);
        }
        ahead_take_stats(&as);
        ahead_stop();
        int split_short = (int)as.short_frames;
        song_default();
        for (int p = 0; p < NFX; p++)
            song.fx[p] = fparam_def(p)->max;
        song.sp[1][SP_VOICE] = 4, song.sp[2][SP_VOICE] = VOICE_PERC(PC_BOWL);
        song.gp[GP_CHANGES] = 1;
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < frames; i += 256)
            engine_render(direct + 2 * i, 256);
        int split_same = split_short == 0 && memcmp(direct, via, (size_t)frames * 4) == 0;
        printf("render split: two threads %d, voices %.1f%% and effects %.1f%% of the work; same sound %d\n", split_ok,
               100.0 * as.us_voices / fmax(1, as.us_voices + as.us_effects),
               100.0 * as.us_effects / fmax(1, as.us_voices + as.us_effects), split_same);
    }

    /* the routing (brickio's routing page, route.c): the tables on interfaces of 1, 2, 4, 7 and 8 outputs, MIX
     * ONLY and STEMS; nothing written past out_ch; a string on the main pair; the old setting read once */
    {
        enum { F = 64, GUARD = 4 };
        static int16_t mix[2 * F];
        static float lanes[NS * F], out[(8 + GUARD) * F];
        for (int i = 0; i < F; i++) {
            mix[2 * i] = (int16_t)(1000 + i), mix[2 * i + 1] = (int16_t)(-2000 - i);
            for (int k = 0; k < NS; k++)
                lanes[NS * i + k] = 0.1f * (k + 1) + 0.0001f * i;
        }
        const float k16 = 1.f / 32768.f;
        UarRouting mixonly, stems;
        route_default(&mixonly), route_default(&stems);
        uar_fill_stems(&stems, NS);
        /* run a routing on out_ch channels, with sentinels past the last frame; 1 if every channel holds what
         * the layout says (the mix on want_mix, strings 1-5 on 3-7 when want_lane) and nothing past out_ch was
         * touched */
#define ROUTE_CASE(ok, rr, pair, och, want_mix, want_lane)                                                        \
        do {                                                                                                     \
            Route t_;                                                                                            \
            route_make(&t_, rr, och, pair);                                                                      \
            for (int i_ = 0; i_ < (8 + GUARD) * F; i_++)                                                          \
                out[i_] = i_ < (och) * F ? 0.f : 99.f;                                                           \
            route_apply(&t_, mix, lanes, out, och, F);                                                           \
            ok = 1;                                                                                              \
            for (int i_ = (och) * F; i_ < (8 + GUARD) * F; i_++)                                                  \
                ok &= out[i_] == 99.f;                                                                           \
            for (int i_ = 0; i_ < F; i_++)                                                                       \
                for (int c_ = 0; c_ < (och); c_++) {                                                             \
                    float w_ = 0.f;                                                                              \
                    if ((och) == 1)                                                                              \
                        w_ = 0.5f * (mix[2 * i_] * k16 + mix[2 * i_ + 1] * k16);                                  \
                    else if (c_ == (want_mix))                                                                   \
                        w_ = mix[2 * i_] * k16;                                                                  \
                    else if (c_ == (want_mix) + 1)                                                               \
                        w_ = mix[2 * i_ + 1] * k16;                                                              \
                    else if ((want_lane) && c_ >= 2 && c_ < 2 + NS)                                              \
                        w_ = lanes[NS * i_ + c_ - 2];                                                            \
                    ok &= out[i_ * (och) + c_] == w_;                                                            \
                }                                                                                                \
        } while (0)
        int o_sp, o_mono, o_8, o_8p, o_4p3, on_2, on_4, on_8, on_mono, on_7, on_p4;
        ROUTE_CASE(o_sp, &mixonly, 0, 2, 0, 0);   /* the speaker: the mix on 1-2, as before */
        ROUTE_CASE(o_mono, &mixonly, 0, 1, 0, 0); /* a mono output: the two sides' average, as before */
        ROUTE_CASE(o_8, &mixonly, 0, 8, 0, 0);    /* MIX ONLY on the MCHStreamer: 1-2 only */
        ROUTE_CASE(o_8p, &mixonly, 1, 8, 2, 0);   /* OUT CH 3-4: the mix there, as brickio's stereo path did */
        ROUTE_CASE(o_4p3, &mixonly, 3, 4, 0, 0);  /* OUT CH 7-8 on a 4-channel interface: back to 1-2, as before */
        ROUTE_CASE(on_2, &stems, 0, 2, 0, 1);     /* STEMS, stereo: 1-2 the mix, the strings only in it */
        ROUTE_CASE(on_4, &stems, 0, 4, 0, 1);     /* STEMS, 4 channels: strings 1-2 on 3-4, strings 3-5 in the mix */
        ROUTE_CASE(on_8, &stems, 0, 8, 0, 1);     /* STEMS, 8 channels: 3-7 strings 1-5, 8 silent */
        ROUTE_CASE(on_7, &stems, 0, 7, 0, 1);     /* exactly the layout */
        ROUTE_CASE(on_mono, &stems, 0, 1, 0, 1);  /* STEMS, mono: the mix's average only */
        ROUTE_CASE(on_p4, &stems, 3, 8, -10, 1);  /* STEMS, OUT CH 7-8: string 5 is on 7, so the mix gives way */
        Route t2, t4, t7, t8, tm;
        route_make(&t2, &stems, 2, 0), route_make(&t4, &stems, 4, 0), route_make(&t7, &stems, 7, 0);
        route_make(&t8, &stems, 8, 0), route_make(&tm, &mixonly, 8, 0);
        int lanes_on = route_lanes_on(&t2) == 0 && route_lanes_on(&t4) == 2 && route_lanes_on(&t7) == NS &&
                       route_lanes_on(&t8) == NS && route_lanes_on(&tm) == 0;
        /* a string on the main pair takes it over: string 1 on 1-2 (both sides), no mix */
        UarRouting own = mixonly;
        own.l[0].out = UAR_OUT_PAIR;
        Route to;
        route_make(&to, &own, 4, 0);
        memset(out, 0, sizeof out);
        route_apply(&to, mix, lanes, out, 4, F);
        int takeover = to.mix_ch < 0;
        for (int i = 0; i < F; i++)
            takeover &= out[4 * i] == lanes[NS * i] && out[4 * i + 1] == lanes[NS * i] && out[4 * i + 2] == 0.f;
        /* the drone's own OUT: a pair the interface has, or OCH's; OFF on any; its change handed over behind the dip */
        UarRouting dr = mixonly;
        dr.l[ROUTE_DRONE].out = UAR_OUT_PAIR + 1;
        Route d4, d2;
        route_make(&d4, &dr, 4, 0), route_make(&d2, &dr, 2, 0);
        int dout = d4.mix_ch == 2 && d2.mix_ch == 0;
        UarBox bx = {0};
        UarFollow fo = {0};
        float g0, g1;
        uar_box_publish(&bx, &mixonly), uar_follow(&fo, &bx, 64, RATE, &g0, &g1);
        dr.l[ROUTE_DRONE].out = ROUTE_OUT_OFF;
        uar_box_publish(&bx, &dr), uar_follow(&fo, &bx, 64, RATE, &g0, &g1);
        dout &= fo.cur.l[ROUTE_DRONE].out != ROUTE_OUT_OFF && g1 < g0;
        for (int i = 0; i < 20; i++)
            uar_follow(&fo, &bx, 64, RATE, &g0, &g1);
        dout &= fo.cur.l[ROUTE_DRONE].out == ROUTE_OUT_OFF && g1 == 1.f;
        for (int och = 1; och <= 4; och++) {
            memset(out, 0, sizeof out);
            route_make(&d4, &fo.cur, och, 0);
            route_apply(&d4, mix, NULL, out, och, F);
            for (int i = 0; i < och * F; i++)
                dout &= out[i] == 0.f;
        }
        printf("the drone's own output: a pair, OFF, behind a dip %d (want 1)\n", dout);
        printf("multichannel off: speaker %d, mono %d, 8 ch on 1-2 %d, OUT CH 3-4 %d, a pair past the interface on "
               "1-2 %d (want 1s: as before)\n", o_sp, o_mono, o_8, o_8p, o_4p3);
        printf("multichannel on: 2 ch %d, 4 ch %d, 7 ch %d, 8 ch %d, mono %d, OUT CH 7-8 (no mix) %d; strings with a channel "
               "%d; nothing past out_ch in any (want 1s)\n", on_2, on_4, on_7, on_8, on_mono, on_p4, lanes_on);

        /* the page: the presets, the pop-up's ROUTING row, and the file (the old setting's STEMS read back) */
        route_r = mixonly;
        inputs_default(&in_cfg);
        int p0 = !strcmp(ui_route_preset_name(), "MIX ONLY");
        ui_route_preset_step(+1);
        int p1 = !strcmp(ui_route_preset_name(), "STEMS") && route_r.l[4].out == UAR_OUT_CH + 6;
        UarRouting was = route_r;
        int saved = uar_save(&route_page, "build/test/routing_test.cfg");
        route_default(&route_r);
        int back = uar_load(&route_page, "build/test/routing_test.cfg") && !memcmp(&was, &route_r, sizeof was);
        remove("build/test/routing_test.cfg");
        /* TWO OUTS: the mix on 1-2, every string on 3-4. FOUR OUTS: strings 1-2 on 3-4, 3-4 on 5-6, 5 on 7-8; those past the
         * interface's channels only in the mix */
        int outs = 1;
        for (int four = 0; four < 2; four++) {
            ui_route_preset_step(+1);
            outs &= !strcmp(ui_route_preset_name(), four ? "FOUR OUTS" : "TWO OUTS");
            for (int och = 2; och <= 8; och += 2) {
                Route t;
                route_make(&t, &route_r, och, 0);
                memset(out, 0, sizeof out);
                route_apply(&t, mix, lanes, out, och, F);
                for (int i = 0; i < F; i++)
                    for (int c = 0; c < och; c++) {
                        float w = mix[2 * i + (c & 1)] * k16;
                        if (c >= 2) {
                            w = 0.f;
                            for (int k = 0; k < NS; k++)
                                if (c / 2 == 1 + (four ? k / 2 : 0))
                                    w += lanes[NS * i + k];
                        }
                        outs &= fabsf(out[i * och + c] - w) < 1e-6f;
                    }
            }
        }
        printf("routing outs: TWO OUTS the strings on 3-4, FOUR OUTS on 3-4, 5-6 and 7-8, the mix on 1-2: %d\n", outs);
        ui_route_preset_step(-1), ui_route_preset_step(-1);
        ui_route_preset_step(-1);
        printf("routing page: MIX ONLY %d, the ROUTING row steps to STEMS %d, saved and read back %d, a string on the "
               "main pair takes it over %d (want 1s)\n", p0, p1, saved && back, takeover);

        /* the engine's lanes: the mix the same sample for sample with them; a string alone is in its own
         * lane only; a muted string's lane silent; and the split render ahead gives the same lanes */
        int nf = RATE * 2;
        int16_t *m0 = malloc(sizeof(int16_t) * 2 * nf), *m1 = malloc(sizeof(int16_t) * 2 * nf);
        float *l1 = malloc(sizeof(float) * NS * nf), *l2 = malloc(sizeof(float) * NS * nf);
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < nf; i += 256)
            engine_render(m0 + 2 * i, 256);
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < nf; i += 256)
            engine_render_lanes(m1 + 2 * i, l1 + NS * i, 256);
        int mix_same = memcmp(m0, m1, sizeof(int16_t) * 2 * nf) == 0;
        double le[NS] = {0};
        for (int i = 0; i < nf; i++)
            for (int k = 0; k < NS; k++)
                le[k] += (double)l1[NS * i + k] * l1[NS * i + k];
        int all_sound = 1;
        for (int k = 0; k < NS; k++)
            all_sound &= le[k] > 1e-3 && song.on[k];
        /* string 3 alone, then muted */
        song_default();
        for (int k = 0; k < NS; k++)
            song.on[k] = k == 2;
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < nf; i += 256)
            engine_render_lanes(m1 + 2 * i, l1 + NS * i, 256);
        double alone[NS] = {0};
        for (int i = 0; i < nf; i++)
            for (int k = 0; k < NS; k++)
                alone[k] += fabs(l1[NS * i + k]);
        int only3 = alone[2] > 1.0;
        for (int k = 0; k < NS; k++)
            only3 &= k == 2 || alone[k] == 0.0;
        int bounded = 1;
        for (int i = 0; i < NS * nf; i++)
            bounded &= l1[i] <= 1.f && l1[i] >= -1.f;
        /* split, through the ring: the same mix and the same lanes as one thread */
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        for (int i = 0; i < nf; i += 256)
            engine_render_lanes(m0 + 2 * i, l1 + NS * i, 256);
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        int sok = ahead_start_split(RATE, 256, 1024, 0, -1, -1);
        for (int i = 0; i < nf; i += 1024) {
            int n = nf - i < 1024 ? nf - i : 1024;
            while (ahead_ready() < n)
                sleep_until(mono_s() + 0.001);
            ahead_read_lanes(m1 + 2 * i, l2 + NS * i, n);
        }
        ahead_stop();
        int split_lanes = sok && memcmp(m0, m1, sizeof(int16_t) * 2 * nf) == 0 &&
                          memcmp(l1, l2, sizeof(float) * NS * nf) == 0;
        printf("multichannel lanes: the mix the same with them %d, every string in its lane %d, a string alone only in "
               "its own %d, within full scale %d, split render ahead the same %d (want 1s)\n", mix_same, all_sound,
               only3, bounded, split_lanes);
        free(m0), free(m1), free(l1), free(l2);
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
#undef ROUTE_CASE
    }

    /* USB MIDI (midi.c), bytes in as from a port: a key plays the selected
     * string's sound at its pitch; a clock sets the tempo; START and STOP start
     * and stop the drone; and the clock out ticks 24 times a beat */
    {
        song_default();
        song.gp[GP_CHANGES] = 0, song.gp[GP_DRIFT] = 0, song.lfo[0][LP_DEPTH] = 0;
        song.fx[FX_SCOUNT] = 0, song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        for (int s = 0; s < NS; s++) /* one string, its rings at rest: the key alone */
            song.on[s] = s == 0, song.sp[s][SP_PON] = song.sp[s][SP_BON] = 0, song.sp[s][SP_BOW] = 0;
        engine_init(RATE);
        engine_set_playing(1);
        midi_reset();
        engine_render(pcm, RATE / 2);
        uint64_t t = 1000000;
        const uint8_t on[] = {0x90, 57, 100}; /* A3, 220 Hz */
        midi_feed(on, 3, t);
        engine_render(pcm, RATE * 2);
        double key_hz = hz_yin(pcm, RATE, RATE / 4);
        const uint8_t off[] = {0x80, 57, 0};
        midi_feed(off, 3, t + 2000000);
        printf("midi key: A3 -> %.1f Hz (want 220: %d), string tuned %.2f\n", key_hz, fabs(key_hz - 220.0) < 2.0,
               engine_string_pitch(0));

        /* each key on the frame it came in on, whatever the block: made in the device's request, and ahead of it on
         * one thread and on two, the first sound comes the same number of frames after the key each time */
        {
            static const int sizes[] = {64, 256, 480, 1024};
            static int16_t kb[1024 * 2];
            const double npf = 1e9 / RATE;
            const uint8_t key_on[] = {0x90, 57, 100}, wheel[] = {0xb0, 1, 40};
            int spread = 0, heard = 1, delays[3] = {0};
            for (int how = 0; how < 3; how++)
                for (int z = 0; z < 4; z++) {
                    int lo = 1 << 30, hi = -1, bs = sizes[z];
                    for (int k = 0; k < 5; k++) {
                        engine_init(RATE);
                        engine_set_playing(0);
                        midi_reset();
                        for (int i = 0; i < RATE; i += 1024) /* what rang before dies away */
                            engine_render(kb, 1024);
                        ahead_keys(midi_block, midi_block_next);
                        const int ahead = bs > 512 ? bs : 512;
                        if (how == 1)
                            ahead_start(key_render, RATE, 128, ahead, 0);
                        if (how == 2)
                            ahead_start_split(RATE, 128, ahead, 0, -1, -1);
                        struct timespec ts; /* a device's clock, run as fast as the sound is made: the stretches of
                                             * time follow one another, near enough to now */
                        clock_gettime(CLOCK_MONOTONIC, &ts);
                        uint64_t base = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
                        int at = 2500 + 211 * k, first = -1, sent = 0;
                        for (int f = 0; f < 9000 && first < 0; f += bs) {
                            uint64_t t0 = base + (uint64_t)(f * npf);
                            if (how)
                                while (ahead_ready() < ahead) /* all of the last stretch's sound made */
                                    usleep(20);
                            if (!sent && at < f + bs) {
                                midi_raw(0, wheel, 3, base + (uint64_t)((at - 30) * npf), NULL);
                                midi_raw(0, key_on, 3, base + (uint64_t)(at * npf) + 10, NULL), sent = 1;
                            }
                            if (how) {
                                ahead_clock(t0, npf, bs);
                                ahead_read(kb, bs);
                            }
                            else {
                                midi_block(t0, npf, bs);
                                for (int a = 0, to; a < bs; a = to)
                                    to = midi_block_next(a), engine_render(kb + 2 * a, to - a);
                            }
                            for (int i = 0; i < bs && first < 0; i++)
                                if (abs(kb[2 * i]) > 60)
                                    first = f + i;
                        }
                        if (how)
                            ahead_stop();
                        heard &= first >= at;
                        lo = first - at < lo ? first - at : lo, hi = first - at > hi ? first - at : hi;
                    }
                    if (getenv("JD_TEST_KEYS"))
                        printf("  keys, way %d, blocks of %d: %d to %d frames after\n", how, bs, lo, hi);
                    spread = hi - lo > spread ? hi - lo : spread;
                    delays[how] = lo;
                }
            printf("midi keys on their frame: in the request %d frames after, ahead %d, on two threads %d; the most they "
                   "differ, in blocks of 64 to 1024, %d frames (want within 48: %d)\n", delays[0], delays[1], delays[2],
                   spread, heard && spread <= 48);
            ahead_keys(NULL, NULL);
            /* no sound being made (no device open): a key plays at once all the same */
            engine_init(RATE), midi_reset();
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            midi_raw(0, key_on, 3, ((uint64_t)ts.tv_sec + 5) * 1000000000ull, NULL);
            printf("midi keys with no sound being made: played at once %d (want 1: %d)\n", midi_voice_of(0, 57) >= 0,
                   midi_voice_of(0, 57) >= 0);
            midi_reset();
        }

        /* the keys: each plays the voice its channel plays (the selected one,
         * or a voice's own channel), at most four keys a voice, on key
         * voices of their own; they sound with the drone stopped and never
         * start it; velocity, aftertouch, the mod wheel and the bend range
         * as the MIDI page sets them */
        {
            uint64_t tk = 5000000;
            uint8_t m[3] = {0x90, 0, 100};
#define SEND(a, b, c) (m[0] = (uint8_t)(a), m[1] = (uint8_t)(b), m[2] = (uint8_t)(c), midi_feed(m, 3, tk += 1000))
#define SEND2(a, b) (m[0] = (uint8_t)(a), m[1] = (uint8_t)(b), midi_feed(m, 2, tk += 1000))
#define KEY_ON(ch, k, v) (SEND(0x90 | (ch), k, v), midi_voice_of(ch, k))
#define KEY_OFF(ch, k) SEND(0x80 | (ch), k, 0)
#define FRESH()                                                                                                       \
    (song_default(), song.gp[GP_CHANGES] = 0, song.fx[FX_SCOUNT] = 0, song.gp[GP_DRIFT] = 0,                          \
     song.lfo[0][LP_DEPTH] = 0, engine_init(RATE), engine_set_playing(0), midi_reset())
            MidiCfg keep = midi_cfg;
            FRESH();
            int sel = ui_selected_string(), v[5];
            static const int chord[5] = {57, 61, 64, 69, 72};
            for (int k = 0; k < 5; k++)
                v[k] = KEY_ON(0, chord[k], 100);
            int apart = 1;
            for (int k = 0; k < 4; k++)
                for (int j = 0; j < k; j++)
                    apart &= v[k] != v[j] && v[k] >= NS && v[k] < NV;
            int steal_ok = v[4] == v[0] && midi_voice_of(0, chord[0]) < 0; /* a fifth on one voice: the oldest gives way */
            for (int k = 1; k < 5; k++)
                KEY_OFF(0, chord[k]);
            /* the strings all muted, the drone stopped: a key sounds, at its pitch, and the drone stays stopped */
            FRESH();
            for (int s = 0; s < NS; s++)
                song.on[s] = 0;
            engine_render(pcm, RATE / 2);
            double before = rms_of(pcm, 0, RATE / 2);
            int kv = KEY_ON(0, 57, 100);
            engine_render(pcm, RATE);
            double key_rms = rms_of(pcm, RATE / 4, RATE / 2), key_hz = hz_yin(pcm, RATE / 2, RATE / 4);
            int stopped = !live.playing;
            KEY_OFF(0, 57);
            for (int i = 0; i < 40 && engine_key_sounding(kv); i++)
                engine_render(pcm, RATE / 4);
            int stops = !engine_key_sounding(kv);
            int sound_ok = before < 1.0 && key_rms > 100.0 && fabs(key_hz - 220.0) < 3.0 && stops && stopped;
            /* the selected voice's LEVEL at 0: its keys are silent; voice 2 on channel 2, its LEVEL kept: channel 2 sounds */
            double lv[2];
            int other = (sel + 1) % NS;
            for (int pass = 0; pass < 2; pass++) {
                FRESH();
                for (int s = 0; s < NS; s++)
                    song.on[s] = 0;
                song.sp[sel][SP_LEVEL] = 0;
                midi_cfg.vch[other] = 2;
                KEY_ON(pass, 57, 100), KEY_ON(pass, 64, 100);
                engine_render(pcm, RATE / 2);
                lv[pass] = rms_of(pcm, RATE / 4, RATE / 4);
                KEY_OFF(pass, 57), KEY_OFF(pass, 64);
                midi_cfg.vch[other] = 0;
            }
            int chan_ok = lv[0] < 5.0 && lv[1] > 100.0;
            /* velocity: a soft key quieter than a hard one, unless VELOCITY is 0 */
            double vr[2][2];
            for (int sens = 0; sens < 2; sens++)
                for (int hard = 0; hard < 2; hard++) {
                    FRESH();
                    for (int s = 0; s < NS; s++)
                        song.on[s] = 0;
                    midi_cfg.vel = sens ? 100 : 0;
                    KEY_ON(0, 57, hard ? 127 : 20);
                    engine_render(pcm, RATE / 4);
                    vr[sens][hard] = rms_of(pcm, 0, RATE / 4);
                    KEY_OFF(0, 57);
                }
            midi_cfg.vel = 100;
            int vel_ok = vr[1][1] > 1.3 * vr[1][0] && fabs(vr[0][1] / vr[0][0] - 1.0) < 0.05;
            /* aftertouch to PITCH: two semitones up at full pressure; bend at 12: an octave */
            FRESH();
            for (int s = 0; s < NS; s++)
                song.on[s] = 0;
            midi_cfg.at_to = MT_PITCH, midi_cfg.bend = 12;
            KEY_ON(0, 57, 100);
            SEND2(0xd0, 127); /* channel pressure: full */
            engine_render(pcm, RATE);
            double at_hz = hz_yin(pcm, RATE / 2, RATE / 4);
            SEND2(0xd0, 0);
            SEND(0xe0, 127, 127); /* bend all the way up */
            engine_render(pcm, RATE);
            double bend_hz = hz_yin(pcm, RATE / 2, RATE / 4);
            KEY_OFF(0, 57);
            midi_cfg.at_to = MT_BOW, midi_cfg.bend = 2;
            /* the mod wheel to TONE, and one key's own aftertouch to TONE: that key's BRIGHT only */
            FRESH();
            midi_cfg.mod_to = MT_TONE, midi_cfg.at_to = MT_TONE;
            int ka = KEY_ON(0, 60, 100), kb = KEY_ON(0, 67, 100);
            int bright0 = engine_param_played(ka, SP_BRIGHT);
            SEND(0xa0, 60, 127); /* key 60 pressed hard */
            int poly_a = engine_param_played(ka, SP_BRIGHT), poly_b = engine_param_played(kb, SP_BRIGHT);
            SEND(0xb0, 1, 127); /* the mod wheel up: both */
            int mod_b = engine_param_played(kb, SP_BRIGHT);
            KEY_OFF(0, 60), KEY_OFF(0, 67);
            midi_cfg = keep;
            int expr_ok = fabs(at_hz / 220.0 - 1.1225) < 0.01 && fabs(bend_hz / 440.0 - 1.0) < 0.01 && poly_a == 100 &&
                          poly_b == bright0 && mod_b == 100;
#undef KEY_ON
#undef KEY_OFF
#undef SEND
#undef SEND2
#undef FRESH
            printf("midi keys: selected %d, four on key voices %d %d %d %d (apart 1: %d), a fifth on the voice takes the "
                   "oldest's %d (1: %d); drone stopped and strings muted, a key rms %.0f at %.1f Hz, the drone still "
                   "stopped and let go it stops (1: %d); selected LEVEL 0 rms %.0f, voice %d on channel 2 %.0f (1: %d); "
                   "velocity soft/hard %.0f/%.0f, at VELOCITY 0 %.0f/%.0f (1: %d); aftertouch PITCH %.1f Hz, bend 12 "
                   "%.1f Hz, key aftertouch TONE %d/%d, mod wheel %d (1: %d): %d\n",
                   sel, v[0], v[1], v[2], v[3], apart, v[4], steal_ok, key_rms, key_hz, sound_ok, lv[0], other + 1,
                   lv[1], chan_ok, vr[1][0], vr[1][1], vr[0][0], vr[0][1], vel_ok, at_hz, bend_hz, poly_a, poly_b,
                   mod_b, expr_ok, apart && steal_ok && sound_ok && chan_ok && vel_ok && expr_ok);
            song_default();
            midi_reset();
        }

        /* how the keys play (the MIDI page): SHIFT, SNAP to the scale, PLAY BOW
         * swelling in where a pluck starts at once, HOLD LATCH droning on
         * after the key is let go until it comes again, POLY 1 */
        {
            uint64_t tk = 9000000;
            uint8_t m[3];
#define SEND(a, b, c) (m[0] = (uint8_t)(a), m[1] = (uint8_t)(b), m[2] = (uint8_t)(c), midi_feed(m, 3, tk += 1000))
#define FRESH()                                                                                                       \
    (song_default(), song.gp[GP_CHANGES] = 0, song.fx[FX_SCOUNT] = 0, song.gp[GP_DRIFT] = 0,                          \
     song.lfo[0][LP_DEPTH] = 0, engine_init(RATE), engine_set_playing(0), midi_reset())
#define MUTE_ALL() for (int s_ = 0; s_ < NS; s_++) song.on[s_] = 0
            MidiCfg keep = midi_cfg;
            FRESH();
            MUTE_ALL();
            midi_cfg.shift = 12;
            SEND(0x90, 57, 100);
            engine_render(pcm, RATE);
            double sh_hz = hz_yin(pcm, RATE / 2, RATE / 4);
            SEND(0x80, 57, 0);
            midi_cfg.shift = 0;
            /* SNAP: a key between two of the scale's notes moves onto one; one on it stays */
            float on = (float)song.gp[GP_ROOT], off = on + 1.f, sn_on = engine_scale_snap(on), sn_off = engine_scale_snap(off);
            int snap_ok = fabsf(sn_on - on) < 1e-3f && fabsf(sn_off - off) > 0.2f && fabsf(sn_off - off) <= 1.f;
            /* PLAY BOW against PLUCK: the first 30 ms */
            double first[2];
            for (int b = 0; b < 2; b++) {
                FRESH();
                MUTE_ALL();
                midi_cfg.play = b ? KP_BOW : KP_PLUCK;
                SEND(0x90, 57, 110);
                engine_render(pcm, RATE * 3 / 100);
                first[b] = rms_of(pcm, 0, RATE * 3 / 100);
                SEND(0x80, 57, 0);
            }
            midi_cfg.play = KP_BOTH;
            int bow_ok = first[1] < 0.3 * first[0];
            /* HOLD LATCH, in RINGS: drones after the key is let go; the key again lets it go */
            FRESH();
            MUTE_ALL();
            midi_cfg.hold = KH_LATCH, midi_cfg.play = KP_BOW;
            int lv = (SEND(0x90, 57, 100), midi_voice_of(0, 57));
            SEND(0x80, 57, 0);
            engine_render(pcm, RATE * 3);
            double latched = rms_of(pcm, RATE * 2, RATE / 2);
            SEND(0x90, 57, 100); /* again: let go */
            SEND(0x80, 57, 0);
            for (int i = 0; i < 80 && engine_key_sounding(lv); i++)
                engine_render(pcm, RATE / 4);
            int latch_ok = latched > 100.0 && !engine_key_sounding(lv);
            midi_cfg.hold = KH_SONG, midi_cfg.play = KP_BOTH;
            /* POLY 1: a second key takes the first one's place */
            FRESH();
            midi_cfg.poly = 1;
            int p1 = (SEND(0x90, 60, 100), midi_voice_of(0, 60)), p2 = (SEND(0x90, 64, 100), midi_voice_of(0, 64));
            int poly_ok = p1 == p2 && midi_voice_of(0, 60) < 0;
            SEND(0x80, 64, 0);
            midi_cfg = keep;
#undef SEND
#undef FRESH
#undef MUTE_ALL
            printf("midi key play: SHIFT +12 %.1f Hz (want 440), SNAP %.2f -> %.2f, %.2f stays (1: %d), PLAY BOW "
                   "first 30 ms %.0f against a pluck's %.0f (1: %d), HOLD LATCH drones %.0f after the key, let go "
                   "by it again (1: %d), POLY 1 one voice (1: %d): %d\n",
                   sh_hz, off, sn_off, on, snap_ok, first[1], first[0], bow_ok, latched, latch_ok, poly_ok,
                   fabs(sh_hz - 440.0) < 4.0 && snap_ok && bow_ok && latch_ok && poly_ok);
            song_default();
            midi_reset();
        }

        /* the MIDI page: START + B on a SOUND control, then a CC learns it;
         * the CC then moves it on the voice of the channel it comes on;
         * kept in midi.cfg and read back */
        {
            song_default();
            MidiCfg keep = midi_cfg;
            for (int i = 0; i < PAGE_COUNT && ui_page() != PAGE_SOUND; i++)
                press(BTN_R1);
            for (int i = 0; i < 12; i++)
                press(BTN_UP);
            press(BTN_DOWN); /* the NOTE row ... */
            press(BTN_DOWN), press(BTN_DOWN), press(BTN_DOWN); /* ... down to BRIGHT */
            ui_button(BTN_START, 1), press(BTN_B), ui_button(BTN_START, 0);
            int learning = ui_midi_learning();
            int took = ui_midi_cc(0, 40, 0); /* CC 40 comes: learned */
            midi_cfg.vch[2] = 4;
            int got = ui_midi_cc(3, 40, 127); /* channel 4: voice 3's BRIGHT */
            int b3 = song.sp[2][SP_BRIGHT], b1 = song.sp[0][SP_BRIGHT];
            ui_tick(1200); /* written */
            char cp[512];
            snprintf(cp, sizeof cp, "%s/midi.cfg", out);
            { /* as the version before TYPE 2 and BLEND wrote it: its map still holds */
                static char old[8192];
                FILE *f = fopen(cp, "r");
                size_t n = f ? fread(old, 1, sizeof old - 1, f) : 0;
                if (f)
                    fclose(f);
                old[n] = 0;
                char *rest = strchr(old, '\n');
                if (rest && (f = fopen(cp, "w"))) {
                    fprintf(f, "jdmidi 1 %d %d %d 18%s", NSP, NGP, NLP, rest);
                    fclose(f);
                }
            }
            midi_cfg = keep;
            midi_cfg.bend = 7;
            for (int i = 0; i < nccm; i++) /* not in memory any more: only the file has it */
                if (ccm[i].cc == 40)
                    ccm[i].cc = 41;
            ui_midi_load();
            int kept = midi_cfg.vch[2] == 4 && midi_cfg.bend == 2;
            song.sp[2][SP_BRIGHT] = 50;
            midi_cfg.vch[2] = 4;
            ui_midi_cc(3, 40, 0);
            int kept_map = song.sp[2][SP_BRIGHT] == 0;
            remove(cp);
            midi_cfg = keep;
            while (ui_page() != PAGE_PLAY)
                press(BTN_R1);
            int ok = learning && took && got && b3 == 100 && b1 != 100 && kept && kept_map;
            printf("midi learn: START+B learns %d, CC 40 taken %d, on channel 4 sets voice 3's BRIGHT %d (others %d); "
                   "kept in midi.cfg %d, the map too %d: %d\n",
                   learning, took, b3, b1, kept, kept_map, ok);
            song_default();
        }

        { /* MIDI CC: a setting by its CC, on the selected string; the fixed CCs stay put */
            song_default();
            uint8_t m[3] = {0xb5, 2, 127}; /* channel 6: any channel is heard */
            int mch, mcc, mv, n = 0;
            midi_feed(m, 3, 1000);           /* STRING: 5 */
            m[1] = 16, m[2] = 0;             /* its LEVEL: 0 */
            midi_feed(m, 3, 2000);
            m[1] = 90, m[2] = 127;           /* BPM: the top */
            midi_feed(m, 3, 3000);
            m[1] = 29, m[2] = 0;             /* string 5 muted */
            midi_feed(m, 3, 4000);
            m[1] = 74, m[2] = 100;           /* TONE: a fixed CC, not queued */
            midi_feed(m, 3, 5000);
            while (midi_take_cc(&mch, &mcc, &mv))
                n += ui_midi_cc(mch, mcc, mv);
            int ok = n == 4 && ui_selected_string() == NS - 1 && song.sp[NS - 1][SP_LEVEL] == 0 &&
                     song.sp[0][SP_LEVEL] != 0 && song.gp[GP_BPM] == 200 && !song.on[NS - 1] && song.on[0];
            printf("midi cc: string 5 selected, its level 0, BPM 200, muted; 74 not queued: %d\n", ok);
            song_default();
            midi_reset();
        }

        song_default();
        engine_init(RATE);
        engine_set_playing(0);
        midi_reset();
        const uint8_t start = 0xfa, stop = 0xfc, tick = 0xf8;
        midi_feed(&start, 1, t);
        int started = live.playing;
        for (int i = 0; i < 24 * 8; i++) { /* 8 beats at 120 BPM: a tick each 20.833 ms */
            t += 20833;
            midi_feed(&tick, 1, t);
            engine_render(pcm, 1000); /* about the time between ticks */
        }
        float bpm_in = engine_bpm();
        midi_feed(&stop, 1, t);
        printf("midi clock in: START plays %d, 120 BPM -> %.1f (%d), STOP stops %d\n", started, bpm_in,
               fabsf(bpm_in - 120.f) < 0.5f, !live.playing);

        song_default();
        song.gp[GP_BPM] = 120;
        engine_init(RATE);
        engine_set_playing(1);
        midi_reset();
        midi_set_latency(0.f);
        uint8_t out[64];
        int ticks_out = 0, starts = 0, stops = 0;
        t = 5000000;
        for (int i = 0; i < 400; i++) { /* 4 s in 10 ms steps */
            engine_render(pcm, RATE / 100);
            t += 10000;
            int n = midi_clock_step(t, out, sizeof out);
            for (int k = 0; k < n; k++)
                ticks_out += out[k] == 0xf8, starts += out[k] == 0xfa;
        }
        engine_set_playing(0);
        int n = midi_clock_step(t + 10000, out, sizeof out);
        for (int k = 0; k < n; k++)
            stops += out[k] == 0xfc;
        printf("midi clock out: START %d, %d ticks in 4 s at 120 BPM (want 192: %d), STOP %d\n", starts, ticks_out,
               abs(ticks_out - 192) <= 1, stops);
        midi_reset();

        /* START OUT off: the clock alone, no START or STOP */
        {
            song_default();
            song.gp[GP_BPM] = 120;
            engine_init(RATE);
            engine_set_playing(1);
            midi_reset();
            midi_cfg.start_out = 0;
            int tk = 0, ss = 0;
            for (int i = 0; i < 100; i++) {
                engine_render(pcm, RATE / 100);
                t += 10000;
                int k = midi_clock_step(t, out, sizeof out);
                for (int j = 0; j < k; j++)
                    tk += out[j] == 0xf8, ss += out[j] == 0xfa || out[j] == 0xfc;
            }
            engine_set_playing(0);
            int k = midi_clock_step(t + 10000, out, sizeof out);
            for (int j = 0; j < k; j++)
                ss += out[j] == 0xfa || out[j] == 0xfc;
            midi_cfg.start_out = 1;
            midi_reset();
            printf("midi start out off: %d ticks, %d START / STOP (want ticks, none: %d)\n", tk, ss, tk > 40 && !ss);
        }

        /* the MIDI page's MIDI CLOCK rows: CLOCK IN, START IN, IN DIV over
         * CLOCK OUT, START OUT, OUT DIV; B down / off, X up / on */
        {
            song_default();
            for (int i = 0; i < PAGE_COUNT && ui_page() != PAGE_MIDI; i++)
                press(BTN_R1);
            for (int i = 0; i < 4; i++)
                press(BTN_UP);
            for (int i = 0; i < 6; i++)
                press(BTN_LEFT);
            for (int i = 0; i < 4; /* past the voices' channels in and out, KEYS and PLAY */ i++)
                press(BTN_DOWN);
            int g[7];
            press(BTN_B); /* CLOCK IN off */
            g[0] = song.gp[GP_MIDI];
            press(BTN_DOWN), press(BTN_B); /* CLOCK OUT off */
            g[1] = song.gp[GP_MIDI];
            press(BTN_UP), press(BTN_X); /* CLOCK IN on again: in only */
            g[2] = song.gp[GP_MIDI];
            press(BTN_RIGHT), press(BTN_B); /* START IN off */
            g[3] = song.gp[GP_MIDISTART];
            press(BTN_DOWN), press(BTN_B); /* START OUT off */
            g[4] = midi_cfg.start_out;
            press(BTN_RIGHT), press(BTN_X), press(BTN_X); /* OUT DIV x2 */
            g[5] = midi_cfg.out_div;
            press(BTN_UP), press(BTN_B), press(BTN_B); /* IN DIV 1/2 */
            g[6] = midi_cfg.in_div;
            int ok = ui_page() == PAGE_MIDI && g[0] == MIDI_SEND && g[1] == MIDI_OFF && g[2] == MIDI_FOLLOW &&
                     g[3] == 1 && g[4] == 0 && g[5] == CLKDIV_X2 && g[6] == CLKDIV_HALF;
            shot(test_dir, "midi_clock", fb);
            press(BTN_X), press(BTN_X);                    /* IN DIV x1 */
            press(BTN_DOWN), press(BTN_B), press(BTN_B);   /* OUT DIV x1 */
            press(BTN_LEFT), press(BTN_X);                 /* START OUT on */
            press(BTN_UP), press(BTN_X);                   /* START IN on */
            press(BTN_LEFT), press(BTN_DOWN), press(BTN_X); /* CLOCK OUT on */
            ok &= song.gp[GP_MIDI] == MIDI_AUTO && song.gp[GP_MIDISTART] == 0 && midi_cfg.start_out == 1 &&
                  midi_cfg.in_div == CLKDIV_X1 && midi_cfg.out_div == CLKDIV_X1;
            for (int i = 0; i < 7; i++)
                press(BTN_UP);
            printf("midi clock switches: CLOCK IN off -> SEND, CLOCK OUT off -> OFF, CLOCK IN on -> FOLLOW, START IN "
                   "off -> IGNORE, START OUT off, OUT DIV x2, IN DIV 1/2, and all back (1: %d)\n", ok);
            song_default();
        }

        /* the shared controls (brickio's padnav) on a settings page: X up, B down, Y the dice, L2 tapped alone plucks,
         * L2 with X a step that doesn't pluck */
        {
            song_default();
            for (int i = 0; i < PAGE_COUNT && ui_page() != PAGE_MIDI; i++)
                press(BTN_R1);
            for (int i = 0; i < 4; i++)
                press(BTN_UP);
            for (int i = 0; i < 6; i++)
                press(BTN_LEFT);
            for (int i = 0; i < 3; i++)
                press(BTN_DOWN);
            int d0 = midi_cfg.out_div;
            press(BTN_Y); /* the MIDI page's settings have no dice */
            int no_dice = midi_cfg.out_div == d0;
            for (int i = 0; i < PAGE_COUNT && ui_page() != PAGE_SOUND; i++)
                press(BTN_R1);
            press(BTN_DOWN), press(BTN_DOWN); /* a string's setting mid-range */
            Song s0 = song;
            press(BTN_X);
            int up = memcmp(&s0, &song, sizeof song) != 0;
            press(BTN_B);
            int down = memcmp(&s0, &song, sizeof song) == 0;
            int seen = 0;
            for (int i = 0; i < 20 && !seen; i++) {
                Song was = song;
                press(BTN_Y);
                seen = memcmp(&was, &song, sizeof song) != 0;
            }
            seen &= no_dice;
            int before = hand_plucks_now();
            press(BTN_L2);
            int plucked = hand_plucks_now() == before + 1;
            ui_button(BTN_L2, 1), press(BTN_X), ui_button(BTN_L2, 0);
            int fine_no_pluck = hand_plucks_now() == before + 1;
            printf("shared controls: X up %d, B down %d, Y dice %d, L2 tap plucks %d, L2 + X no pluck %d (1: %d)\n",
                   up, down, seen, plucked, fine_no_pluck, up && down && seen && plucked && fine_no_pluck);
            song_default();
        }

        /* the divisions: OUT DIV x2 sends twice the ticks; IN DIV 1/2 follows
         * a 120 BPM clock at 60, its phase held at half the clock's count */
        {
            song_default();
            song.gp[GP_BPM] = 120;
            engine_init(RATE);
            engine_set_playing(1);
            midi_reset();
            midi_cfg.out_div = CLKDIV_X2;
            int tk = 0;
            for (int i = 0; i < 400; i++) {
                engine_render(pcm, RATE / 100);
                t += 10000;
                int k = midi_clock_step(t, out, sizeof out);
                for (int j = 0; j < k; j++)
                    tk += out[j] == 0xf8;
            }
            engine_set_playing(0);
            midi_clock_step(t + 10000, out, sizeof out);
            midi_cfg.out_div = CLKDIV_X1;

            song_default();
            engine_init(RATE);
            engine_set_playing(0);
            midi_reset();
            midi_set_latency(0.f);
            midi_cfg.in_div = CLKDIV_HALF;
            midi_feed(&start, 1, t);
            double perr = 0.0;
            for (int i = 0; i < 24 * 16; i++) { /* 16 beats of the clock at 120 BPM */
                t += 20833;
                midi_feed(&tick, 1, t);
                engine_render(pcm, 1000);
            }
            /* 384 ticks at half time: 32 of the drone's 16ths, less what is in the pipe */
            perr = fabs(fmod(engine_position() - 32.0 + 8.0, 16.0) - 8.0);
            float half = engine_bpm();
            midi_feed(&stop, 1, t);
            midi_cfg.in_div = CLKDIV_X1;
            midi_reset();
            printf("midi clock divisions: OUT x2 %d ticks in 4 s at 120 BPM (want 384: %d); IN 1/2 a 120 BPM clock -> "
                   "%.1f BPM, %.2f 16ths off (want 60, under 1: %d)\n",
                   tk, abs(tk - 384) <= 2, half, perr, fabsf(half - 60.f) < 0.5f && perr < 1.0);
        }

    /* ---- the SONG page's MIDI setting: AUTO follows a clock coming in and
     * sends one, SEND only sends (and ignores one coming in), FOLLOW only
     * follows, OFF neither; the setting cycles on the page with X */
    {
        static int16_t pcm[2048 * 2 * 24];
        const uint8_t start = 0xfa, stop = 0xfc, tick = 0xf8;
        int got[NMIDIMODE][2], ok = 1;
        static const int want[NMIDIMODE][2] = {{1, 1}, {0, 1}, {1, 0}, {0, 0}}; /* follows, sends */
        for (int m = 0; m < NMIDIMODE; m++) {
            song_default();
            song.gp[GP_MIDI] = m;
            engine_init(RATE);
            engine_set_playing(0);
            midi_reset();
            midi_set_latency(0.f);
            uint64_t t = 1000000;
            midi_feed(&start, 1, t);
            for (int i = 0; i < 48; i++) {
                t += 20833;
                midi_feed(&tick, 1, t);
                engine_render(pcm, 1000);
            }
            got[m][0] = midi_following() && live.playing;
            midi_feed(&stop, 1, t);
            engine_set_playing(0);
            midi_reset();
            engine_set_playing(1);
            uint8_t out[64];
            int ticks = 0;
            for (int i = 0; i < 100; i++) {
                engine_render(pcm, RATE / 100);
                t += 10000;
                int n = midi_clock_step(t, out, sizeof out);
                for (int k = 0; k < n; k++)
                    ticks += out[k] == 0xf8;
            }
            engine_set_playing(0);
            midi_clock_step(t + 10000, out, sizeof out);
            got[m][1] = ticks > 0;
            ok &= got[m][0] == want[m][0] && got[m][1] == want[m][1];
        }
        midi_reset();
        /* saved with the song, and a v0.13 save (JDR17) loads with AUTO and FOLLOW */
        song_default();
        song.gp[GP_MIDI] = MIDI_FOLLOW, song.gp[GP_MIDISTART] = 1;
        char sp[600];
        snprintf(sp, sizeof sp, "%s/midi_mode.jds", test_dir);
        song_save(sp);
        song_default();
        int page = song_load(sp) && song.gp[GP_MIDI] == MIDI_FOLLOW && song.gp[GP_MIDISTART] == 1;
        {
            /* the song as the raw JDR20 file it was saved as before JDS2 */
            static unsigned char buf[sizeof(Song)];
            size_t got = jdr20(&song, buf);
            FILE *f;
            /* JDR17: 28 string params (no ACCENT) and 32 global params */
            static unsigned char old[sizeof(Song)];
            size_t n = offsetof(Song, sp), gp = offsetof(Song, gp);
            memcpy(old, buf, n);
            for (int v = 0; v < NS; v++, n += 28 * sizeof(int))
                memcpy(old + n, buf + offsetof(Song, sp) + (size_t)v * NSP * sizeof(int), 28 * sizeof(int));
            memcpy(old + n, buf + gp, 32 * sizeof(int));
            n += 32 * sizeof(int);
            memcpy(old + n, buf + gp + 34 * sizeof(int), got - gp - 34 * sizeof(int));
            n += got - gp - 34 * sizeof(int);
            uint32_t magic = 0x4a445211u;
            memcpy(old, &magic, 4);
            f = fopen(sp, "wb");
            if (f) {
                fwrite(old, 1, n, f);
                fclose(f);
            }
            song.gp[GP_MIDI] = MIDI_OFF;
            page &= song_load(sp) && song.gp[GP_MIDI] == MIDI_AUTO && song.gp[GP_MIDISTART] == 0 &&
                    song.gp[GP_PULSE] == 5;
        }
        song_default();
        printf("midi modes (follows, sends): AUTO %d %d, SEND %d %d, FOLLOW %d %d, OFF %d %d; saved, and an older save loads %d "
               "(want 1: %d)\n",
               got[0][0], got[0][1], got[1][0], got[1][1], got[2][0], got[2][1], got[3][0], got[3][1], page,
               ok && page);
    }
    /* ---- the Brick clock link and MIDI clock-only (midi.c, link.c) */
    {
        static int16_t pcm[2048 * 2 * 24];
        const uint8_t start = 0xfa, stop = 0xfc, tick = 0xf8;
        /* clock only: START and STOP pass by, the tempo still follows */
        aclock_init(RATE, 0); /* nothing from the sync tests: the engine's position less the latency */
        song_default();
        song.gp[GP_MIDISTART] = 1;
        engine_init(RATE);
        engine_set_playing(0);
        midi_reset();
        midi_set_latency(0.f);
        uint64_t t = 1000000;
        midi_feed(&start, 1, t);
        int start_ignored = !live.playing;
        for (int i = 0; i < 48; i++) {
            t += 20833;
            midi_feed(&tick, 1, t);
            engine_render(pcm, 1000);
        }
        int tempo = midi_following() && fabsf(engine_bpm() - 120.f) < 0.2f;
        engine_set_playing(1); /* started by hand */
        midi_feed(&stop, 1, t);
        int stop_ignored = live.playing;
        engine_set_playing(0);

        /* the link: a leader at 137.37 BPM sends where its sound is every 20 ms;
         * this one, stopped, joins it mid-song and holds it */
        static const double tempos[] = {137.37, 200.0, 224.5, 250.0};
        double worst_ms_at[4], worst_ms = 0.0, bpm = 0.0, lat = 512.0 / RATE, lead0 = 37.25;
        int joined = 1, exact_tempo = 1;
        uint8_t msg[16];
        for (int k = 0; k < 4; k++) {
            bpm = tempos[k];
            song_default();
            song.gp[GP_MIDISTART] = 0;
            engine_init(RATE);
            engine_set_playing(0);
            midi_reset();
            midi_set_latency((float)lat);
            t = 5000000;
            double worst = 0.0;
            for (int i = 0; i < 400; i++) { /* 8 s */
                double lead = lead0 + (double)(t - 5000000) * 1e-6 * bpm / 15.0;
                /* after a few seconds, how far this one's sound is from the leader's, now */
                if (i > 150) {
                    double heard = engine_position() - lat * engine_bpm() / 15.0;
                    double e = fabs(lead - heard);
                    worst = e > worst ? e : worst;
                }
                int n = midi_link_pos(msg, sizeof msg, lead, bpm, 1);
                /* it arrives 0.15 to 0.45 ms after it was sent (USB through the hub and
                 * the thread waking), at random, while this one plays on */
                int late = (int)(0.00015 * RATE) + rand() % (int)(0.0003 * RATE + 1);
                engine_render(pcm, late);
                midi_feed(msg, n, t + (uint64_t)late * 1000000 / RATE);
                if (i == 0)
                    joined &= live.playing;
                engine_render(pcm, RATE / 50 - late);
                t += 20000;
            }
            worst_ms_at[k] = worst * 15000.0 / bpm;
            worst_ms = fmax(worst_ms, worst_ms_at[k]);
            exact_tempo &= fabs(engine_bpm() - bpm) < 0.001;
        }
        /* the leader stops: so does this one */
        int n = midi_link_pos(msg, sizeof msg, 0.0, bpm, 0);
        midi_feed(msg, n, t);
        int stops = !live.playing;

        /* clock only over the link: started by hand somewhere else, it lines up the bar */
        song.gp[GP_MIDISTART] = 1;
        midi_reset();
        engine_init(RATE);
        engine_set_playing(0);
        engine_set_playing(1);
        engine_set_position(5.3);
        double bar_err = 99.0;
        for (int i = 0; i < 150; i++) {
            double lead = lead0 + (double)(t - 5000000) * 1e-6 * bpm / 15.0;
            n = midi_link_pos(msg, sizeof msg, lead, bpm, 1);
            midi_feed(msg, n, t);
            engine_render(pcm, RATE / 50);
            t += 20000;
            if (i == 149) {
                double heard = engine_position() - lat * engine_bpm() / 15.0;
                double d = lead + (20000 * 1e-6 + 0.0003) * bpm / 15.0 - heard;
                bar_err = fabs(d - 16.0 * floor((d + 8.0) / 16.0));
            }
        }
        n = midi_link_pos(msg, sizeof msg, 0.0, bpm, 0);
        midi_feed(msg, n, t);
        int no_stop = live.playing; /* the clock only: the leader stopping doesn't stop it */
        engine_set_playing(0);
        song.gp[GP_MIDISTART] = 0;

        /* a Brick following another clock passes it on to the ones linked to it */
        midi_reset();
        midi_set_latency(0.f);
        engine_init(RATE);
        t = 9000000;
        midi_feed(&start, 1, t);
        for (int i = 0; i < 48; i++) {
            t += 20833;
            midi_feed(&tick, 1, t);
            engine_render(pcm, 1000);
        }
        n = midi_link_step(t + 1, msg, sizeof msg);
        int relays = midi_following() && n == 14 && msg[0] == 0xf0 && msg[1] == 0x7d && msg[13] == 0xf7;
        midi_feed(&stop, 1, t);
        midi_reset();

        /* the follower's USB descriptors, and the leader finding a linked Brick
         * in a stand-in sysfs: not the test memory stick with the same ids */
        uint8_t d[256];
        int dn = link_descriptors(d, sizeof d), sn = link_strings(d + 128, 128);
        /* the head (12 bytes) and the full- and high-speed counts (8), then the
         * interface (9) and its bulk OUT endpoint (7), for each speed */
        int desc = dn == 52 && d[0] == 3 && d[20 + 5] == 0xff && d[20 + 6] == LINK_SUBCLASS &&
                   d[20 + 7] == LINK_PROTOCOL && d[29 + 2] == 0x01 && d[29 + 3] == 2 && d[45 + 4] == 0 &&
                   d[45 + 5] == 2 && sn > 16;
        char fs[600], fp[800];
        snprintf(fs, sizeof fs, "%s.fakeusb", test_dir);
        mkdir(fs, 0755);
        const char *const tree[][2] = {
            {"1-1.3/idVendor", "1d6b"},           {"1-1.3/idProduct", "0104"},
            {"1-1.3/busnum", "1"},                {"1-1.3/devnum", "5"},
            {"1-1.3/1-1.3:1.0/bInterfaceClass", "ff"}, {"1-1.3/1-1.3:1.0/bInterfaceSubClass", "42"},
            {"1-1.3/1-1.3:1.0/bInterfaceProtocol", "4c"}, {"1-1.3/1-1.3:1.0/ep_02/direction", "out"},
            {"1-1.3/1-1.3:1.0/ep_02/type", "Bulk"}, {"1-1.3/1-1.3:1.0/ep_02/bEndpointAddress", "02"},
            {"1-1.4/idVendor", "1d6b"},           {"1-1.4/idProduct", "0104"},
            {"1-1.4/busnum", "1"},                {"1-1.4/devnum", "6"},
            {"1-1.4/1-1.4:1.0/bInterfaceClass", "08"},
        };
        for (size_t k = 0; k < sizeof tree / sizeof tree[0]; k++) {
            snprintf(fp, sizeof fp, "%s/%s", fs, tree[k][0]);
            for (char *c = fp + strlen(fs) + 1; *c; c++)
                if (*c == '/') {
                    *c = 0;
                    mkdir(fp, 0755);
                    *c = '/';
                }
            FILE *f = fopen(fp, "w");
            if (f) {
                fprintf(f, "%s\n", tree[k][1]);
                fclose(f);
            }
        }
        LinkDev ld[4];
        int found = link_find(fs, ld, 4);
        int finds = found == 1 && ld[0].bus == 1 && ld[0].dev == 5 && ld[0].ep == 0x02;
        /* plain MIDI clock from outside gear at 250 BPM (a tick every 10 ms): how close the ticks alone hold it */
        song_default();
        engine_init(RATE);
        engine_set_playing(0);
        midi_reset();
        midi_set_latency(0.f);
        t = 20000000;
        midi_feed(&start, 1, t);
        engine_render(pcm, 64);
        /* each tick arrives 0 to 2 ms late at random (USB, the thread waking) while this one plays on;
         * how much its sound wobbles around its average offset (that average is the cable's own delay) */
        static double tk_err[24 * 8];
        int ne = 0;
        for (int i = 1; i <= 24 * 32; i++) {
            int late = rand() % (int)(0.002 * RATE + 1);
            engine_render(pcm, late);
            midi_feed(&tick, 1, t + 10000 + (uint64_t)late * 1000000 / RATE);
            engine_render(pcm, RATE / 100 - late);
            t += 10000;
            if (i > 24 * 24 && ne < 24 * 8)
                tk_err[ne++] = engine_position() - i / 6.0;
        }
        midi_feed(&stop, 1, t);
        midi_reset();
        double mean = 0.0, wob = 0.0;
        for (int k = 0; k < ne; k++)
            mean += tk_err[k] / ne;
        for (int k = 0; k < ne; k++)
            wob = fmax(wob, fabs(tk_err[k] - mean));
        double tick_ms = wob * 15000.0 / 250.0;
        printf("midi clock in at 250 BPM: the tempo %.1f, the sound within %.3f ms of steady, ticks up to 2 ms late "
               "(want under 0.5: %d)\n",
               engine_bpm(), tick_ms, tick_ms < 0.5);
        printf("clock only: START ignored %d, STOP ignored %d, the tempo followed %d (want 1: %d)\n", start_ignored,
               stop_ignored, tempo, start_ignored && stop_ignored && tempo);
        printf("link sync: joins mid-song %d, the exact tempo %d, the sound within %.3f / %.3f / %.3f / %.3f ms of the "
               "leader's at 137.37 / 200 / 224.5 / 250 BPM (want under 0.25: %d), stops with it %d; clock only: the bar within %.3f steps %d, keeps playing %d; "
               "a follower passes the clock on %d (want 1: %d)\n",
               joined, exact_tempo, worst_ms_at[0], worst_ms_at[1], worst_ms_at[2], worst_ms_at[3], worst_ms < 0.25,
               stops, bar_err, bar_err < 0.01, no_stop, relays,
               joined && exact_tempo && worst_ms < 0.25 && stops && bar_err < 0.01 && no_stop && relays);
        printf("link usb: descriptors %d (%d bytes), strings %d, a linked Brick found %d (bus %d device %d endpoint "
               "0x%02x), the memory stick passed over %d (want 1: %d)\n",
               desc, dn, sn > 16, finds, found ? ld[0].bus : 0, found ? ld[0].dev : 0, found ? ld[0].ep : 0,
               found == 1, desc && finds);
    }

        { /* JUMP: a click in a clean tone is found; a tone, a square wave, a crushed tone and the drone are not */
            static int16_t b[48000 * 2];
            unsigned seg[5];
            for (int k = 0; k < 4; k++) {
                for (int i = 0; i < 48000; i++) {
                    double ph = 2 * M_PI * 220.0 * i / 48000.0, x = k == 2 ? (sin(ph) > 0 ? 0.5 : -0.5) : 0.4 * sin(ph);
                    if (k == 3)
                        x = floor(x * 8.0) / 8.0;
                    if (k == 1 && i == 30000)
                        x += 0.5;
                    b[i * 2] = b[i * 2 + 1] = (int16_t)(x * 32767);
                }
                if (k >= 2)
                    perf_audio_output(b, 48000); /* a second of it first: the switch to it is a jump of its own */
                unsigned before = perf_jumps();
                perf_audio_output(b, 48000);
                seg[k] = perf_jumps() - before;
            }
            song_default();
            engine_init(RATE);
            engine_set_playing(1);
            for (int i = 0; i < 4; i++) /* settle */
                engine_render(b, 512), perf_audio_output(b, 512);
            unsigned before = perf_jumps();
            for (int i = 0; i < 20 * RATE / 512; i++) {
                engine_render(b, 512);
                perf_audio_output(b, 512);
            }
            seg[4] = perf_jumps() - before;
            engine_set_playing(0);
            printf("perflog jumps: tone %u, tone with a click %u, square %u, crushed %u, 20 s of the drone %u "
                   "(want 0 1 0 0 0: %d)\n", seg[0], seg[1], seg[2], seg[3], seg[4],
                   seg[0] == 0 && seg[1] == 1 && seg[2] == 0 && seg[3] == 0 && seg[4] == 0);
            song_default();
            engine_init(RATE);
        }

        /* the Brick Pro's left stick: bowing by hand, lighter or harder, and
         * a bend of two semitones */
        double lvl[2];
        for (int k = 0; k < 2; k++) {
            song_default();
            song.gp[GP_CHANGES] = 0, song.gp[GP_DRIFT] = 0, song.lfo[0][LP_DEPTH] = 0;
            song.fx[FX_SCOUNT] = 0, song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
            song.gp[GP_SUB] = 0;
            for (int s = 0; s < NS; s++)
                song.on[s] = s == 1, song.sp[s][SP_PON] = song.sp[s][SP_BON] = 0, song.sp[s][SP_BOW] = 0;
            engine_init(RATE);
            engine_set_playing(1);
            engine_bow_pressure(1, k ? 1.0f : 0.25f);
            engine_bow(1, 1);
            engine_render(pcm, RATE * 3);
            lvl[k] = live.meter[1];
            engine_bow(1, 0);
            engine_bow_pressure(1, 1.f);
        }
        song_default();
        song.gp[GP_CHANGES] = 0, song.gp[GP_DRIFT] = 0, song.lfo[0][LP_DEPTH] = 0;
        song.fx[FX_SCOUNT] = 0, song.fx[FX_DMIX] = song.fx[FX_VSEND] = 0;
        for (int s = 0; s < NS; s++)
            song.on[s] = s == 0, song.sp[s][SP_PON] = song.sp[s][SP_BON] = 0;
        engine_init(RATE);
        engine_set_playing(1);
        engine_render(pcm, RATE * 2);
        double f_flat = hz_yin(pcm, RATE, RATE / 4);
        engine_express_bend(0, 2.f);
        engine_render(pcm, RATE * 2);
        double f_bent = hz_yin(pcm, RATE, RATE / 4);
        engine_express_bend(0, 0.f);
        printf("stick: bow light %.3f, hard %.3f (lighter is softer: %d); bend +2 x%.3f (want 1.122: %d)\n", lvl[0],
               lvl[1], lvl[0] < lvl[1] * 0.8, f_bent / f_flat, fabs(f_bent / f_flat - 1.1225) < 0.006);

        /* the sticks' reach: a stick that goes only 70% of the way still bows
         * at full once it has been there; a round gate's diagonal reaches
         * both ends; the bow covers the engine's whole range */
        float sv[STK_AXES];
        sticks_reset(0.6f);
        sticks_axis(STK_LY, -22937); /* 70% up */
        sticks_read(sv);
        float up70 = -sv[STK_LY];
        sticks_axis(STK_LY, 0);
        sticks_axis(STK_RX, 23170), sticks_axis(STK_RY, -23170); /* up and right on a round gate: 0.707 each */
        sticks_axis(STK_RX, 32767), sticks_axis(STK_RX, 23170); /* (the stick has been all the way across) */
        sticks_axis(STK_RY, -32767), sticks_axis(STK_RY, -23170);
        sticks_read(sv);
        float diag_x = sv[STK_RX], diag_y = -sv[STK_RY];
        sticks_axis(STK_RX, 300), sticks_axis(STK_RY, -300); /* resting near the centre */
        sticks_read(sv);
        int rest = sv[STK_RX] == 0.f && sv[STK_RY] == 0.f;
        float bp0 = stick_bow_pressure(0.f), bp_light = stick_bow_pressure(0.05f), bp_full = stick_bow_pressure(1.f);
        printf("stick reach: 70%% stick up -> %.2f (want 1: %d); diagonal -> %.2f %.2f (want both 1: %d); rest 0: %d; "
               "bow %.2f .. %.2f .. %.2f (want 0, light, 1.5: %d)\n",
               up70, up70 > 0.99f, diag_x, diag_y, diag_x > 0.99f && diag_y > 0.99f, rest, bp0, bp_light, bp_full,
               bp0 == 0.f && bp_light > 0.f && bp_light < 0.2f && fabsf(bp_full - 1.5f) < 1e-4f);

        /* the right stick: HARM from OFF up to the 5th and back, with no
         * flicker between two steps; the mapped control's whole range */
        int held = -1000, h_half, h_full, flips = 0, last;
        h_half = stick_control(&held, 0, 0, 4, 0.5f);
        last = h_half;
        for (int i = 0; i < 200; i++) { /* a hand trembling at a step's edge */
            int v = stick_control(&held, 0, 0, 4, 0.625f + 0.05f * sinf(i * 0.7f));
            flips += v != last, last = v;
        }
        h_full = stick_control(&held, 0, 0, 4, 1.f);
        int vheld = -1000;
        int lo = stick_control(&vheld, 40, 0, 100, -1.f), mid = stick_control(&vheld, 40, 0, 100, 0.5f),
            hi = stick_control(&vheld, 40, 0, 100, 1.f);
        printf("right stick: HARM OFF -> half %d, full %d (want 2, 4: %d), flicker %d (want under 2: %d); "
               "BRIGHT 40 -> %d %d %d (want 0 70 100: %d)\n",
               h_half, h_full, h_half == 2 && h_full == 4, flips, flips < 2, lo, mid, hi, lo == 0 && mid == 70 && hi == 100);

        /* a control played from the stick sounds as the song's would, and
         * leaves the song as it was */
        double e[2][2];
        for (int k = 0; k < 2; k++) {
            song_default();
            song.gp[GP_CHANGES] = 0, song.gp[GP_DRIFT] = 0, song.lfo[0][LP_DEPTH] = 0;
            for (int s = 0; s < NS; s++)
                song.on[s] = s == 0, song.sp[s][SP_PON] = 0;
            if (k == 0)
                song.sp[0][SP_HARM] = 2, song.sp[0][SP_FOLD] = 60;
            engine_init(RATE);
            engine_set_playing(1);
            if (k == 1)
                engine_express_param(0, SP_HARM, 1, 2), engine_express_param(0, SP_FOLD, 1, 60);
            engine_render(pcm, RATE);
            e[k][0] = 0, e[k][1] = live.meter[0];
            for (int i = 0; i < RATE * 2; i++)
                e[k][0] += (double)pcm[i] * pcm[i];
            engine_express_param(0, SP_HARM, 0, 0), engine_express_param(0, SP_FOLD, 0, 0);
        }
        int song_kept = song.sp[0][SP_HARM] == 0 && song.sp[0][SP_FOLD] == 0;
        printf("stick control: HARM 3RD and FOLD 60 played live as from the song %d (energy %.4g / %.4g), song kept %d\n",
               fabs(e[0][0] - e[1][0]) <= 1e-9 * e[0][0], e[0][0], e[1][0], song_kept);

        /* the lights: written as colours and given back at the end */
        char ld[600], lp[700];
        snprintf(ld, sizeof ld, "%s/led_anim", out_dir);
        char mk[700];
        snprintf(mk, sizeof mk, "mkdir -p '%s'", ld);
        if (system(mk) != 0)
            printf("lights: no folder\n");
        /* as MustardOS leaves them: brightness 0 */
        const char *files[8][2] = {{"effect_rgb_hex_l", "00FF00 "}, {"effect_rgb_hex_r", "0000FF "},
                                   {"effect_l", "2"},           {"effect_r", "2"},
                                   {"max_scale", "0"},          {"effect_enable", "0"},
                                   {"effect_cycles_l", "3"},    {"effect_cycles_r", "3"}};
        for (int i = 0; i < 8; i++) {
            snprintf(lp, sizeof lp, "%s/%s", ld, files[i][0]);
            FILE *f = fopen(lp, "w");
            if (f)
                fprintf(f, "%s\n", files[i][1]), fclose(f);
        }
        int found = leds_open(ld);
        leds_show(stick_led_colour(0xff8018, 1.f), stick_led_colour(0x18e8a0, 0.5f));
        char got[8][32];
#define LED_READ(n)                                                                                                    \
    for (int i = 0; i < (n); i++) {                                                                                    \
        snprintf(lp, sizeof lp, "%s/%s", ld, files[i][0]);                                                             \
        FILE *f = fopen(lp, "r");                                                                                      \
        got[i][0] = 0;                                                                                                 \
        if (f) {                                                                                                       \
            if (!fgets(got[i], sizeof got[i], f))                                                                      \
                got[i][0] = 0;                                                                                         \
            fclose(f);                                                                                                 \
        }                                                                                                              \
        got[i][strcspn(got[i], " \n")] = 0;                                                                            \
    }
        LED_READ(8)
        int shown_ok = !strcmp(got[0], "FF8018") && !strcmp(got[2], "4") && !strcmp(got[3], "4") &&
                       !strcmp(got[4], "60") && !strcmp(got[5], "1") && !strcmp(got[6], "-1");
        printf("lights: found %d, left %s right %s effect %s/%s brightness %s enable %s cycles %s (want FF8018 and a "
               "dimmer green, effect 4, brightness 60, enable 1, cycles -1: %d)",
               found, got[0], got[1], got[2], got[3], got[4], got[5], got[6], shown_ok);
        leds_close();
        LED_READ(8)
#undef LED_READ
        printf("; given back %s %s brightness %s cycles %s (want 00FF00 0000FF 0 3: %d)\n", got[0], got[1], got[4],
               got[6], !strcmp(got[0], "00FF00") && !strcmp(got[1], "0000FF") && !strcmp(got[4], "0") &&
                   !strcmp(got[6], "3"));
    }

    { /* the Brick Pro's rings, LED by LED (frame_hex): the left stick up lights the left ring's upper corners,
       * the right stick right the right ring's right corners; the rest dark; given back at the end */
        char ld[600], lp[700], mk[700];
        snprintf(ld, sizeof ld, "%s/led_frame", out_dir);
        snprintf(mk, sizeof mk, "mkdir -p '%s'", ld);
        if (system(mk) != 0)
            printf("rings: no folder\n");
        const char *files[][2] = {{"effect_rgb_hex_l", "000000 "}, {"effect_rgb_hex_r", "000000 "}, {"effect_l", "4"},
                                  {"effect_r", "4"}, {"effect_m", "4"}, {"max_scale", "0"}, {"effect_enable", "1"},
                                  {"frame_hex", "000000 "}};
        for (int i = 0; i < 8; i++) {
            snprintf(lp, sizeof lp, "%s/%s", ld, files[i][0]);
            FILE *f = fopen(lp, "w");
            if (f)
                fprintf(f, "%s\n", files[i][1]), fclose(f);
        }
        setenv("JD_LED_FRAME", "1", 1);
        int found = leds_open(ld);
        uint32_t l[4], r[4];
        stick_ring(0.f, 1.f, 0xff8018, l);
        stick_ring(1.f, 0.f, 0x18e8a0, r);
        leds_show_rings(l, r);
        char frame[400] = "", en[16] = "";
        snprintf(lp, sizeof lp, "%s/frame_hex", ld);
        FILE *f = fopen(lp, "r");
        if (f) {
            if (!fgets(frame, sizeof frame, f))
                frame[0] = 0;
            fclose(f);
        }
        snprintf(lp, sizeof lp, "%s/effect_enable", ld);
        if ((f = fopen(lp, "r"))) {
            if (!fgets(en, sizeof en, f))
                en[0] = 0;
            fclose(f);
        }
        unsigned v[23] = {0};
        int n = 0;
        for (char *q = frame; n < 23 && sscanf(q, "%6x", &v[n]) == 1; q += 7)
            n++;
        int lit[23];
        for (int i = 0; i < 23; i++)
            lit[i] = v[i] != 0;
        /* 11-14 the left ring (upper left, lower left, lower right, upper right), 15-18 the right */
        int ok = found && n == 23 && lit[10] && !lit[11] && !lit[12] && lit[13] && !lit[14] && !lit[15] && lit[16] &&
                 lit[17] && v[10] == 0xff8018 && v[16] == 0x18e8a0 && en[0] == '0';
        for (int i = 0; i < 23; i++)
            if (i < 10 || i > 17)
                ok &= !lit[i];
        leds_close();
        unsetenv("JD_LED_FRAME");
        snprintf(lp, sizeof lp, "%s/frame_hex", ld);
        if ((f = fopen(lp, "r"))) {
            if (!fgets(frame, sizeof frame, f))
                frame[0] = 0;
            fclose(f);
        }
        snprintf(lp, sizeof lp, "%s/effect_enable", ld);
        if ((f = fopen(lp, "r"))) {
            if (!fgets(en, sizeof en, f))
                en[0] = 0;
            fclose(f);
        }
        int back = strncmp(frame, "000000 000000", 13) == 0 && en[0] == '1';
        printf("rings: left up lights the left ring's upper corners, right right the right ring's right corners, the "
               "rest dark: %d; given back (dark frame, effects on): %d\n", ok, back);
    }

    { /* the top bar's level meter: full scale on the left lights the left half to its red end, silence on the
       * right leaves the right half dark; -21 dB lights two LEDs from the centre */
        uint32_t b[8];
        level_bar(1.f, 0.f, b);
        int full = b[0] && b[1] && b[2] && b[3] && !b[4] && !b[5] && !b[6] && !b[7] && ((b[0] >> 16) & 255) > 200 &&
                   ((b[0] >> 8) & 255) < 60;
        level_bar(0.0891f, 0.0891f, b);
        int half = b[3] && b[2] && !b[1] && !b[0] && b[4] && b[5] && !b[6] && !b[7];
        /* shown in the frame, LEDs 1-8 */
        char ld[600], lp[700], mk[700];
        snprintf(ld, sizeof ld, "%s/led_bar", out_dir);
        snprintf(mk, sizeof mk, "mkdir -p '%s' && cp '%s/led_frame/'* '%s/'", ld, out_dir, ld);
        int shown = 0;
        if (system(mk) == 0) {
            setenv("JD_LED_FRAME", "1", 1);
            leds_open(ld);
            uint32_t z[4] = {0, 0, 0, 0};
            level_bar(1.f, 1.f, b);
            leds_set_bar(b);
            leds_show_rings(z, z);
            char frame[400] = "";
            snprintf(lp, sizeof lp, "%s/frame_hex", ld);
            FILE *f = fopen(lp, "r");
            if (f) {
                if (!fgets(frame, sizeof frame, f))
                    frame[0] = 0;
                fclose(f);
            }
            unsigned v[23] = {0};
            int n = 0;
            for (char *q = frame; n < 23 && sscanf(q, "%6x", &v[n]) == 1; q += 7)
                n++;
            shown = n == 23;
            for (int i = 0; i < 23; i++)
                shown &= i < 8 ? v[i] == b[i] : v[i] == 0;
            leds_set_bar(NULL);
            leds_close();
            unsetenv("JD_LED_FRAME");
        }
        printf("level bar: full scale left %d, -21 dB two from the centre %d, shown on LEDs 1-8 %d\n", full, half,
               shown);
    }

    /* DSP benchmark: 30 s of the default drone */
    song_default();
    engine_init(RATE);
    engine_set_playing(1);
    clock_t c0 = clock();
    for (int i = 0; i < 30 * RATE / 1024; i++)
        engine_render(pcm, 1024);
    double secs_cpu = (double)(clock() - c0) / CLOCKS_PER_SEC;
    printf("dsp: 30 s rendered in %.2f s host cpu (%.1f%%)\n", secs_cpu, secs_cpu / 30.0 * 100.0);
    song_default();
    for (int s = 0; s < NS; s++)
        song.sp[s][SP_VOICE] = 1 + EX_BANSURI;
    song.gp[GP_SUB] = 50;
    engine_init(RATE);
    engine_set_playing(1);
    c0 = clock();
    for (int i = 0; i < 30 * RATE / 1024; i++)
        engine_render(pcm, 1024);
    secs_cpu = (double)(clock() - c0) / CLOCKS_PER_SEC;
    printf("dsp WIND (bansuri, undertones): 30 s in %.2f s host cpu (%.1f%%)\n", secs_cpu, secs_cpu / 30.0 * 100.0);
    song_default(); /* the heaviest struck case: five bowed cymbals */
    for (int s = 0; s < NS; s++)
        song.sp[s][SP_VOICE] = VOICE_PERC(PC_CYMBAL), song.sp[s][SP_BOW] = 60;
    engine_init(RATE);
    engine_set_playing(1);
    c0 = clock();
    for (int i = 0; i < 30 * RATE / 1024; i++)
        engine_render(pcm, 1024);
    secs_cpu = (double)(clock() - c0) / CLOCKS_PER_SEC;
    printf("dsp STRUCK (five bowed cymbals): 30 s in %.2f s host cpu (%.1f%%)\n", secs_cpu, secs_cpu / 30.0 * 100.0);
    /* the worst cases: every effect at its top (the sympathetic strings,
     * body, delay, reverb, binaural, undertones), each voice at full bow or
     * breath, ring, sizzle, fold and stretch, the fastest tempo: five bowed
     * cymbals, then a mixture of struck, wind and string. Everyday playing
     * costs less than these. */
    {
        static const int mixes[3][NS] = {
            {VOICE_PERC(PC_CYMBAL), VOICE_PERC(PC_CYMBAL), VOICE_PERC(PC_CYMBAL), VOICE_PERC(PC_CYMBAL),
             VOICE_PERC(PC_CYMBAL)},
            {VOICE_PERC(PC_CYMBAL), VOICE_PERC(PC_CYMBAL), 1 + EX_FLUTE, 1 + EX_FLUTE, 1 + EX_FREE},
            {0, 1 + EX_FREE, VOICE_PERC(PC_CYMBAL), 1 + EX_FLUTE, VOICE_PERC(PC_GONG)},
        };
        static const char *const mix_names[3] = {"five bowed cymbals", "2 cymbals, 2 flutes, free reed",
                                                 "string, free reed, cymbal, flute, gong"};
        for (int m = 0; m < 3; m++) {
            song_default();
            for (int p = 0; p < NFX; p++)
                song.fx[p] = fparam_def(p)->max;
            song.gp[GP_SUB] = gparam_def(GP_SUB)->max;
            song.gp[GP_SUBRES] = gparam_def(GP_SUBRES)->max;
            song.gp[GP_BPM] = gparam_def(GP_BPM)->max;
            for (int s = 0; s < NS; s++) {
                song.on[s] = 1;
                song.sp[s][SP_VOICE] = mixes[m][s];
                static const int top[] = {SP_BOW, SP_DECAY, SP_BUZZ, SP_FOLD, SP_STIFF, SP_BRIGHT};
                for (int k = 0; k < 6; k++)
                    song.sp[s][top[k]] = sparam_def(top[k])->max;
            }
            engine_init(RATE);
            engine_set_playing(1);
            c0 = clock();
            for (int i = 0; i < 30 * RATE / 1024; i++)
                engine_render(pcm, 1024);
            secs_cpu = (double)(clock() - c0) / CLOCKS_PER_SEC;
            printf("dsp WORST (%s, everything up): 30 s in %.2f s host cpu (%.1f%%), sounding %d\n", mix_names[m],
                   secs_cpu, secs_cpu / 30.0 * 100.0, rms_of(pcm, 0, 1024) > 100);
        }
    }

    /* the struck modes kept between sub-blocks give exactly the sound of
     * working them out every time: with drift moving the pitch, CHORD
     * following the scale's changes, and a voice switched mid-way */
    {
        static int16_t a[RATE * 6 * 2], b[RATE * 6 * 2];
        for (int pass = 0; pass < 2; pass++) {
            song_default();
            song.gp[GP_DRIFT] = gparam_def(GP_DRIFT)->max;
            song.gp[GP_CHANGES] = 1;
            for (int s = 0; s < NS; s++)
                song.sp[s][SP_VOICE] = VOICE_PERC(s == 4 ? PC_CHORD : s * 2), song.sp[s][SP_STIFF] = 30 * (s & 1);
            engine_perc_cache = pass;
            engine_init(RATE);
            engine_set_playing(1);
            int16_t *dst = pass ? b : a;
            for (int i = 0; i < 6; i++) {
                if (i % 2 == 0)
                    engine_pluck(0), engine_pluck(2), engine_pluck(4);
                if (i == 3)
                    song.sp[1][SP_VOICE] = VOICE_PERC(PC_CYMBAL);
                engine_render(dst + 2 * RATE * i, RATE);
            }
        }
        engine_perc_cache = 1;
        printf("struck cache: same sound as working the modes out every time %d\n", memcmp(a, b, sizeof a) == 0);
    }

    /* AIR in LATCH: a latched flute, four gongs listening. The listeners are
     * never latched (pressing them does nothing) yet sing; with AIR off they
     * stay silent */
    {
        extern float engine_vout_pk[NS];
        float sing[2];
        int refused = 0;
        for (int a = 0; a < 2; a++) {
            song_default();
            song.gp[GP_PLAYMODE] = PLAY_LATCH;
            song.gp[GP_CHANGES] = 0;
            song.fx[FX_AIR] = a ? 100 : 0;
            song.sp[0][SP_VOICE] = 1 + EX_FLUTE;
            for (int v = 1; v < NS; v++)
                song.sp[v][SP_VOICE] = VOICE_PERC(PC_GONG), song.sp[v][SP_LISTEN] = AIR_LISTENS,
                song.sp[v][SP_NOTE] = song.sp[0][SP_NOTE], song.sp[v][SP_DECAY] = 100;
            engine_init(RATE);
            engine_set_playing(1);
            engine_render(pcm, 1024);
            engine_latch(0, LATCH_BOW);
            refused += engine_latch(2, LATCH_BOW) == LATCH_OFF;
            engine_render(pcm, RATE * 4);
            memset(engine_vout_pk, 0, sizeof engine_vout_pk);
            engine_render(pcm, RATE);
            sing[a] = 0;
            for (int v = 1; v < NS; v++)
                sing[a] += engine_vout_pk[v];
        }
        printf("air in latch: listeners off %.4f, on %.3f (want them singing: %d), a listener refuses the latch %d\n",
               sing[0], sing[1], sing[1] > 0.02f && sing[0] < 1e-4f, refused == 2);
    }

    /* AURA, BOTH: whatever the voices are set to, the sound never comes back round through the air; a voice
     * that plays and hears changes, the SEND voice it hears doesn't, and at AMOUNT 0 it plays as on SEND */
    {
        extern float engine_vout_pk[NS];
        int round = 0, same0 = 1, changed = 0;
        float pk[3][NS];
        song_default();
        for (int k = 0; k < 1024; k++) { /* every setting of the five voices */
            int h[NS][NS];
            for (int v = 0; v < NS; v++)
                song.sp[v][SP_LISTEN] = k >> (2 * v) & 3;
            for (int i = 0; i < NS; i++)
                for (int j = 0; j < NS; j++)
                    h[i][j] = engine_air_hears(i, j);
            for (int m = 0; m < NS; m++)
                for (int i = 0; i < NS; i++)
                    for (int j = 0; j < NS; j++)
                        h[i][j] |= h[i][m] && h[m][j];
            for (int i = 0; i < NS; i++)
                round += h[i][i];
        }
        static int16_t a[3][RATE * 4 * 2];
        for (int k = 0; k < 3; k++) { /* all on SEND; BOTH at AMOUNT 0; BOTH at 100 */
            song_default();
            song.gp[GP_CHANGES] = 0;
            song.sp[0][SP_VOICE] = 1 + EX_FLUTE;
            for (int v = 0; v < NS; v++)
                song.on[v] = 1, song.sp[v][SP_LISTEN] = v && k ? AIR_BOTH : AIR_SENDS;
            song.fx[FX_AIR] = k == 2 ? 100 : 0;
            song.fx[FX_SYMP] = 0; /* COUPLE off: only the air joins them */
            engine_init(RATE);
            engine_set_playing(1);
            memset(engine_vout_pk, 0, sizeof engine_vout_pk);
            engine_render(a[k], RATE * 4);
            memcpy(pk[k], engine_vout_pk, sizeof pk[k]);
        }
        same0 = !memcmp(a[0], a[1], sizeof a[0]);
        for (int v = 1; v < NS; v++)
            changed += pk[2][v] != pk[1][v];
        printf("aura both: comes back round %d, at amount 0 as on SEND %d, the SEND voice untouched %d, voices changed %d of 4\n",
               round, same0, pk[2][0] == pk[1][0], changed);
    }

    /* skipping silent struck modes: the same sound with and without, and
     * cheaper once a struck body has rung down (no bow, struck now and then,
     * strings ringing beside it into the sympathetic strings) */
    {
        static int16_t a[RATE * 12 * 2], b[RATE * 12 * 2];
        double cpu[2];
        for (int pass = 0; pass < 2; pass++) {
            song_default();
            song.fx[FX_SYMP] = fparam_def(FX_SYMP)->max;
            song.fx[FX_SCOUNT] = fparam_def(FX_SCOUNT)->max;
            for (int s = 0; s < NS; s++)
                song.sp[s][SP_VOICE] = s < 3 ? VOICE_PERC(s == 0 ? PC_CYMBAL : s == 1 ? PC_GENDER : PC_DRUM) : 0,
                song.sp[s][SP_BOW] = s < 3 ? 0 : song.sp[s][SP_BOW],
                song.sp[s][SP_PON] = s < 3 ? 0 : song.sp[s][SP_PON]; /* the struck ones struck by hand, now and then */
            engine_perc_skip = pass;
            engine_init(RATE);
            engine_set_playing(1);
            int16_t *dst = pass ? b : a;
            clock_t t0 = clock();
            for (int i = 0; i < 12; i++) {
                if (i % 4 == 0)
                    engine_pluck(0), engine_pluck(1), engine_pluck(2);
                engine_render(dst + 2 * RATE * i, RATE);
            }
            cpu[pass] = (double)(clock() - t0) / CLOCKS_PER_SEC;
        }
        engine_perc_skip = 1;
        double sig = 0, err = 0;
        for (int i = 0; i < RATE * 12 * 2; i++) {
            double d = (double)a[i] - b[i];
            sig += (double)a[i] * a[i];
            err += d * d;
        }
        double snr = err > 0 ? 10 * log10(sig / err) : 200;
        /* 60 dB: inaudible. (Out of the limiter's reach it is 87 dB; the limiter holds its
         * gain for 80 ms, which carries skipping's rounding a little further.) */
        printf("struck skipping: difference %.0f dB below the sound (want over 60: %d); cpu %.2f s -> %.2f s\n", snr,
               snr > 60, cpu[0], cpu[1]);
    }
    song_default();
    for (int s = 0; s < NS; s++)
        song.sp[s][SP_VOICE] = 1 + EX_BANSURI;
    engine_init(RATE);
    engine_set_playing(1);
    /* mixed screens: two strings, a reed, a gamelan gender and a singing bowl */
    song.sp[0][SP_VOICE] = song.sp[1][SP_VOICE] = 0;
    song.sp[2][SP_VOICE] = 1 + EX_REED;
    song.sp[3][SP_VOICE] = VOICE_PERC(PC_GENDER);
    song.sp[4][SP_VOICE] = VOICE_PERC(PC_BOWL);
    for (int i = 0; i < 300; i++) {
        engine_render(pcm, RATE / 100);
        ui_tick(10);
    }
    shot(out, "wind_play", fb);
    while (ui_page() != PAGE_SOUND)
        next_page();
    shot(out, "wind_sound", fb);
    { /* the singers */
        Song keep = song;
        for (int s = 0; s < NS; s++)
            song.sp[s][SP_VOICE] = VOICE_SUNG(s), song.sp[s][SP_POS] = 25 * s;
        for (int i = 0; i < 100; i++)
            engine_render(pcm, RATE / 100), ui_tick(10);
        shot(out, "sung_sound", fb);
        ui_button(BTN_R2, 1);
        ui_tick(10);
        shot(out, "sung_sound_r2", fb);
        ui_button(BTN_R2, 0);
        while (ui_page() != PAGE_PLAY)
            next_page();
        engine_render(pcm, RATE / 100), ui_tick(10);
        shot(out, "sung_play", fb);
        while (ui_page() != PAGE_SOUND)
            next_page();
        song = keep;
        for (int i = 0; i < 100; i++)
            engine_render(pcm, RATE / 100), ui_tick(10);
    }
    {
        /* SONG with a progression recorded and two presets */
        engine_prog_mode(PROG_RECORD);
        for (int i = 0; i < 5; i++)
            engine_next_chord();
        engine_prog_mode(PROG_PLAY);
        engine_next_chord();
        engine_next_chord();
        char pp[512];
        snprintf(pp, sizeof pp, "%s/preset_01.jds", out);
        song_save(pp);
        while (ui_page() != PAGE_SONG)
            next_page(); /* SOUND -> SONG */
        ui_set_dir(out);
        shot(out, "song", fb);
    }
    { /* the presets ask before they are lost: X on a used one and R2 + Y take the same press twice (a held button
       * isn't one, nor is a press after the question has gone), and a cleared one comes back on R2 + Y */
        char p1[512], old[512];
        snprintf(p1, sizeof p1, "%s/preset_01.jds", out);
        snprintf(old, sizeof old, "%s/preset_01.old", out);
        remove(old);
        for (int i = 0; i < ncell; i++)
            if (cells[i].kind == CK_SLOT && cells[i].a == 0)
                sel_cell[PAGE_SONG] = i;
        Song kept, now;
        song_peek(p1, &kept);
        int bpm0 = song.gp[GP_BPM];
        song.gp[GP_BPM] = bpm0 == 70 ? 71 : 70;
        toast_ms = 0;
        ui_button(BTN_X, 1), ui_tick(900), ui_button(BTN_X, 0); /* held: asks, and only asks */
        int asks = song_peek(p1, &now) && now.gp[GP_BPM] == kept.gp[GP_BPM];
        ui_tick(2000); /* the question gone: asked again */
        press(BTN_X);
        asks &= song_peek(p1, &now) && now.gp[GP_BPM] == kept.gp[GP_BPM];
        press(BTN_X);
        int saves = song_peek(p1, &now) && now.gp[GP_BPM] == song.gp[GP_BPM];
        toast_ms = 0;
        ui_button(BTN_R2, 1), press(BTN_Y);
        int clears = song_peek(p1, &now);
        press(BTN_Y);
        clears &= !song_peek(p1, &now);
        press(BTN_Y), ui_button(BTN_R2, 0);
        int back = song_peek(p1, &now) && now.gp[GP_BPM] == song.gp[GP_BPM];
        printf("preset asks: X asks first %d, again saves %d; R2+Y twice clears %d, once more brings it back %d: %d\n", asks, saves,
               clears, back, asks && saves && clears && back);

        /* program change: 1-10 load the presets; an empty one and the rest change nothing */
        char p2[512], p9[512];
        snprintf(p2, sizeof p2, "%s/preset_09.jds", out), snprintf(p9, sizeof p9, "%s/preset_10.jds", out);
        remove(p2), remove(p9);
        song.gp[GP_BPM] = 91, song_save(p2);
        song.gp[GP_BPM] = 92, song_save(p9);
        song.gp[GP_BPM] = 93;
        int mch, mcc, mv;
        midi_reset();
#define PROGRAM(...) \
    do { \
        const uint8_t pm[] = {__VA_ARGS__}; \
        midi_feed(pm, sizeof pm, 1000); \
        while (midi_take_cc(&mch, &mcc, &mv)) \
            ui_midi_cc(mch, mcc, mv); \
    } while (0)
        PROGRAM(0xc5, 8); /* any channel */
        int first = song.gp[GP_BPM] == 91;
        PROGRAM(0xc0, 9);
        int last = song.gp[GP_BPM] == 92;
        remove(p2);
        PROGRAM(0xc0, 8, 10, 127); /* running status: an empty one, then not ours */
        int none = song.gp[GP_BPM] == 92;
        PROGRAM(0xc0, 9, 0xb0, 90, 127);
        int order = song.gp[GP_BPM] == 200;
        PROGRAM(0xb0, 90, 127, 0xc0, 9);
        order &= song.gp[GP_BPM] == 92;
        setenv("JD_MIDI_PROGRAM", "0", 1);
        midi_settings();
        song.gp[GP_BPM] = 93;
        PROGRAM(0xc0, 9);
        int off = song.gp[GP_BPM] == 93;
        unsetenv("JD_MIDI_PROGRAM");
        midi_settings();
#undef PROGRAM
        remove(p9);
        midi_reset();
        printf("midi program: 9 loads preset 9 %d, 10 the last %d, an empty one or past 10 nothing %d, in order with the CCs %d, "
               "JD_MIDI_PROGRAM=0 none %d: %d\n", first, last, none, order, off, first && last && none && order && off);
        song.gp[GP_BPM] = bpm0;
        song_save(p1);
    }
    while (ui_page() != PAGE_PLAY)
        next_page(); /* back to PLAY */
    snprintf(path, sizeof path, "%s/wind.wav", out);
    {
        song_default();
        for (int s = 0; s < NS; s++)
            song.sp[s][SP_VOICE] = 1 + EX_BANSURI;
        song.gp[GP_SUB] = 40;
        engine_init(RATE);
        engine_set_playing(1);
        engine_render(pcm, RATE * 12);
        write_wav(path, pcm, RATE * 12);
    }
    { /* the update prompt: it takes the buttons (the page, the drone and its strings stay as
       * they are), A installs, B closes it; a string bowed before it opened is let go */
        song_default();
        engine_init(RATE);
        ui_tick(5000); /* past the start-up screen */
        while (ui_page() != PAGE_PLAY)
            next_page();
        ui_button(BTN_R2, 1); /* bowing the selected string when the prompt comes up */
        snprintf(fake_update.latest, sizeof fake_update.latest, "9.9.9");
        fake_update.state = UP_AVAILABLE;
        ui_set_update(&fake_update, fake_install);
        ui_tick(10);
        ui_draw(fb);
        int shown = ui_update_open() && (fb[120 * SCREEN_W + SCREEN_W / 2] & 0xffffff) == 0xb3875c; /* its copper edge */
        shot(out, "update", fb);
        int playing = live.playing, page = ui_page();
        press(BTN_R1);
        press(BTN_START);
        press(BTN_X);
        ui_button(BTN_R2, 0); /* letting go of R2 still stops the bow */
        ui_tick(500);
        int kept = live.playing == playing && ui_page() == page && ui_update_open();
        int let_go = !engine_bowing(ui_selected_string());
        press(BTN_A);
        int started = fake_update.state == UP_INSTALLING;
        shot(out, "update_install", fb);
        fake_update.state = UP_FAILED;
        snprintf(fake_update.err, sizeof fake_update.err, "update check: couldn't reach api.github.com");
        shot(out, "update_failed", fb);
        press(BTN_B);
        ui_tick(10);
        ui_draw(fb);
        int closed = !ui_update_open() && (fb[120 * SCREEN_W + SCREEN_W / 2] & 0xffffff) != 0xb3875c;
        press(BTN_R1);
        int buttons_back = ui_page() != page;
        printf("update prompt: shown %d, page and drone kept %d, the bow let go %d, A installs %d, B closes it %d, "
               "buttons back %d\n", shown, kept, let_go, started, closed, buttons_back);
        ui_set_update(NULL, NULL);
    }
    /* undo: three quick X on string 2's FOLD are one step, STIFF another; a chord change meanwhile stays;
     * START + LEFT undoes, START + RIGHT redoes, a new change ends the redo */
    {
        song_default();
        engine_set_playing(1);
        while (ui_page() != PAGE_SOUND)
            next_page();
        for (int i = 0; i < 16; i++)
            press(BTN_UP); /* the first row */
        for (int i = 0; i < 6; i++)
            press(BTN_LEFT); /* string 1 */
        press(BTN_RIGHT);
        for (int i = 0; i < 6; i++)
            press(BTN_DOWN); /* string 2's FOLD */
        ui_tick(1000);
        int f0 = song.sp[1][SP_FOLD], b0 = song.sp[1][SP_STIFF];
        for (int i = 0; i < 3; i++)
            press(BTN_X), ui_tick(100);
        ui_tick(1000);
        press(BTN_UP), press(BTN_X), ui_tick(1000); /* the row above, STIFF (its pair: POS) */
        int f3 = song.sp[1][SP_FOLD], b1 = song.sp[1][SP_STIFF];
        song.sp[0][SP_NOTE] = 3; /* a chord change, not a press */
        ui_button(BTN_START, 1), press(BTN_LEFT), ui_button(BTN_START, 0);
        int buzz_back = song.sp[1][SP_STIFF] == b0 && song.sp[1][SP_FOLD] == f3;
        ui_button(BTN_START, 1), press(BTN_LEFT), ui_button(BTN_START, 0);
        int fold_back = song.sp[1][SP_FOLD] == f0 && song.sp[0][SP_NOTE] == 3;
        ui_button(BTN_START, 1), press(BTN_RIGHT), ui_button(BTN_START, 0);
        int redo = song.sp[1][SP_FOLD] == f3 && song.sp[1][SP_STIFF] == b0;
        ui_tick(1000);
        press(BTN_X); /* string 2's STIFF again: what was undone can't come back */
        int b2 = song.sp[1][SP_STIFF];
        ui_button(BTN_START, 1), press(BTN_RIGHT), ui_button(BTN_START, 0);
        int redo_gone = song.sp[1][SP_STIFF] == b2 && song.sp[1][SP_FOLD] == f3;
        int playing = live.playing;
        for (int i = 0; i < 7; i++)
            press(BTN_UP);
        press(BTN_LEFT);
        while (ui_page() != PAGE_PLAY)
            next_page();
        song_default();
        printf("undo: FOLD %d -> %d in one step, STIFF %d -> %d; undo STIFF %d, undo FOLD (the chord kept) %d, redo %d, a new "
               "change ends the redo %d, START still %s: %d\n", f0, f3, b0, b1, buzz_back, fold_back, redo, redo_gone,
               playing ? "playing" : "stopped", f3 == f0 + 3 && b1 == b0 + 1 && buzz_back && fold_back && redo && redo_gone);
    }
    /* copy and paste: on RHYTHM, string 1's rings onto string 3 (its sound and tuning stay), undone in one step */
    {
        song_default();
        while (ui_page() != PAGE_RHYTHM)
            next_page();
        ui_tick(1000);
        Song was = song;
        ui_button(BTN_START, 1), press(BTN_UP), ui_button(BTN_START, 0); /* string 1 (the cursor's first column) */
        press(BTN_RIGHT), press(BTN_RIGHT);
        ui_button(BTN_START, 1), press(BTN_DOWN), ui_button(BTN_START, 0);
        int rings = 1, kept = 1;
        for (int p = 0; p < NSP; p++) {
            int ringp = (p >= SP_PON && p <= SP_RATE) || p == SP_PCHANCE || p == SP_BCHANCE || (p >= SP_PPHASE && p <= SP_BLEN);
            if (ringp)
                rings &= song.sp[2][p] == was.sp[0][p];
            else
                kept &= song.sp[2][p] == was.sp[2][p];
        }
        int others = !memcmp(song.sp[1], was.sp[1], sizeof song.sp[1]) && !memcmp(song.sp[0], was.sp[0], sizeof song.sp[0]);
        ui_tick(1000);
        ui_button(BTN_START, 1), press(BTN_LEFT), ui_button(BTN_START, 0);
        int undone = !memcmp(song.sp[2], was.sp[2], sizeof song.sp[2]);
        press(BTN_LEFT), press(BTN_LEFT);
        while (ui_page() != PAGE_PLAY)
            next_page();
        song_default();
        printf("copy and paste: string 1's rings onto 3 %d, its sound and tuning kept %d, the others untouched %d, "
               "undone in one step %d: %d\n", rings, kept, others, undone, rings && kept && others && undone);
    }
    /* help: START + X on SOUND over string 2's DECAY; any press closes it and does nothing else */
    {
        song_default();
        while (ui_page() != PAGE_SOUND)
            next_page();
        press(BTN_RIGHT);
        for (int i = 0; i < 4; i++)
            press(BTN_DOWN); /* VOICE, NOTE, HARM, BOW, DECAY */
        ui_button(BTN_START, 1), press(BTN_X), ui_button(BTN_START, 0);
        int open = ui_help_open(), page_kept = ui_page() == PAGE_SOUND, playing = live.playing;
        ui_tick(10);
        shot(out, "help", fb);
        int decay = song.sp[1][SP_DECAY];
        press(BTN_X); /* closes it; the value stays */
        int closed = !ui_help_open() && song.sp[1][SP_DECAY] == decay && live.playing == playing;
        for (int i = 0; i < 4; i++)
            press(BTN_UP);
        press(BTN_LEFT);
        while (ui_page() != PAGE_PLAY)
            next_page();
        printf("help: START + X opens it %d over the page %d, a press closes it and does nothing else %d: %d\n", open,
               page_kept, closed, open && page_kept && closed);
    }
    /* AURA on MIX, a voice on each setting: the stage draws who hears whom */
    {
        song_default();
        static const int how[NS] = {AIR_SENDS, AIR_BOTH, AIR_LISTENS, AIR_OUT, AIR_LISTENS};
        for (int v = 0; v < NS; v++)
            song.sp[v][SP_LISTEN] = how[v];
        song.fx[FX_AIR] = 60;
        while (ui_page() != PAGE_MIX)
            next_page();
        for (int i = 0; i < 5; i++)
            ui_tick(1000); /* any message has gone */
        shot(out, "mix_aura", fb);
        while (ui_page() != PAGE_PLAY)
            next_page();
        song_default();
    }
    /* sound snapshots (MIX): START + L2 stores A, START + R2 B; MORPH between them moves a level
     * smoothly and a voice at halfway; A on MORPH crossfades over FADE (1 bar); a hand edit stays while
     * MORPH stands still; they go into the song file and come back; the notes and rings are not in them */
    {
        song_default();
        engine_set_bpm((float)song.gp[GP_BPM]);
        while (ui_page() != PAGE_MIX)
            next_page();
        ui_tick(1000);
        ui_button(BTN_START, 1), press(BTN_L2), ui_button(BTN_START, 0);
        int a_ok = song.snap_has[0] && song.gp[GP_MORPH] == 0;
        int lv_a = song.sp[0][SP_LEVEL], vo_a = song.sp[1][SP_VOICE], send_a = song.fx[FX_VSEND],
            note_a = song.sp[2][SP_NOTE];
        song.sp[0][SP_LEVEL] = 10, song.sp[1][SP_VOICE] = VOICE_PERC(PC_BOWL), song.fx[FX_VSEND] = 90;
        ui_tick(1000);
        ui_button(BTN_START, 1), press(BTN_R2), ui_button(BTN_START, 0);
        int b_ok = song.snap_has[1] && song.gp[GP_MORPH] == 100 && song.sp[0][SP_LEVEL] == 10;
        song.sp[2][SP_NOTE] = note_a + 2; /* a chord change: not the snapshots' */
        song.gp[GP_MORPH] = 50; /* by hand (or a CC) */
        ui_tick(10);
        int mid = song.sp[0][SP_LEVEL] == (lv_a + 10 + 1) / 2 && song.sp[1][SP_VOICE] == VOICE_PERC(PC_BOWL) &&
                  song.fx[FX_VSEND] == (send_a + 90 + 1) / 2 && song.sp[2][SP_NOTE] == note_a + 2;
        song.gp[GP_MORPH] = 49;
        ui_tick(10);
        mid &= song.sp[1][SP_VOICE] == vo_a;
        /* A on MORPH: to A (it sits nearer A) over a bar */
        song.gp[GP_MORPH] = 100, song.gp[GP_FADE] = 2;
        ui_tick(10);
        for (int i = 0; i < 20 && !(cells[sel_cell[PAGE_MIX]].kind == CK_G && cells[sel_cell[PAGE_MIX]].b == GP_MORPH); i++)
            press(BTN_DOWN);
        int on_morph = cells[sel_cell[PAGE_MIX]].kind == CK_G && cells[sel_cell[PAGE_MIX]].b == GP_MORPH;
        press(BTN_A);
        int bar_ms = (int)(4 * 60000.0 / song.gp[GP_BPM]), half = 0, halfway_lv = 0;
        for (int t = 0; t < bar_ms + 100; t += 10) {
            ui_tick(10);
            if (!half && t >= bar_ms / 2)
                half = song.gp[GP_MORPH], halfway_lv = song.sp[0][SP_LEVEL];
        }
        int fade = on_morph && half > 40 && half < 60 && halfway_lv > 10 && halfway_lv < lv_a && song.gp[GP_MORPH] == 0 &&
                   song.sp[0][SP_LEVEL] == lv_a && song.fx[FX_VSEND] == send_a && song.sp[1][SP_VOICE] == vo_a;
        song.sp[0][SP_LEVEL] = 70; /* by hand: it stays while MORPH stands */
        for (int i = 0; i < 50; i++)
            ui_tick(10);
        int kept = song.sp[0][SP_LEVEL] == 70;
        static unsigned char buf[sizeof(Song) * 2];
        Song t;
        size_t n = song_to_mem(&song, buf, sizeof buf);
        int file = n && song_from_mem(buf, n, &t) && t.snap_has[0] && t.snap_has[1] &&
                   !memcmp(t.snap_sp, song.snap_sp, sizeof t.snap_sp) && !memcmp(t.snap_fx, song.snap_fx, sizeof t.snap_fx) &&
                   t.gp[GP_MORPH] == 0 && t.gp[GP_FADE] == 2;
        song_default();
        n = song_to_mem(&song, buf, sizeof buf);
        int none = n && song_from_mem(buf, n, &t) && !t.snap_has[0] && !t.snap_has[1];
        while (ui_page() != PAGE_PLAY)
            next_page();
        int ok = a_ok && b_ok && mid && fade && kept && file && none;
        printf("snapshots: A %d, B %d; MORPH 50 a level halfway, a voice at half, the note not theirs %d; A on MORPH "
               "(%d) to A in a bar, %d at half %d; a hand edit kept %d; in the song file %d, none when unset %d: %d\n",
               a_ok, b_ok, mid, on_morph, half, fade, kept, file, none, ok);
    }
    /* the preset chain (SONG): L2 + X gives preset 5 two bars and preset 7 one (kept in chain.cfg); L2 + A
     * on 5 starts it; 7 comes in the last step of bar 2, so it starts on the downbeat, then 5 again after
     * one bar; L2 + A stops it */
    {
        char p5[600], p7[600], pc[600];
        snprintf(p5, sizeof p5, "%s/preset_05.jds", out);
        snprintf(p7, sizeof p7, "%s/preset_07.jds", out);
        snprintf(pc, sizeof pc, "%s/chain.cfg", out);
        song_default();
        song.gp[GP_BPM] = 120;
        song_save(p5);
        song.gp[GP_BPM] = 100;
        song_save(p7);
        song_default();
        ui_set_dir(out);
        engine_init(RATE);
        while (ui_page() != PAGE_SONG)
            next_page();
        for (int i = 0; i < 12; i++)
            press(BTN_UP);
        for (int i = 0; i < 6; i++)
            press(BTN_LEFT);
        for (int i = 0; i < 4; i++)
            press(BTN_RIGHT); /* preset 5 */
        int at5 = cells[sel_cell[PAGE_SONG]].kind == CK_SLOT && cells[sel_cell[PAGE_SONG]].a == 4;
        ui_button(BTN_L2, 1), press(BTN_X), press(BTN_X), ui_button(BTN_L2, 0);
        press(BTN_DOWN), press(BTN_LEFT), press(BTN_LEFT), press(BTN_LEFT); /* preset 7 */
        int at7 = cells[sel_cell[PAGE_SONG]].kind == CK_SLOT && cells[sel_cell[PAGE_SONG]].a == 6;
        ui_button(BTN_L2, 1), press(BTN_X), ui_button(BTN_L2, 0);
        ui_set_dir(out); /* read back from chain.cfg */
        int kept = chain_bar_count(4) == 2 && chain_bar_count(6) == 1 && chain_bar_count(0) == 0;
        press(BTN_UP), press(BTN_RIGHT), press(BTN_RIGHT), press(BTN_RIGHT);
        engine_set_playing(1);
        ui_button(BTN_L2, 1), press(BTN_A), ui_button(BTN_L2, 0);
        int started = chain_on && song.gp[GP_BPM] == 120;
        double sw[2] = {-1, -1};
        int nsw = 0, last = song.gp[GP_BPM];
        for (int i = 0; i < 800 && nsw < 2; i++) { /* 8 s: bars of 2 s at 120, 2.4 s at 100 */
            engine_render(pcm, RATE / 100);
            ui_tick(10);
            if (song.gp[GP_BPM] != last)
                sw[nsw++] = engine_position(), last = song.gp[GP_BPM];
            if (i == 250) { /* bar 2 of preset 5, for the manual */
                ui_draw(fb);
                shot(out, "song_chain", fb);
            }
        }
        int timed = nsw == 2 && sw[0] >= 31 && sw[0] < 32 && sw[1] >= 47 && sw[1] < 48 && last == 120;
        ui_button(BTN_L2, 1), press(BTN_A), ui_button(BTN_L2, 0);
        int stopped = !chain_on;
        engine_set_playing(0);
        { /* the presets' names: Y types one, an empty slot has none, it stays when saved over and with the chain in
           * chain.cfg, comes back with a cleared preset, and a new preset there starts without; START types and never plays */
            press(BTN_Y);
            int nm = np_is_open();
            press(BTN_A);
            for (int i = 0; i < 8; i++) /* PRESET-5 */
                press(BTN_B);
            press(BTN_A), press(BTN_RIGHT), press(BTN_A), press(BTN_START); /* AB */
            ui_draw(fb), shot(out, "song_name", fb);
            press(BTN_START);
            nm &= !np_is_open() && !strcmp(preset_name[4], "AB") && !live.playing && toast_ms > 0;
            press(BTN_Y), press(BTN_B), press(BTN_Y), press(BTN_MENU);
            nm &= !np_is_open() && !strcmp(preset_name[4], "AB") && !ui_quit_requested();
            toast_ms = 0, press(BTN_X), press(BTN_X), nm &= !strcmp(preset_name[4], "AB");
            ui_set_dir(out);
            nm &= !strcmp(preset_name[4], "AB") && !preset_name[6][0] && chain_bar_count(4) == 2;
            toast_ms = 0, ui_button(BTN_R2, 1), press(BTN_Y), press(BTN_Y);
            int gone = !song_peek(p5, &(Song){0});
            press(BTN_Y), ui_button(BTN_R2, 0);
            nm &= gone && song_peek(p5, &(Song){0}) && !strcmp(preset_name[4], "AB");
            ui_draw(fb), shot(out, "song_named", fb);
            toast_ms = 0, ui_button(BTN_R2, 1), press(BTN_Y), press(BTN_Y), ui_button(BTN_R2, 0);
            press(BTN_Y), nm &= !np_is_open();
            press(BTN_X), nm &= song_peek(p5, &(Song){0}) && !preset_name[4][0];
            FILE *f = fopen(pc, "w"); /* by hand, badly */
            if (f)
                fprintf(f, "jdchain 1\nname 0 NO\nname 11 NO\nname 2\nname 3 dusk drone / \x80!\nname 4 %0200d\nbars 1 3\n", 7), fclose(f);
            ui_set_dir(out);
            nm &= !preset_name[1][0] && !strcmp(preset_name[2], "DUSK-DRONE") && strlen(preset_name[3]) == NP_NAME_MAX && chain_bar_count(0) == 4;
            char old5[512];
            snprintf(old5, sizeof old5, "%s/preset_05.old", out), remove(old5);
            printf("preset names: %d\n", nm);
        }
        remove(p5), remove(p7), remove(pc);
        ui_set_dir(out);
        song_default();
        while (ui_page() != PAGE_PLAY)
            next_page();
        int ok = at5 && at7 && kept && started && timed && stopped;
        printf("preset chain: bars set on 5 and 7 %d, kept in chain.cfg %d, started on 5 %d, 7 at step %.2f and 5 "
               "again at %.2f (the last step of bars 2 and 3) %d, stopped %d: %d\n",
               at5 && at7, kept, started, sw[0], sw[1], timed, stopped, ok);
    }
    /* INPUT (engine_input): at gain 0 nothing is asked and the sound is the same, sample for sample; on,
     * the input changes the sound but not the voices (their meters the same, block for block), and with
     * the drone stopped it is heard through the effects only, with a tail after it stops */
    {
        const int blocks = 200, bn = RATE / 100;
        int16_t *ref = malloc(sizeof(int16_t) * 2 * bn * blocks);
        float *met = malloc(sizeof(float) * NS * blocks);
        int same0 = 1, meters_same = 1, differs = 0;
        for (int pass = 0; pass < 3; pass++) {
            song_default();
            engine_init(RATE);
            engine_set_playing(1);
            engine_input = pass ? in_tone : NULL;
            engine_input_gain = pass == 2 ? 0.8f : 0.f;
            in_asked = 0, in_tone_on = 1;
            for (int i = 0; i < blocks; i++) {
                engine_render(pcm, bn);
                if (pass == 0) {
                    memcpy(ref + (size_t)i * 2 * bn, pcm, sizeof(int16_t) * 2 * bn);
                    for (int k = 0; k < NS; k++)
                        met[i * NS + k] = live.meter[k];
                }
                else {
                    int same_b = !memcmp(ref + (size_t)i * 2 * bn, pcm, sizeof(int16_t) * 2 * bn);
                    if (pass == 1)
                        same0 &= same_b;
                    else
                        differs |= !same_b;
                    for (int k = 0; k < NS; k++)
                        meters_same &= met[i * NS + k] == live.meter[k];
                }
            }
            if (pass == 1)
                same0 &= in_asked == 0;
        }
        /* stopped: the voices silent, the input through the effects; then the input stops: a tail */
        song_default();
        engine_init(RATE);
        engine_input = in_tone, engine_input_gain = 0.8f, in_tone_on = 1;
        double e_on = 0, e_tail = 0, e_late = 0;
        for (int i = 0; i < 300; i++) {
            if (i == 100)
                in_tone_on = 0;
            engine_render(pcm, bn);
            double e = 0;
            for (int j = 0; j < 2 * bn; j++)
                e += (double)pcm[j] * pcm[j];
            e = sqrt(e / (2 * bn)) / 32768.0;
            if (i >= 50 && i < 100)
                e_on += e / 50;
            else if (i >= 100 && i < 120)
                e_tail += e / 20;
            else if (i >= 280)
                e_late += e / 20;
        }
        engine_input = NULL, engine_input_gain = 0.f;
        song_default();
        engine_init(RATE);
        free(ref), free(met);
        int effects = e_on > 0.01 && e_tail > 0.002 && e_tail < e_on && e_late < e_tail;
        printf("input: gain 0 the same sound and nothing asked %d; on, the sound changed %d, the voices' meters "
               "the same %d; drone stopped: heard %.4f, a tail %.4f, then %.5f (1: %d): %d\n",
               same0, differs, meters_same, e_on, e_tail, e_late, effects, same0 && differs && meters_same && effects);
    }
    test_inputs(out, fb);
    /* NOTE OUT (midi.c): string 1's ring hits as notes on channel 3, each sent
     * when it is heard, each let go before it comes again; the rest stay
     * silent, nothing is left sounding at STOP, and with it off nothing is
     * queued at all */
    {
        song_default();
        engine_init(RATE);
        engine_set_playing(1);
        song.gp[GP_CHANGES] = 0;
        for (int s = 0; s < NS; s++)
            midi_cfg.out_ch[s] = s == 0 ? 3 : 0;
        engine_hits_on = 1;
        int ons = 0, offs = 0, other = 0, late = 0, overlap = 0, rings = 0, up[128] = {0}, vlo = 127, vhi = 0;
        float last = 0;
        uint8_t b[192];
        int blocks = (int)(16 * 60.0 / song.gp[GP_BPM] * 100); /* 4 bars in 10 ms blocks */
        for (int i = 0; i < blocks; i++) {
            engine_render(pcm, RATE / 100);
            int rang = live.flash[0][0] > last + 0.3f, sent = 0;
            rings += rang;
            last = live.flash[0][0];
            double heard = engine_position();
            int n = midi_noteout_step(heard, 1, b, sizeof b);
            for (int j = 0; j + 3 <= n; j += 3) {
                int st = b[j] & 0xf0, ch = b[j] & 15, nt = b[j + 1] & 127;
                other |= ch != 2;
                if (st == 0x90) {
                    sent++, ons++, overlap |= up[nt] > 0, up[nt]++;
                    vlo = b[j + 2] < vlo ? b[j + 2] : vlo, vhi = b[j + 2] > vhi ? b[j + 2] : vhi;
                }
                else if (st == 0x80)
                    offs++, up[nt]--;
            }
            late += sent != rang; /* sent in the block it was heard in */
        }
        EngineHit h;
        int n = midi_noteout_step(engine_position(), 0, b, sizeof b); /* STOP */
        for (int j = 0; j + 3 <= n; j += 3)
            offs += (b[j] & 0xf0) == 0x80;
        engine_hits_on = 0;
        for (int s = 0; s < NS; s++)
            midi_cfg.out_ch[s] = 0;
        int quiet = 1;
        for (int i = 0; i < 200; i++)
            engine_render(pcm, RATE / 100);
        quiet = !engine_take_hit(&h) && midi_noteout_step(engine_position(), 1, b, sizeof b) == 0;
        int ok = ons > 0 && abs(ons - rings) <= 1 && !other && !overlap && offs == ons && !late && quiet && vlo >= 1 &&
                 vhi <= 127;
        printf("note out: string 1's %d ring hits, %d notes on channel 3, %d let go, others silent %d, "
               "never doubled %d, each in the block it sounds %d, velocity %d..%d, off: nothing queued %d: %d\n",
               rings, ons, offs, !other, !overlap, !late, vlo, vhi, quiet, ok);
        song_default();
        engine_init(RATE);
    }

    /* paired cells: on RHYTHM string 1's P PATTERN, X moves the pulses and R2 + X the steps (R2 + B back,
     * one undo); on SOUND its STIFF / POS, R2 + X the position only; Y with R2 dices the second only */
    {
        song_default();
        while (ui_page() != PAGE_RHYTHM)
            press(BTN_R1);
        for (int i = 0; i < 16; i++)
            press(BTN_UP);
        for (int i = 0; i < 6; i++)
            press(BTN_LEFT);
        press(BTN_DOWN); /* P PATTERN */
        int *P = song.sp[0];
        int p0 = P[SP_PPULSES], s0 = P[SP_PSTEPS];
        press(BTN_X);
        int first = P[SP_PPULSES] == (p0 < s0 ? p0 + 1 : s0) && P[SP_PSTEPS] == s0;
        ui_tick(1000);
        int p1 = P[SP_PPULSES];
        ui_button(BTN_R2, 1);
        press(BTN_X), press(BTN_X);
        ui_tick(3000); /* the message gone: the footer names both */
        shot(out, "rhythm_pair", fb); /* R2 held: STEPS shown */
        ui_button(BTN_R2, 0);
        int second = P[SP_PSTEPS] == s0 + 2 && P[SP_PPULSES] == p1;
        ui_tick(1000);
        ui_button(BTN_START, 1), press(BTN_LEFT), ui_button(BTN_START, 0);
        int undone = P[SP_PSTEPS] == s0 && P[SP_PPULSES] == p1;
        ui_button(BTN_R2, 1), press(BTN_B), ui_button(BTN_R2, 0);
        int back = P[SP_PSTEPS] == s0 - 1 && P[SP_PPULSES] <= P[SP_PSTEPS];
        while (ui_page() != PAGE_SOUND)
            press(BTN_R1);
        for (int i = 0; i < 16; i++)
            press(BTN_UP);
        for (int i = 0; i < 6; i++)
            press(BTN_LEFT);
        for (int i = 0; i < 5; i++)
            press(BTN_DOWN); /* STIFF / POS */
        int st0 = P[SP_STIFF], po0 = P[SP_POS];
        ui_button(BTN_R2, 1), press(BTN_X), ui_button(BTN_R2, 0);
        int pos = P[SP_POS] == po0 + 1 && P[SP_STIFF] == st0;
        press(BTN_X);
        int stiff = P[SP_STIFF] == st0 + 1 && P[SP_POS] == po0 + 1;
        int dice_ok = 1, rolled = 0;
        for (int k = 0; k < 8; k++) {
            int st = P[SP_STIFF], po = P[SP_POS];
            ui_button(BTN_R2, 1), press(BTN_Y), ui_button(BTN_R2, 0);
            dice_ok &= P[SP_STIFF] == st;
            rolled |= P[SP_POS] != po;
        }
        dice_ok &= rolled;
        /* down from string 3's last row: the band's first row, not past it */
        for (int i = 0; i < 2; i++)
            press(BTN_RIGHT);
        press(BTN_DOWN), press(BTN_DOWN);
        printf("SOUND: down from string 3's last row to the band's first %d\n", cells[sel_cell[PAGE_SOUND]].y == BAND_Y);
        while (ui_page() != PAGE_PLAY)
            press(BTN_R1);
        int ok = first && second && undone && back && pos && stiff && dice_ok;
        printf("paired cells: P PATTERN X pulses %d, R2+X steps %d, one undo %d, R2+B %d; STIFF/POS R2+X POS %d, "
               "X STIFF %d, R2+Y dices POS only %d: %d\n",
               first, second, undone, back, pos, stiff, dice_ok, ok);
        song_default();
        engine_init(RATE);
    }

    /* help on every page: START + X opens it (PLAY in RINGS and in LATCH), a press closes it, the song kept */
    {
        song_default();
        while (ui_page() != PAGE_PLAY)
            press(BTN_R1);
        int opened = 0, closed = 0, kept = 1;
        for (int k = 0; k <= PAGE_COUNT; k++) {
            int latch = k == PAGE_COUNT; /* last: PLAY again, in LATCH */
            if (latch)
                ui_button(BTN_START, 1), press(BTN_A), ui_button(BTN_START, 0);
            Song before = song;
            ui_button(BTN_START, 1), press(BTN_X), ui_button(BTN_START, 0);
            opened += ui_help_open();
            press(BTN_X); /* closes it, and isn't a plus */
            closed += !ui_help_open();
            kept &= !memcmp(&before, &song, sizeof song);
            if (latch)
                ui_button(BTN_START, 1), press(BTN_A), ui_button(BTN_START, 0);
            else
                press(BTN_R1);
        }
        while (ui_page() != PAGE_PLAY)
            press(BTN_R1);
        int ok = opened == PAGE_COUNT + 1 && closed == PAGE_COUNT + 1 && kept;
        printf("help everywhere: opened on %d of %d pages (PLAY in LATCH too), closed %d, nothing else changed %d: %d\n",
               opened, PAGE_COUNT + 1, closed, kept, ok);
        song_default();
    }
    test_rhythm(fb);
    test_tuning(out, fb);
    test_tap();
    test_rec(out, fb);
    free(pcm);
    return 0;
}

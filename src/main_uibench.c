/* What a frame of each page costs to draw (ui_draw into the 640x480 buffer, as the app does 30 times a
 * second), with the drone playing so the meters, rings and lanes move. Built for the host (make uibench)
 * and for the device (make build/brick/jd_uibench), where the numbers are the ones that matter.
 *
 * usage: jd_uibench [frames per page, default 300] */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "engine.h"
#include "gfx.h"
#include "inputs.h"
#include "route.h"
#include "ui.h"

#define RATE 48000

static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e6 + ts.tv_nsec * 1e-3;
}

static void press(int b)
{
    ui_button(b, 1);
    ui_tick(10);
    ui_button(b, 0);
    ui_tick(10);
}

static uint32_t fb[SCREEN_W * SCREEN_H];
static int16_t pcm[2 * RATE / 30];

static double run(int frames)
{
    double best = 1e9;
    for (int rep = 0; rep < 3; rep++) { /* the fastest of three: the least disturbed */
        double t = 0;
        for (int f = 0; f < frames; f++) {
            engine_render(pcm, RATE / 30); /* a frame's worth of sound: the meters and rings move */
            ui_tick(33);
            double t0 = now_us();
            ui_draw(fb);
            t += now_us() - t0;
        }
        if (t / frames < best)
            best = t / frames;
    }
    return best;
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 300;
    ui_set_dir("/tmp");
    song_default();
    engine_init(RATE);
    ui_init();
    for (int i = 0; i < 300; i++) /* past the splash */
        ui_tick(10);
    press(BTN_START); /* the drone on */
    engine_set_playing(1);
    static const char *const names[] = {"PLAY", "RHYTHM", "SOUND", "COMPOSE", "MIX", "SONG", "MIDI"};
    double sum = 0;
    for (int p = 0; p < PAGE_COUNT; p++) {
        double us = run(frames);
        sum += us;
        printf("%-12s %7.0f us a frame\n", names[p], us);
        if (p == 0) { /* PLAY's other views: the lanes (START + Y) and the quiet view (START + R2) */
            ui_button(BTN_START, 1), press(BTN_Y), ui_button(BTN_START, 0), ui_tick(10);
            printf("%-12s %7.0f us a frame\n", "PLAY lanes", run(frames));
            ui_button(BTN_START, 1), press(BTN_Y), ui_button(BTN_START, 0), ui_tick(10);
            ui_button(BTN_START, 1), press(BTN_R2), ui_button(BTN_START, 0), ui_tick(10);
            printf("%-12s %7.0f us a frame\n", "PLAY quiet", run(frames));
            ui_button(BTN_START, 1), press(BTN_R2), ui_button(BTN_START, 0), ui_tick(10);
        }
        press(BTN_R1);
    }
    route_default(&route_r);
    inputs_default(&in_cfg);
    ui_route_open(1), ui_route_preset_step(-1); /* the ROUTING page, on RESONATOR */
    printf("%-12s %7.0f us a frame\n", "ROUTING", run(frames));
    ui_route_open(0);
    printf("%-12s %7.0f us a frame (the pages' mean)\n", "ALL", sum / PAGE_COUNT);
    return 0;
}

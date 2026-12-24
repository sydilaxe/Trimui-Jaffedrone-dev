/* Recording what is played: see rec.h */
#include "rec.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "engine.h"
#include "wavrec.h"

int rec_strings;

void rec_toggle(char *msg, int n)
{
    static const char *const name[NS] = {"STRING1", "STRING2", "STRING3", "STRING4", "STRING5"};
    if (rec_poll(msg, n))
        return; /* (the last one ended just now: said first) */
    int st = wr_state();
    if (st == WR_ENDING)
        snprintf(msg, (size_t)n, "STILL WRITING THE LAST RECORDING");
    else if (st != WR_OFF) {
        wr_stop();
        snprintf(msg, (size_t)n, "RECORDING ENDED");
    }
    else {
        int playing = live.playing; /* the drone runs: from its next bar. Played by hand: at once */
        wr_tracks(name, rec_strings ? NS : 0);
        if (!wr_start("rec", "JAFFEDRONE", playing ? 16 : 0))
            snprintf(msg, (size_t)n, "CAN'T RECORD: %s", strerror(errno));
        else
            snprintf(msg, (size_t)n, "RECORDS%s%s  START+R1 ENDS IT", playing ? " FROM THE NEXT BAR" : "",
                     rec_strings ? ", EACH STRING" : "");
    }
}

int rec_poll(char *msg, int n) { return wr_poll(msg, n); }

int rec_begin(void)
{
    int st = wr_state();
    if (st != WR_ARMED && st != WR_ON)
        return 0;
    return REC_MIX | (wr_track_count() ? REC_LANES : 0);
}

static int16_t s16(float x) { return (int16_t)(x > 32767.f ? 32767.f : x < -32768.f ? -32768.f : x); }

void rec_block(int want, const int16_t *mix, const float *inputs, const float *lanes, int frames, int rate, double pos,
               double per_frame)
{
    static int16_t own[2 * REC_MAX];
    if (!want || frames > REC_MAX)
        return;
    /* MONO+CLK: the sound on both sides, not the clock's pulses */
    int clk = song.gp[GP_OUTPUT] == OUT_MONO_CLOCK;
    if (inputs || clk) {
        int side = song.gp[GP_CLKSIDE] != 0; /* the sound's */
        for (int i = 0; i < 2 * frames; i++)
            own[i] = s16((clk ? mix[(i & ~1) + side] : mix[i]) + (inputs ? inputs[i] * 32768.f : 0.f));
        mix = own;
    }
    /* the sound leaves the leveller a little after the place it was played at: the bar line is there, too */
    wr_push_tracks(mix, want & REC_LANES ? lanes : NULL, NS, frames, rate, pos - engine_lookahead() * per_frame, per_frame);
}

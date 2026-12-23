/* Where the sound goes on the interface's channels: see route.h */
#include "route.h"

#include <string.h>

static const UarLaneInfo LANES[ROUTE_LANES] = {
    {"STRING 1", UAR_LANE_MIXED}, {"STRING 2", UAR_LANE_MIXED}, {"STRING 3", UAR_LANE_MIXED},
    {"STRING 4", UAR_LANE_MIXED}, {"STRING 5", UAR_LANE_MIXED},
};
const UarPreset ROUTE_PRESETS[ROUTE_NPRESETS] = {
    [ROUTE_MIX_ONLY] = {"MIX ONLY", uar_fill_mix},
    [ROUTE_STEMS] = {"STEMS", uar_fill_stems},
};

/* uar_row_press closes the audio pop-up: lib/brickio/uapanel.c's, in the app; the harnesses and benches don't link
 * it, so a stand-in it replaces */
__attribute__((weak)) void uap_open(int on) { (void)on; }

UarRouting route_r;
UarBox route_box;
UarPage route_page = {"ROUTING", "Jaffedrone", LANES, ROUTE_LANES, &route_r, ROUTE_PRESETS, ROUTE_NPRESETS, NULL,
                      NULL, NULL, NULL, "Each string's own output is it alone, dry; it stays in the mix too.", NULL,
                      0, 0};

void route_default(UarRouting *r)
{
    memset(r, 0, sizeof *r);
    for (int k = 0; k < ROUTE_LANES; k++)
        r->l[k] = (UarLane){UAR_IN_OFF, UAR_OUT_MAIN, 0, 1};
}

void route_make(Route *t, const UarRouting *r, int out_ch, int out_pair)
{
    UarPlan pl;
    uar_resolve(&pl, r, ROUTE_LANES, NULL, 0, out_ch, 0, out_pair);
    memset(t, 0, sizeof *t);
    t->mix_ch = pl.main_out_c;
    int m0 = pl.main_out_c, m1 = pl.main_out_c + (pl.main_out_n > 1 ? 1 : 0);
    for (int k = 0; k < ROUTE_LANES; k++) {
        const UarLanePlan *P = &pl.l[k];
        t->lane_ch[k] = (int8_t)(P->own_n > 0 ? P->own_c : -1);
        t->lane_n[k] = (int8_t)P->own_n;
        if (P->own_n > 0 && out_ch > 1 && P->own_c <= m1 && P->own_c + P->own_n - 1 >= m0)
            t->mix_ch = -1; /* on the main pair: it takes it over */
    }
}

void route_apply(const Route *t, const int16_t *mix, const float *lanes, float *out, int out_ch, int frames)
{
    if (out_ch <= 0 || frames <= 0)
        return;
    const float k16 = 1.f / 32768.f;
    if (out_ch == 1) { /* mono: both sides, as brickio's stereo path did */
        for (int i = 0; i < frames; i++)
            out[i] = 0.5f * (mix[2 * i] * k16 + mix[2 * i + 1] * k16);
        return;
    }
    int a = t->mix_ch;
    if (a + 1 >= out_ch) /* a pair the interface hasn't: the first, as before */
        a = 0;
    if (a >= 0)
        for (int i = 0; i < frames; i++) {
            out[i * out_ch + a] = mix[2 * i] * k16;
            out[i * out_ch + a + 1] = mix[2 * i + 1] * k16;
        }
    if (!lanes)
        return;
    for (int k = 0; k < ROUTE_LANES; k++) {
        int c = t->lane_ch[k], n = t->lane_n[k];
        if (c < 0 || c + n - 1 >= out_ch) /* not on this interface: it is in the mix */
            continue;
        for (int i = 0; i < frames; i++)
            for (int j = 0; j < n; j++)
                out[i * out_ch + c + j] += lanes[ROUTE_LANES * i + k];
    }
}

int route_drone_pair(int drone_out, int out_ch, int out_pair)
{
    int c0;
    return drone_out < UAR_OUT_CH && uar_out_chans(drone_out, out_ch, &c0) == 2 ? c0 / 2 : out_pair;
}

int route_lanes_on(const Route *t)
{
    int n = 0;
    for (int k = 0; k < ROUTE_LANES; k++)
        n += t->lane_ch[k] >= 0;
    return n;
}

/* Where the sound goes on the interface's channels: see route.h */
#include "route.h"

#include <string.h>

void route_make(Route *r, int multichannel, int out_pair)
{
    memset(r, 0, sizeof *r);
    r->multichannel = multichannel != 0;
    r->mix_ch = multichannel ? 0 : (out_pair > 0 ? out_pair * 2 : 0);
    for (int k = 0; k < ROUTE_LANES; k++)
        r->lane_ch[k] = (int8_t)(multichannel ? ROUTE_LANE0 + k : -1);
}

void route_apply(const Route *r, const int16_t *mix, const float *lanes, float *out, int out_ch, int frames)
{
    if (out_ch <= 0 || frames <= 0)
        return;
    const float k16 = 1.f / 32768.f;
    if (out_ch == 1) { /* mono: both sides, as brickio's stereo path did */
        for (int i = 0; i < frames; i++)
            out[i] = 0.5f * (mix[2 * i] * k16 + mix[2 * i + 1] * k16);
        return;
    }
    int a = r->mix_ch;
    if (a < 0 || a + 1 >= out_ch) /* a pair the interface hasn't: the first, as before */
        a = 0;
    for (int i = 0; i < frames; i++) {
        out[i * out_ch + a] = mix[2 * i] * k16;
        out[i * out_ch + a + 1] = mix[2 * i + 1] * k16;
    }
    if (!r->multichannel || !lanes)
        return;
    for (int k = 0; k < ROUTE_LANES; k++) {
        int c = r->lane_ch[k];
        if (c < 0 || c >= out_ch) /* not on this interface: dropped (it is in the mix) */
            continue;
        for (int i = 0; i < frames; i++)
            out[i * out_ch + c] = lanes[ROUTE_LANES * i + k];
    }
}

int route_lanes_on(const Route *r, int out_ch)
{
    int n = 0;
    for (int k = 0; k < ROUTE_LANES; k++)
        n += r->multichannel && r->lane_ch[k] >= 0 && r->lane_ch[k] < out_ch;
    return n;
}

void route_box_init(RouteBox *b, const Route *r)
{
    b->slot[0] = b->slot[1] = *r;
    __atomic_store_n(&b->ix, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&b->seen, 0, __ATOMIC_RELEASE);
}

int route_publish(RouteBox *b, const Route *r)
{
    int ix = __atomic_load_n(&b->ix, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&b->seen, __ATOMIC_ACQUIRE) != ix)
        return 0; /* the audio thread may still be in the other slot */
    b->slot[!ix] = *r;
    __atomic_store_n(&b->ix, !ix, __ATOMIC_RELEASE);
    return 1;
}

const Route *route_current(RouteBox *b)
{
    int ix = __atomic_load_n(&b->ix, __ATOMIC_ACQUIRE);
    __atomic_store_n(&b->seen, ix, __ATOMIC_RELEASE);
    return &b->slot[ix];
}

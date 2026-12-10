#include "route.h"

#include <string.h>

void route_build(RouteTable *t, int multichannel, int out_pair)
{
    memset(t, 0, sizeof *t);
    memset(t->lane_at, ROUTE_NONE, sizeof t->lane_at);
    if (!multichannel) {
        t->mix_at = out_pair > 0 && out_pair * 2 + 1 < ROUTE_MAXCH ? out_pair * 2 : 0;
        return;
    }
    t->mix_at = 0; /* 1-2 the mix */
    for (int s = 0; s < NS; s++)
        t->lane_at[s] = (unsigned char)(2 + s); /* 3-7 the strings */
}

void route_apply(const RouteTable *t, const float *mix, const float *lanes, float *out, int out_ch, int frames)
{
    if (out_ch <= 0)
        return;
    if (out_ch == 1) { /* one channel: the mix in mono, as brickio makes it */
        for (int i = 0; i < frames; i++)
            out[i] = 0.5f * (mix[2 * i] + mix[2 * i + 1]);
        return;
    }
    int a = t->mix_at + 1 < out_ch ? t->mix_at : 0; /* the pair gone (a smaller interface): 1-2, as brickio does */
    for (int i = 0; i < frames; i++) {
        out[i * out_ch + a] = mix[2 * i];
        out[i * out_ch + a + 1] = mix[2 * i + 1];
    }
    if (!lanes)
        return;
    for (int s = 0; s < NS; s++) {
        int c = t->lane_at[s];
        if (c == ROUTE_NONE || c >= out_ch || c == a || c == a + 1)
            continue; /* past the interface's channels (it's in the mix), or under the mix */
        for (int i = 0; i < frames; i++)
            out[i * out_ch + c] = lanes[i * NS + s];
    }
}

int route_lanes_heard(const RouteTable *t, int out_ch)
{
    int a = t->mix_at + 1 < out_ch ? t->mix_at : 0, n = 0;
    for (int s = 0; s < NS; s++) {
        int c = t->lane_at[s];
        n += out_ch > 1 && c != ROUTE_NONE && c < out_ch && c != a && c != a + 1;
    }
    return n;
}

static RouteTable tab[2];
static int cur;          /* the table the audio thread reads (atomic) */
static unsigned changes; /* route_set calls (atomic): a copy that saw one start again */

void route_set(int multichannel, int out_pair)
{
    int next = !__atomic_load_n(&cur, __ATOMIC_ACQUIRE);
    route_build(&tab[next], multichannel, out_pair);
    __atomic_store_n(&cur, next, __ATOMIC_RELEASE);
    __atomic_add_fetch(&changes, 1, __ATOMIC_RELEASE);
}

void route_take(RouteTable *t)
{
    /* two changes in the time of one copy would write the table being copied: copy again (a few
     * tries at most: changes come from button presses) */
    for (int tries = 0; tries < 4; tries++) {
        unsigned g = __atomic_load_n(&changes, __ATOMIC_ACQUIRE);
        *t = tab[__atomic_load_n(&cur, __ATOMIC_ACQUIRE)];
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&changes, __ATOMIC_RELAXED) == g)
            return;
    }
}

/* the first table (before any route_set): the mix on 1-2 */
__attribute__((constructor)) static void route_init(void)
{
    route_build(&tab[0], 0, 0);
    route_build(&tab[1], 0, 0);
}

/* The ROUTING page (the audio pop-up's ROUTING row opens it, MENU goes back): the drone, the inputs and the
 * strings, each a list of settings: where it comes from, its effects in order, where it goes. What it edits is
 * in_cfg (inputs.h) and route_r (route.h); the platform keeps and publishes them (ui_route_changed) */
#include "ui_int.h"

#include "inputs.h"
#include "route.h"

static int open_, src, row; /* src: 0 the drone, 1 .. the inputs, then the strings; row: into items */
static UiRouteNow now = {.in_ch = 8, .out_ch = 8, .opened = 1};
void (*ui_route_changed)(void);
enum { RI_MODE, RI_PRESET, RI_IN, RI_LEVEL, RI_SLOT, RI_DRY, RI_OUT, RI_ORDER, RI_STRING };
typedef struct {
    int kind, k; /* k: the slot, the place in the order or the string */
} Item;

int ui_route_is_open(void) { return open_; }
void ui_route_open(int on) { open_ = on; }
void ui_route_now(const UiRouteNow *n) { now = *n; }

static int nsrc(void) { return inputs_count(&in_cfg) + 2; }
static int is_strings(void) { return src == nsrc() - 1; }
/* the input shown; NULL: the drone or the strings */
static InChain *chain(void) { return src > 0 && !is_strings() ? &in_cfg.c[src - 1] : NULL; }

static int items(Item *it)
{
    int n = 0;
    it[n++] = (Item){RI_MODE, 0};
    it[n++] = (Item){RI_PRESET, 0};
    if (src == 0) {
        for (int k = 0; k < NDFX; k++)
            it[n++] = (Item){RI_ORDER, k};
        it[n++] = (Item){RI_OUT, 0};
    }
    else if (is_strings())
        for (int k = 0; k < NS; k++)
            it[n++] = (Item){RI_STRING, k};
    else {
        it[n++] = (Item){RI_IN, 0};
        it[n++] = (Item){RI_LEVEL, 0};
        for (int k = 0; k < inputs_slots(&in_cfg); k++)
            it[n++] = (Item){RI_SLOT, k};
        it[n++] = (Item){RI_DRY, 0};
        it[n++] = (Item){RI_OUT, 0};
    }
    return n;
}

/* ------------------------------------------------------------ the presets */
enum { RP_MIX, RP_STEMS, RP_TWO_OUTS, RP_FOUR_OUTS, RP_THROUGH, RP_SEND, RP_RESONATOR, NRP };
static const char *const rp_names[NRP] = {"MIX ONLY", "STEMS", "TWO OUTS", "FOUR OUTS", "THROUGH", "SEND FX", "RESONATOR"};
static InputsCfg own_in; /* the routing made by hand, kept while the presets are stepped through */
static UarRouting own_r;
static int have_own;
static void preset_make(int p, InputsCfg *c, UarRouting *r)
{
    inputs_default(c);
    route_default(r);
    if (p == RP_STEMS)
        uar_fill_stems(r, ROUTE_LANES);
    if (p == RP_TWO_OUTS || p == RP_FOUR_OUTS) /* a stereo interface to each pair: brickio's OUTPUT 2 to 4 */
        for (int k = 0; k < ROUTE_LANES; k++)
            r->l[k].out = (unsigned char)(UAR_OUT_PAIR + 1 + (p == RP_FOUR_OUTS ? k / 2 : 0));
    if (p < RP_THROUGH)
        return;
    InChain *h = &c->c[0];
    h->in = UAR_IN_MAIN;
    if (p == RP_THROUGH)
        return;
    static const unsigned char fx[NSLOT] = {IF_BODY, IF_SYMP, IF_GONG, IF_BINAURAL, IF_NONE}, amt[NSLOT] = {40, 60, 50, 100, 50};
    memcpy(h->fx, fx, sizeof fx), memcpy(h->amt, amt, sizeof amt);
    h->wet = p == RP_SEND;
}
static int same_out(const UarRouting *a, const UarRouting *b)
{
    for (int k = 0; k < ROUTE_LANES; k++)
        if (a->l[k].out != b->l[k].out)
            return 0;
    return 1;
}
static int preset_now(void)
{
    for (int p = 0; p < NRP; p++) {
        InputsCfg c;
        UarRouting r;
        preset_make(p, &c, &r);
        if (!memcmp(&c, &in_cfg, sizeof c) && same_out(&r, &route_r))
            return p;
    }
    return -1;
}
const char *ui_route_preset_name(void)
{
    int p = preset_now();
    return p < 0 ? "CUSTOM" : rp_names[p];
}
static void changed_now(void)
{
    if (src >= nsrc())
        src = nsrc() - 1;
    if (ui_route_changed)
        ui_route_changed();
}
void ui_route_preset_step(int dir)
{
    int p = preset_now();
    if (p < 0)
        own_in = in_cfg, own_r = route_r, have_own = 1;
    int n = NRP + have_own; /* a routing made by hand comes round again after the last */
    p = ((p < 0 ? NRP : p) + (dir > 0 ? 1 : n - 1)) % n;
    if (p == NRP)
        in_cfg = own_in, route_r = own_r;
    else
        preset_make(p, &in_cfg, &route_r);
    changed_now();
}

/* ------------------------------------------------------------ the settings */
/* the next choice of an input or output there is on the interface (all of them while none is known) */
static int in_ok(int in)
{
    int c0;
    if (in == UAR_IN_PREV || (in >= UAR_IN_CH && !in_cfg.multi))
        return 0;
    return in < UAR_IN_PAIR || !now.in_ch || uar_in_chans(in, now.in_ch, &c0) > (in < UAR_IN_CH);
}
static int out_ok(int out)
{
    int c0;
    return out == UAR_OUT_MAIN || (out > UAR_OUT_MAIN && (!now.out_ch || uar_out_chans(out, now.out_ch, &c0) > (out < UAR_OUT_CH)));
}
/* the outputs, then the extra one (the drone's effects for an input, OFF for the drone; 0: none) */
static int out_step(int v, int dir, int last, int extra)
{
    int list[UAR_NOUT + 1], n = 0, at = 0;
    for (int o = UAR_OUT_MAIN; o < last; o++)
        if (out_ok(o) || o == v)
            list[n++] = o;
    if (extra)
        list[n++] = extra;
    for (int k = 0; k < n; k++)
        if (list[k] == v)
            at = k;
    return list[clampi(at + dir, 0, n - 1)];
}

static void adjust(const Item *it, int dir, int second, int fine)
{
    InChain *h = chain();
    switch (it->kind) {
    case RI_MODE: in_cfg.multi = dir > 0; break;
    case RI_PRESET: ui_route_preset_step(dir); return;
    case RI_IN:
        for (int v = h->in + dir; v >= 0 && v < UAR_NIN; v += dir)
            if (in_ok(v)) {
                h->in = (unsigned char)v;
                break;
            }
        break;
    case RI_LEVEL: h->level = (unsigned char)clampi(h->level + dir * (fine ? 1 : 5), 0, 100); break;
    case RI_SLOT:
        if (second) {
            h->amt[it->k] = (unsigned char)clampi(h->amt[it->k] + dir * (fine ? 1 : 5), 0, 100);
            break;
        }
        for (int v = h->fx[it->k] + dir; v >= 0 && v < NIF; v += dir)
            if (inputs_fx_free(h, it->k, v)) {
                h->fx[it->k] = (unsigned char)v;
                break;
            }
        break;
    case RI_DRY: h->wet = dir > 0; break;
    case RI_OUT:
        if (src)
            h->out = (unsigned char)out_step(h->out, dir, UAR_NOUT, ROUTE_OUT_DRONE);
        else
            in_cfg.drone_out = (unsigned char)out_step(in_cfg.drone_out, dir, UAR_OUT_CH, ROUTE_OUT_OFF);
        break;
    case RI_ORDER: { /* the next effect comes here; the one that was here goes to its place */
        int v = (in_cfg.order[it->k] + dir + NDFX) % NDFX, j = 0;
        while (in_cfg.order[j] != v)
            j++;
        in_cfg.order[j] = in_cfg.order[it->k];
        in_cfg.order[it->k] = (unsigned char)v;
        break;
    }
    case RI_STRING: route_r.l[it->k].out = (unsigned char)out_step(route_r.l[it->k].out, dir, UAR_NOUT, 0); break;
    }
    changed_now();
}

/* a press (or its repeat) on the page */
void route_button(int b, int repeat)
{
    Item it[16];
    int n = items(it);
    row = clampi(row, 0, n - 1);
    switch (b) {
    case BTN_UP: row = row <= 1 ? row : row == 2 ? 0 : row - 1; break;
    case BTN_DOWN: row = row <= 1 ? 2 : clampi(row + 1, 0, n - 1); break;
    case BTN_LEFT:
    case BTN_RIGHT:
        if (row <= 1) {
            row = b == BTN_RIGHT;
            break;
        } /* beside the list are the other lists */
        /* fall through */
    case BTN_L1:
    case BTN_R1:
        src = clampi(src + (b == BTN_R1 || b == BTN_RIGHT ? 1 : -1), 0, nsrc() - 1);
        n = items(it);
        row = clampi(row, 0, n - 1);
        break;
    case BTN_B:
    case BTN_X:
    case BTN_A:
        if (repeat && it[row].kind != RI_LEVEL && !(it[row].kind == RI_SLOT && held[BTN_R2]))
            break;
        adjust(&it[row], b == BTN_B ? -1 : 1, held[BTN_R2], held[BTN_L2]);
        break;
    case BTN_MENU: open_ = 0; break;
    }
}

/* ------------------------------------------------------------ drawing */
/* the drone's effects by the inputs' names */
static const unsigned char dfx_if[NDFX] = {[DFX_SYMP] = IF_SYMP, [DFX_BODY] = IF_BODY, [DFX_BINAURAL] = IF_BINAURAL,
                                           [DFX_DELAY] = IF_DELAY, [DFX_REVERB] = IF_REVERB};
static const char *const short_names[NIF] = {"", "BODY", "SYMP", "BOWL", "GONG", "GLASS", "BINAUR", "DELAY", "VERB"};
static void src_name(int k, char *b, int n)
{
    if (k == 0)
        snprintf(b, (size_t)n, "DRONE");
    else if (k == nsrc() - 1)
        snprintf(b, (size_t)n, "STRINGS");
    else
        snprintf(b, (size_t)n, "%s%d", in_cfg.multi ? "IN " : "INPUT ", k);
}
static void in_text(int in, char *b, int n)
{
    if (in == UAR_IN_OFF)
        snprintf(b, (size_t)n, "OFF");
    else if (in == UAR_IN_MAIN && now.in_ch == 1)
        snprintf(b, (size_t)n, "MAIN 1");
    else if (in == UAR_IN_MAIN)
        snprintf(b, (size_t)n, "MAIN %d-%d", 2 * now.in_pair + 1, 2 * now.in_pair + 2);
    else
        snprintf(b, (size_t)n, "%s", uar_in_name(in) + 3);
}
static void out_text(int out, char *b, int n)
{
    if (out == UAR_OUT_MAIN)
        snprintf(b, (size_t)n, "MAIN MIX");
    else if (out == ROUTE_OUT_DRONE)
        snprintf(b, (size_t)n, "DRONE'S EFFECTS");
    else if (out == ROUTE_OUT_OFF)
        snprintf(b, (size_t)n, "OFF");
    else
        snprintf(b, (size_t)n, "%s", uar_out_name(out));
}

/* an item's name, value and bar; second: a slot's amount instead of its effect */
static void item_text(const Item *it, int second, char *nm, char *val, float *t)
{
    const InChain *h = chain();
    *t = 0.f;
    switch (it->kind) {
    case RI_MODE: strcpy(nm, "MODE"), strcpy(val, in_cfg.multi ? "MULTI" : "STANDARD"), *t = in_cfg.multi; break;
    case RI_PRESET: strcpy(nm, "PRESET"), strcpy(val, ui_route_preset_name()); break;
    case RI_IN: strcpy(nm, "IN"), in_text(h->in, val, 24), *t = h->in / (float)(UAR_NIN - 1); break;
    case RI_LEVEL: strcpy(nm, "LEVEL"), snprintf(val, 24, "%d", h->level), *t = h->level / 100.f; break;
    case RI_SLOT:
        if (second)
            snprintf(nm, 24, "%s", h->fx[it->k] ? inputs_fx_name(h->fx[it->k]) : "EMPTY"), snprintf(val, 24, "%d%%", h->amt[it->k]);
        else
            snprintf(nm, 24, "EFFECT %d", it->k + 1), strcpy(val, inputs_fx_name(h->fx[it->k]));
        *t = h->fx[it->k] ? h->amt[it->k] / 100.f : 0.f;
        break;
    case RI_DRY: strcpy(nm, "DRY SOUND"), strcpy(val, h->wet ? "WET ONLY" : "ON"), *t = !h->wet; break;
    case RI_OUT: strcpy(nm, "OUT"), out_text(src ? h->out : in_cfg.drone_out, val, 24); break;
    case RI_ORDER: snprintf(nm, 24, "EFFECT %d", it->k + 1), strcpy(val, inputs_fx_name(dfx_if[in_cfg.order[it->k]])); break;
    case RI_STRING: snprintf(nm, 24, "STRING %d", it->k + 1), out_text(route_r.l[it->k].out, val, 24); break;
    }
}

#define LIST_Y 108
#define LIST_W 334
#define SIDE_X 350
void route_draw(void)
{
    /* the top: the page's name, MODE and PRESET, then what is routed */
    gfx_fill(0, 0, SCREEN_W, HEADER_H, C_PANEL);
    gfx_fill(0, HEADER_H - 2, SCREEN_W, 2, C_COPPER);
    gfx_text(12, 2, "ROUTING", C_COPPER, FONT_SMALL);
    char nm[24], val[24], t[64];
    if (now.in_ch || now.out_ch)
        snprintf(t, sizeof t, "%d IN  %d OUT", now.in_ch, now.out_ch);
    else
        snprintf(t, sizeof t, "NO INTERFACE");
    gfx_text(SCREEN_W - 12 - gfx_text_w(t, FONT_SMALL), 2, t, C_DIM, FONT_SMALL);
    Item it[16];
    int n = items(it), slots = inputs_slots(&in_cfg);
    row = clampi(row, 0, n - 1);
    float f;
    for (int k = 0; k < 2; k++) {
        item_text(&it[k], 0, nm, val, &f);
        param_row(k ? 254 : 6, 37, k ? SCREEN_W - 260 : 242, 32, row == k, 1, nm, val, f, 0, C_COPPER, 0);
    }
    for (int k = 0, x = 8; k < nsrc(); k++) {
        src_name(k, nm, sizeof nm);
        int w = gfx_text_w(nm, FONT_SMALL) + 18;
        gfx_fill(x, 77, w, 23, k == src ? C_COPPER : C_PANEL2);
        gfx_text(x + 9, 77, nm, k == src ? 0x000000 : C_DIM, FONT_SMALL);
        x += w + 5;
    }
    /* the list */
    for (int k = 2; k < n; k++) {
        int second = it[k].kind == RI_SLOT && k == row && held[BTN_R2], quiet_ = 0;
        item_text(&it[k], second, nm, val, &f);
        uint32_t col = it[k].kind == RI_STRING ? scol[it[k].k] : it[k].kind == RI_SLOT || it[k].kind == RI_ORDER ? C_SEA : C_SAND;
        if (chain())
            quiet_ = (chain()->in == UAR_IN_OFF && it[k].kind != RI_IN) || (it[k].kind == RI_SLOT && !chain()->fx[it[k].k]);
        param_row(6, LIST_Y + (k - 2) * 38, LIST_W, 34, k == row, !quiet_, nm, val, f, 0, col, it[k].kind == RI_SLOT ? 1 + second : 0);
    }
    /* beside it: everything at once, each from where, through what, to where */
    int y = LIST_Y, w = SCREEN_W - SIDE_X - 6;
    gfx_fill(SIDE_X, y, w, FOOTER_Y - 6 - y, C_PANEL);
    y += 4;
    for (int k = 0; k < nsrc() - 1; k++) {
        char from[24], to[24], fx[48] = "";
        const InChain *h = k ? &in_cfg.c[k - 1] : NULL;
        src_name(k, nm, sizeof nm);
        out_text(h ? h->out : in_cfg.drone_out, to, sizeof to);
        if (h && h->out == ROUTE_OUT_DRONE)
            strcpy(to, "DRONE FX");
        if (h && h->in == UAR_IN_OFF)
            snprintf(t, sizeof t, "%s  OFF", nm);
        else if (h) {
            in_text(h->in, from, sizeof from);
            snprintf(t, sizeof t, "%s  %s > %s", nm, from, to);
        }
        else
            snprintf(t, sizeof t, "%s > %s", nm, to);
        int on = !h || h->in != UAR_IN_OFF;
        gfx_text(SIDE_X + 10, y, t, k == src ? C_COPPER : on ? C_TEXT : C_DIM, FONT_SMALL);
        y += 21;
        if (!on)
            continue;
        for (int j = 0; j < (h ? slots : NDFX); j++) {
            const char *e = h ? short_names[h->fx[j]] : short_names[dfx_if[in_cfg.order[j]]];
            if (*e)
                snprintf(fx + strlen(fx), sizeof fx - strlen(fx), "%s%s", *fx ? " " : "", e);
        }
        gfx_text(SIDE_X + 10, y, *fx ? fx : h->wet ? "NO EFFECT: SILENT" : "PLAIN STEREO", C_SEA, FONT_SMALL);
        y += 21;
        if (h) { /* what is coming in */
            float m = fminf(1.f, inputs_meter(k - 1));
            gfx_fill(SIDE_X + 10, y + 3, w - 20, 3, C_LINE);
            gfx_fill(SIDE_X + 10, y + 3, (int)((w - 20) * sqrtf(m)), 3, m > 0.95f ? C_RED : C_SAND);
        }
        y += h ? 10 : 6;
    }
    /* what stands in the way, or what the inputs cost */
    int c0;
    const InChain *h = chain();
    const char *warn = NULL;
    if (inputs_wanted(&in_cfg) && !now.opened)
        warn = "INPUTS OPEN AT NEXT START";
    else if (h && h->in >= UAR_IN_PAIR && !uar_in_chans(h->in, now.in_ch, &c0))
        warn = "NO SUCH INPUT HERE";
    else if (inputs_wanted(&in_cfg) && !now.in_ch)
        warn = "NO INPUT ON THIS DEVICE";
    if (warn)
        gfx_text(SIDE_X + 10, FOOTER_Y - 30, warn, C_RED, FONT_SMALL);
    else if (inputs_wanted(&in_cfg)) {
        snprintf(t, sizeof t, "LOAD %d%%", (int)(now.load * 100.f + 0.5f));
        gfx_text(SIDE_X + 10, FOOTER_Y - 30, t, now.load > 0.6f ? C_RED : C_DIM, FONT_SMALL);
    }
    footer_draw(it[row].kind == RI_SLOT ? "B/X:EFFECT  R2+B/X:AMOUNT  L1/R1:SOURCE  MENU:BACK"
                                        : "D-PAD:MOVE  B:-  X:+  L1/R1:SOURCE  MENU:BACK");
}

/* the help's words for the row under the cursor */
const char *route_help(char *name, int n)
{
    Item it[16];
    int c = items(it);
    row = clampi(row, 0, c - 1);
    char nm[24], val[24];
    float f;
    item_text(&it[row], 0, nm, val, &f);
    snprintf(name, (size_t)n, "%s: %s", nm, val);
    switch (it[row].kind) {
    case RI_MODE: return "STANDARD: one stereo input with five effects. MULTI: up to five inputs, each a pair or one channel, with three effects each.";
    case RI_PRESET: return "MIX ONLY: the drone alone. STEMS: strings on 3-7 too. TWO OUTS: all on 3-4. FOUR OUTS: on 3-4, 5-6, 7-8. THROUGH: "
                           "the input, plain. SEND FX: a mixer's send, wet only. RESONATOR: the input with effects. Yours comes round again.";
    case RI_IN: return "Where this input comes from: MAIN is the pop-up's IN CH pair, or a pair or channel of the interface.";
    case RI_LEVEL: return "How loud the input comes in. 80 is as it is.";
    case RI_SLOT: return "B / X: the effect here. R2 + B / X: how much of it. SYMP and AURA are tuned to the drone's notes. DELAY, "
                         "REVERB, BODY and BINAURAL take their times, type and beat from the song (beat OFF: 5 Hz).";
    case RI_DRY: return "ON: the input is heard with its effects. WET ONLY: only what the effects make, for a mixer's send.";
    case RI_OUT: return src ? "MAIN MIX, an output of its own, or the drone's own effects (strings, delay, reverb; about 11 ms later)."
                            : "Where the drone comes out: the main mix, a pair of its own away from the inputs, or OFF.";
    case RI_ORDER: return "The order the drone passes through its effects; their amounts are on SOUND and MIX. TONE comes before the "
                          "first of DELAY and REVERB.";
    default: return "An output of its own for this string, dry. It stays in the mix too.";
    }
}

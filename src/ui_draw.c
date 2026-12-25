/* The pages drawn: the shapes the look is made of, then each page, the header and footer, the splash and
 * the update prompt. */
#include "ui_int.h"
#include "wavrec.h"
#include "logo_data.h"

/* -------------------------------------------------------- shape helpers */

/* a mass whose top edge slopes: left corner at y, right corner at y + drop */
static void roof(int x, int y, int w, int h, int drop, uint32_t c)
{
    int top = drop > 0 ? y + drop : y, bot = y + h;
    gfx_fill(x, top, w, bot - top, c);
    if (drop > 0)
        gfx_tri(x, y, x + w, y + drop, x, y + drop, c);
    else if (drop < 0)
        gfx_tri(x, y, x + w, y + drop, x + w, y, c);
}

/* a block with its top-right corner cut off */
static void chamfer(int x, int y, int w, int h, int cut, uint32_t c)
{
    gfx_fill(x, y + cut, w, h - cut, c);
    gfx_fill(x, y, w - cut, cut, c);
    gfx_tri(x + w - cut, y, x + w, y + cut, x + w - cut, y + cut, c);
}

/* a parallelogram whose top is shifted right by skew */
static void para(int x, int y, int w, int h, int skew, uint32_t c)
{
    gfx_fill(x + skew, y, w - skew, h, c);
    gfx_tri(x, y + h, x + skew, y, x + skew, y + h, c);
    gfx_tri(x + w, y, x + w + skew, y, x + w, y + h, c);
}

/* a thin diagonal line as two triangles */
static void slant(int x0, int y0, int x1, int y1, int t, uint32_t c)
{
    gfx_tri(x0, y0, x1, y1, x1, y1 + t, c);
    gfx_tri(x0, y0, x0, y0 + t, x1, y1 + t, c);
}

/* a straight line of thickness t at any angle, as a quad */
static void line(float x0, float y0, float x1, float y1, float t, uint32_t c)
{
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 0.5f)
        return;
    float nx = -dy / l * t * 0.5f, ny = dx / l * t * 0.5f;
    gfx_tri(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, c);
    gfx_tri(x0 + nx, y0 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c);
}

/* a diamond (a square on its corner) */
static void diamond(float x, float y, float r, uint32_t c)
{
    gfx_tri(x, y - r, x + r, y, x, y + r, c);
    gfx_tri(x, y - r, x - r, y, x, y + r, c);
}

/* t without its first space, if it's wider than room */
static void squeeze(char *t, int room)
{
    char *sp = strchr(t, ' ');
    if (sp && gfx_text_w(t, FONT_SMALL) > room)
        memmove(sp, sp + 1, strlen(sp + 1) + 1);
}

/* a setting's name and value on one line, never over each other: a name with no room beside its value loses
 * its ring's letter (P PHASE: PHASE, under the ring's other rows), then the value its space (16BARS); a
 * name with no room even then is left out whole */
static void name_value(int x, int y, int w, const char *name, const char *val, uint32_t nc, uint32_t vc)
{
    char v[24];
    snprintf(v, sizeof v, "%s", val);
    int room = w - 4 - gfx_text_w(v, FONT_SMALL);
    if (gfx_text_w(name, FONT_SMALL) > room && (name[0] == 'P' || name[0] == 'B') && name[1] == ' ')
        name += 2;
    int nw = gfx_text_w(name, FONT_SMALL);
    squeeze(v, w - 4 - nw);
    int vw = gfx_text_w(v, FONT_SMALL);
    if (nw + 4 + vw <= w)
        gfx_text(x, y, name, nc, FONT_SMALL);
    gfx_text(x + w - vw, y, v, vc, FONT_SMALL);
}

/* a parameter row: name left, value right, bar along the bottom. part: 0 a cell of one setting; 1 or 2: a pair, its first or its second shown (two marks at the bar's end) */
void param_row(int x, int y, int w, int h, int sel, int on, const char *name, const char *val,
                      float t, int bipolar, uint32_t col, int part)
{
    chamfer(x, y, w, h, 7, sel ? gfx_mix(C_PANEL2, col, 0.18f) : C_PANEL);
    if (sel)
        gfx_fill(x, y, 3, h, col);
    name_value(x + 9, y + (h < 36 ? 2 : (h - 28) / 2), w - 18, name, val, sel ? col : C_DIM, on ? C_TEXT : C_DIM);
    int bx = x + 9, bw = w - 18, bh = h < 31 ? 3 : 4, by = y + h - (h < 31 ? 5 : 8);
    if (part) {
        for (int k = 0; k < 2; k++)
            gfx_fill(bx + bw - 10 + k * 6, by, 4, 4, part == k + 1 ? col : C_OFF);
        bw -= 16;
    }
    gfx_fill(bx, by, bw, bh, C_LINE);
    if (bipolar) {
        int mid = bx + bw / 2, end = bx + (int)(bw * t);
        gfx_fill(end < mid ? end : mid, by, abs(end - mid) + 1, bh, on ? col : C_DIM);
    }
    else
        gfx_fill(bx, by, (int)(bw * t), bh, on ? col : C_DIM);
}

/* what a voice is, for drawing: 0 a string, 1 a wind, 2 struck, 3 sung */
static int vkind_of(int s) { return engine_voice_sung(s) ? 3 : engine_voice_perc(s) ? 2 : engine_voice_wind(s) ? 1 : 0; }

/* a vibrating string: a standing wave whose amplitude follows the meter */
static void draw_string_big(int x0, int x1, int y, float amp, float ph, uint32_t col, int on, float big, int kind)
{
    int w = x1 - x0;
    int wind = kind == 1;
    /* in decibels, so a quiet string still visibly moves: -54 dB still,
     * -10 dB the full swing */
    float db = amp > 1e-6f ? 20.f * log10f(amp) : -120.f;
    float a = fminf(1.f, fmaxf(0.f, (db + 54.f) / 44.f)) * 11.f * big;
    if (kind == 2) {
        /* struck: a metal bar resting on two cords at its nodes (22% and
         * 78% along), flexing in its first mode, the ends swinging against
         * the middle */
        uint32_t bc = on ? col : C_OFF;
        int th = (int)(2 * big) + 2, py2 = 0;
        for (int i = 0; i <= w; i++) {
            float t = (float)i / w, sh = cosf(6.2831853f * (t - 0.5f));
            int yy = y + (int)(sh * sinf(ph * 2.f) * a * 0.6f);
            if (i > 0) {
                int lo = yy < py2 ? yy : py2, hi = yy < py2 ? py2 : yy;
                gfx_fill(x0 + i, lo - th / 2, 1, hi - lo + th, bc);
            }
            py2 = yy;
        }
        for (int k = 0; k < 2; k++) { /* the cords under the nodes */
            float xn = x0 + w * (k ? 0.776f : 0.224f);
            gfx_tri(xn - 5 * big, y + th + 7 * big, xn + 5 * big, y + th + 7 * big, xn, y + th, on ? gfx_mix(C_BG, col, 0.5f) : C_OFF);
        }
        return;
    }
    int py = y;
    for (int i = 0; i <= w; i++) {
        float t = (float)i / w;
        float s = sinf(t * 3.14159265f) * sinf(t * 6.2831853f * 2.f + ph) * a;
        int yy = y + (int)s;
        if (i > 0) {
            int lo = yy < py ? yy : py, hi = yy < py ? py : yy;
            gfx_fill(x0 + i, lo, 1, hi - lo + 2, on ? col : C_OFF);
        }
        py = yy;
    }
    if (kind == 3) {
        /* sung: a mouth, opening with the sound */
        float mx = x0 - 3 * big, op = (2.f + a / (11.f * big) * 7.f) * big, wd = 5.f * big;
        uint32_t lc = on ? col : C_OFF;
        gfx_line(mx - wd, y, mx, y - op, 1.6f * big, lc), gfx_line(mx, y - op, mx + wd, y, 1.6f * big, lc);
        gfx_line(mx - wd, y, mx, y + op, 1.6f * big, lc), gfx_line(mx, y + op, mx + wd, y, 1.6f * big, lc);
        gfx_fill(x1, y - 7, 3, 15, on ? col : C_OFF);
        return;
    }
    if (wind) {
        /* a bore: two walls, closed at the mouthpiece, open at the bell */
        int hw = (int)(9 * big) + 4;
        uint32_t wc = on ? gfx_mix(C_BG, col, 0.55f) : C_OFF;
        gfx_fill(x0, y - hw, w, 2, wc);
        gfx_fill(x0, y + hw, w, 2, wc);
        gfx_fill(x0 - 3, y - hw, 3, 2 * hw + 2, on ? col : C_OFF);
        gfx_tri(x1, y - hw, x1 + 6, y - hw - 5, x1, y - hw + 2, wc);
        gfx_tri(x1, y + hw + 2, x1 + 6, y + hw + 7, x1, y + hw, wc);
        return;
    }
    /* end posts */
    gfx_fill(x0 - 2, y - 7, 3, 15, on ? col : C_OFF);
    gfx_fill(x1, y - 7, 3, 15, on ? col : C_OFF);
}

static void draw_string(int x0, int x1, int y, float amp, float ph, uint32_t col, int on, int kind)
{
    draw_string_big(x0, x1, y, amp, ph, col, on, 1.f, kind);
}

/* ---------------------------------------------------------------- pages */

/* the wordmark (tools/mklogo.py): solid block letters whose tops follow the
 * house's two roofs, h pixels high, with a fine darker edge */
static void draw_logo_a(float x, float y, float h, float edge, uint32_t fill, uint32_t col, int alpha)
{
    float k = h / LOGO_H, xy[2 * LOGO_MAXPT];
    for (int l = 0; l < LOGO_NLETTER; l++) {
        int a = logo_start[l], n = logo_start[l + 1] - a;
        for (int i = 0; i < n; i++)
            xy[2 * i] = x + logo_pt[a + i][0] * k, xy[2 * i + 1] = y + logo_pt[a + i][1] * k;
        gfx_poly_a(xy, n, fill, alpha);
        for (int i = 0, j = n - 1; i < n; j = i++) /* the edge also smooths the fill's steps */
            gfx_line(xy[2 * j], xy[2 * j + 1], xy[2 * i], xy[2 * i + 1], edge, col);
    }
}

/* the header: one thin band, the pages as tabs on the left, the key and
 * tempo on the right with the beat, Wi-Fi sync and the log beside them */
static void draw_header(void)
{
    gfx_fill(0, 0, SCREEN_W, HEADER_H, C_PANEL);
    /* the roofline: one copper edge along the band's foot */
    slant(0, HEADER_H - 2, SCREEN_W, HEADER_H - 6, 2, C_COPPER);
    int x = 8;
    for (int p = 0; p < PAGE_COUNT; p++) {
        int w = gfx_text_w(page_names[p], FONT_SMALL) + 16;
        para(x, 3, w, 21, 5, p == page ? C_COPPER : C_PANEL2);
        gfx_text(x + 9, 2, page_names[p], p == page ? 0x000000 : C_DIM, FONT_SMALL);
        x += w + 5;
    }
    char s[24], nm[8];
    note_name(song.gp[GP_ROOT], nm, sizeof nm);
    snprintf(s, sizeof s, "%s  %d BPM", nm, song.gp[GP_BPM]);
    int bw = gfx_text_w(s, FONT_SMALL);
    gfx_text(SCREEN_W - 10 - bw, 2, s, C_SAND, FONT_SMALL);
    int ix = SCREEN_W - 10 - bw - 24, rec = wr_state();
    if (rec == WR_ON || rec == WR_ARMED) /* recording: a red light, blinking till the bar line */
        gfx_disc(ix + 8, 13, 6.f, rec == WR_ON || now_ms / 250 % 2 ? C_RED : C_LINE);
    else if (live.playing) {
        float ph = 1.f - fmodf(now_ms / 1000.f * engine_bpm() / 60.f, 1.f);
        gfx_disc(ix + 8, 13, 4.f + 3.f * ph * ph, C_SEA);
    }
    else
        gfx_ring(ix + 8, 13, 6.f, 2.f, C_DIM);
    int lx = ix - 6;
    if (rec == WR_ON) {
        snprintf(s, sizeof s, "%d:%02d", wr_seconds() / 60, wr_seconds() % 60);
        lx -= gfx_text_w(s, FONT_SMALL) + 4;
        gfx_text(lx, 2, s, C_RED, FONT_SMALL);
        return; /* (in the place of what is beside it, which there is no room for) */
    }
    if (song.gp[GP_SYNC] != SYNC_OFF) {
        const SyncStatus *ss = sync_status();
        int linked = ss->leading || ss->following;
        const char *t = ss->leading ? "LEAD" : ss->following ? "FOLLOW" : "SYNC";
        int w = gfx_text_w(t, FONT_SMALL) + 16;
        lx -= w + 6;
        para(lx, 3, w, 21, 5, linked ? C_SEA : C_PANEL2);
        gfx_text(lx + 9, 2, t, linked ? 0x000000 : C_DIM, FONT_SMALL);
    }
    if (bat_pct >= 0) { /* the battery: a small gauge, red at 15% and below, sea green while it charges */
        lx -= 30;
        uint32_t c = bat_chg ? C_SEA : bat_pct <= 15 ? C_RED : C_DIM;
        gfx_fill(lx, 8, 22, 11, c);
        gfx_fill(lx + 2, 10, 18, 7, C_PANEL);
        gfx_fill(lx + 22, 11, 2, 5, c);
        int w = (18 * bat_pct + 50) / 100;
        if (w > 0)
            gfx_fill(lx + 2, 10, w, 7, bat_chg || bat_pct <= 15 ? c : C_SAND);
    }
    if (jdlog_level() != LOG_OFF) {
        lx -= gfx_text_w("LOG", FONT_SMALL) + 10;
        gfx_text(lx, 2, "LOG", jdlog_level() == LOG_DETAIL ? C_SEA : C_DIM, FONT_SMALL);
    }
}

static void draw_footer(void)
{
    static const char *const hints[PAGE_COUNT] = {
        NULL, /* PLAY: by the voice, below */
        "D-PAD:MOVE B:- X:+ Y:DICE A:RING ON/OFF",
        "D-PAD:MOVE B:- X:+ Y:DICE A:MUTE",
        "D-PAD:MOVE B:- X:+ Y:DICE",
        "D-PAD:MOVE B:- X:+ Y:DICE A:MUTE",
        "PRESET A:LOAD X:SAVE Y:NAME R2+Y:CLEAR (PROG TOO)",
        "D-PAD:MOVE B:- X:+ Y:DICE A:LEARN R2+Y:FORGET",
    };
    const Cell *c = sel();
    int vs = page == PAGE_PLAY ? cur_s : cell_string(); /* the voice under the cursor */
    int kind = vs >= 0 ? vkind_of(vs) : 0;
    static const char *const play[4] = {"A:ON/OFF B/X:PULSES Y:NEW L2:PLUCK R2:BOW L2+R2:HARM",
                                        "A:ON/OFF B/X:PULSES Y:NEW L2:TONGUE R2:BLOW L2+R2:OVER",
                                        "A:ON/OFF B/X:PULSES Y:NEW L2:STRIKE R2:BOW L2+R2:HARM",
                                        "A:ON/OFF B/X:PULSES Y:NEW L2:SING R2:HOLD L2+R2:HIGH"};
    static const char *const latch[4] = {"L2:PLUCK R2:BOW B:HARMONIC Y/X:ATK ^v:REL A:ALL GO",
                                         "L2:TONGUE R2:BLOW B:OVERBLOW Y/X:ATK ^v:REL",
                                         "L2:STRIKE R2:BOW B:HARMONIC Y/X:ATK ^v:REL A:ALL GO",
                                         "L2:SING R2:HOLD B:FALSETTO Y/X:ATK ^v:REL"};
    static const char *const pluck[4] = {"L2:PLUCK", "L2:TONGUE", "L2:STRIKE", "L2:SING"};
    char hint[96];
    const char *h = hint;
    if (page == PAGE_PLAY)
        h = latch_on() ? latch[kind] : play[kind];
    else if (page == PAGE_SONG || page == PAGE_MIDI)
        h = hints[page];
    else if (page == PAGE_RHYTHM && c && c->kind == CK_S && c->b == SP_RATE)
        h = "B:- X:+ Y:DICE A:MUTE START+Y:READY-MADE RHYTHMS";
    else if (page == PAGE_SOUND && vs >= 0 && c->b == SP_VOICE)
        h = "D-PAD:MOVE A:VOICES B:- X:+ Y:DICE L2+A:MUTE";
    else
        snprintf(hint, sizeof hint, "%s %s%s", hints[page], pluck[kind], page == PAGE_RHYTHM ? "" : " L1/R1:PAGE");
    if (page == PAGE_MIX && c && c->kind == CK_G && (c->b == GP_MORPH || c->b == GP_FADE))
        h = "A:CROSSFADE B:- X:+ START+L2:STORE A START+R2:STORE B";
    if (c && page != PAGE_PLAY && c->kind == CK_G && c->b == GP_SCALE)
        h = "D-PAD:MOVE B:- X:+ Y:DICE A:TUNING, SCALA FILES";
    /* a pair selected: what B / X and R2 + B / X move */
    if (page != PAGE_PLAY && c && c->b2 >= 0) {
        Cell c2 = cell_half(c, 1);
        snprintf(hint, sizeof hint, "B/X:%s  R2+B/X:%s  Y:DICE%s", ring_short(cell_name(c)), ring_short(cell_name(&c2)),
                 vs < 0 ? "" : page == PAGE_RHYTHM && row_ring(c->b) >= 0 ? " A:RING" : " A:MUTE");
        h = hint;
    }
    if (learn_on)
        h = "LEARNING: MOVE A KNOB OR SLIDER   START+B: CANCEL";
    else if (page == PAGE_PLAY && held[BTN_L2])
        h = "L2+ ^v:STEPS <>:RATE B:FEEL X/Y:ROTATE A:MUTE";
    else if (page == PAGE_PLAY && held[BTN_R2])
        h = "R2+ X/Y:RING CHANCE <>:SCALE ^v:TONE A/B:BODY";
    footer_draw(h);
}

void footer_draw(const char *h)
{
    gfx_fill(0, FOOTER_Y, SCREEN_W, SCREEN_H - FOOTER_Y, C_PANEL);
    gfx_fill(0, FOOTER_Y, 4, SCREEN_H - FOOTER_Y, C_COPPER);
    /* at the left the page's hints (54 characters fit), or a message while it shows: over the page it would
     * cover the settings; at the right how to reach the help */
    if (toast_ms > 0)
        gfx_text(12, FOOTER_Y + 2, toast, C_TEXT, FONT_SMALL);
    else
        gfx_text(12, FOOTER_Y + 2, h, C_DIM, FONT_SMALL);
    const char *tag = "START+X:HELP";
    int tx = SCREEN_W - 8 - gfx_text_w(tag, FONT_SMALL);
    gfx_fill(tx - 8, FOOTER_Y, SCREEN_W - tx + 8, SCREEN_H - FOOTER_Y, C_PANEL2);
    gfx_fill(tx - 8, FOOTER_Y, 2, SCREEN_H - FOOTER_Y, C_COPPER);
    gfx_text(tx, FOOTER_Y + 2, tag, C_COPPER, FONT_SMALL);
}

static void text_c(int cx, int y, const char *t, uint32_t c, int font)
{
    gfx_text(cx - gfx_text_w(t, font) / 2, y, t, c, font);
}

static void np_fill(int x, int y, int w, int h, unsigned rgb, void *ud) { (void)ud, gfx_fill(x, y, w, h, rgb); }
static void np_text(int x, int y, const char *t, unsigned rgb, void *ud) { (void)ud, gfx_text(x, y, t, rgb, FONT_SMALL); }
static void draw_name(void)
{
    if (!np_is_open())
        return;
    const UapDraw d = {np_fill, np_text, gfx_text_w("M", FONT_SMALL), gfx_font_h(FONT_SMALL), 0, C_PANEL, C_LINE,
                       C_COPPER, C_TEXT, C_DIM, C_PANEL2, C_SEA, C_RED, NULL};
    gfx_fill_a(0, 0, SCREEN_W, SCREEN_H, 0x000000, 150);
    np_draw(&d, 8, 8, SCREEN_W - 16, SCREEN_H - 16);
}

static void draw_update(void)
{
    if (!upd_open)
        return;
    int st = upd->state, w = 500, h = 230, x = (SCREEN_W - w) / 2, y = 120;
    char s[200];
    gfx_fill_a(0, 0, SCREEN_W, SCREEN_H, 0x000000, 150);
    gfx_fill(x, y, w, h, C_PANEL);
    gfx_rect(x, y, w, h, 2, C_COPPER);
    snprintf(s, sizeof s, "V%s IS OUT", upd->latest);
    text_c(SCREEN_W / 2, y + 16, s, C_COPPER, FONT_LARGE);
    text_c(SCREEN_W / 2, y + 58, "THIS IS V" JD_VERSION, C_DIM, FONT_SMALL);
    if (st == UP_INSTALLING || st == UP_INSTALLED) {
        int bw = 360, bx = (SCREEN_W - bw) / 2, p = st == UP_INSTALLED ? 100 : upd->progress;
        p = p < 0 ? 0 : p > 100 ? 100 : p;
        gfx_rect(bx, y + 104, bw, 16, 1, C_LINE);
        gfx_fill(bx + 2, y + 106, (bw - 4) * p / 100, 12, C_COPPER);
        if (st == UP_INSTALLED)
            snprintf(s, sizeof s, "UPDATED - RESTARTING...");
        else
            snprintf(s, sizeof s, "DOWNLOADING... %d%%", p);
        text_c(SCREEN_W / 2, y + 136, s, C_TEXT, FONT_SMALL);
        return;
    }
    if (st == UP_FAILED) {
        int n = snprintf(s, sizeof s, "%s", upd->err);
        for (int i = 0; s[i]; i++)
            s[i] = (char)toupper((unsigned char)s[i]);
        while (n > 3 && gfx_text_w(s, FONT_SMALL) > w - 24) /* a long path: cut it short */
            memcpy(s + (n -= 4), "...", 4);
        text_c(SCREEN_W / 2, y + 100, s, C_RED, FONT_SMALL);
        text_c(SCREEN_W / 2, y + 126, "NOTHING WAS CHANGED", C_DIM, FONT_SMALL);
        text_c(SCREEN_W / 2, y + h - 40, "A:TRY AGAIN  B:CLOSE", C_TEXT, FONT_SMALL);
        return;
    }
    text_c(SCREEN_W / 2, y + 100, "DOWNLOAD IT AND RESTART?", C_TEXT, FONT_SMALL);
    text_c(SCREEN_W / 2, y + 126, "YOUR SONG, PRESETS AND MIDI MAP STAY", C_DIM, FONT_SMALL);
    text_c(SCREEN_W / 2, y + h - 40, "A:UPDATE AND RESTART  B:NOT NOW", C_TEXT, FONT_SMALL);
}

static void draw_toast(void)
{
    if (toast_ms <= 0)
        return;
    int w = gfx_text_w(toast, FONT_SMALL) + 36, h = 30;
    int x = (SCREEN_W - w) / 2, y = FOOTER_Y - h - 10;
    chamfer(x, y, w, h, 10, C_PANEL2);
    gfx_fill(x, y, 3, h, C_COPPER);
    gfx_text(x + 16, y + 6, toast, C_TEXT, FONT_SMALL);
}

/* the colour of a cell: its string's, or its section's */
static const uint32_t lfo_col[NLFO] = {C_COPPER, C_SAND, C_SEA};
static uint32_t cell_col(const Cell *c)
{
    if (c->kind == CK_S)
        return scol[c->a];
    if (c->kind == CK_M)
        return c->b < M_KEYS ? scol[c->b - M_VCH] : c->b >= M_OCH ? scol[c->b - M_OCH] : C_SEA;
    if (c->kind == CK_L)
        return lfo_col[c->a];
    if (c->kind == CK_F && c->b >= FX_SCOUNT && c->b <= FX_AIR)
        return C_SEA;
    if (c->kind == CK_F && c->b >= FX_SYMP)
        return C_SAND;
    if (c->kind == CK_G && c->b == GP_MATERIAL)
        return C_SAND;
    if (c->kind == CK_G && c->b >= GP_SUB)
        return C_CEDAR + 0x303030;
    if (page == PAGE_COMPOSE && c->kind == CK_G && c->b >= GP_MOTION)
        return C_SEA;
    if (page == PAGE_MIX && c->kind == CK_F && c->b < FX_SYMP)
        return c->b < 3 ? C_COPPER : c->b < 6 ? C_SAND : C_SEA;
    return c->kind == CK_G && c->b == GP_CUTOFF ? C_SAND : C_COPPER;
}

/* a cell's setting: its name, value, bar and whether it's lit */
typedef struct {
    char nm[24], val[24];
    float t;
    int on, bipolar;
} Part;
static void cell_part(const Cell *c, Part *o)
{
    const ParamDef *d;
    int *v = cell_ref(c, &d);
    cell_format(c, o->val, sizeof o->val);
    /* a voice's control shows what it plays: the song's, or the right stick's */
    o->t = (float)((c->kind == CK_S ? engine_param_played(c->a, c->b) : *v) - d->min) / (d->max - d->min);
    o->bipolar = d->min < 0;
    int on = c->kind == CK_S ? song.on[c->a] : 1;
    if (c->kind == CK_F && c->b > FX_SCOUNT && song.fx[FX_SCOUNT] == 0)
        on = 0;
    if (c->kind == CK_S && c->b == SP_NOTE && song.gp[GP_MODE] == MODE_MONO && c->a > 0)
        on = 0;
    if (c->kind == CK_G && c->b == GP_MATERIAL && !engine_wind_count(&song))
        on = 0; /* no winds, no bore */
    if (c->kind == CK_G && (c->b == GP_SUBDIV || c->b == GP_SUBRES) && !song.gp[GP_SUB])
        on = 0;
    if (c->kind == CK_G && c->b == GP_MODALITY && !engine_scale_modal())
        on = 0; /* modes are for EQUAL, and tunings of 12 notes */
    if (c->kind == CK_G && song.gp[GP_KEYLOCK] && (c->b == GP_SCALE || c->b == GP_ROOT || c->b == GP_MODALITY))
        on = 0; /* locked */
    if (c->kind == CK_G && c->b > GP_OUTPUT && c->b <= GP_PULSE && song.gp[GP_OUTPUT] != OUT_MONO_CLOCK)
        on = 0; /* no clock in stereo */
    if (c->kind == CK_S && c->b == SP_PAN && song.gp[GP_OUTPUT] == OUT_MONO_CLOCK)
        on = 0; /* mono + clock plays every voice from the centre */
    if (c->kind == CK_S && c->b == SP_FEEL && !song.sp[c->a][SP_SWING])
        on = 0; /* no swing, no feel */
    if (c->kind == CK_M && c->b < M_KEYS)
        snprintf(o->nm, sizeof o->nm, "VOICE %d", c->b - M_VCH + 1), on = *v != 0;
    else if (c->kind == CK_M && c->b >= M_OCH)
        snprintf(o->nm, sizeof o->nm, "OUT %d", c->b - M_OCH + 1), on = *v != 0;
    else
        snprintf(o->nm, sizeof o->nm, "%s", ring_short(cell_name(c)));
    int rg = c->kind == CK_S ? row_ring(c->b) : -1;
    if (page == PAGE_RHYTHM && rg >= 0 && !song.sp[c->a][RING_P(rg, 0)])
        on = 0; /* the ring is off */
    o->on = on;
}

/* the right stick plays setting b of cell c (its string's); moved: it is pushing it now */
static int on_stick(const Cell *c, int b, int moved)
{
    return sticks_on && b >= 0 && c->kind == CK_S && c->a == cur_s && (b == stick_p || b == SP_HARM) &&
           (!moved || engine_param_played(c->a, b) != song.sp[c->a][b]);
}

/* a pair shows one setting at a time: the first; its second (the whole page's) while R2 is held, or while the
 * right stick moves the second alone */
int cell_second(const Cell *c)
{
    return c->b2 >= 0 && (held[BTN_R2] || (on_stick(c, c->b2, 1) && !on_stick(c, c->b, 1)));
}

static void draw_cells(void)
{
    layout(page);
    for (int i = 0; i < ncell; i++) {
        const Cell *c = &cells[i];
        if (c->kind == CK_SLOT || c->kind == CK_MAP)
            continue; /* drawn as tiles by draw_song, as a list by draw_midi */
        int second = cell_second(c);
        Cell one = cell_half(c, second);
        Part p;
        cell_part(&one, &p);
        param_row(c->x, c->y, c->w, c->h, i == sel_cell[page], p.on, p.nm, p.val, p.t, p.bipolar, cell_col(c),
                  c->b2 < 0 ? 0 : 1 + second);
        /* the rows the right stick plays, on the string it plays: a mark at
         * the right edge, lit while the stick moves them */
        if (on_stick(c, c->b, 0) || on_stick(c, c->b2, 0)) {
            int moved = on_stick(c, c->b, 1) || on_stick(c, c->b2, 1);
            diamond(c->x + c->w - 4.f, c->y + 4.f, moved ? 4.f : 3.f, moved ? C_SEA : C_COPPER);
        }
    }
}

/* the five strings as a header: a long roof falling across them */
static void string_heads(int y0, int h)
{
    const int cw = SCREEN_W / NS;
    int cs = cell_string();
    for (int s = 0; s < NS; s++) {
        int x = s * cw + 3, w = cw - 6, on = song.on[s];
        uint32_t col = scol[s];
        roof(x, y0, w, h, 4, s == cs ? gfx_mix(C_PANEL2, col, 0.14f) : C_PANEL);
        char nm[24], dn[16];
        engine_degree_name(song.gp[GP_MODE] == MODE_MONO ? song.sp[0][SP_NOTE] : song.sp[s][SP_NOTE], dn, sizeof dn);
        snprintf(nm, sizeof nm, "%d %s", s + 1, dn);
        gfx_text(x + 8, y0 + 1, nm, on ? col : C_DIM, FONT_SMALL);
        if (!on)
            gfx_fill(x + w - 26, y0 + 12, 18, 4, C_RED);
        if (h > 30)
            draw_string_big(x + 12, x + w - 12, y0 + h - 9, on ? live.meter[s] : 0.f, live.phase[s], col, on, 0.6f, vkind_of(s));
        else /* a short header: the string as a line that brightens as it sounds */
        {
            int lx = x + 8 + gfx_text_w(nm, FONT_SMALL) + 8, lw = x + w - 10 - lx; /* clear of the note's name */
            if (on && lw > 0)
                gfx_fill(lx, y0 + 11, lw, 2, gfx_mix(C_PANEL2, col, 0.3f + fminf(0.7f, live.meter[s] * 4.f)));
        }
    }
}

static void draw_sound(void)
{
    string_heads(BODY_Y, ENGINE_Y - BODY_Y - 3);
    /* the resonance band: one copper roofline over body and sympathetic strings */
    slant(0, BAND_Y - 2, SCREEN_W, BAND_Y - 4, 2, C_COPPER);
    draw_cells();
    /* the sympathetic strings' meters, small posts on a strip of their own under the band */
    int n = song.fx[FX_SCOUNT];
    for (int k = 0; k < n; k++) {
        int h = (int)(fminf(1.f, engine_symp_meter(k) * 6.f) * 6.f);
        gfx_fill(SCREEN_W - 10 - (n - k) * 5, BAND_Y + 36 + 41 - h, 3, h + 1, C_SEA);
    }
}

/* a ring's pattern as it plays now: what the LFOs and the stick do to it (on), and how far PHASE has turned it */
static void ring_now(int s, int rg, const int *P, int on, int *steps, int *pulses, int *rot)
{
    int n = P[RING_P(rg, 1)], p = P[RING_P(rg, 2)], r = P[RING_P(rg, 3)];
    if (n > 0 && on) {
        p = live.pulse_mod[s][rg] ? clampi(p + live.pulse_mod[s][rg], 1, n) : p;
        r = ((r + live.rot_mod[s][rg]) % n + n) % n;
    }
    *steps = n, *pulses = p, *rot = n > 0 ? (r + live.phase_rot[s][rg]) % n : r;
}

/* a ring's pattern as a row of steps: a block a pulse, a line a rest, the step playing lit */
static void ring_strip(int x, int y, int w, int s, int rg)
{
    int on = song.sp[s][RING_P(rg, 0)] && song.on[s], n, pulses, rot;
    ring_now(s, rg, song.sp[s], on, &n, &pulses, &rot);
    for (int i = 0; i < n; i++) {
        int x0 = x + i * w / n, x1 = x + (i + 1) * w / n - 2, hit = euclid_hit(n, pulses, rot, i);
        int now = on && live.playing && live.step[s][rg] == i;
        uint32_t c = now ? C_TEXT : on ? gfx_mix(C_BG, scol[s], hit ? 0.85f : 0.4f) : C_OFF;
        gfx_fill(x0, hit ? y : y + 3, x1 - x0, hit ? 8 : 2, c);
    }
}

/* RHYTHM: the strings' heads and RATE, then the pluck ring, the bow ring and the groove, each under its heading */
static void draw_rhythm(void)
{
    static const char *const names[3] = {"PLUCK", "BOW", "GROOVE"}, *const what[3] = {"THE HITS", "THE SWELLS", "SWING AND LOOSENESS"};
    const int cw = SCREEN_W / NS;
    string_heads(BODY_Y, RHY_Y - BODY_Y - 3);
    int cur = sel_cell[page] / NS; /* the row the cursor is in */
    for (int h = 0; h < 3; h++) {
        int y = rhy_y(rhy_heads[h]) - rhy_head_h[h], in = cur >= rhy_heads[h] && (h == 2 || cur < rhy_heads[h + 1]);
        slant(0, y, SCREEN_W, y - 1, 1, gfx_mix(C_BG, C_COPPER, 0.6f));
        int x = gfx_text(8, y - 1, names[h], in ? C_SAND : C_COPPER, FONT_SMALL);
        gfx_text(x + 12, y - 1, what[h], C_DIM, FONT_SMALL);
        for (int s = 0; h < 2 && s < NS; s++)
            ring_strip(s * cw + 8, y + 21, cw - 14, s, h ? RING_BOW : RING_PLUCK);
    }
    draw_cells();
}

/* the scale as a polygon round (cx, cy): each degree at its true angle in the octave; the chord joined inside
 * it, the sympathetic strings as dots; mark: a degree to point at, or -1 */
void scale_wheel(float cx, float cy, float r, int mark)
{
    int n = engine_scale_n();
    float vx[12], vy[12];
    for (int i = 0; i < n; i++) {
        float a = -1.5707963f + 6.2831853f * engine_scale_cents(i) / engine_scale_period();
        vx[i] = cx + r * cosf(a);
        vy[i] = cy + r * sinf(a);
    }
    for (int i = 0; i < n; i++)
        line(vx[i], vy[i], vx[(i + 1) % n], vy[(i + 1) % n], 1.f, C_LINE);
    int has[12] = {0}, order[12], no = 0;
    for (int s = 0; s < NS; s++)
        if (song.on[s]) {
            int d = song.gp[GP_MODE] == MODE_MONO ? song.sp[0][SP_NOTE] : song.sp[s][SP_NOTE];
            has[((d % n) + n) % n] |= 1 << s;
        }
    for (int i = 0; i < n; i++)
        if (has[i])
            order[no++] = i;
    uint32_t fill = gfx_mix(C_BG, C_COPPER, 0.35f + 0.3f * (live.master_meter > 0.5f));
    for (int k = 1; k + 1 < no; k++)
        gfx_tri(vx[order[0]], vy[order[0]], vx[order[k]], vy[order[k]], vx[order[k + 1]], vy[order[k + 1]], fill);
    for (int k = 0; no >= 2 && k < no; k++)
        line(vx[order[k]], vy[order[k]], vx[order[(k + 1) % no]], vy[order[(k + 1) % no]], 2.f, C_COPPER);
    int sym[12] = {0};
    for (int k = 0; k < song.fx[FX_SCOUNT]; k++) {
        int d = engine_symp_degree(k);
        sym[((d % n) + n) % n]++;
    }
    for (int i = 0; i < n; i++) {
        if (i == mark)
            diamond(vx[i], vy[i], 10.f, C_SEA);
        diamond(vx[i], vy[i], has[i] ? 6.f : 3.f, has[i] ? C_TEXT : C_DIM);
        /* the strings on a degree step inward, the sympathetic strings outward */
        for (int s = 0, j = 0; s < NS; s++)
            if (has[i] & (1 << s))
                diamond(cx + (vx[i] - cx) * (0.84f - 0.12f * j), cy + (vy[i] - cy) * (0.84f - 0.12f * j), 4.f, scol[s]), j++;
        for (int k = 0; k < sym[i]; k++)
            gfx_disc(cx + (vx[i] - cx) * (1.12f + 0.07f * k), cy + (vy[i] - cy) * (1.12f + 0.07f * k), 2.f, C_SEA);
        char nm[12];
        engine_pc_name(i, nm, sizeof nm);
        float lx = cx + (vx[i] - cx) * 1.5f, ly = cy + (vy[i] - cy) * 1.42f;
        if (n <= 8 || has[i] || i == mark)
            gfx_text((int)lx - gfx_text_w(nm, FONT_SMALL) / 2, (int)ly - 11, nm, i == mark ? C_SEA : has[i] ? C_SAND : C_DIM, FONT_SMALL);
    }
}

static void draw_compose(void)
{
    int px = 6, pw = 252;
    roof(px, BODY_Y, pw, FOOTER_Y - 6 - BODY_Y, 20, C_PANEL);
    slant(px, BODY_Y, px + pw, BODY_Y + 20, 2, C_COPPER);
    gfx_text(px + 10, BODY_Y + 22, engine_scale_name(song.gp[GP_SCALE]), C_DIM, FONT_SMALL);
    float cx = px + pw / 2.f;
    scale_wheel(cx, BODY_Y + 150, 74.f, -1);
    /* the chord now, and the ones before it fading down the roof */
    const char *cn = engine_chord_name();
    gfx_text((int)cx - gfx_text_w(cn, FONT_LARGE) / 2, BODY_Y + 254, cn[0] ? cn : "-", C_SAND, FONT_LARGE);
    for (int i = 1; i < 4; i++) {
        const char *h = engine_chord_history(i);
        if (!h[0])
            break;
        int y = BODY_Y + 288 + (i - 1) * 22;
        para(px + 16 + i * 6, y + 4, 10, 12, 3, gfx_mix(C_PANEL, C_COPPER, 0.9f - 0.15f * i));
        gfx_text(px + 36 + i * 6, y, h, gfx_mix(C_PANEL, C_DIM, 1.f - 0.12f * i), FONT_SMALL);
    }
    static const int bars_of[6] = {0, 1, 2, 4, 8, 16};
    int bars = bars_of[song.gp[GP_CHANGES]];
    if (bars) {
        int done = (int)((live.beat / 4) % (uint32_t)bars), bw = bars > 8 ? 9 : 16;
        for (int i = 0; i < bars; i++)
            para(px + 14 + i * (bw + 4), FOOTER_Y - 26, bw, 12, 3, i <= done ? C_COPPER : C_PANEL2);
    }
    /* the controls: harmony and time, the algorithm, then the LFOs */
    for (int l = 0; l < NLFO; l++) {
        int x = COMP_X + l * LFO_CW;
        char t[12];
        snprintf(t, sizeof t, "LFO %d", l + 1);
        gfx_text(x + 4, LFO_Y - 22, t, lfo_col[l], FONT_SMALL);
        int bw = LFO_CW - 70;
        gfx_fill(x + 60, LFO_Y - 13, bw, 4, C_PANEL2);
        gfx_fill(x + 60, LFO_Y - 13, (int)(bw * live.lfo_val[l]), 4, song.lfo[l][LP_DEPTH] ? lfo_col[l] : C_LINE);
    }
    draw_cells();
}

static void draw_mix(void)
{
    const int cw = SCREEN_W / NS;
    int cs = cell_string();
    for (int s = 0; s < NS; s++) {
        int x = s * cw + 3, w = cw - 6, on = song.on[s];
        uint32_t col = scol[s];
        chamfer(x, BODY_Y, w, 38, 8, s == cs ? gfx_mix(C_PANEL2, col, 0.14f) : C_PANEL);
        char nm[8];
        snprintf(nm, sizeof nm, "%d", s + 1);
        gfx_text(x + 8, BODY_Y, nm, on ? col : C_DIM, FONT_SMALL);
        if (!on)
            gfx_fill(x + 24, BODY_Y + 9, 18, 4, C_RED);
        /* the meter, placed where the string sits in the stereo field */
        int mw = w - 16, mx = x + 8, my = BODY_Y + 26;
        gfx_fill(mx, my, mw, 5, C_PANEL2);
        int lv = (int)(mw * fminf(1.f, sqrtf(live.meter[s] * 4.f)) * (on ? 1 : 0));
        gfx_fill(mx, my, lv, 5, col);
        int pp = mx + mw / 2 + (song.gp[GP_OUTPUT] == OUT_MONO_CLOCK ? 0 : song.sp[s][SP_PAN] * mw / 100);
        gfx_fill(pp - 1, my - 4, 3, 13, C_TEXT);
    }
    int mm = (int)(628 * fminf(1.f, live.master_meter));
    gfx_fill(6, BODY_Y + 231, 628, 3, C_PANEL2);
    gfx_fill(6, BODY_Y + 231, mm, 3, live.master_meter > 0.95f ? C_RED : C_SEA);

    /* the panels, left to right: AURA, DELAY, REVERB, BINAURAL (c: which one,
     * 3 being AURA) */
    static const char *const names[4] = {"DELAY", "REVERB", "BINAURAL", "AURA"};
    static const int col_of[4] = {1, 2, 3, 0};
    for (int c = 0; c < 4; c++) {
        int k = col_of[c], x = k * MIX_FXW + 4, w = MIX_FXW - 8;
        uint32_t col = c == 0 ? C_COPPER : c == 1 ? C_SAND : c == 2 ? C_SEA : C_TEXT;
        roof(x, MIX_FX_Y + k * 3, w, MIX_FXC_Y - 4 - MIX_FX_Y - k * 3, 6, C_PANEL);
        gfx_text(x + 10, MIX_FX_Y + k * 3 + 3, names[c], col, FONT_SMALL);
        int gx = x + 12, gy = MIX_FX_Y + 32, gw = w - 24, gh = 26;
        if (c == 3) { /* the stage: players (discs), listeners (rings) and those that do both, who hears whom joined */
            static const float at[4] = {[AIR_SENDS] = 0.15f, [AIR_BOTH] = 0.5f, [AIR_LISTENS] = 0.85f, [AIR_OUT] = 0.15f};
            float a = song.fx[FX_AIR] / 100.f, sx[NS], sy[NS];
            for (int s = 0; s < NS; s++)
                sx[s] = gx + gw * (0.5f + song.sp[s][SP_PAN] / 100.f), sy[s] = gy + gh * at[song.sp[s][SP_LISTEN]];
            for (int s = 0; s < NS; s++)
                for (int l = 0; l < NS; l++)
                    if (a > 0.f && song.on[s] && song.on[l] && engine_air_hears(l, s))
                        gfx_line(sx[s], sy[s], sx[l], sy[l], 1.f, gfx_mix(C_PANEL2, scol[s], 0.3f + 0.6f * a));
            for (int s = 0; s < NS; s++) {
                int how = song.sp[s][SP_LISTEN];
                uint32_t vc = song.on[s] ? scol[s] : C_DIM;
                if (how == AIR_OUT) { /* out of the air */
                    gfx_fill((int)sx[s] - 4, (int)sy[s], 8, 2, C_DIM);
                    continue;
                }
                if (how != AIR_LISTENS)
                    gfx_disc(sx[s], sy[s], how == AIR_BOTH ? 2.5f : 4.5f, vc);
                if (how != AIR_SENDS)
                    gfx_ring(sx[s], sy[s], how == AIR_BOTH ? 5.5f : 4.5f, 1.6f, vc);
            }
            continue;
        }
        if (c == 0) { /* echoes dying away */
            float fb = song.fx[FX_DFB] / 100.f, a = 1.f;
            for (int i = 0; i < 6; i++) {
                int h = (int)(gh * a * (0.3f + 0.7f * song.fx[FX_DMIX] / 100.f));
                gfx_fill(gx + i * (gw / 6), gy + gh - h, gw / 6 - 6, h, i ? gfx_mix(C_PANEL2, col, a) : col);
                a *= 0.35f + 0.6f * fb;
            }
        }
        else if (c == 1) { /* a wedge of decay */
            int len = (int)(gw * (0.3f + 0.7f * song.fx[FX_VTIME] / 100.f));
            gfx_tri(gx, gy, gx + len, gy + gh, gx, gy + gh, gfx_mix(C_PANEL2, col, 0.3f + 0.6f * song.fx[FX_VSEND] / 100.f));
        }
        else { /* two waves, left and right, sliding past each other at the beat */
            float hz = live.bin_hz, d = song.fx[FX_BINDEPTH] / 100.f;
            float drift = hz > 0.f ? 6.2831853f * fmodf(now_ms * 0.001f * hz, 1.f) * d : 0.f;
            for (int w = 0; w < 2; w++) {
                int py = 0;
                uint32_t wc = hz > 0.f ? (w ? col : gfx_mix(col, C_SAND, 0.5f)) : C_LINE;
                for (int i = 0; i <= gw; i++) {
                    float t = (float)i / gw * 6.2831853f * 3.f + (w ? drift : 0.f);
                    int yy = gy + gh / 2 + (int)(sinf(t) * gh * 0.32f);
                    if (i)
                        gfx_fill(gx + i, yy < py ? yy : py, 1, abs(yy - py) + 2, wc);
                    py = yy;
                }
            }
            gfx_text(x + w - 14 - gfx_text_w(hz > 0.f ? "L  R" : "OFF", FONT_SMALL), MIX_FX_Y + k * 3 + 3,
                     hz > 0.f ? "L  R" : "OFF", C_DIM, FONT_SMALL);
        }
    }
    draw_cells();
}

/* s, cut to what fits (o and s may be the same) */
static void fit_to(char *o, int n, const char *s, int room)
{
    if (o != s)
        snprintf(o, n, "%s", s);
    for (int l = (int)strlen(o); l > 0 && gfx_text_w(o, FONT_SMALL) > room;)
        o[--l] = 0;
}
/* a scale's name on a preset tile, in room pixels: the long ones cut to a word that still reads, and beside
 * a chain's bars without the space, then to what fits */
static void tile_scale(int sc, const char *own, int room, char *t, int n)
{
    const char *s = sc == SCALE_OWN ? own : engine_scale_name(sc);
    snprintf(t, n, "%s", !strcmp(s, "JUST MAJOR") ? "JUST MAJ" : !strcmp(s, "JUST MINOR") ? "JUST MIN"
                       : !strcmp(s, "PENTA JUST") ? "PENTA" : s);
    squeeze(t, room);
    fit_to(t, n, t, room);
}

/* SONG: ten preset tiles, the progression memory, then its controls */
static void draw_song(void)
{
    if (!slots_read)
        read_slots();
    layout(page);
    gfx_text(8, BODY_Y, "PRESETS", C_DIM, FONT_SMALL);
    {
        int any = 0;
        for (int k = 0; k < NPRESET; k++)
            any |= chain_bars[k] != 0;
        char ch[64];
        if (chain_on)
            snprintf(ch, sizeof ch, "CHAIN: PRESET %d, BAR %d/%d   L2+A: STOP", chain_cur + 1, chain_bar_now(),
                     chain_bar_count(chain_cur));
        else
            snprintf(ch, sizeof ch, "%s", any ? "CHAIN: L2+A ON A PRESET STARTS IT" : "L2+X: A PRESET'S BARS IN A CHAIN");
        gfx_text(SCREEN_W - 8 - gfx_text_w(ch, FONT_SMALL), BODY_Y, ch, chain_on ? C_SEA : C_DIM, FONT_SMALL);
    }
    for (int i = 0; i < ncell; i++) {
        const Cell *c = &cells[i];
        if (c->kind != CK_SLOT)
            continue;
        int k = c->a, sel = i == sel_cell[page], used = slot_info[k].used;
        uint32_t col = used ? C_COPPER : C_LINE;
        chamfer(c->x, c->y, c->w, c->h, 10, sel ? gfx_mix(C_PANEL2, C_COPPER, 0.25f) : C_PANEL);
        if (sel)
            gfx_fill(c->x, c->y, 3, c->h, C_COPPER);
        char t[32];
        snprintf(t, sizeof t, "%d", k + 1);
        gfx_text(c->x + 8, c->y + 2, t, used ? C_SAND : C_DIM, FONT_SMALL);
        int nx = k < 9 ? 24 : 30, room = c->w - 8 - nx; /* the name's place, and its room up to a chain's bars */
        int inch = chain_bars[k] != 0, playing = chain_on && chain_cur == k;
        if (inch) { /* in the chain: its bars at the top right, the one playing in sea */
            snprintf(t, sizeof t, "x%d", chain_bar_count(k));
            gfx_text(c->x + c->w - 8 - gfx_text_w(t, FONT_SMALL), c->y + 2, t, playing ? C_SEA : C_SAND, FONT_SMALL);
            room -= gfx_text_w(t, FONT_SMALL) + 6;
            if (playing)
                gfx_fill(c->x + 3, c->y + c->h - 4, c->w - 14, 3, C_SEA);
        }
        if (used) {
            if (preset_name[k][0]) /* its name, or else its scale's */
                fit_to(t, sizeof t, preset_name[k], room);
            else
                tile_scale(slot_info[k].scale, slot_info[k].own, room, t, sizeof t);
            gfx_text(c->x + nx, c->y + 2, t, C_TEXT, FONT_SMALL);
            int w = slot_info[k].winds, pc = slot_info[k].percs, st_ = NS - w - pc; /* how the five voices are split */
            if (w == NS || pc == NS || st_ == NS)
                snprintf(t, sizeof t, "%s %d", w ? "WIND" : pc ? "STRUCK" : "STRING", slot_info[k].bpm);
            else if (!pc)
                snprintf(t, sizeof t, "%dS+%dW %d", st_, w, slot_info[k].bpm);
            else
                snprintf(t, sizeof t, "%dS%dW%dP %d", st_, w, pc, slot_info[k].bpm);
            gfx_text(c->x + 8, c->y + 28, t, C_DIM, FONT_SMALL);
            if (slot_info[k].prog_n) /* a mark for a kept progression */
                para(c->x + c->w - 22, c->y + 32, 12, 12, 3, col);
        }
        else
            gfx_text(c->x + nx, c->y + 2, "-", C_DIM, FONT_SMALL);
    }
    /* the progression memory: up to sixteen chords; the one playing ringed */
    int pm = song.gp[GP_PROG];
    char hd[48];
    snprintf(hd, sizeof hd, "PROGRESSION  %d/%d  %s", song.prog_n, NPROG, pm == PROG_RECORD ? "RECORDING" : pm == PROG_PLAY ? "PLAYING" : "");
    gfx_text(8, PROGT_Y - 24, hd, pm == PROG_RECORD ? C_RED : pm == PROG_PLAY ? C_SEA : C_DIM, FONT_SMALL);
    for (int k = 0; k < NPROG; k++) {
        int x = 5 + (k % 8) * 79, y = PROGT_Y + (k / 8) * 34, here = pm == PROG_PLAY && k == song.prog_pos;
        para(x, y, 72, 30, 5, k < song.prog_n ? (here ? gfx_mix(C_PANEL2, C_SEA, 0.5f) : C_PANEL2) : C_PANEL);
        if (k < song.prog_n) {
            char t[12];
            snprintf(t, sizeof t, "%.7s", song.prog_name[k]);
            gfx_text(x + 8, y + 4, t, here ? C_TEXT : C_SAND, FONT_SMALL);
        }
    }
    draw_cells();
}

/* MIDI: the voices' channels, how the keys play, then the CC map */
static void draw_midi(void)
{
    layout(page);
    gfx_text(8, BODY_Y, "EACH VOICE'S CHANNEL IN (KEYS: THE SELECTED VOICE), AND NOTE OUT", C_DIM, FONT_SMALL);
    gfx_text(8, KEYS_Y - 21, "HOW THE KEYS PLAY", C_DIM, FONT_SMALL);
    gfx_text(8, CLK_Y - 21, "MIDI CLOCK  (START: START, STOP, CONTINUE, SONG POSITION)", C_DIM, FONT_SMALL);
    char hd[64];
    snprintf(hd, sizeof hd, "CC MAP  %d  (START+B ON ANY CONTROL: LEARN)", nccm);
    gfx_text(8, MAP_Y - 22, hd, learn_on ? C_RED : C_DIM, FONT_SMALL);
    draw_cells();
    for (int i = 0; i < ncell; i++) {
        const Cell *c = &cells[i];
        if (c->kind != CK_MAP)
            continue;
        int k = c->a, sel = i == sel_cell[page], learning = learn_on && learn_idx == k;
        const CcMap *m = &ccm[k];
        uint32_t col = m->kind == CK_S || m->kind == CCK_STRING || m->kind == CCK_ON ? C_SAND : C_COPPER;
        chamfer(c->x, c->y, c->w, c->h, 6, sel ? gfx_mix(C_PANEL2, col, 0.22f) : C_PANEL);
        if (sel)
            gfx_fill(c->x, c->y, 3, c->h, col);
        char nm[32], v[16];
        target_name(m->kind, m->a, m->b, nm, sizeof nm);
        snprintf(v, sizeof v, learning ? "LEARN" : "CC %d", m->cc);
        gfx_text(c->x + 9, c->y + 1, nm, sel ? col : C_TEXT, FONT_SMALL);
        gfx_text(c->x + c->w - 9 - gfx_text_w(v, FONT_SMALL), c->y + 1, v, learning ? C_RED : C_DIM, FONT_SMALL);
    }
    if (map_top > 0)
        gfx_text(SCREEN_W - 22, MAP_Y - 22, "^", C_DIM, FONT_SMALL);
    if ((map_top + MAP_ROWS) * MAP_COLS < nccm)
        gfx_text(SCREEN_W - 22, FOOTER_Y - 18, "v", C_DIM, FONT_SMALL);
}

/* a Euclidean ring as geometry: the steps are the corners of a polygon, the
 * pulses are joined into a second polygon inside it, which lights on a hit.
 * glow (0..1) fills it: the flash for plucks, the bow's swell for bows. */
/* PHASE's turns, eased: the pulses swing round to their new place over a moment instead of jumping
 * (in steps still to go, per string and ring) */
static float phase_ease[NS][NRING];
static int phase_seen[NS][NRING];
static void draw_ring(int s, float cx, float cy, float r, const int *P, int rg, int cur, float glow, uint32_t col,
                      int sel, int dim)
{
    int on = P[RING_P(rg, 0)] && !dim, steps, pulses, rot;
    float ease = 0.f;
    ring_now(s, rg, P, on, &steps, &pulses, &rot);
    if (steps > 0) {
        int pr = live.phase_rot[s][rg];
        if (pr != phase_seen[s][rg]) {
            phase_ease[s][rg] = pr == 0 ? 0.f : phase_ease[s][rg] + 1.f; /* (back to 0 at START: no swing) */
            phase_seen[s][rg] = pr;
        }
        phase_ease[s][rg] *= 0.85f;
        if (phase_ease[s][rg] < 0.01f)
            phase_ease[s][rg] = 0.f;
        ease = phase_ease[s][rg];
    }
    uint32_t edge = on ? gfx_mix(C_PANEL2, col, 0.45f) : C_LINE;
    float vx[16], vy[16], qx[16], qy[16]; /* the corners; the pulses' places, still turning */
    for (int i = 0; i < steps; i++) {
        float a = -1.5707963f + 6.2831853f * i / steps;
        vx[i] = cx + r * cosf(a);
        vy[i] = cy + r * sinf(a);
        a -= 6.2831853f * ease / steps;
        qx[i] = cx + r * cosf(a);
        qy[i] = cy + r * sinf(a);
    }
    if (sel) /* a square frame, chamfered, around the selected ring */
        gfx_rect((int)(cx - r - 10), (int)(cy - r - 10), (int)(2 * r + 20), (int)(2 * r + 20), 1, col);
    /* the cycle as a faint circle behind the corners (a ring of two steps is a ring, not a line) */
    gfx_ring(cx, cy, r, 1.f, on ? gfx_mix(C_BG, col, 0.22f) : gfx_mix(C_BG, C_LINE, 0.6f));
    /* the pulse polygon, filled as a fan */
    int px[16], np = 0;
    for (int i = 0; i < steps; i++)
        if (euclid_hit(steps, pulses, rot, i))
            px[np++] = i;
    /* a ring that is off still lights when the string is played by hand */
    uint32_t fill = on ? gfx_mix(C_BG, col, 0.12f + 0.55f * glow)
                       : glow > 0.03f && !dim ? gfx_mix(C_BG, col, 0.5f * glow) : gfx_mix(C_BG, C_LINE, 0.5f);
    if (np >= 3)
        for (int k = 1; k + 1 < np; k++)
            gfx_tri(qx[px[0]], qy[px[0]], qx[px[k]], qy[px[k]], qx[px[k + 1]], qy[px[k + 1]], fill);
    for (int k = 0; np >= 2 && k < np; k++) {
        int a = px[k], b = px[(k + 1) % np];
        if (np == 2 && k == 1)
            break;
        line(qx[a], qy[a], qx[b], qy[b], 2.f, on ? gfx_mix(fill, col, 0.6f) : C_LINE);
    }
    if (np == 1 && on)
        line(cx, cy, qx[px[0]], qy[px[0]], 2.f, gfx_mix(fill, col, 0.6f));
    /* the outer polygon */
    if (steps >= 2)
        for (int i = 0; i < steps; i++) {
            int j = (i + 1) % steps;
            if (steps == 2 && i == 1)
                break;
            line(vx[i], vy[i], vx[j], vy[j], 1.f, edge);
        }
    /* corners: pulses solid, rests small, the current step ringed */
    for (int i = 0; i < steps; i++) {
        int hit = euclid_hit(steps, pulses, rot, i);
        if (hit)
            diamond(qx[i], qy[i], 5.f, on ? col : C_DIM);
        else
            diamond(vx[i], vy[i], 2.5f, edge);
        if (on && i == cur && live.playing) {
            diamond(vx[i], vy[i], 8.f, C_TEXT);
            diamond(vx[i], vy[i], 6.f, hit ? col : C_BG);
        }
    }
    /* the playhead: a dot sweeping round the circle from the step sounding to the next, so a faster
     * ring visibly turns faster */
    if (on && live.playing && steps >= 2 && cur >= 0 && cur < steps) {
        double div = engine_rate_t24(engine_ring_rate(s, rg)), pos = engine_position() * 6.0; /* 24ths of a beat */
        float frac = (float)(fmod(pos, div) / div);
        float a = -1.5707963f + 6.2831853f * (cur + frac) / steps;
        gfx_disc(cx + r * cosf(a), cy + r * sinf(a), 3.f, C_TEXT);
    }
}

/* LATCH: a board with a shed-roof top, like the house's walls, filled to
 * how open the string's gate is; its state and RELEASE under it */
static void draw_latch(int s, int x, int y, int w, int h, uint32_t col, int sel, int on)
{
    float slope = 14.f, x1 = x + w, yb = y + h, yt = y;
    float lv = fminf(1.f, fmaxf(0.f, live.bow_env[s]));
    int st = live.latch[s], wnd = engine_voice_wind(s), prc = engine_voice_perc(s), sng = engine_voice_sung(s);
    if (lv > 0.003f) {
        float yf = yb - lv * (yb - yt);
        float pts[10];
        int n = 0;
#define PT(a, b) (pts[2 * n] = (a), pts[2 * n + 1] = (b), n++)
        PT(x, yb);
        if (yf >= yt + slope) /* below the roof: a flat top */
            PT(x, yf), PT(x1, yf);
        else if (yf >= yt) { /* in the roof: the left part under its slope */
            float xc = x + (yt + slope - yf) / slope * w;
            PT(x, yt + slope), PT(xc, yf), PT(x1, yf);
        }
        else
            PT(x, yt + slope), PT(x1, yt);
        PT(x1, yb);
#undef PT
        gfx_poly(pts, n, gfx_mix(C_BG, col, (st ? 0.25f : 0.12f) + 0.35f * lv));
    }
    uint32_t edge = !on ? C_OFF : st ? col : sel ? gfx_mix(C_BG, col, 0.7f) : gfx_mix(C_BG, col, 0.4f);
    float th = st ? 2.f : 1.3f;
    gfx_line(x, yb, x, yt + slope, th, edge);
    gfx_line(x, yt + slope, x1, yt, th, edge);
    gfx_line(x1, yt, x1, yb, th, edge);
    gfx_line(x, yb, x1, yb, th, edge);
    const char *word = st && s == harm_s ? (wnd ? "OVERBLOWN" : sng ? "FALSETTO" : "HARMONIC")
                       : st == LATCH_HAMMER ? (wnd || prc ? "HARD" : sng ? "ROLLED" : "STRUCK")
                       : st == LATCH_PLUCK ? (wnd ? "TONGUED" : prc ? "STRUCK" : sng ? "SUNG" : "PLUCKED")
                       : st == LATCH_BOW ? (wnd ? "BLOWN" : sng ? "HELD" : "BOWED")
                       : lv > 0.02f      ? "FADING"
                                         : "L2 / R2";
    gfx_text(x + w / 2 - gfx_text_w(word, FONT_SMALL) / 2, (int)(yb - h * 0.45f), word, st ? C_TEXT : C_DIM, FONT_SMALL);
    char rel[16], atk[16], lb[24];
    sparam_format(s, SP_RELEASE, rel, sizeof rel);
    sparam_format(s, SP_LATK, atk, sizeof atk);
    snprintf(lb, sizeof lb, "ATK %s", atk);
    gfx_text(x + w / 2 - gfx_text_w(lb, FONT_SMALL) / 2, (int)yb + 4, lb, sel ? col : C_DIM, FONT_SMALL);
    snprintf(lb, sizeof lb, "REL %s", rel);
    gfx_text(x + w / 2 - gfx_text_w(lb, FONT_SMALL) / 2, (int)yb + 22, lb, sel ? col : C_DIM, FONT_SMALL);
}

/* the lanes: each string's two rings as lines of hits, half a bar behind and a bar and a half ahead of
 * the playhead, so the strings' rhythms can be seen against each other (COMP's interlock, the rates) */
#define LANE_BACK 48
#define LANE_SPAN 192
static void draw_lanes(int top)
{
    const int x0 = 70, x1 = SCREEN_W - 10, W = x1 - x0;
    int rowh = (FOOTER_Y - 8 - top) / NS;
    double kf = engine_position() * 6.0; /* 24ths of a beat */
    int64_t ka = (int64_t)floor(kf) - LANE_BACK, kb = ka + LANE_SPAN;
    if (ka < 0)
        ka = 0;
#define LX(k) (x0 + (float)(((double)(k) - kf + LANE_BACK) / LANE_SPAN) * W)
    for (int s = 0; s < NS; s++) {
        int y = top + s * rowh, sel = s == cur_s, on = song.on[s];
        uint32_t col = scol[s];
        const int *P = song.sp[s];
        roof(3, y, SCREEN_W - 6, rowh - 4, 4, sel ? gfx_mix(C_BG, col, 0.10f) : C_PANEL);
        char nm[24], dn[16];
        engine_degree_name(song.gp[GP_MODE] == MODE_MONO ? song.sp[0][SP_NOTE] : P[SP_NOTE], dn, sizeof dn);
        snprintf(nm, sizeof nm, "%d %s", s + 1, dn);
        gfx_text(10, y + 6, nm, on ? col : C_DIM, FONT_SMALL);
        if (P[SP_COMP]) {
            char cv[16];
            sparam_format(s, SP_COMP, cv, sizeof cv);
            gfx_text(10, y + 26, cv, sel ? col : C_DIM, FONT_SMALL);
        }
        int py = y + rowh / 3, by = y + rowh * 2 / 3;
        /* the beats faint, the bars brighter */
        for (int64_t k = (ka / 24) * 24; k <= kb; k += 24) {
            float x = LX(k);
            if (x >= x0 && x <= x1)
                gfx_fill((int)x, y + 6, 1, rowh - 14, k % 96 ? gfx_mix(C_PANEL, C_LINE, 0.5f) : C_LINE);
        }
        gfx_fill(x0, py, W, 1, gfx_mix(C_PANEL, C_LINE, 0.6f));
        /* the bow lane: a bar for each pulse as long as it holds (B LENGTH), a steady one when it's off */
        if (!P[SP_BON]) {
            if (on && P[SP_BOW] > 0)
                gfx_fill(x0, by - 2, W, 4, gfx_mix(C_BG, col, 0.35f));
        }
        else {
            int div = engine_rate_t24(engine_ring_rate(s, RING_BOW));
            static const float bl[NBLEN] = {1.f, 0.25f, 0.5f, 0.75f, 2.f, 3.f, 4.f, 8.f};
            float len = bl[clampi(P[SP_BLEN], 0, NBLEN - 1)] * div;
            for (int64_t k = ka - (int64_t)len; k <= kb; k++) {
                if (k < 0 || engine_lane_hit(s, RING_BOW, k) != 1)
                    continue;
                float xa = fmaxf(LX(k), (float)x0), xb = fminf(LX(k + len) - 1.f, (float)x1);
                if (xb > xa)
                    gfx_fill((int)xa, by - 5, (int)(xb - xa) + 1, 10,
                             !on ? C_OFF : k + len < kf ? gfx_mix(C_BG, col, 0.3f) : gfx_mix(C_BG, col, 0.7f));
            }
        }
        /* the pluck lane: pulses as diamonds, rests as dots, a pulse COMP leaves out as a ring */
        for (int64_t k = ka; k <= kb; k++) {
            int h = engine_lane_hit(s, RING_PLUCK, k);
            if (h < 0)
                continue;
            float x = LX(k);
            if (x < x0 || x > x1)
                continue;
            int past = k < (int64_t)kf;
            uint32_t c = !on || !P[SP_PON] ? C_DIM : past ? gfx_mix(C_BG, col, 0.45f) : col;
            if (h == 1)
                diamond(x, (float)py, 6.f, c);
            else if (h == 2)
                gfx_ring(x, (float)py, 4.f, 1.f, gfx_mix(C_BG, c, 0.6f));
            else
                gfx_fill((int)x, py - 1, 2, 3, gfx_mix(C_PANEL, C_LINE, 0.9f));
        }
    }
    /* the playhead */
    float xp = LX(kf);
    gfx_fill((int)xp, top, 2, NS * rowh - 6, C_TEXT);
#undef LX
}

static void draw_play(void)
{
    const int cw = SCREEN_W / NS;
    /* the chord band: one long roof, the scale, the chord, and the bars to
     * the next change as a row of tilted blocks */
    roof(0, BODY_Y - 6, SCREEN_W, 44, -10, C_PANEL);
    slant(0, BODY_Y + 38, SCREEN_W, BODY_Y + 28, 2, C_COPPER);
    gfx_text(12, BODY_Y, engine_scale_name(song.gp[GP_SCALE]), C_DIM, FONT_SMALL);
    const char *cn = engine_chord_name();
    if (cn[0])
        gfx_text((SCREEN_W - gfx_text_w(cn, FONT_LARGE)) / 2, BODY_Y - 8, cn, C_SAND, FONT_LARGE);
    static const int bars_of[6] = {0, 1, 2, 4, 8, 16};
    int bars = bars_of[song.gp[GP_CHANGES]];
    if (bars) {
        int done = (int)((live.beat / 4) % (uint32_t)bars), bw = bars > 8 ? 7 : 12;
        for (int i = 0; i < bars; i++) {
            int x = SCREEN_W - 14 - (bars - i) * (bw + 3);
            para(x, BODY_Y + 2, bw, 14, 3, i <= done ? C_COPPER : C_PANEL2);
        }
    }

    int top = BODY_Y + 46;
    if (lanes && !latch_on()) {
        draw_lanes(top);
        return;
    }
    for (int s = 0; s < NS; s++) {
        int x = s * cw + 3, w = cw - 6, sel = s == cur_s, on = song.on[s];
        uint32_t col = scol[s];
        const int *P = song.sp[s];
        int drop = 5, t = top + s * drop;
        roof(x, t, w, FOOTER_Y - 6 - t, drop, sel ? gfx_mix(C_BG, col, 0.10f) : C_PANEL);
        if (sel)
            gfx_fill(x, FOOTER_Y - 9, w, 3, col);
        char nm[24], dn[16];
        int note = song.gp[GP_MODE] == MODE_MONO ? song.sp[0][SP_NOTE] : P[SP_NOTE];
        engine_degree_name(note, dn, sizeof dn);
        snprintf(nm, sizeof nm, "%d %s", s + 1, dn);
        gfx_text(x + 8, t + drop + 2, nm, on ? col : C_DIM, FONT_SMALL);
        if (!on) /* muted: a red bar across the header */
            gfx_fill(x + w - 30, t + drop + 10, 20, 4, C_RED);
        /* the string itself, brighter while bowed by hand */
        int sy = t + drop + 42;
        draw_string(x + 12, x + w - 12, sy, on ? live.meter[s] : 0.f, live.phase[s],
                    gfx_mix(col, C_TEXT, 0.6f * live.hand_env[s] + 0.4f * live.flash[s][RING_PLUCK]), on, vkind_of(s));
        if (latch_on()) { /* LATCH: one board that fills while the string drones */
            draw_latch(s, x + 14, sy + 26, w - 28, FOOTER_Y - 62 - (sy + 26), col, sel, on);
            continue;
        }
        float r = 38.f, cx = x + w / 2.f;
        float pcy = sy + 20 + r + 12, bcy = pcy + 2 * r + 34;
        draw_ring(s, cx, pcy, r, P, RING_PLUCK, live.step[s][RING_PLUCK], live.flash[s][RING_PLUCK], col,
                  sel && ring == RING_PLUCK, !on);
        draw_ring(s, cx, bcy, r, P, RING_BOW, live.step[s][RING_BOW], P[SP_BON] ? live.bow_env[s] : live.hand_env[s], col,
                  sel && ring == RING_BOW, !on);
        /* when the bow ring is off the bow holds: a steady bar across the ring */
        if (!P[SP_BON] && on && P[SP_BOW] > 0)
            gfx_fill((int)(cx - r * 0.6f), (int)bcy - 1, (int)(r * 1.2f), 3, gfx_mix(C_BG, col, 0.5f));
        char lb[40];
        int sng = engine_voice_sung(s), wnd = engine_voice_wind(s) || sng, prc = engine_voice_perc(s);
        const char *pw = sng ? "SING" : wnd ? "TONGUE" : prc ? "STRIKE" : "PLUCK";
        char rn[16]; /* the step length both rings keep, under the pluck ring */
        sparam_format(s, SP_RATE, rn, sizeof rn);
        if (P[SP_PCHANCE] < 100)
            snprintf(lb, sizeof lb, "%s %d%%", rn, P[SP_PCHANCE]);
        else
            snprintf(lb, sizeof lb, "%s %s", pw, rn);
        gfx_text((int)cx - gfx_text_w(lb, FONT_SMALL) / 2, (int)(pcy + r + 4), lb, sel && ring == 0 ? col : C_DIM, FONT_SMALL);
        if (P[SP_BRATE] > 0) { /* the bow ring on its own rate */
            char br[16];
            sparam_format(s, SP_BRATE, br, sizeof br);
            if (P[SP_BCHANCE] < 100)
                snprintf(lb, sizeof lb, "%s %d%%", br, P[SP_BCHANCE]);
            else
                snprintf(lb, sizeof lb, "%s %s", wnd ? "BREATH" : "BOW", br);
        }
        else
            snprintf(lb, sizeof lb, P[SP_BCHANCE] < 100 ? (wnd ? "BREATH %d%%" : "BOW %d%%") : (wnd ? "BREATH" : "BOW"),
                     P[SP_BCHANCE]);
        gfx_text((int)cx - gfx_text_w(lb, FONT_SMALL) / 2, (int)(bcy + r + 4), lb, sel && ring == 1 ? col : C_DIM, FONT_SMALL);
    }
}

/* the quiet view: five strings across the room under one long roof, each
 * with its rings small at the end; no words but the chord */
static void draw_quiet(void)
{
    slant(0, 70, SCREEN_W, 30, 3, gfx_mix(C_BG, C_COPPER, 0.6f));
    for (int s = 0; s < NS; s++) {
        int y = 120 + s * 72, on = song.on[s];
        const int *P = song.sp[s];
        draw_string_big(40, SCREEN_W - 150, y, on ? live.meter[s] : 0.f, live.phase[s], scol[s], on, 2.4f, vkind_of(s));
        draw_ring(s, SCREEN_W - 110, y, 20.f, P, RING_PLUCK, live.step[s][RING_PLUCK], live.flash[s][RING_PLUCK], scol[s], 0, !on);
        draw_ring(s, SCREEN_W - 50, y, 20.f, P, RING_BOW, live.step[s][RING_BOW], P[SP_BON] ? live.bow_env[s] : live.hand_env[s],
                  scol[s], 0, !on);
    }
    const char *cn = engine_chord_name();
    gfx_text((SCREEN_W - gfx_text_w(cn, FONT_SMALL)) / 2, SCREEN_H - 34, cn, C_DIM, FONT_SMALL);
}

/* the start-up screen: the house's roofline (splash.jdi, from
 * tools/mksplash.py) with the wordmark large on the siding below the
 * valley, its own two roofs answering the house's */
#define SPLASH_LOGO_H 92.f /* the wordmark's height on the start-up screen (read by tools/mksplash.py) */
static uint8_t *splash_px;
static uint32_t splash_pal[256];
static int splash_tried;

static void splash_load(void)
{
    splash_tried = 1;
    char p[3][512];
    snprintf(p[0], sizeof p[0], "%s/splash.jdi", preset_dir);
    snprintf(p[1], sizeof p[1], "splash.jdi");
    snprintf(p[2], sizeof p[2], "dist/Jaffedrone/splash.jdi");
    for (int i = 0; i < 3 && !splash_px; i++) {
        FILE *f = fopen(p[i], "rb");
        if (!f)
            continue;
        unsigned char hd[8], pal[768];
        if (fread(hd, 1, 8, f) == 8 && !memcmp(hd, "JDI1", 4) && (hd[4] | hd[5] << 8) == SCREEN_W &&
            (hd[6] | hd[7] << 8) == SCREEN_H && fread(pal, 1, 768, f) == 768) {
            for (int c = 0; c < 256; c++)
                splash_pal[c] = (uint32_t)pal[3 * c] << 16 | pal[3 * c + 1] << 8 | pal[3 * c + 2];
            splash_px = malloc(SCREEN_W * SCREEN_H);
            if (splash_px && fread(splash_px, 1, SCREEN_W * SCREEN_H, f) != SCREEN_W * SCREEN_H) {
                free(splash_px);
                splash_px = NULL;
            }
        }
        fclose(f);
    }
}

static void draw_splash(uint32_t *fb)
{
    if (!splash_tried)
        splash_load();
    /* centred on the screen, in the siding below the valley; the photo is
     * placed so the house's valley meets the wordmark's (tools/mksplash.py) */
    float h = SPLASH_LOGO_H, k = h / LOGO_H;
    float x = (SCREEN_W - LOGO_W * k) / 2, y = 262.f;
    if (splash_px)
        for (int i = 0; i < SCREEN_W * SCREEN_H; i++)
            fb[i] = splash_pal[splash_px[i]];
    else { /* no picture: the two roofs drawn */
        gfx_clear(0x9db4f0);
        float xy[10] = {0, 40, 325, 248, 640, 92, 640, 480, 0, 480};
        gfx_poly(xy, 5, 0xdcdcd8);
    }
    draw_logo_a(x, y, h, 1.4f, C_SLATE, C_SLATE_D, 210); /* 82%: painted on, the boards faintly through */
    char v[24];
    snprintf(v, sizeof v, "v%s", JD_VERSION);
    gfx_text((SCREEN_W - gfx_text_w(v, FONT_SMALL)) / 2, (int)(y + h + 16), v, C_SLATE, FONT_SMALL);
}

void ui_draw(uint32_t *fb)
{
    gfx_target(fb);
    gfx_clear(C_BG);
    if (splash_ms > 0) {
        draw_splash(fb);
        return;
    }
    if (splash_px) { /* done with the picture */
        free(splash_px);
        splash_px = NULL;
    }
    if (help_on) { /* START + X: help over the page (the header stays) */
        draw_header();
        help_draw();
        draw_toast();
        return;
    }
    if (ui_route_is_open()) {
        route_draw();
        draw_update();
        return;
    }
    if (ui_tune_is_open()) {
        tune_draw();
        draw_update();
        return;
    }
    if (page == PAGE_PLAY && quiet) {
        draw_quiet();
        draw_update();
        draw_toast();
        return;
    }
    draw_header();
    switch (page) {
    case PAGE_PLAY: draw_play(); break;
    case PAGE_RHYTHM: draw_rhythm(); break;
    case PAGE_SOUND: draw_sound(); break;
    case PAGE_COMPOSE: draw_compose(); break;
    case PAGE_SONG: draw_song(); break;
    case PAGE_MIDI: draw_midi(); break;
    default: draw_mix(); break;
    }
    draw_footer();
    pick_draw();
    draw_name();
    draw_update();
}


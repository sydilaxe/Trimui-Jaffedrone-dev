/* The TUNING page (A on SCALE opens it, MENU goes back): the scale playing, a note a row, each to be moved, made
 * pure, added or taken away, and the Scala files in the scales folder beside the presets. The built in scales stay
 * as they are: the first change makes the song a tuning of its own (tuning.c). */
#include "ui_int.h"

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#define SCL_DIR "scales"
#define NSCL 256
#define SCL_MAX 65536
enum { TR_FILE, TR_CHORDS, TR_OCTAVE, TR_NOTE }; /* the rows: then the notes above the root */
static int open_, row;
static char (*files)[64];
static int nfiles, file_at;

static int by_name(const void *a, const void *b) { return strcasecmp(a, b); }
static void read_files(void)
{
    char p[512];
    snprintf(p, sizeof p, "%s/" SCL_DIR, preset_dir);
    mkdir(p, 0755); /* there to be found when the card is read elsewhere */
    nfiles = 0, file_at = -1;
    if (!files && !(files = malloc(NSCL * sizeof *files)))
        return;
    DIR *d = opendir(p);
    if (!d)
        return;
    for (struct dirent *e; nfiles < NSCL && (e = readdir(d));) {
        size_t l = strlen(e->d_name);
        if (l > 4 && l < sizeof files[0] && e->d_name[0] != '.' && !strcasecmp(e->d_name + l - 4, ".scl"))
            strcpy(files[nfiles++], e->d_name);
    }
    closedir(d);
    qsort(files, (size_t)nfiles, sizeof *files, by_name);
}

int ui_tune_is_open(void) { return open_; }
void tune_open(void)
{
    open_ = 1, row = TR_OCTAVE + 1;
    read_files();
}

static const char *const style_names[NSTYLE] = {"CHORDS", "RAGA", "GAMELAN"};

/* ------------------------------------------------------------ pure intervals */
static const unsigned char ratios[][2] = {{16, 15}, {10, 9}, {9, 8}, {8, 7}, {7, 6}, {6, 5}, {11, 9}, {5, 4}, {9, 7}, {4, 3},
                                          {11, 8}, {7, 5}, {10, 7}, {3, 2}, {14, 9}, {8, 5}, {13, 8}, {5, 3}, {12, 7},
                                          {7, 4}, {16, 9}, {9, 5}, {11, 6}, {15, 8}, {2, 1}, {3, 1}};
#define NRATIO ((int)(sizeof ratios / sizeof ratios[0]))
static int ratio_c(int k) { return (int)lrintf(120000.f * log2f((float)ratios[k][0] / ratios[k][1])); }
/* the nearest to c, hundredths of a cent; the octave's own are 2/1 and 3/1 */
static int pure_near(int c, int octave)
{
    int best = octave ? NRATIO - 2 : 0;
    for (int k = best; k < (octave ? NRATIO : NRATIO - 2); k++)
        if (abs(ratio_c(k) - c) < abs(ratio_c(best) - c))
            best = k;
    return best;
}

/* ------------------------------------------------------------ the changes */
static int nrows(const Tuning *t) { return TR_NOTE + t->n - 1; }
/* a note no longer the scale's as it was named: marked */
static void mark(Tuning *t)
{
    size_t l = strlen(t->name);
    if (l && t->name[l - 1] == '*')
        return;
    if (l > sizeof t->name - 2)
        l = sizeof t->name - 2;
    strcpy(t->name + l, "*");
}

/* note i (n: the octave) at c, between its neighbours; 0: there is no room for it */
static int put_note(Tuning *t, int i, int c)
{
    int octave = i == t->n, lo = t->c[i - 1] + TUNING_GAP, hi = (octave ? TUNING_PMAX : i + 1 < t->n ? t->c[i + 1] - TUNING_GAP
                                                                                                    : t->period - TUNING_GAP);
    if (octave && lo < TUNING_PMIN)
        lo = TUNING_PMIN;
    int *at = octave ? &t->period : &t->c[i], v = clampi(c, lo, hi);
    if (v == *at)
        return 0;
    *at = v;
    mark(t);
    return v == c;
}

/* the next file that way, played at once; what is wrong with it when it can't be */
static int step_file(Tuning *t, int dir)
{
    if (!nfiles) {
        say("PUT .SCL FILES IN THE " SCL_DIR " FOLDER");
        return 0;
    }
    file_at = file_at < 0 ? (dir > 0 ? 0 : nfiles - 1) : (file_at + dir + nfiles) % nfiles;
    char p[600], nm[64];
    snprintf(p, sizeof p, "%s/" SCL_DIR "/%s", preset_dir, files[file_at]);
    FILE *f = fopen(p, "rb");
    char *b = f ? malloc(SCL_MAX) : NULL;
    size_t got = b ? fread(b, 1, SCL_MAX, f) : 0;
    if (f)
        fclose(f);
    int style = t->style;
    const char *bad = b ? engine_tuning_scl(b, got, t) : "IT CAN'T BE READ";
    free(b);
    snprintf(nm, sizeof nm, "%.*s", (int)strlen(files[file_at]) - 4, files[file_at]);
    for (char *c = nm; *c; c++)
        *c = *c >= ' ' && *c <= '~' ? (char)toupper((unsigned char)*c) : '-';
    if (bad) {
        say("%.18s: %s", nm, bad);
        return 0;
    }
    t->style = style;
    snprintf(t->name, sizeof t->name, "%.18s", nm); /* (room for the mark) */
    say("%s: %d NOTES", t->name, t->n);
    return 1;
}

/* a press (or its repeat) on the page. Takes the lock itself: a file is read before the sound waits for it */
void tune_button(int b, int repeat)
{
    static const int dir_of[BTN_COUNT] = {[BTN_X] = 1, [BTN_B] = -1};
    Tuning t;
    engine_tuning_get(&t);
    int n = nrows(&t), dir = dir_of[b], set = 0, by_pitch = 0, hear = 0;
    row = clampi(row, 0, n - 1);
    int note = row >= TR_NOTE ? row - TR_NOTE + 1 : row == TR_OCTAVE ? t.n : 0; /* what a row moves; 0: no note */
    switch (b) {
    case BTN_UP: row = repeat ? clampi(row - 1, 0, n - 1) : (row + n - 1) % n; return;
    case BTN_DOWN: row = repeat ? clampi(row + 1, 0, n - 1) : (row + 1) % n; return;
    case BTN_L1:
    case BTN_R1:
        cur_s = (cur_s + (b == BTN_R1 ? 1 : NS - 1)) % NS;
        say("A PLAYS THE NOTE ON STRING %d", cur_s + 1);
        return;
    case BTN_MENU: open_ = 0; return;
    case BTN_A: hear = !repeat && note && !held[BTN_R2]; break;
    }
    if (song.gp[GP_KEYLOCK] && (dir || b == BTN_Y || b == BTN_A)) {
        say("KEY LOCKED");
        return;
    }
    if (dir && row == TR_FILE)
        set = by_pitch = step_file(&t, dir);
    else if (dir && row == TR_CHORDS)
        t.style = clampi(t.style + dir, 0, NSTYLE - 1), set = 1;
    else if (dir) { /* a cent, or with L2 a tenth; held, five */
        int was = row == TR_OCTAVE ? t.period : t.c[note];
        put_note(&t, note, was + dir * (held[BTN_L2] ? 10 : repeat > 12 ? 500 : 100));
        set = was != (row == TR_OCTAVE ? t.period : t.c[note]);
    }
    else if (b == BTN_Y && !repeat && note && held[BTN_R2] && row >= TR_NOTE) { /* the note away */
        if (t.n <= 2)
            say("A TUNING HAS AT LEAST 2 NOTES");
        else {
            memmove(t.c + note, t.c + note + 1, sizeof t.c[0] * (size_t)(t.n - note - 1));
            t.c[--t.n] = 0;
            mark(&t);
            set = by_pitch = 1;
        }
    }
    else if (b == BTN_A && !repeat && note && held[BTN_R2]) { /* one more, halfway to the note above (the octave: below) */
        int i = row == TR_OCTAVE ? t.n - 1 : note, top = i + 1 < t.n ? t.c[i + 1] : t.period;
        if (t.n >= TUNING_MAX)
            say("A TUNING HAS AT MOST %d NOTES", TUNING_MAX);
        else if (top - t.c[i] < 2 * TUNING_GAP)
            say("NO ROOM FOR A NOTE");
        else {
            memmove(t.c + i + 2, t.c + i + 1, sizeof t.c[0] * (size_t)(t.n - i - 1));
            t.c[i + 1] = (t.c[i] + top) / 2;
            t.n++;
            mark(&t);
            row = TR_NOTE + i;
            set = by_pitch = 1;
        }
    }
    else if (b == BTN_Y && !repeat && note && !held[BTN_R2]) { /* pure */
        int k = pure_near(row == TR_OCTAVE ? t.period : t.c[note], row == TR_OCTAVE), c = ratio_c(k);
        if (c == (row == TR_OCTAVE ? t.period : t.c[note]))
            say("%d/%d ALREADY", ratios[k][0], ratios[k][1]);
        else if ((set = put_note(&t, note, c)))
            say("PURE: %d/%d", ratios[k][0], ratios[k][1]);
        else
            say("NO ROOM FOR %d/%d BETWEEN ITS NEIGHBOURS", ratios[k][0], ratios[k][1]);
    }
    if (!set && !hear)
        return;
    ui_lock();
    undo_before();
    if (set)
        engine_tuning_set(&t, by_pitch);
    if (hear) { /* the note on the string A plays, in the octave nearest where it is */
        int d = song.sp[cur_s][SP_NOTE], o = (d - note + 24 * t.n + t.n / 2) / t.n - 24;
        d = o * t.n + note;
        song.sp[cur_s][SP_NOTE] = d > 24 ? d - t.n : d < -24 ? d + t.n : d;
        engine_pluck(cur_s);
    }
    undo_after(b | PAGE_COUNT << 5 | row << 8 | cur_s << 16 | held[BTN_L2] << 28);
    ui_unlock();
    changed = 1;
}

/* ------------------------------------------------------------ drawing */
#define LIST_Y 37
#define LIST_W 372
#define ROW_H 29
#define SIDE_X 386

/* a row's name, value and bar */
static void row_text(const Tuning *t, int r, char *nm, char *val, float *f)
{
    *f = 0.f;
    if (r == TR_FILE) {
        strcpy(nm, "FILE");
        if (file_at >= 0)
            snprintf(val, 24, "%d OF %d", file_at + 1, nfiles), *f = (file_at + 1.f) / nfiles;
        else
            snprintf(val, 24, nfiles ? "%d FOUND" : "NONE", nfiles);
    }
    else if (r == TR_CHORDS)
        strcpy(nm, "MOVES AS"), strcpy(val, style_names[t->style]), *f = t->style / (float)(NSTYLE - 1);
    else {
        int i = r - TR_NOTE + 1, c = r == TR_OCTAVE ? t->period : t->c[i];
        if (r == TR_OCTAVE)
            strcpy(nm, "OCTAVE");
        else {
            char p[12];
            engine_pc_name(i, p, sizeof p);
            snprintf(nm, 24, "%d  %s", i + 1, p);
        }
        snprintf(val, 24, "%d.%02d", c / 100, c % 100);
        *f = r == TR_OCTAVE ? (c - TUNING_PMIN) / (float)(TUNING_PMAX - TUNING_PMIN) : c / (float)t->period;
    }
}

void tune_draw(void)
{
    Tuning t;
    engine_tuning_get(&t);
    int n = nrows(&t);
    row = clampi(row, 0, n - 1);
    gfx_fill(0, 0, SCREEN_W, HEADER_H, C_PANEL);
    gfx_fill(0, HEADER_H - 2, SCREEN_W, 2, C_COPPER);
    int x = gfx_text(12, 2, "TUNING", C_COPPER, FONT_SMALL);
    gfx_text(x + 14, 2, engine_scale_name(song.gp[GP_SCALE]), C_SAND, FONT_SMALL);
    char nm[24], val[24], s[64];
    float f;
    snprintf(s, sizeof s, "%d NOTES", t.n);
    gfx_text(SCREEN_W - 12 - gfx_text_w(s, FONT_SMALL), 2, s, C_DIM, FONT_SMALL);
    for (int r = 0; r < n; r++) {
        row_text(&t, r, nm, val, &f);
        param_row(6, LIST_Y + r * ROW_H, LIST_W, ROW_H - 2, r == row, !song.gp[GP_KEYLOCK], nm, val, f, 0,
                  r < TR_OCTAVE ? C_COPPER : r == TR_OCTAVE ? C_SAND : C_SEA, 0);
    }
    /* beside it the scale round its octave, and the note under the cursor */
    int w = SCREEN_W - SIDE_X - 6, cx = SIDE_X + w / 2;
    gfx_fill(SIDE_X, LIST_Y, w, FOOTER_Y - 6 - LIST_Y, C_PANEL);
    scale_wheel((float)cx, LIST_Y + 134.f, 74.f, row >= TR_NOTE ? row - TR_NOTE + 1 : -1);
    int y = LIST_Y + 266;
    if (row >= TR_OCTAVE) {
        int c = row == TR_OCTAVE ? t.period : t.c[row - TR_NOTE + 1], k = pure_near(c, row == TR_OCTAVE), off = c - ratio_c(k);
        int e = c - (c + 5000) / 10000 * 10000; /* from the piano's */
        snprintf(s, sizeof s, "%d/%d", ratios[k][0], ratios[k][1]);
        gfx_text(cx - gfx_text_w(s, FONT_LARGE) / 2, y, s, abs(off) < 10 ? C_SEA : C_SAND, FONT_LARGE);
        if (abs(off) < 10)
            snprintf(s, sizeof s, "PURE");
        else
            snprintf(s, sizeof s, "%.1f CENTS %s PURE", abs(off) / 100.f, off > 0 ? "OVER" : "UNDER");
        gfx_text(cx - gfx_text_w(s, FONT_SMALL) / 2, y + 40, s, C_TEXT, FONT_SMALL);
        snprintf(s, sizeof s, "%+.1f FROM EQUAL", e / 100.f);
        gfx_text(cx - gfx_text_w(s, FONT_SMALL) / 2, y + 62, s, C_DIM, FONT_SMALL);
        snprintf(s, sizeof s, "A PLAYS IT ON STRING %d", cur_s + 1);
        gfx_text(cx - gfx_text_w(s, FONT_SMALL) / 2, y + 100, s, scol[cur_s], FONT_SMALL);
    }
    else {
        const char *l[4] = {"SCALA (.SCL) FILES GO", "IN THE " SCL_DIR " FOLDER,", "BESIDE THE PRESETS", ""};
        if (row == TR_CHORDS)
            l[0] = "HOW SELECT AND", l[1] = "CHANGES MOVE IN IT:", l[2] = "CHORDS, A RAGA'S VOICES", l[3] = "OR A GAMELAN'S PAIRS";
        else if (file_at >= 0)
            l[0] = files[file_at], l[1] = l[2] = "";
        for (int k = 0; k < 4; k++) {
            snprintf(s, sizeof s, "%.24s", l[k]);
            gfx_text(cx - gfx_text_w(s, FONT_SMALL) / 2, y + 8 + k * 22, s, k || file_at < 0 || row ? C_DIM : C_SAND, FONT_SMALL);
        }
    }
    footer_draw(row < TR_OCTAVE ? "D-PAD:MOVE  B:-  X:+  MENU:BACK"
                : row == TR_OCTAVE ? "B:- X:+ L2+B/X:FINE Y:PURE R2+A:ADD MENU:BACK"
                                   : "B:- X:+ Y:PURE A:HEAR R2+A:ADD R2+Y:REMOVE MENU:BACK");
}

/* the help's words for the row under the cursor */
const char *tune_help(char *name, int n)
{
    Tuning t;
    engine_tuning_get(&t);
    row = clampi(row, 0, nrows(&t) - 1);
    char nm[24], val[24];
    float f;
    row_text(&t, row, nm, val, &f);
    snprintf(name, (size_t)n, "%s: %s", nm, val);
    switch (row) {
    case TR_FILE: return "The Scala tunings (.scl) in the scales folder beside the presets, each played as you come to it. "
                         "Up to 12 notes; the octave may be any size from 600 to 3600 cents.";
    case TR_CHORDS: return "How SELECT and CHANGES move in this tuning: CHORDS stacks its notes, RAGA keeps a tanpura below voices "
                           "that wander, GAMELAN moves a gong and beating pairs together.";
    case TR_OCTAVE: return "Where the tuning repeats, in cents: 1200 is a pure octave. A little more stretches it, as gamelan do.";
    default: return "This note's distance from the root in cents. Y makes it the nearest pure interval. The first change makes a "
                    "tuning of the song's own, saved with it; the built in scales stay as they are.";
    }
}

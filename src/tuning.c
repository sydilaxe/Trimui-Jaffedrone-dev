/* The song's own tuning: a Scala file (.scl) or a scale changed by hand, up to TUNING_MAX notes to its octave.
 * It is kept in the song (song.own) in hundredths of a cent; own_scale is what the engine reads, made again by
 * engine_tuning_changed whenever the song's changes. */
#include "engine_int.h"

_Static_assert(SCALE_OWN == NSCALE, "the song's own scale comes after the built in ones");

Scale own_scale = {.name = song.own.name, .n = 1};

int engine_tuning_ok(const Tuning *t)
{
    if (t->n < 2 || t->n > TUNING_MAX || t->style < ST_CHORD || t->style > ST_GAMELAN || t->period < TUNING_PMIN ||
        t->period > TUNING_PMAX || t->c[0] || t->period - t->c[t->n - 1] < TUNING_GAP)
        return 0;
    for (int i = 1; i < t->n; i++)
        if (t->c[i] >= t->period || t->c[i] - t->c[i - 1] < TUNING_GAP)
            return 0;
    return 1;
}

void engine_tuning_changed(void)
{
    if (!engine_tuning_ok(&song.own)) { /* none: nothing plays in it */
        memset(&song.own, 0, sizeof song.own);
        if (song.gp[GP_SCALE] == SCALE_OWN)
            song.gp[GP_SCALE] = 0;
        return;
    }
    own_scale.n = song.own.n;
    own_scale.style = song.own.style;
    own_scale.period = song.own.period / 100.f;
    for (int i = 0; i < song.own.n; i++)
        own_scale.cents[i] = song.own.c[i] / 100.f;
}

void engine_tuning_get(Tuning *t)
{
    if (song.gp[GP_SCALE] == SCALE_OWN) {
        *t = song.own;
        return;
    }
    const Scale *sc = cur_scale();
    memset(t, 0, sizeof *t);
    t->n = sc->n, t->style = sc->style, t->period = (int)lrintf(sc_period(sc) * 100.f);
    for (int i = 0; i < sc->n; i++)
        t->c[i] = (int)lrintf(sc->cents[i] * 100.f);
    snprintf(t->name, sizeof t->name, "%s", sc->name);
}

int engine_tuning_set(const Tuning *t, int by_pitch)
{
    if (!engine_tuning_ok(t))
        return 0;
    Scale from = *cur_scale();
    int style = from.style;
    song.own = *t;
    song.own.name[sizeof song.own.name - 1] = 0;
    song.gp[GP_SCALE] = SCALE_OWN;
    engine_tuning_changed();
    if (by_pitch) { /* other degrees: every string, and every chord kept, to the nearest */
        for (int s = 0; s < NS; s++) {
            song.sp[s][SP_NOTE] = nearest_degree(&own_scale, deg_cents(&from, song.sp[s][SP_NOTE]));
            for (int k = 0; k < song.prog_n; k++)
                song.prog_note[k][s] = nearest_degree(&own_scale, deg_cents(&from, song.prog_note[k][s]));
        }
    }
    if (by_pitch || style != t->style)
        chords_home();
    return 1;
}

/* ------------------------------------------------------------ Scala files
 *
 * Lines beginning with ! are comments. The first other line is a description, the next the number of notes,
 * then a note a line: cents when it has a point, else a ratio (3/2, or 2 for 2/1); what follows it is ignored.
 * The last is the octave; the first, 1/1, isn't written. (https://www.huygens-fokker.org/scala/scl_format.html) */
static int next_line(const char **p, const char *end, char *ln, int n)
{
    while (*p < end) {
        int l = 0;
        const char *q = *p;
        while (q < end && *q != '\n' && *q != '\r') {
            if (l < n - 1)
                ln[l++] = *q ? *q : ' ';
            q++;
        }
        ln[l] = 0;
        if (q < end && *q == '\r' && q + 1 < end && q[1] == '\n')
            q++;
        *p = q < end ? q + 1 : q;
        if (ln[0] != '!')
            return 1;
    }
    return 0;
}

/* a note's cents, or -1 */
static double scl_note(const char *s)
{
    char num[64], *e;
    s += strspn(s, " \t");
    snprintf(num, sizeof num, "%.*s", (int)strspn(s, "0123456789./"), s);
    double a = strtod(num, &e), b = 1.;
    if (e == num)
        return -1.;
    if (strchr(num, '.'))
        return a;
    if (*e == '/')
        b = strtod(e + 1, NULL);
    return a > 0. && b > 0. ? 1200. * log2(a / b) : -1.;
}

const char *engine_tuning_scl(const char *text, size_t len, Tuning *t)
{
    const char *p = text, *end = text + len;
    char ln[256];
    double c[TUNING_MAX];
    memset(t, 0, sizeof *t);
    if (!next_line(&p, end, ln, sizeof ln) || !next_line(&p, end, ln, sizeof ln))
        return "NOT A SCALA FILE";
    char *e;
    long n = strtol(ln, &e, 10);
    if (e == ln || n < 1)
        return "NOT A SCALA FILE";
    if (n > TUNING_MAX)
        return "MORE THAN 12 NOTES";
    for (int i = 0; i < n; i++)
        if (!next_line(&p, end, ln, sizeof ln) || (c[i] = scl_note(ln)) < 0. || c[i] > 1e5)
            return "A NOTE IT CAN'T READ";
    double period = c[n - 1];
    t->period = (int)lrint(period * 100.);
    if (t->period < TUNING_PMIN || t->period > TUNING_PMAX)
        return "ITS OCTAVE IS TOO FAR FROM 2/1";
    /* rising from the root, each within the octave; two the same are one */
    t->n = 1;
    for (int i = 0; i < n - 1; i++) {
        int x = (int)lrint(fmod(c[i], period) * 100.), k = t->n;
        while (k > 0 && t->c[k - 1] > x)
            k--;
        if (x - t->c[k - 1] < TUNING_GAP || (k < t->n && t->c[k] - x < TUNING_GAP) || t->period - x < TUNING_GAP)
            continue;
        memmove(t->c + k + 1, t->c + k, sizeof t->c[0] * (size_t)(t->n - k));
        t->c[k] = x, t->n++;
    }
    return t->n < 2 ? "FEWER THAN 2 NOTES" : NULL;
}

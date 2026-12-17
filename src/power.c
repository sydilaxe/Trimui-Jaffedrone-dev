#include "power.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>

static int dim_after = 5 * 60 * 1000, last_press, dimmed;

void power_init(int dim_ms) { dim_after = dim_ms; }

int power_press(int now_ms)
{
    last_press = now_ms;
    return dimmed; /* dimmed: the press only wakes the screen (power_tick brings it back) */
}

int power_tick(int now_ms)
{
    if (!dimmed && dim_after > 0 && now_ms - last_press >= dim_after) {
        dimmed = 1;
        return 1;
    }
    if (dimmed && now_ms - last_press < dim_after) {
        dimmed = 0;
        return -1;
    }
    return 0;
}

int power_dimmed(void) { return dimmed; }

/* 30 a second while anything moves; after half a second of the same picture, 10 a second; dimmed, 2 */
int power_frame_ms(int same_frames)
{
    if (dimmed)
        return 500;
    return same_frames >= 15 ? 100 : 33;
}

static int read_line(const char *path, char *b, int n)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    int ok = fgets(b, n, f) != NULL;
    fclose(f);
    if (ok)
        b[strcspn(b, "\r\n")] = 0;
    return ok;
}

int power_battery(const char *root, int *charging)
{
    DIR *d = opendir(root);
    struct dirent *e;
    int pct = -1;
    *charging = 0;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char p[512], b[32];
        snprintf(p, sizeof p, "%s/%s/type", root, e->d_name);
        if (!read_line(p, b, sizeof b) || strcmp(b, "Battery"))
            continue;
        snprintf(p, sizeof p, "%s/%s/capacity", root, e->d_name);
        if (!read_line(p, b, sizeof b))
            continue;
        int v = -1;
        if (sscanf(b, "%d", &v) != 1 || v < 0)
            continue;
        pct = v > 100 ? 100 : v;
        snprintf(p, sizeof p, "%s/%s/status", root, e->d_name);
        *charging = read_line(p, b, sizeof b) && (!strcmp(b, "Charging") || !strcmp(b, "Full"));
        break;
    }
    if (d)
        closedir(d);
    return pct;
}

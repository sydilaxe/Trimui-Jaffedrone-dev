#include "update.h"

#include <string.h>
#include <strings.h>

#include "engine.h"

/* the song (*.sav), presets (*.jds), settings (*.cfg), Scala tunings (*.scl), the logs, brickio's audio choices, the recordings (rec/) */
static int mine(const char *rel, int exists)
{
    (void)exists;
    size_t n = strlen(rel);
    return strstr(rel, ".sav") || (n > 4 && (!strcmp(rel + n - 4, ".jds") || !strcasecmp(rel + n - 4, ".scl") || !strcmp(rel + n - 4, ".cfg"))) ||
           !strcmp(rel, "log.txt") || !strncmp(rel, "jaffedrone_log.txt", 18) || !strcmp(rel, "sysinfo.txt") ||
           !strcmp(rel, "audio.txt") || !strncmp(rel, "rec/", 4);
}

const UpdateApp jd_release = {
    .repo = "sydilaxe/Trimui-Jaffedrone-dev",
    .version = JD_VERSION,
    .asset = "Jaffedrone-mustardos-" JD_DEVICE ".muxapp",
    .folder = "Jaffedrone/",
    .binary = "jaffedrone",
    .api_env = "JD_UPDATE_API",
    .mine = mine,
};

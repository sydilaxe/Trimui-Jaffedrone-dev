/* Self-update (brickio's appupdate): Jaffedrone's release, its package for this device, and the files that are the
 * player's. */
#pragma once
#include "appupdate.h"

#ifdef JD_BRICKPRO
#define JD_DEVICE "brickpro"
#else
#define JD_DEVICE "brick"
#endif
extern const UpdateApp jd_release;

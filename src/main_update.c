/* Jaffedrone's update on its own, for tools/update_test.sh: checks GitHub (or JD_UPDATE_API) and installs into a folder.
 *
 *   build/jd_update APP_DIR [--force] */
#include "update.h"

int main(int argc, char **argv)
{
    update_setup(&jd_release);
    return update_main(argc, argv);
}

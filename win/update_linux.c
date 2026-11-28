/* Linux build: what update_win.c and launcher.c do on Windows. There is no in-game updater for the
 * AppImage yet (the menu's UPDATE says where to get a new one) and no launcher window (the
 * settings it writes are config/windows.ini and config/settings.ini, which can be edited). */
#include <stdio.h>
#include <string.h>

#include "win.h"
#include "../switch/update.h"
#include "mkdd_version.h"

const char *update_version(void) { return MKDD_VERSION; }
void update_init(const char *nro_path) { (void)nro_path; }
void update_status(UpdateStatus *out) {
    memset(out, 0, sizeof *out);
    out->state = UPD_ERROR;
    snprintf(out->msg, sizeof out->msg, "NEW APPIMAGE: GITHUB.COM/DIGDAT0/MKDD-NX/RELEASES");
}
void update_start(void) {}

bool launcher_run(void) { return true; }

#ifndef TL_APP_H
#define TL_APP_H

#include "config/config.h"

/* The playerctl command for a key, or NULL. */
const char *tl_playback_command(int key);

/* Shows lyrics until the user quits. Returns the process exit status, or -1
 * with *error set when the interface cannot run. */
int tl_app_run(const tl_config *config, tl_str *error);

#endif

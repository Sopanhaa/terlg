#ifndef TL_CONFIG_CONFIG_H
#define TL_CONFIG_CONFIG_H

#include "util/str.h"

/* Settings chosen on the command line. */
typedef struct {
    const char *player; /* borrowed from argv; "" selects any player */
    double refresh;     /* seconds between playback polls */
    double offset;      /* seconds the lyrics are advanced */
} tl_config;

typedef enum { TL_ACTION_RUN, TL_ACTION_HELP, TL_ACTION_VERSION, TL_ACTION_CHECK, TL_ACTION_ERROR } tl_action;

/* Parses arguments in order and says what to do. *error is set, and must be
 * freed, for TL_ACTION_ERROR. */
tl_action tl_config_parse(int argc, char *const *argv, tl_config *config, tl_str *error);

#endif

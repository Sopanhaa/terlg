#include "config/config.h"
#include "util/text.h"

static bool parse_seconds(tl_sv name, const char *value, double *seconds, tl_str *error) {
    if (tl_parse_double(tl_sv_c(value), seconds)) return true;
    tl_str_append(error, name);
    tl_str_append_c(error, " requires a finite number of seconds.");
    return false;
}

tl_action tl_config_parse(int argc, char *const *argv, tl_config *config, tl_str *error) {
    *config = (tl_config){.player = "", .refresh = 0.5, .offset = 0};
    for (int index = 1; index < argc; ++index) {
        const tl_sv argument = tl_sv_c(argv[index]);
        if (tl_sv_eq_c(argument, "--help") || tl_sv_eq_c(argument, "-h")) return TL_ACTION_HELP;
        if (tl_sv_eq_c(argument, "--version") || tl_sv_eq_c(argument, "-V")) return TL_ACTION_VERSION;
        if (tl_sv_eq_c(argument, "--check")) return TL_ACTION_CHECK;

        const size_t equals = tl_sv_find(argument, "=", 0);
        const tl_sv name = tl_sv_sub(argument, 0, equals);
        const bool player = tl_sv_eq_c(name, "--player"), refresh = tl_sv_eq_c(name, "--refresh");
        if (!player && !refresh && !tl_sv_eq_c(name, "--offset")) {
            tl_str_appendf(error, "Unknown option: %s. Use --help for usage.", argv[index]);
            return TL_ACTION_ERROR;
        }

        const char *value;
        if (equals != TL_NPOS) {
            value = argv[index] + equals + 1;
        } else if (++index < argc) {
            value = argv[index];
        } else {
            tl_str_append(error, name);
            tl_str_append_c(error, " requires a value.");
            return TL_ACTION_ERROR;
        }

        if (player) {
            if (!*value) {
                tl_str_append_c(error, "--player requires a nonempty player name.");
                return TL_ACTION_ERROR;
            }
            config->player = value;
        } else if (!parse_seconds(name, value, refresh ? &config->refresh : &config->offset, error)) {
            return TL_ACTION_ERROR;
        }
    }
    if (config->refresh < 0.1) {
        tl_str_append_c(error, "--refresh must be at least 0.1 seconds.");
        return TL_ACTION_ERROR;
    }
    return TL_ACTION_RUN;
}

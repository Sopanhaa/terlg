# Bash completion for terlg (Terminal Lyrics)

# Lists the MPRIS players on the session bus.
_terlg_players() {
    dbus-send --session --print-reply --dest=org.freedesktop.DBus / org.freedesktop.DBus.ListNames 2>/dev/null |
        sed -n -e '/MediaPlayer2\.playerctld"/d' -e 's/.*"org\.mpris\.MediaPlayer2\.\([^"]*\)".*/\1/p'
}

_terlg_completions() {
    local cur prev words cword
    cur="${COMP_WORDS[COMP_CWORD]}"
    prev=""
    if [ "${COMP_CWORD}" -gt 0 ]; then
        prev="${COMP_WORDS[COMP_CWORD - 1]}"
    fi

    local opts="--player --refresh --offset --check -V --version -h --help"

    # Handle --option=value forms
    case "${cur}" in
        --player=*)
            local prefix="--player="
            local val="${cur#--player=}"
            local players
            players="$(_terlg_players)"
            COMPREPLY=()
            local item
            for item in ${players}; do
                if [[ "${item}" == "${val}"* ]]; then
                    COMPREPLY+=("${prefix}${item}")
                fi
            done
            return 0
            ;;
        --refresh=*)
            local prefix="--refresh="
            local val="${cur#--refresh=}"
            COMPREPLY=()
            local item
            for item in 0.1 0.25 0.5 1.0; do
                if [[ "${item}" == "${val}"* ]]; then
                    COMPREPLY+=("${prefix}${item}")
                fi
            done
            return 0
            ;;
        --offset=*)
            local prefix="--offset="
            local val="${cur#--offset=}"
            COMPREPLY=()
            local item
            for item in -1.0 -0.5 -0.25 0 0.25 0.5 1.0; do
                if [[ "${item}" == "${val}"* ]]; then
                    COMPREPLY+=("${prefix}${item}")
                fi
            done
            return 0
            ;;
    esac

    case "${prev}" in
        --player)
            local players
            players="$(_terlg_players)"
            # shellcheck disable=SC2207
            COMPREPLY=($(compgen -W "${players}" -- "${cur}"))
            return 0
            ;;
        --refresh)
            # shellcheck disable=SC2207
            COMPREPLY=($(compgen -W "0.1 0.25 0.5 1.0" -- "${cur}"))
            return 0
            ;;
        --offset)
            # shellcheck disable=SC2207
            COMPREPLY=($(compgen -W "-1.0 -0.5 -0.25 0 0.25 0.5 1.0" -- "${cur}"))
            return 0
            ;;
    esac

    # shellcheck disable=SC2207
    COMPREPLY=($(compgen -W "${opts}" -- "${cur}"))
    return 0
}

complete -F _terlg_completions terlg terminal-lyrics

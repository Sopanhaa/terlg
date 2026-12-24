# Bash completion for terlg (Terminal Lyrics)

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
            local players=""
            if command -v playerctl >/dev/null 2>&1; then
                players="$(playerctl --list-all 2>/dev/null || true)"
            fi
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
            if command -v playerctl >/dev/null 2>&1; then
                local players
                players="$(playerctl --list-all 2>/dev/null || true)"
                # shellcheck disable=SC2207
                COMPREPLY=($(compgen -W "${players}" -- "${cur}"))
            else
                COMPREPLY=()
            fi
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

# Fish completion for terlg (Terminal Lyrics)

function __terlg_list_players
    dbus-send --session --print-reply --dest=org.freedesktop.DBus / org.freedesktop.DBus.ListNames 2>/dev/null |
        string match -rg '"org\.mpris\.MediaPlayer2\.([^"]+)"' |
        string match -v playerctld
end

for cmd in terlg terminal-lyrics
    complete -c $cmd -f
    complete -c $cmd -s h -l help -d 'Show help message'
    complete -c $cmd -s V -l version -d 'Show version information'
    complete -c $cmd -l check -d 'Check runtime dependencies and installation status'
    complete -c $cmd -l player -x -a '(__terlg_list_players)' -d 'Choose an MPRIS player'
    complete -c $cmd -l refresh -x -a '0.1 0.25 0.5 1.0' -d 'Playback polling interval in seconds'
    complete -c $cmd -l offset -x -a '-1.0 -0.5 -0.25 0 0.25 0.5 1.0' -d 'Initial lyric timing offset in seconds'
end

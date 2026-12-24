#include "terminal_lyrics/process.hpp"
#include "terminal_lyrics/ui.hpp"
#include "terminal_lyrics/version.hpp"
#include <climits>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace {
std::string program_name(const char* argv0) {
    if (!argv0 || !*argv0) return tl::app_name;
    std::string path(argv0);
    const auto slash = path.find_last_of('/');
    if (slash != std::string::npos) path = path.substr(slash + 1);
    return path.empty() ? std::string(tl::app_name) : path;
}

std::string executable_path(const char* argv0) {
    char buffer[PATH_MAX];
    const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length > 0) {
        buffer[length] = '\0';
        return std::string(buffer);
    }
    return argv0 && *argv0 ? std::string(argv0) : std::string(tl::app_name);
}

std::string first_line(const std::string& text) {
    const auto end = text.find_first_of("\r\n");
    return tl::trim(end == std::string::npos ? text : text.substr(0, end));
}

void help(const std::string& prog) {
    std::cout << "Terminal Lyrics (" << tl::app_name << " " << tl::app_version
              << ") — C++17 Linux lyrics viewer\n\n"
              << "Usage: " << prog << " [OPTIONS]\n\n"
              << "Options:\n"
              << "  --player NAME      Choose an MPRIS player, e.g. brave, spotify, or vlc\n"
              << "  --refresh SECONDS  Playback polling interval (default 0.5; minimum 0.1)\n"
              << "  --offset SECONDS   Positive values advance the lyrics (default 0)\n"
              << "  --check            Check runtime dependencies and installation status\n"
              << "  -V, --version      Show version information\n"
              << "  -h, --help         Show this help\n\n"
              << "Keys: q quit, Space play/pause, n/b next/previous, Tab switch view,\n"
              << "      arrows scroll, f follow, ]/[ adjust timing, 0 reset timing.\n";
}

void print_version() {
    std::cout << tl::app_name << ' ' << tl::app_version << '\n';
}

int run_check(const char* argv0) {
    bool all_ok = true;
    std::cout << "TERLG Installation & Dependency Check\n"
              << "  Version:     " << tl::app_version << '\n'
              << "  Executable:  " << executable_path(argv0) << '\n';

    bool has_playerctl = false;
    for (const auto* dependency : {"playerctl", "curl"}) {
        const std::string path = tl::find_command(dependency);
        if (path.empty()) {
            std::cout << "  [MISSING]    " << dependency << " (not found in PATH)\n";
            all_ok = false;
            continue;
        }
        if (std::string(dependency) == "playerctl") has_playerctl = true;
        const auto probe = tl::run_process({path, "--version"}, 2.0);
        const std::string ver = probe.exit_code == 0 ? first_line(probe.output) : std::string{};
        std::cout << "  [OK]         " << dependency << ": " << path;
        if (!ver.empty()) std::cout << " (" << ver << ')';
        std::cout << '\n';
    }

    if (has_playerctl) {
        const auto players = tl::run_process({"playerctl", "--list-all"}, 2.0);
        const std::string raw = tl::trim(players.output);
        if (players.exit_code == 0 && !raw.empty()) {
            std::string joined;
            std::size_t start = 0;
            while (start < raw.size()) {
                const auto end = raw.find_first_of("\r\n", start);
                const std::string item = tl::trim(raw.substr(start, end == std::string::npos ? end : end - start));
                if (!item.empty()) {
                    if (!joined.empty()) joined += ", ";
                    joined += item;
                }
                if (end == std::string::npos) break;
                start = end + 1;
            }
            std::cout << "  [OK]         MPRIS players: " << joined << '\n';
        } else {
            std::cout << "  [INFO]       MPRIS players: none active (start a player such as Spotify, VLC, or Firefox)\n";
        }
    }

    const char* term = std::getenv("TERM");
    const bool interactive = ::isatty(STDIN_FILENO) && ::isatty(STDOUT_FILENO);
    std::cout << "  [INFO]       Terminal: TERM=" << (term && *term ? term : "(unset)")
              << ", TTY=" << (interactive ? "yes" : "no")
              << ", UTF-8=" << (MB_CUR_MAX > 1 ? "yes" : "no") << '\n';

    if (all_ok) {
        std::cout << "Status: OK — all required runtime dependencies are available.\n";
        return 0;
    }
    std::cout << "Status: FAILED — install missing dependencies (playerctl, curl); see README.md.\n";
    return 1;
}

double number(const std::string& option, const std::string& value) {
    try {
        std::size_t end = 0;
        const double parsed = std::stod(value, &end);
        if (end != value.size() || !std::isfinite(parsed)) throw std::invalid_argument("number");
        return parsed;
    } catch (const std::exception&) {
        throw std::runtime_error(option + " requires a finite number of seconds.");
    }
}
}

int main(int argc, char** argv) {
    std::setlocale(LC_CTYPE, "");
    const std::string prog = program_name(argc > 0 ? argv[0] : nullptr);
    tl::Options options;
    try {
        for (int index = 1; index < argc; ++index) {
            std::string argument = argv[index];
            if (argument == "--help" || argument == "-h") { help(prog); return 0; }
            if (argument == "--version" || argument == "-V") { print_version(); return 0; }
            if (argument == "--check") { return run_check(argc > 0 ? argv[0] : nullptr); }
            const auto equals = argument.find('=');
            const std::string name = argument.substr(0, equals);
            if (name != "--player" && name != "--refresh" && name != "--offset")
                throw std::runtime_error("Unknown option: " + argument + ". Use --help for usage.");
            std::string value;
            if (equals != std::string::npos) value = argument.substr(equals + 1);
            else if (++index < argc) value = argv[index];
            else throw std::runtime_error(name + " requires a value.");
            if (name == "--player") {
                if (value.empty()) throw std::runtime_error("--player requires a nonempty player name.");
                options.player = value;
            } else if (name == "--refresh") options.refresh = number(name, value);
            else options.offset = number(name, value);
        }
        if (options.refresh < 0.1) throw std::runtime_error("--refresh must be at least 0.1 seconds.");
        for (const auto* dependency : {"playerctl", "curl"}) {
            if (!tl::command_exists(dependency))
                throw std::runtime_error(std::string(dependency) + " is missing. Install it first; see README.md.");
        }
        if (!::isatty(STDIN_FILENO) || !::isatty(STDOUT_FILENO))
            throw std::runtime_error("Run Terminal Lyrics in an interactive terminal.");
        return tl::live(options);
    } catch (const std::exception& error) {
        std::cerr << prog << ": " << error.what() << '\n';
        return 1;
    }
}

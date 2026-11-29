#include "backlight.hpp"

#if defined(__linux__)
#include <SDL3/SDL_log.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <spawn.h>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace {
const std::array<std::filesystem::path, 2> panels{
    "/run/nibos/backlight/top", "/run/nibos/backlight/bottom"};
constexpr auto nib = "/usr/bin/nib";
}

void ScreenBacklight::enable()
{
    if (access(nib, X_OK) != 0)
        return;
    std::array<int, 2> ranges{};
    for (size_t i = 0; i < panels.size(); ++i) {
        std::ifstream input(panels[i] / "max_brightness");
        if (!(input >> ranges[i]) || ranges[i] <= 0 || access((panels[i] / "brightness").c_str(), W_OK) != 0)
            return;
    }
    std::ifstream config("/usr/lib/nibos/board.conf");
    constexpr std::string_view key = "NIBOS_BACKLIGHT_MIN_PERCENT=";
    for (std::string line; std::getline(config, line);) {
        if (!line.starts_with(key))
            continue;
        int value = 0;
        const auto parsed = std::from_chars(line.data() + key.size(), line.data() + line.size(), value);
        if (parsed.ec == std::errc{} && value >= 0 && value < 100)
            minimumPercent = value;
        break;
    }
    maximum = ranges;
    if (!refresh())
        maximum = {};
}

void ScreenBacklight::restore()
{
    if (!available())
        enable();
    if (!available())
        return;
    for (size_t i = 0; i < panels.size(); ++i) {
        std::error_code error;
        const auto device = std::filesystem::read_symlink(panels[i], error);
        if (error)
            continue;
        int raw = 0;
        std::ifstream saved(std::filesystem::path("/var/lib/nibos/backlight") / device.filename());
        if (!(saved >> raw) || raw < 1 || raw > maximum[i])
            continue;
        std::ofstream output(panels[i] / "brightness");
        output << raw << '\n';
        output.close();
        if (!output)
            SDL_Log("Unable to restore the %s backlight", panels[i].filename().c_str());
    }
    refresh();
}

bool ScreenBacklight::refresh()
{
    if (!available())
        return false;
    std::array<int, 2> current{};
    for (size_t i = 0; i < panels.size(); ++i) {
        int raw = 0;
        std::ifstream input(panels[i] / "brightness");
        if (!(input >> raw))
            return false;
        const auto floor = static_cast<std::int64_t>(maximum[i]) * minimumPercent / 100;
        const auto span = maximum[i] - floor;
        const auto offset = std::clamp<std::int64_t>(raw - floor, 0, span);
        current[i] = static_cast<int>((offset * 100 + span / 2) / span);
    }
    levels = current;
    return true;
}

bool ScreenBacklight::setPercent(int percent)
{
    if (!available() || (refresh() && levels[0] == percent && levels[1] == percent))
        return false;
    auto value = std::to_string(percent);
    char command[] = "nib";
    char brightness[] = "brightness";
    char all[] = "all";
    char* args[] = {command, brightness, all, value.data(), nullptr};
    pid_t pid = 0;
    int status = 0;
    if (posix_spawn(&pid, nib, nullptr, nullptr, args, environ) == 0) {
        pid_t waited;
        do {
            waited = waitpid(pid, &status, 0);
        } while (waited < 0 && errno == EINTR);
        if (waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0) {
            levels.fill(percent);
            refresh();
            return true;
        }
    }
    SDL_Log("Unable to set the nibOS screen brightness");
    refresh();
    return false;
}
#else
void ScreenBacklight::enable() {}
void ScreenBacklight::restore() {}
bool ScreenBacklight::refresh() { return false; }
bool ScreenBacklight::setPercent(int) { return false; }
#endif

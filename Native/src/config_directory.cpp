#include "config_directory.hpp"
#include "media.hpp"

#include <SDL3/SDL.h>

#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace fs = std::filesystem;

namespace {
fs::path legacyConfigDirectory()
{
    const std::unique_ptr<char, decltype(&SDL_free)> path(SDL_GetPrefPath("DeckDS", "DeckDS"), SDL_free);
    return path ? fs::path(path.get()).lexically_normal() : fs::path{};
}

bool legacyConfigFile(std::string_view name)
{
    return name == "preview.conf" || name == "preview-libraries.conf" ||
           (name.starts_with("preview-music-") && name.ends_with(".conf")) ||
           name == "settings.conf" || name == "clock.conf" || name == "music-folder" ||
           name == "library-sync-url" || name == "cache-storage" || name == "ota-url" ||
           name == "web-password" || name == "car-audio.conf";
}
}

fs::path deckdsConfigDirectory()
{
    const auto working = fs::current_path();
    fs::path directory = working / "conf";
    if (const auto* overridePath = std::getenv("DECKDS_CONFIG_DIR"); overridePath && *overridePath) {
        directory = fs::absolute(overridePath).lexically_normal();
        if (directory.filename().empty() && directory.has_relative_path())
            directory = directory.parent_path();
#ifdef __APPLE__
    } else if (working == working.root_path()) {
        const auto legacy = legacyConfigDirectory();
        if (legacy.empty())
            throw std::runtime_error("Cannot find the DeckDS application support directory");
        directory = legacy / "conf";
#endif
    }
    // An existing configuration takes priority over the legacy profile.
    if (fs::exists(directory)) {
        if (!fs::is_directory(directory))
            throw std::runtime_error(directory.string() + " is not a directory");
        if (!fs::is_empty(directory))
            return directory;
    }

    const auto legacy = legacyConfigDirectory();
    if (!legacy.empty() && fs::exists(directory) && fs::equivalent(legacy, directory))
        return directory;

    fs::create_directories(directory.parent_path());
    auto staging = directory;
    staging += ".import-" + std::to_string(SDL_rand_bits());
    if (!fs::create_directory(staging))
        throw std::runtime_error("Cannot stage the DeckDS configuration");
    try {
        fs::permissions(staging, fs::perms::owner_all);
        if (!legacy.empty() && fs::is_directory(legacy)) {
            for (const auto& entry : fs::directory_iterator(legacy)) {
                const auto name = entry.path().filename();
                if (entry.is_regular_file() && legacyConfigFile(name.string()))
                    fs::copy_file(entry.path(), staging / name);
            }
            const auto database = legacy / "library.sqlite";
            if (fs::is_regular_file(database))
                backupMusicIndex(database, staging / "library.sqlite");
        }
        // Rename only after all files are available. A concurrent initializer may win this rename.
        std::error_code error;
        fs::rename(staging, directory, error);
        if (error && (!fs::is_directory(directory) || fs::is_empty(directory)))
            throw fs::filesystem_error("Cannot install the DeckDS configuration", staging, directory, error);
        fs::remove_all(staging, error);
    } catch (...) {
        std::error_code error;
        fs::remove_all(staging, error);
        throw;
    }
    return directory;
}

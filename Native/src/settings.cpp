#include "deck_ui.hpp"
#include "music_identity.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace {
constexpr std::string_view settingsVersion = "deckds-settings-1";
constexpr std::string_view legacySettingsVersion = "deckds-preview-1";

template <class T>
void readRange(std::istream& input, T& field, int min, int max)
{
    int value = 0;
    if (input >> value && value >= min && value <= max)
        field = static_cast<T>(value);
}
}

bool DeckUi::loadSettings(std::istream& settings, const MusicIdAliases& aliases)
{
    std::string key;
    if (!std::getline(settings, key) || (key != settingsVersion && key != legacySettingsVersion))
        return false;

    std::unordered_map<std::string_view, int> trackIndices;
    trackIndices.reserve(player.tracks.size());
    for (size_t i = 0; i < player.tracks.size(); ++i)
        trackIndices.emplace(player.tracks[i].id, static_cast<int>(i));
    for (const auto& [oldId, currentId] : aliases) {
        if (const auto found = trackIndices.find(currentId); found != trackIndices.end())
            trackIndices.try_emplace(oldId, found->second);
    }
    const auto readTrackList = [&](std::istream& input, bool activeOnly = false) {
        std::vector<int> indices;
        for (std::string id; input >> std::quoted(id);) {
            if (const auto found = trackIndices.find(id); found != trackIndices.end() &&
                (!activeOnly || player.canPlayTrack(found->second)))
                indices.push_back(found->second);
        }
        return indices;
    };

    Tab savedTab = tab;
    Player::ShuffleOrder unshuffledOrder;
    bool hasUnshuffledOrder = false;
    playbackScope = {};
    while (settings >> key) {
        std::string name, line;
        if (key == "playlist" && !(settings >> std::quoted(name)))
            break;
        std::getline(settings, line);
        std::istringstream input(std::move(line));
        if (key == "display") {
            readRange(input, theme, 0, static_cast<int>(Theme::Vfd));
            readRange(input, scaleMode, 0, static_cast<int>(PreviewScale::Count) - 1);
            readRange(input, brightness, 0, static_cast<int>(std::size(brightnessLevels)) - 1);
            readRange(input, stage, 0, static_cast<int>(TopView::Count) - 1);
            for (auto& accent : themeAccents)
                readRange(input, accent, 0, 3);
        } else if (key == "system") {
            // The first field was the interface language in earlier preview settings.
            std::string legacyLanguage;
            input >> legacyLanguage;
            readRange(input, pocket, 0, 1);
            readRange(input, clock24h, 0, 1);
            readRange(input, clockOffsetMinutes, 0, 24 * 60 - 1);
        } else if (key == "wifi") {
            readRange(input, wifiMode, static_cast<int>(WifiMode::Off), static_cast<int>(WifiMode::On));
        } else if (key == "library") {
            readRange(input, savedTab, 0, static_cast<int>(Tab::Queue));
            readRange(input, albumsInGrid, 0, 1);
        } else if (key == "sort") {
            int index = -1, field = -1;
            bool direction = false;
            if (input >> index >> field >> direction && index >= 0 && index < static_cast<int>(sortFields.size())) {
                const auto specs = sortSpecsFor(static_cast<Tab>(index));
                if (std::ranges::any_of(specs, [&](const SortSpec& spec) { return static_cast<int>(spec.field) == field; })) {
                    sortFields[index] = static_cast<SortField>(field);
                    sortDirections[index] = direction;
                }
            }
        } else if (key == "audio") {
            readRange(input, player.volume, 0, 100);
            readRange(input, lastNonZeroVolume, 1, 100);
            readRange(input, player.mute, 0, 1);
            readRange(input, player.shuffle, 0, 1);
            readRange(input, player.repeat, 0, 2);
            int legacyOutput = 0;
            input >> legacyOutput;
            readRange(input, player.sfx, 0, 1);
            readRange(input, player.sfxVolume, 0, 2);
            readRange(input, player.sfxSpeaker, 0, 1);
        } else if (key == "previewBluetooth" || key == "previewBluetoothPaired") {
            std::string id;
            if (input >> std::quoted(id))
                bluetooth.restoreDemoDevice(id, key == "previewBluetooth");
        } else if (key == "position") {
            std::string id;
            int seconds = 0;
            if (input >> std::quoted(id) >> seconds) {
                if (id.empty()) {
                    player.current = -1;
                    player.seconds = 0;
                } else if (const auto found = trackIndices.find(id); found != trackIndices.end() && player.canPlayTrack(found->second)) {
                    player.current = found->second;
                    player.seconds = std::clamp(seconds, 0, std::max(0, player.track()->duration - 1));
                    readRange(input, player.currentStarted, 0, 1);
                }
            }
        } else if (key == "queue") {
            player.queue = readTrackList(input, true);
        } else if (key == "unshuffledOrder") {
            unshuffledOrder.scope = readTrackList(input, true);
            hasUnshuffledOrder = true;
        } else if (key == "unshuffledPriority") {
            unshuffledOrder.priority = readTrackList(input, true);
        } else if (key == "unshuffledAdded") {
            unshuffledOrder.appended = readTrackList(input, true);
        } else if (key == "playbackScope") {
            PlaybackScope scope;
            readRange(input, scope.source, static_cast<int>(Tab::Albums), static_cast<int>(Tab::Songs));
            if (input >> scope.detail >> scope.playlist >> std::quoted(scope.group)
                      >> std::quoted(scope.albumArtist) >> std::quoted(scope.parentArtist) >> std::quoted(scope.filter))
                playbackScope = std::move(scope);
        } else if (key == "history") {
            player.history = readTrackList(input, true);
        } else if (key == "played") {
            player.played = readTrackList(input, true);
        } else if (key == "stars") {
            std::fill(player.stars.begin(), player.stars.end(), false);
            for (int index : readTrackList(input))
                player.stars[index] = true;
        } else if (key == "playlists") {
            player.playlists.clear();
        } else if (key == "playlist") {
            player.playlists.push_back({std::move(name), readTrackList(input)});
        } else if (key == "playlist-id" && !player.playlists.empty()) {
            std::string id;
            if (input >> id && musicIsUuid(id))
                player.playlists.back().id = std::move(id);
        }
    }

    if (player.shuffle && !hasUnshuffledOrder)
        unshuffledOrder.scope = player.queue;
    player.restoreShuffleOrder(std::move(unshuffledOrder));
    setTab(static_cast<int>(savedTab));
    settleTab();
    return true;
}

void DeckUi::saveSettings(std::ostream& settings) const
{
    settings << settingsVersion << '\n'
             << "display " << static_cast<int>(theme) << ' ' << static_cast<int>(scaleMode) << ' '
             << brightness << ' ' << static_cast<int>(stage);
    for (const int accent : themeAccents)
        settings << ' ' << accent;
    settings << "\nsystem 0 " << pocket << ' ' << clock24h << ' ' << clockOffsetMinutes
             << "\nwifi " << static_cast<int>(wifiMode)
             << "\nlibrary " << static_cast<int>(tab) << ' ' << albumsInGrid << '\n';
    for (const auto sortedTab : {Tab::Albums, Tab::Artists, Tab::Songs}) {
        const auto index = static_cast<int>(sortedTab);
        const auto field = sortedTab == tab ? sortField : sortFields[index];
        const bool direction = sortedTab == tab ? ascending : sortDirections[index];
        settings << "sort " << index << ' ' << static_cast<int>(field) << ' ' << direction << '\n';
    }
    settings << "audio " << player.volume << ' ' << lastNonZeroVolume << ' ' << player.mute << ' ' << player.shuffle
             << ' ' << player.repeat << ' ' << (bluetoothConnected() ? 2 : 0) << ' ' << player.sfx << ' ' << player.sfxVolume
             << ' ' << player.sfxSpeaker << '\n';
    const auto activeBluetooth = bluetooth.demoDevice();
    if (!activeBluetooth.empty())
        settings << "previewBluetooth " << std::quoted(activeBluetooth) << '\n';
    for (const auto id : bluetooth.demoPairedDevices())
        if (id != activeBluetooth)
            settings << "previewBluetoothPaired " << std::quoted(id) << '\n';
    const auto* track = player.track();
    settings << "position " << std::quoted(track ? track->id : std::string_view{})
             << ' ' << static_cast<int>(player.seconds) << ' ' << player.currentStarted << '\n';

    const auto writeTrackList = [&](const std::vector<int>& indices) {
        for (const int index : indices)
            settings << ' ' << std::quoted(player.tracks[index].id);
        settings << '\n';
    };
    settings << "queue";
    writeTrackList(player.queue);
    if (player.shuffle) {
        const auto& order = player.orderBeforeShuffle();
        settings << "unshuffledOrder";
        writeTrackList(order.scope);
        if (!order.priority.empty()) {
            settings << "unshuffledPriority";
            writeTrackList(order.priority);
        }
        if (!order.appended.empty()) {
            settings << "unshuffledAdded";
            writeTrackList(order.appended);
        }
    }
    if (playbackScope.source != Tab::Deck) {
        settings << "playbackScope " << static_cast<int>(playbackScope.source) << ' ' << playbackScope.detail
                 << ' ' << playbackScope.playlist << ' ' << std::quoted(playbackScope.group) << ' '
                 << std::quoted(playbackScope.albumArtist) << ' ' << std::quoted(playbackScope.parentArtist) << ' '
                 << std::quoted(playbackScope.filter) << '\n';
    }
    settings << "history";
    writeTrackList(player.history);
    settings << "played";
    writeTrackList(player.played);
    settings << "stars";
    for (size_t i = 0; i < player.stars.size(); ++i)
        if (player.stars[i])
            settings << ' ' << std::quoted(player.tracks[i].id);
    settings << "\nplaylists\n";
    for (const auto& playlist : player.playlists) {
        settings << "playlist " << std::quoted(playlist.name);
        writeTrackList(playlist.tracks);
        if (!playlist.id.empty())
            settings << "playlist-id " << playlist.id << '\n';
    }
}

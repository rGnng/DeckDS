#include "deck_ui.hpp"
#include "design_assets.inc"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <set>
#include <utility>

// Keep the manual clock controls for when they are needed again.
#define DECKDS_ENABLE_SET_CLOCK 0

namespace {
constexpr std::string_view tabNames[] = {"DECK", "ALBUMS", "ARTISTS", "PLAYLISTS", "SONGS", "QUEUE"};
constexpr std::string_view tabIcons[] = {"nav-play", "album", "artist", "playlists", "tracks", "nav-queue"};
constexpr std::array<std::string_view, static_cast<size_t>(TopView::Count)> stageIcons{
    "stage-cover", "stage-vu", "stage-spectrum", "info"};
constexpr std::string_view themeNames[] = {"Obsidian", "Ceramic", "VFD"};

enum TrackOptId {
    OptNone = 0,
    OptPlayNext,
    OptAddQueue,
    OptGoAlbum,
    OptGoArtist,
    OptStar,
    OptAddPlaylist,
    OptGetInfo,
    OptRemoveQueue,
    OptRemovePlaylist,
    OptShuffle,
    OptRepeat,
};
enum SettingsRow {
    BrightnessRow,
    VisualThemeRow,
    AccentRow,
    TimeFormatRow,
#if DECKDS_ENABLE_SET_CLOCK
    SetClockRow,
#endif
    WifiRow,
    SfxRow,
    SfxVolumeRow,
    SfxOutputRow,
    LidCloseRow,
    LibraryScanRow,
};
constexpr Rect fullPanel{0, 0, 1024, 768};
constexpr Rect railBox{944, 0, 64, 0};
const std::vector<std::string> dotRailTicks(5, ".");
constexpr float railThumbHeight = railBox.w;
constexpr float railThumbCenterInset = railThumbHeight / 2;
constexpr int keyColumns = 10;
constexpr Uint64 backHoldMs = 500;
constexpr Uint64 listRepeatDelayMs = 250;
constexpr Uint64 listRepeatIntervalMs = 75;
constexpr float queueLabelHold = .500f;
constexpr float queueLabelFlip = .120f;
constexpr float stageFadeSeconds = .060f;
constexpr float playheadFadeSeconds = .120f;
constexpr float progressPhaseSeconds = .080f;
constexpr float catalogTop = 92.f;
constexpr float catalogBottom = 752.f;
constexpr float catalogToolbarCardHeight = 88.f;
constexpr float catalogToolbarHeight = catalogToolbarCardHeight + 16.f;
constexpr float catalogHeaderEdge = 2.f;
constexpr float catalogGroupGap = 12.f;
constexpr float catalogPlaybackButtonWidth = 132.f;
constexpr float catalogInset = 4.f;
constexpr float catalogEndPadding = 16.f;
constexpr float listRowHeight = 116.f;
constexpr float songRowHeight = 92.f;
constexpr float listRowGap = 12.f;
constexpr float listTitleHeight = 44.f;
constexpr float listSubtitleHeight = 36.f;
constexpr float settingsLeft = 16.f;
constexpr float settingsWidth = 916.f;
constexpr float settingsLabelWidth = 226.f;
constexpr float settingsRowHeight = 76.f;
constexpr float settingsHeadingHeight = 42.f;
constexpr float settingsGroupGap = 14.f;
constexpr float brightnessTrackLeft = settingsLeft + settingsLabelWidth + 40.f;
constexpr float brightnessTrackWidth = settingsWidth - settingsLabelWidth - 80.f;
constexpr float sheetOptionPitch = 92.f;
constexpr float audioHeadingHeight = 58.f;
constexpr float audioActionWidth = 168.f;
constexpr float unpairActionWidth = 188.f;
constexpr float audioAboutHeight = settingsRowHeight;
constexpr float trailingGlyphPadding = 12.f;
constexpr float trailingGlyphGap = 4.f;
constexpr float buttonPressShrink = .06f;
constexpr float stickDeadZone = .25f;
constexpr int firstBluetoothRow = 1;
constexpr int audioHeaderSelection = -1;
using NoiseMode = BluetoothPairing::NoiseMode;
constexpr std::array noiseModes{NoiseMode::Off, NoiseMode::Transparency, NoiseMode::Cancellation};
constexpr std::array noiseLabels{"Off", "Transparency", "Noise Cancelling"};
constexpr int quickScanOption = 70, fullScanOption = 71, librarySyncOption = 72, reviewMissingOption = 73;
constexpr float syncPickerRowHeight = 78.f;
constexpr int firstWifiOption = 40;
constexpr std::array wifiLabels{"Off", "Off when BT connected", "On"};

std::string_view wifiRadioLabel(DeckUi::WifiRadioState state)
{
    using State = DeckUi::WifiRadioState;
    switch (state) {
    case State::Unavailable: return "Unavailable";
    case State::Updating: return "Switching…";
    case State::Off: return "Radio off";
    case State::On: return "Radio on";
    case State::Failed: return "Switch failed";
    }
    return {};
}

float scrollRailFraction(Rect rail, float y)
{
    return (y - rail.y - railThumbCenterInset) / (rail.h - railThumbHeight);
}

Rect centeredSheet(float height)
{
    return {62, even((fullPanel.h - height) / 2), 900, height};
}

constexpr float settingsRowOffset(int row)
{
    const int groupGaps = (row >= WifiRow) + (row >= SfxRow) + (row >= LidCloseRow) + (row >= LibraryScanRow);
    const int headings = row >= SfxRow ? 2 : 1;
    return row * settingsRowHeight + headings * settingsHeadingHeight + groupGaps * settingsGroupGap;
}

constexpr float settingsHeightForRow(int row)
{
    return settingsRowHeight + (row == LibraryScanRow ? settingsHeadingHeight : 0.f);
}

int lastSettingsRow()
{
    return mediaSupported() ? LibraryScanRow : LidCloseRow;
}

float settingsContentHeight()
{
    const int last = lastSettingsRow();
    return settingsRowOffset(last) + settingsHeightForRow(last);
}

float rowTextTop(Rect row, bool hasSubtitle)
{
    const float height = listTitleHeight + (hasSubtitle ? listSubtitleHeight : 0.f);
    return row.y + (row.h - height) / 2;
}

const KeyAsset* referenceKey(bool symbols, int position)
{
    for (const auto& key : keyAssets)
        if (key.symbols == symbols && key.row == position / keyColumns &&
            position % keyColumns >= key.column && position % keyColumns < key.column + key.span)
            return &key;
    return nullptr;
}

std::string twoDigits(int value)
{
    return (value < 10 ? "0" : "") + std::to_string(value);
}

std::string normalize(std::string_view value)
{
    const std::pair<std::string_view, std::string_view> folds[] = {
        {"ō", "o"}, {"Ō", "o"}, {"ū", "u"}, {"Ū", "u"}, {"é", "e"}, {"è", "e"}, {"ü", "u"}
    };
    std::string text(value);
    for (const auto& [from, to] : folds)
        for (size_t pos = text.find(from); pos != std::string::npos; pos = text.find(from, pos + to.size()))
            text.replace(pos, from.size(), to);
    for (char& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool matches(std::string_view text, std::string_view query)
{
    if (query.empty())
        return true;
    const auto normalized = normalize(text);
    if (normalized.find(query) != std::string::npos)
        return true;
    if (query.size() <= 2 || !std::ranges::all_of(query, [](unsigned char c) { return c < 128; }))
        return false;
    size_t next = 0;
    for (const char ch : normalized)
        if (ch == query[next] && ++next == query.size())
            return true;
    return false;
}

bool confirm(SDL_Keycode key)
{
    return key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_Z;
}

bool listDirection(SDL_Keycode key)
{
    return key == SDLK_UP || key == SDLK_DOWN || key == SDLK_LEFT || key == SDLK_RIGHT;
}

float expApproach(float current, float target, float dt, float duration)
{
    const float factor = 1.f - std::pow(.003f, dt / std::max(.01f, duration));
    const float next = std::lerp(current, target, std::clamp(factor, 0.f, 1.f));
    return std::abs(next - target) < .003f ? target : next;
}

void fillCardZone(Draw& d, Rect zone, Rect interior, float radius, Color fill)
{
    SDL_Rect previous{};
    const bool clipped = SDL_RenderClipEnabled(d.renderer) && SDL_GetRenderClipRect(d.renderer, &previous);
    if (clipped) {
        const Rect existing{static_cast<float>(previous.x), static_cast<float>(previous.y),
                            static_cast<float>(previous.w), static_cast<float>(previous.h)};
        Rect visible{};
        if (!SDL_GetRectIntersectionFloat(&zone, &existing, &visible))
            return;
        zone = visible;
    }
    d.clip(zone);
    d.round(interior, radius, fill);
    SDL_SetRenderClipRect(d.renderer, clipped ? &previous : nullptr);
}

void shadePressedZone(Draw& d, Rect zone, Rect interior, float radius, float amount)
{
    if (amount > 0.f)
        fillCardZone(d, zone, interior, radius, mix(d.p().card, d.p().raised, amount));
}
}

bool DeckUi::textInput() const { return input != Input::None; }
bool DeckUi::displaysOff() const { return lid || screenOff || poweredOff; }

std::optional<bool> DeckUi::desiredWifiEnabled() const
{
    if (wifiMode != WifiMode::OffWithBluetooth)
        return wifiMode == WifiMode::On;
    if (bluetoothConnected() || usingBluetoothOutput)
        return false;
    if (bluetooth.refreshingPaired())
        return std::nullopt;
    return true;
}
float DeckUi::backlight() const { return displaysOff() ? 0.f : .28f + .72f * brightnessLevels[brightness] / 100; }

int DeckUi::brightnessStep() const
{
    if (!screenBacklight.available())
        return brightness;
    const int percent = screenBacklight.percent();
    const auto closest = std::ranges::min_element(brightnessLevels, {}, [percent](int level) {
        return std::abs(level - percent);
    });
    return static_cast<int>(closest - brightnessLevels);
}

bool DeckUi::setBrightness(int step)
{
    step = std::clamp(step, 0, static_cast<int>(std::size(brightnessLevels)) - 1);
    if (screenBacklight.available())
        return screenBacklight.setPercent(brightnessLevels[step]);
    if (brightness == step)
        return false;
    brightness = step;
    return true;
}

std::string DeckUi::clockString() const
{
    const auto now = std::time(nullptr);
    int totalMin = 0;
    if (const auto* local = std::localtime(&now))
        totalMin = local->tm_hour * 60 + local->tm_min;
#if DECKDS_ENABLE_SET_CLOCK
    totalMin = ((totalMin + clockOffsetMinutes) % 1440 + 1440) % 1440;
#endif
    const int h24 = totalMin / 60;
    const int m = totalMin % 60;
    if (clock24h)
        return twoDigits(h24) + ":" + twoDigits(m);
    const bool pm = h24 >= 12;
    const int h12 = (h24 % 12 == 0) ? 12 : (h24 % 12);
    return std::to_string(h12) + ":" + twoDigits(m) + (pm ? " PM" : " AM");
}

std::string_view DeckUi::sleepMessage() const
{
    if (poweredOff) return "Powered off / press Power to start";
    if (lid) return "Lid closed / press Lid to reopen";
    if (screenOff) return "Screens off / press Power to wake";
    return {};
}

std::vector<DeckUi::SortSpec> DeckUi::sortSpecsFor(Tab which) const
{
    switch (which) {
    case Tab::Artists:
        return {
            {SortField::Name, "Name", "A → Z", "Z → A", true, true},
            {SortField::AlbumCount, "Album Count",
             "Fewest First", "Most First", false, false},
            {SortField::SongCount, "Song Count",
             "Fewest First", "Most First", false, false},
        };
    case Tab::Songs:
        return {
            {SortField::Added, "Added",
             "Oldest First", "Newest First", false, false},
            {SortField::Name, "Name", "A → Z", "Z → A", true, true},
            {SortField::Year, "Year",
             "Oldest First", "Newest First", false, false},
            {SortField::Artist, "Artist", "A → Z", "Z → A", true, true},
            {SortField::Album, "Album", "A → Z", "Z → A", true, true},
        };
    default:
        return {
            {SortField::Added, "Added",
             "Oldest First", "Newest First", false, false},
            {SortField::Name, "Name", "A → Z", "Z → A", true, true},
            {SortField::Year, "Year",
             "Oldest First", "Newest First", false, false},
            {SortField::Artist, "Artist", "A → Z", "Z → A", true, true},
        };
    }
}

DeckUi::SortSpec DeckUi::activeSortSpec() const
{
    const auto specs = sortSpecsFor(tab);
    for (const auto& s : specs)
        if (s.field == sortField)
            return s;
    return specs.front();
}

std::span<const DeckUi::Action> DeckUi::catalogTools() const
{
    static constexpr Action detail[]{Action::ListPlay, Action::ListShuffle, Action::DetailQueue};
    static constexpr Action search[]{Action::Search, Action::ClearSearch};
    static constexpr Action albums[]{Action::Search, Action::Grid, Action::Order, Action::ListShuffle, Action::ListPlay};
    static constexpr Action playlists[]{Action::Search, Action::NewPlaylist};
    static constexpr Action list[]{Action::Search, Action::Order, Action::ListShuffle, Action::ListPlay};
    if (!details.empty())
        return detail;
    if (tab == Tab::Deck || tab == Tab::Queue)
        return {};
    if (!query.empty() || input == Input::Search)
        return search;
    if (tab == Tab::Albums)
        return albums;
    if (tab == Tab::Playlists)
        return playlists;
    return list;
}

DeckUi::PlaybackScope DeckUi::catalogPlaybackScope() const
{
    PlaybackScope scope;
    if (details.empty()) {
        scope.source = tab;
        scope.filter = query;
        return scope;
    }
    const auto groupKey = [&](const Row& row) -> std::string_view {
        if (row.cover < 0)
            return row.title;
        const auto& track = player.tracks[row.cover];
        const auto id = row.source == Tab::Albums ? track.albumId : track.artistId;
        return id.empty() ? std::string_view(row.title) : id;
    };
    const auto& row = details.back().row;
    scope.source = row.source;
    scope.detail = true;
    scope.playlist = row.playlist;
    if (row.source != Tab::Playlists) {
        scope.group = groupKey(row);
        if (row.source == Tab::Albums && row.cover >= 0 && player.tracks[row.cover].albumId.empty())
            scope.albumArtist = player.tracks[row.cover].albumArtist;
        if (details.size() > 1 && details[details.size() - 2].row.source == Tab::Artists)
            scope.parentArtist = groupKey(details[details.size() - 2].row);
    }
    return scope;
}

bool DeckUi::playingRootCatalogScope() const
{
    return details.empty() && (player.track() || !player.queue.empty()) &&
           playbackScope == catalogPlaybackScope();
}

DeckUi::Action DeckUi::focusedCatalogTool() const
{
    if (!toolFocus)
        return Action::None;
    const auto tools = catalogTools();
    return tools.empty() ? Action::None : tools[std::clamp(toolSelection, 0, static_cast<int>(tools.size()) - 1)];
}

bool DeckUi::needsAnimationFrame() const
{
    const auto transitioning = [](float progress) { return progress > 0.f && progress < 1.f; };
    const auto meterMoving = [](const auto& levels) {
        return std::ranges::any_of(levels, [](float level) { return level > .005f; });
    };
    return player.playing || musicScan || musicSync || stageTime < 1.f || tabTime < 1.f ||
           tabContent != TabContent::Ready ||
           (tab == Tab::Queue && queueLabelTime < queueLabelHold + queueLabelFlip) ||
           (tab == Tab::Deck ? deckProgressTransition < 2.f || transitioning(waveformLoadProgress)
                            : deckProgressTransition > 0.f) ||
           transitioning(deckPlayheadOpacity) || transitioning(searchAnim) ||
           std::ranges::any_of(catBtnAnim, transitioning) || std::ranges::any_of(detailBtnAnim, transitioning) ||
           (keyboardHeight > 0.f && keyboardHeight < 280.f) ||
           scrollTime < 1.f || settingsScrollTime < 1.f ||
           (railToolbarHeight > 0.f && input != Input::Search) || railPopup > 0.f ||
           pressed || listPointer || settingsPointer || sheetListPointer || releaseTime > 0.f ||
           !heldKeyUi.empty() || heldVolumeKey != SDLK_UNKNOWN || nextListStep || seekDirection ||
           std::abs(analogX) > stickDeadZone || std::abs(analogY) > stickDeadZone ||
           (stage == TopView::Vu && (meterMoving(meter.needle) || meterMoving(meter.peak))) ||
           (stage == TopView::Spectrum && (meterMoving(meter.band) || meterMoving(meter.bandPeak)));
}

void DeckUi::update(double dt)
{
    const auto step = static_cast<float>(dt);
    if (powerDown && !poweredOff && (powerTime += dt) >= 3) {
        powerLong = poweredOff = true;
        screenOff = false;
        player.pause();
    }
    if (tab == Tab::Queue && tabContent == TabContent::Ready)
        rows();
    outputVolume.update();
    player.useSystemVolume(outputVolume.level().has_value());
    bool refreshBluetooth = false;
    if (outputVolume.managesOutput()) {
        const auto* output = outputVolume.defaultOutput();
        const bool bluetoothOutput = output && outputVolume.route() == OutputVolume::Route::Bluetooth;
        player.useBluetoothAudio(bluetoothOutput);
        const bool outputChanged = player.systemOutputChanged(output);
        const bool bluetoothOutputLost = usingBluetoothOutput && (!bluetoothOutput || outputChanged);
        refreshBluetooth = (usingBluetoothOutput || bluetoothOutput) && outputChanged;
        usingBluetoothOutput = bluetoothOutput;
        if (bluetoothOutputLost)
            player.pause();
        player.useSystemOutput(output);
    }
    if (heldVolumeKey != SDLK_UNKNOWN) {
        if (tab != Tab::Deck || sheet != Sheet::None || displaysOff() || showKeys || textInput()) {
            heldVolumeKey = SDLK_UNKNOWN;
        } else if (const auto now = SDL_GetTicks(); now >= nextVolumeStep) {
            adjustVolume(heldVolumeKey == SDLK_UP ? 5 : -5);
            nextVolumeStep = now + 75;
        }
    }
    if (nextListStep != 0) {
        if (tab == Tab::Deck || tabContent != TabContent::Ready || sheet != Sheet::None ||
            displaysOff() || showKeys || textInput() || !keypad) {
            nextListStep = 0;
        } else if (const auto now = SDL_GetTicks(); now >= nextListStep) {
            const auto focus = std::tuple{selection, toolFocus, toolSelection};
            libraryKey(heldListDirection);
            if (focus == std::tuple{selection, toolFocus, toolSelection}) {
                nextListStep = 0;
            } else {
                player.chime("tick");
                nextListStep = now + listRepeatIntervalMs;
            }
        }
    }
    if (const auto removedIndex = player.update())
        followQueuePlaybackChange(*removedIndex);
    const bool scrubbing = pressed && pressed->action == Action::Scrub && player.track();
    const bool showPlayhead = player.playing || scrubbing;
    const float playheadStep = step / playheadFadeSeconds;
    deckPlayheadOpacity = std::clamp(deckPlayheadOpacity + (showPlayhead ? playheadStep : -playheadStep), 0.f, 1.f);
    const auto deviceCount = bluetooth.devices().size();
    const auto* selectedDevice = sheet == Sheet::Output ? audioDevice(sheetSelection) : nullptr;
    const std::string selectedId = selectedDevice ? selectedDevice->id : std::string{};
    const bool selectedNoise = sheet == Sheet::Output && sheetSelection == audioOutputRows();
    bluetooth.update(dt);
    if (refreshBluetooth && !bluetooth.busy() &&
        bluetooth.state() != BluetoothPairing::State::Searching)
        bluetooth.refreshPaired();
    if (sheet == Sheet::Output && bluetooth.devices().size() < deviceCount) {
        // Removing a device can shift the row captured by an input that is still held.
        const auto deviceAction = [](Action action, int row) {
            return row >= firstBluetoothRow && (action == Action::Option || action == Action::BluetoothUnpair);
        };
        if (pressed && deviceAction(pressed->action, pressed->data))
            pressed.reset();
        std::erase_if(heldKeyUi, [&](const auto& entry) {
            if (!deviceAction(entry.second.first, entry.second.second))
                return false;
            heldKeys.erase(entry.first);
            return true;
        });
    }
    if (sheet == Sheet::Output) {
        bool selectionChanged = selectedNoise && sheetSelection != audioOutputRows();
        if (selectedNoise)
            sheetSelection = audioOutputRows();
        if (!selectedId.empty()) {
            const auto& devices = bluetooth.devices();
            const auto device = std::ranges::find(devices, selectedId, &BluetoothPairing::Device::id);
            if (device != devices.end()) {
                const auto row = firstBluetoothRow + static_cast<int>(device - devices.begin());
                selectionChanged = row != sheetSelection;
                sheetSelection = row;
            } else {
                sheetSelection = std::min(sheetSelection, audioOutputRows() - 1);
                selectionChanged = true;
            }
        }
        const auto* accessory = audioSettingsDevice();
        if (sheetSelection == audioOutputRows() && (!accessory || !accessory->airPods->noise)) {
            --sheetSelection;
            selectionChanged = true;
        }
        if (selectionChanged && keypad)
            revealAudioOutputRow();
    }
    if (!displaysOff())
        rowMarqueeTime += step;
    const auto showing = [&](TopView view) {
        return stage == view || (stageTime < 1.f && outgoingStage == view);
    };
    if (!displaysOff() && (showing(TopView::Vu) || showing(TopView::Spectrum)))
        meter.update(player, dt, showing(TopView::Spectrum));
    stageTime = std::min(1.f, stageTime + step / stageFadeSeconds);
    tabTime = std::min(1.f, tabTime + step / .22f);
    if (tab == Tab::Queue)
        queueLabelTime = std::min(queueLabelHold + queueLabelFlip, queueLabelTime + step);
    const int visualTab = tabSliding ? slideTab : static_cast<int>(tab);
    for (int i = 0; i < 6; ++i)
        tabWidths[i] = std::lerp(tabStart[i], i == visualTab ? tabActiveWidth : tabInactiveWidth, smooth(tabTime));

    if (tabSliding && tabSlideMoved && !tabSlideCommitted) {
        tabSlideDwell += step;
        if (tabSlideDwell >= .18f) {
            tabSlideCommitted = true;
            setTab(slideTab, true);
            player.chime("deck", true);
        }
    }

    const float progressStep = step / progressPhaseSeconds;
    const auto* track = player.track();
    if (track)
        lastPlayheadProgress = player.progress();
    const bool local = track && !track->path.empty();
    const std::string_view waveformKey = !track ? std::string_view{} : local ? track->visualKey : track->id;
    const bool waveformChanged = waveformKey != waveformTrackKey;
    if (waveformChanged) {
        waveformTrackKey = waveformKey;
        deckWaveform.reset();
        detailTags.reset();
        titleMarqueeTime = 0.f;
    } else if (track && !displaysOff()) {
        titleMarqueeTime += step;
    }
    const bool waveformWasReady = !waveformChanged && (!local || deckWaveform.has_value());
    if (!displaysOff()) {
        if (local && !track->missing && !deckWaveform)
            deckWaveform = cachedWaveform(track->visualKey, track->path);
        if (local && !track->missing && !detailTags && showing(TopView::Details))
            detailTags = cachedTrackDetailTags(track->visualKey, track->path);
        if (player.hasMediaLibrary()) {
            const auto waveformSource = [&](int index) -> WaveformSource {
                if (index < 0 || index >= static_cast<int>(player.tracks.size()))
                    return {};
                const auto& neighbor = player.tracks[index];
                if (neighbor.path.empty() || neighbor.missing || neighbor.visualKey == waveformKey)
                    return {};
                return {neighbor.visualKey, neighbor.path};
            };
            prefetchWaveforms(waveformSource(player.queue.empty() ? -1 : player.queue.front()),
                              waveformSource(player.history.empty() ? -1 : player.history.back()));
        }
    }

    if (tab == Tab::Deck) {
        const float slideRemaining = std::max(0.f, 1.f - deckProgressTransition) * progressPhaseSeconds;
        deckProgressTransition = std::min(2.f, deckProgressTransition + progressStep);
        const float timeAfterSlide = std::max(0.f, step - slideRemaining);
        if (!waveformWasReady)
            waveformLoadProgress = 0.f;
        else
            waveformLoadProgress = std::min(1.f, waveformLoadProgress + timeAfterSlide / progressPhaseSeconds);
    } else {
        deckProgressTransition = std::max(0.f, std::min(1.f, deckProgressTransition) - progressStep);
        waveformLoadProgress = (!local || deckWaveform) ? 1.f : 0.f;
    }

    const bool fullSearch = !query.empty() || input == Input::Search;
    searchAnim = expApproach(searchAnim, fullSearch ? 1.f : 0.f, step, .22f);

    const auto focusedTool = focusedCatalogTool();
    constexpr Action rootPlayback[]{Action::ListShuffle, Action::ListPlay};
    for (int i = 0; i < 2; ++i) {
        const bool expand = details.empty() && focusedTool == rootPlayback[i];
        catBtnAnim[i] = expApproach(catBtnAnim[i], expand ? 1.f : 0.f, step, .24f);
    }
    for (int i = 0; i < 3; ++i) {
        const bool expand = !details.empty() && focusedTool == catalogTools()[i];
        detailBtnAnim[i] = expApproach(detailBtnAnim[i], expand ? 1.f : 0.f, step, .24f);
    }

    const float keyTarget = textInput() ? 280.f : 0.f;
    keyboardHeight = expApproach(keyboardHeight, keyTarget, step, .20f);
    if (std::abs(keyboardHeight - keyTarget) < .5f)
        keyboardHeight = keyTarget;

    if (scrollTime < 1) {
        scrollTime = std::min(1.f, scrollTime + step / .20f);
        scroll = std::lerp(scrollFrom, scrollTarget, smooth(scrollTime));
    }
    if (settleToolbarAfterWheel && scrollTime >= 1.f) {
        settleToolbarAfterWheel = false;
        settleCatalogToolbar();
    }
    if (railToolbarHeight > 0.f && !listPointer && input != Input::Search &&
        (!pressed || pressed->action != Action::Rail)) {
        railToolbarHeight = std::max(0.f, railToolbarHeight - step * catalogToolbarHeight / .20f);
    }
    if (settingsScrollTime < 1) {
        settingsScrollTime = std::min(1.f, settingsScrollTime + step / .20f);
        settingsScroll = std::lerp(settingsScrollFrom, settingsScrollTarget, smooth(settingsScrollTime));
    }

    railPopup = std::max(0.f, railPopup - step);
    releaseTime = std::max(0.f, releaseTime - step);
    if (!heldKeyUi.empty())
        keyPressTime += step;
    else
        keyPressTime = 0;

    if (pressed) {
        pressTime += step;
        if ((pressed->action == Action::Previous || pressed->action == Action::Next) && pressTime >= .32f) {
            held = true;
            player.seekSeconds((pressed->action == Action::Previous ? -1 : 1) * step * 16);
        }
    }
    if (seekDirection != 0) {
        seekHold += step;
        if (seekHold >= .32f)
            player.seekSeconds(seekDirection * step * 16);
    }
    if (std::abs(analogX) > stickDeadZone && tab == Tab::Deck && sheet == Sheet::None && !displaysOff())
        player.seekSeconds(analogX * step * 20);
    scrollWithStick(step);
}

namespace {
std::string scanCount(size_t number)
{
    auto text = std::to_string(number);
    for (auto i = text.size(); i > 3; i -= 3)
        text.insert(i - 3, 1, ',');
    return text;
}

int scanPercent(size_t checked, size_t total)
{
    return total ? static_cast<int>(std::min(99.0, 100.0 * checked / total)) : 0;
}
}

void DeckUi::MusicScan::draw(Draw& d, Rect area, Size titleSize, Size percentSize) const
{
    constexpr std::string_view labels[] = {"Scanning.", "Scanning..", "Scanning..."};
    const auto phase = (SDL_GetTicks() - started) / 300 % std::size(labels);
    const float width = d.textWidth(labels[2], titleSize, Face::Mono, true);
    const float center = area.x + area.w / 2;
    const float row = area.h / 3;
    d.label(labels[phase], {center - width / 2, area.y, width, row},
            titleSize, d.p().text, Face::Mono, Align::Left, true);
    const int percent = scanPercent(checked, total);
    const float percentWidth = d.textWidth("99%", percentSize, Face::Mono, true);
    d.label(std::to_string(percent) + "%", {center - percentWidth / 2, area.y + row, percentWidth, row},
            percentSize, d.p().dim, Face::Mono, Align::Right, true);

    const float slashWidth = d.textWidth("/", percentSize, Face::Mono);
    const float gap = slashWidth / 4;
    const float column = (area.w - slashWidth) / 2 - gap;
    auto doneLabel = scanCount(checked);
    auto totalLabel = total ? scanCount(total) : "?";
    if (d.textWidth(totalLabel, percentSize, Face::Mono) > column) {
        doneLabel = std::to_string(checked);
        totalLabel = std::to_string(total);
    }
    const float y = area.y + 2 * row;
    d.label(doneLabel, {area.x, y, column, row}, percentSize, d.p().dim, Face::Mono, Align::Right);
    d.label("/", {center - slashWidth / 2, y, slashWidth, row}, percentSize, d.p().dim, Face::Mono);
    d.label(totalLabel, {center + slashWidth / 2 + gap, y, column, row},
            percentSize, d.p().dim, Face::Mono);
}

static void drawLibraryStatus(Draw& d, Rect area, std::string_view label, size_t checked, size_t total, Uint64 started)
{
    const int percent = scanPercent(checked, total);
    const std::string count = scanCount(checked) + " / " + (total ? scanCount(total) : "?");
    const auto dots = (SDL_GetTicks() - started) / 300 % 3 + 1;
    const float right = area.x + area.w;
    const float statusX = right - 446.f;
    d.label(std::string(label) + std::string(dots, '.'), {statusX, area.y, 152, area.h},
            Size::Sub, d.p().dim, Face::Mono);
    d.label(std::to_string(percent) + "%", {statusX + 154, area.y, 54, area.h}, Size::Sub,
            d.p().accent, Face::Mono, Align::Right, true);
    d.label(count, {statusX + 225, area.y, 221, area.h}, Size::Sub, d.p().dim, Face::Mono, Align::Right);
}

void DeckUi::upper(Draw& d, SDL_Texture* fadeLayer)
{
    d.theme = theme;
    d.accentIndex = currentAccent();
    if (displaysOff()) {
        d.clear(color(0x000000));
        return;
    }
    const float progressSlide = std::min(1.f, deckProgressTransition);
    const auto volume = volumeState();
    const float outputLevel = volume.silent() ? 0.f : volume.percent / 100.f;
    float titleOpacity = stage == TopView::Details ? 0.f : 1.f;
    if (stageTime < 1 && fadeLayer && stage != outgoingStage) {
        auto* target = SDL_GetRenderTarget(d.renderer);
        SDL_SetRenderTarget(d.renderer, fadeLayer);
        drawStage(d, player, meter, stage, progressSlide, outputLevel, detailTags);
        SDL_SetRenderTarget(d.renderer, target);
        drawStage(d, player, meter, outgoingStage, progressSlide, outputLevel, detailTags);
        const float fade = stageTime * stageTime * (3 - 2 * stageTime);
        d.texture(fadeLayer, fullPanel, fade);
        titleOpacity = std::lerp(outgoingStage == TopView::Details ? 0.f : 1.f, titleOpacity, fade);
    } else {
        drawStage(d, player, meter, stage, progressSlide, outputLevel, detailTags);
    }
    std::optional<float> syncPhase;
    const auto* current = player.track();
    const bool preparingWaveform = current && !current->path.empty() && !current->missing &&
                                   !deckWaveform;
    if (musicScan || musicSync || preparingWaveform) {
        constexpr Uint64 rotationMs = 1200;
        syncPhase = static_cast<float>(SDL_GetTicks() % rotationMs) / rotationMs;
    }
    const auto& devices = bluetooth.devices();
    const auto activeDevice = std::ranges::find_if(devices, [&](const auto& device) {
        return usesBluetoothOutput(device);
    });
    const auto bluetoothBattery = activeDevice != devices.end() ? activeDevice->batteryPercent : std::nullopt;
    drawTopChrome(d, player, titleOpacity, clockString(), batteryPercent, batteryCharging, wifiConnected, bluetoothConnected(),
                  bluetoothBattery, syncPhase, progressSlide, titleMarqueeTime);
    if (!screenBacklight.available())
        d.rect(fullPanel, alpha(color(0x000000), 1 - backlight()));
}

void DeckUi::lower(Draw& d)
{
    d.theme = theme;
    d.accentIndex = currentAccent();
    hits.clear();
    if (displaysOff()) {
        d.clear(color(0x000000));
        return;
    }
    d.clear(d.p().bg);
    if (sheet == Sheet::Settings || sheet == Sheet::Output)
        settingsTabBar(d);
    else
        tabs(d);
    if (sheet == Sheet::Settings) {
        settingsUi(d);
    } else if (sheet == Sheet::Output) {
        audioOutputUi(d);
    } else if (tab == Tab::Deck) {
        transport(d);
    } else if (tabContent == TabContent::ShowTabs) {
        tabContent = TabContent::PrepareList;
    } else {
        if (tabContent == TabContent::PrepareList)
            restoreTabList();
        catalog(d);
        if (keyboardHeight > 1 && sheet == Sheet::None)
            keypadUi(d);
    }
    if (sheet != Sheet::None && sheet != Sheet::Settings && sheet != Sheet::Output)
        overlay(d);
    if (!screenBacklight.available())
        d.rect(fullPanel, alpha(color(0x000000), 1 - backlight()));
}

bool DeckUi::Hit::contains(float x, float y) const
{
    if (!inside(box, x, y))
        return false;
    if (action != Action::TabStep)
        return true;

    const bool left = data < 0;
    const float edge = left ? tabBarFrame.x : tabBarFrame.x + tabBarFrame.w;
    if (left ? x < edge : x >= edge)
        return true;
    const float dx = tabBarRadius - std::abs(x - edge);
    const float dy = y - (tabBarHeight - tabBarRadius);
    return dy > 0.f && dx * dx + dy * dy > tabBarRadius * tabBarRadius;
}

void DeckUi::hit(Rect r, Action action, int data)
{
    if (hitClip) {
        SDL_FRect visible{};
        if (!SDL_GetRectIntersectionFloat(&*hitClip, &r, &visible))
            return;
        r = visible;
    }
    hits.push_back({r, action, data});
}

bool DeckUi::isUiHeld(Action action, int data) const
{
    for (const auto& [k, pair] : heldKeyUi) {
        (void)k;
        if (pair.first == action && pair.second == data)
            return true;
    }
    return false;
}

float DeckUi::activePressAmount(Action action, int data, std::optional<Rect> checkBox) const
{
    const bool ptrDown = pressed && pressed->action == action && pressed->data == data && !dragging &&
                         (!checkBox || inside(*checkBox, pressed->box.x + pressed->box.w / 2,
                                              pressed->box.y + pressed->box.h / 2));
    if (ptrDown)
        return smooth(pressTime / .09f);
    if (isUiHeld(action, data))
        return smooth(keyPressTime / .09f);
    if (lastAction == action && lastData == data && releaseTime > 0)
        return releaseTime / .11f;
    return 0.f;
}

void DeckUi::button(Draw& d, Rect r, Action action, int value, std::string_view glyph,
                    std::string_view text, bool focus, bool hero, int iconSize,
                    std::optional<Color> background, std::optional<Color> ink, int vfdSize, int corner, bool marker,
                    Size labelSize, Align glyphAlign)
{
    const auto& p = d.p();
    const bool enabled = action != Action::None;
    if (enabled)
        hit(r, action, value);
    const bool down = enabled && ((pressed && pressed->action == action && pressed->data == value && !dragging &&
                                   inside(r, pressed->box.x + pressed->box.w / 2, pressed->box.y + pressed->box.h / 2)) ||
                                  isUiHeld(action, value));
    const float amount = enabled ? activePressAmount(action, value, r) : 0.f;
    const float radius = d.vfd() ? 2 : corner;
    const float scale = 1 - buttonPressShrink * amount;
    const float dx = even((1 - scale) * r.w / 2);
    const float dy = even((1 - scale) * r.h / 2);
    r = {r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy};
    Color fill = background.value_or(hero ? p.raised : p.card);
    if (down)
        fill = mix(fill, p.raised, .55f);
    if (focus || amount > .01f)
        d.strokeRound(inset(r, -4), radius + 4, p.soft, 4);
    if (fill.a || focus || down)
        d.frame(r, radius, fill.a ? fill : p.elevated, focus || down ? p.accent : p.strong, focus ? 4 : 2);
    const auto foreground = ink.value_or(hero ? p.accent : p.text);
    if (glyphAlign == Align::Right && !text.empty()) {
        const float iconX = r.x + r.w - trailingGlyphPadding - iconSize;
        const float margin = trailingGlyphPadding + iconSize + trailingGlyphGap;
        d.label(text, {r.x + margin, r.y, r.w - 2 * margin, r.h},
                labelSize, foreground, Face::Display, Align::Center, true, true);
        if (!glyph.empty())
            d.icon(glyph, {iconX, r.y + even((r.h - iconSize) / 2), static_cast<float>(iconSize),
                           static_cast<float>(iconSize)}, foreground, vfdSize);
    } else if (!glyph.empty()) {
        if (text.empty()) {
            const float x = r.x + even((r.w - iconSize) / 2);
            const float y = r.y + even((r.h - iconSize) / 2);
            d.icon(glyph, {x, y, static_cast<float>(iconSize), static_cast<float>(iconSize)}, foreground, vfdSize);
        } else if (r.w >= 120) {
            const float textW = std::min(d.textWidth(text, labelSize, Face::Display, true), r.w - iconSize - 26);
            const float x = r.x + even((r.w - iconSize - 8 - textW) / 2);
            d.icon(glyph, {x, r.y + even((r.h - iconSize) / 2), static_cast<float>(iconSize),
                           static_cast<float>(iconSize)}, foreground, vfdSize);
            d.label(text, {x + iconSize + 8, r.y, textW, r.h},
                    labelSize, foreground, Face::Display, Align::Left, true);
        } else {
            const float x = r.x + even((r.w - iconSize) / 2);
            d.icon(glyph, {x, r.y + even((r.h - iconSize) / 2), static_cast<float>(iconSize),
                           static_cast<float>(iconSize)}, foreground, vfdSize);
        }
    } else {
        d.label(text, inset(r, 4), labelSize, foreground, Face::Display, Align::Center, true);
    }
    if (hero)
        d.round({r.x + even((r.w - 56) / 2), r.y + r.h - 20, 56, 4}, 2, alpha(p.accent, .85f));
    if (marker)
        d.circle(r.x + even(r.w / 2), r.y + r.h - 16, 4, p.text);
}

void DeckUi::tabs(Draw& d)
{
    const auto& p = d.p();
    constexpr float edge = 2.f;
    constexpr float panelHeight = tabBarHeight - edge;
    constexpr float right = tabBarFrame.x + tabBarFrame.w;
    constexpr Rect leftZone{0, 0, tabBarFrame.x + tabBarRadius, tabBarHeight};
    constexpr Rect rightZone{right - tabBarRadius, 0, fullPanel.w - right + tabBarRadius, tabBarHeight};
    const auto interior = inset(tabBarFrame, edge);
    const auto paintEdgeGlow = [&](Rect box, int direction) {
        const bool down = (pressed && pressed->action == Action::TabStep && pressed->data == direction) ||
                          isUiHeld(Action::TabStep, direction);
        const float amount = down ? 1.f : activePressAmount(Action::TabStep, direction, box);
        if (amount > 0.f) {
            const float x = direction < 0 ? tabBarFrame.x : right;
            d.glow(x, box.y, {tabBarRadius * 1.5f, box.h},
                   alpha(p.accent, .76f * amount), alpha(p.accent, .36f * amount));
        }
    };
    paintEdgeGlow(leftZone, -1);
    paintEdgeGlow(rightZone, 1);
    d.round(tabBarFrame, tabBarRadius, p.border);
    d.round(interior, tabBarRadius - edge, p.elevated);

    const int visualTab = tabSliding ? slideTab : static_cast<int>(tab);
    constexpr float iconSize = 32.f;
    constexpr float iconGap = 8.f;
    float x = tabBarFrame.x;
    for (int i = 0; i < 6; ++i) {
        const float left = even(x);
        x += tabWidths[i];
        const float width = (i == 5 ? right : even(x)) - left;
        const Rect box{left, 0, width, tabBarHeight};
        tabRects[i] = box;
        hit(box, Action::Tab, i);
        const Rect face{left, 0, width, panelHeight};
        const bool isActive = i == visualTab;
        if (isActive) {
            const std::string_view tabLabel = tabNames[i];
            fillCardZone(d, face, interior, tabBarRadius - edge, tabSliding ? p.raised : p.card);
            const float nameW = std::min(d.textWidth(tabLabel, Size::Sub, Face::Display, true), face.w - 60);
            const bool showText = face.w >= 170;
            const bool queueTab = i == static_cast<int>(Tab::Queue) && tab == Tab::Queue;
            const float flip = queueTab ? std::clamp((queueLabelTime - queueLabelHold) / queueLabelFlip, 0.f, 1.f) : 0.f;
            const bool showCount = flip >= .5f;
            std::string remaining;
            float countW = nameW;
            if (flip > 0.f) {
                remaining = std::to_string(player.queue.size());
                countW = std::min(d.textWidth(remaining, Size::Sub, Face::Display, true), face.w - 60);
            }
            const float textW = std::lerp(nameW, countW, smooth(flip));
            const float ix = face.x + even((face.w - (showText ? iconSize + iconGap + textW : iconSize)) / 2);
            d.icon(tabIcons[i], {ix, face.y + (face.h - iconSize) / 2, iconSize, iconSize}, p.accent);
            if (showText) {
                const float fade = std::clamp((face.w - 170.f) / 70.f, 0.f, 1.f);
                const float textX = ix + iconSize + iconGap;
                float y = face.y;
                float verticalScale = 1.f;
                if (flip > 0.f && flip < 1.f) {
                    const float angle = flip * std::numbers::pi_v<float>;
                    // The old face rotates up and the new face rises from below.
                    y += (showCount ? 8.f : -8.f) * std::sin(angle);
                    verticalScale = std::abs(std::cos(angle));
                }
                const std::string_view label = showCount ? std::string_view(remaining) : tabLabel;
                d.label(label, {textX, y, (showCount ? countW : nameW) + 4, face.h}, Size::Sub,
                        alpha(p.text, fade), Face::Display, Align::Left, true, false, 0, -1.f, verticalScale);
            }
        } else {
            d.icon(tabIcons[i], {face.x + even((face.w - iconSize) / 2), face.y + (face.h - iconSize) / 2,
                               iconSize, iconSize}, p.dim);
        }
    }
    for (size_t i = 1; i < tabRects.size(); ++i)
        d.rect({tabRects[i].x - edge / 2, 0, edge, panelHeight}, p.border);
    hit(leftZone, Action::TabStep, -1);
    hit(rightZone, Action::TabStep, 1);
}

void DeckUi::transport(Draw& d)
{
    const auto& p = d.p();
    const auto* track = player.track();

    constexpr float frameEdge = 2.f;
    constexpr float shortcutStart = 784.f;
    constexpr float headerPadding = 20.f;
    const auto cardInterior = inset(deckPlaybackCard, frameEdge);
    const float playbackRadius = d.vfd() ? 2.f : 16.f;
    const float interiorRadius = playbackRadius - frameEdge;
    const auto pressZone = [&](Rect zone, Rect interior, Action action, int data = 0) {
        if (action == Action::None)
            return 0.f;
        hit(zone, action, data);
        const bool down = (pressed && pressed->action == action && pressed->data == data && !dragging) ||
                          isUiHeld(action, data);
        const float amount = activePressAmount(action, data, zone);
        shadePressedZone(d, zone, interior, interiorRadius, down ? 1.f : amount);
        return amount;
    };
    const auto groupDivider = [&](Rect interior, float x) {
        d.rect({x - frameEdge / 2, interior.y, frameEdge, interior.h}, p.border);
    };
    const auto groupButton = [&](Rect zone, Rect interior, Action action, int data, std::string_view glyph,
                                 float iconSide, int pixelSize, Color ink, bool marker = false) {
        const float amount = pressZone(zone, interior, action, data);
        const float x = zone.x + even((zone.w - iconSide) / 2);
        const float y = zone.y + even((zone.h - iconSide) / 2);
        d.icon(glyph, {x, y, iconSide, iconSide}, mix(ink, p.accent, amount), pixelSize);
        if (marker)
            d.circle(zone.x + even(zone.w / 2), zone.y + zone.h - 16, 4, p.text);
    };

    d.frame(deckPlaybackCard, playbackRadius, p.card, p.border, frameEdge);
    const std::string elapsed = timecode(player.seconds);
    const std::string duration = timecode(track ? track->duration : 0);
    const std::string total = "/ " + duration;
    const float elapsedW = even(2 + std::max(d.textWidth(elapsed, Size::Body, Face::Mono, true),
                                             d.textWidth(duration, Size::Body, Face::Mono, true)));
    const float totalW = even(2 + d.textWidth(total, Size::Body, Face::Mono, true));
    const float totalX = shortcutStart - frameEdge / 2 - headerPadding - totalW;
    const float elapsedX = totalX - 12 - elapsedW;
    const float titleX = cardInterior.x + headerPadding;
    if (track)
        d.label(track->title, {titleX, 108, elapsedX - titleX - 12, 48}, Size::Body, p.text,
                Face::Display, Align::Left, true, true);
    else if (!mediaStatus.empty() || player.activeLibrarySize() == 0)
        d.label(mediaStatus.empty() ? std::string_view(noMediaFile) : std::string_view(mediaStatus),
                {titleX, 108, elapsedX - titleX - 12, 48}, Size::Body, p.muted,
                Face::Display, Align::Left, true, true);
    d.label(elapsed, {elapsedX, 108, elapsedW, 48}, Size::Body, p.accent, Face::Mono, Align::Right, true);
    d.label(total, {totalX, 108, totalW, 48}, Size::Body, p.muted, Face::Mono, Align::Right, true);
    const auto shortcutButton = [&](Rect r, Action act, int data, std::string_view glyph, std::string_view keycap,
                                    float keycapWidth) {
        const float amount = pressZone(r, cardInterior, act, data);
        const float dx = even(.06f * amount * r.w / 2);
        const float dy = even(.06f * amount * r.h / 2);
        r = {r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy};
        constexpr float gap = 8;
        constexpr float keycapHeight = 26;
        const float size = d.vfd() ? 32.f : 24.f;
        const float contentWidth = size + gap + keycapWidth;
        const float x = r.x + (r.w - contentWidth) / 2;
        d.icon(glyph, {x, r.y + (r.h - size) / 2, size, size}, mix(p.text, p.accent, amount), 32);
        const Rect keycapBox{x + size + gap, r.y + (r.h - keycapHeight) / 2, keycapWidth, keycapHeight};
        if (keycap == "LB1") {
            d.strokeRound(inset(keycapBox, 1), 6, p.dim, 2);
            d.label(keycap, keycapBox, Size::Caption, p.dim, Face::Mono, Align::Center, true);
        } else {
            d.icon(keycap, keycapBox, p.dim, 0);
        }
    };
    const float headerHeight = deckWave.y - cardInterior.y;
    const float shortcutWidth = (cardInterior.x + cardInterior.w - shortcutStart) / 2;
    const Rect contextZone{shortcutStart, cardInterior.y, shortcutWidth, headerHeight};
    const Rect settingsZone{shortcutStart + shortcutWidth, cardInterior.y, shortcutWidth, headerHeight};
    shortcutButton(contextZone, Action::Context, player.current, "more", "keycap-y", 26);
    shortcutButton(settingsZone, Action::Settings, 0, "settings", "LB1", 46);
    d.rect({contextZone.x - 1, contextZone.y, 2, contextZone.h}, p.border);
    d.rect({settingsZone.x - 1, settingsZone.y, 2, settingsZone.h}, p.border);

    d.rect({cardInterior.x, deckWave.y, cardInterior.w, deckWave.h}, p.bg);
    d.rect({cardInterior.x, deckWave.y, cardInterior.w, frameEdge}, p.border);
    d.rect({cardInterior.x, deckTransportTop - frameEdge, cardInterior.w, frameEdge}, p.border);

    const auto signalArea = inset(deckWave, frameEdge);
    drawWaveform(d, player, deckWaveform, signalArea, smooth(deckProgressTransition - 1.f),
                 smooth(waveformLoadProgress), deckPlayheadOpacity, lastPlayheadProgress);
    hit(deckWave, Action::Scrub);

    constexpr Rect playbackGroup{deckPlaybackCard.x, deckTransportTop, deckPlaybackCard.w,
                                 deckPlaybackCard.y + deckPlaybackCard.h - deckTransportTop};
    constexpr float sideWidth = 184.f;
    constexpr float playWidth = playbackGroup.w - 3 * sideWidth;
    constexpr Rect previousZone{playbackGroup.x, playbackGroup.y, sideWidth, playbackGroup.h};
    constexpr Rect playZone{previousZone.x + previousZone.w, playbackGroup.y, playWidth, playbackGroup.h};
    constexpr Rect nextZone{playZone.x + playZone.w, playbackGroup.y, sideWidth, playbackGroup.h};
    constexpr Rect starZone{nextZone.x + nextZone.w, playbackGroup.y, sideWidth, playbackGroup.h};
    const Rect playbackInterior{cardInterior.x, playbackGroup.y, cardInterior.w, playbackGroup.h - frameEdge};
    groupButton(previousZone, cardInterior, Action::Previous, 0, "prev", 48, 48, p.text);
    groupButton(playZone, cardInterior, Action::Play, 0, player.playing ? "pause" : "play", 56, 64, p.accent);
    groupButton(nextZone, cardInterior, Action::Next, 0, "next", 48, 48, p.text);
    groupButton(starZone, cardInterior, Action::Star, player.current,
                track && player.stars[player.current] ? "star-filled" : "star", 48, 48, p.text);
    for (const auto zone : {playZone, nextZone, starZone})
        groupDivider(playbackInterior, zone.x);

    const auto volumeInterior = inset(volumeGroup, frameEdge);
    d.frame(volumeGroup, playbackRadius, p.card, p.border, frameEdge);
    const auto volumeButton = [&](Rect zone, Action action, std::string_view glyph) {
        const float amount = pressZone(zone, volumeInterior, action);
        constexpr float iconSide = 36;
        float x = zone.x + even((zone.w - iconSide) / 2);
        float y = zone.y + even((zone.h - iconSide) / 2);
        if (action == Action::Mute) {
            x -= d.vfd() ? 1.f : 2.5f;
            y -= d.vfd() ? 0.f : 1.f;
        }
        const auto tint = mix(p.text, p.accent, amount);
        d.icon(glyph, {x, y, iconSide, iconSide}, tint, 32);
    };

    const auto volume = volumeState();
    const bool isMuted = volume.silent();
    volumeButton({volumeGroup.x, volumeGroup.y, volumeGroup.h, volumeGroup.h},
                 Action::Mute, isMuted ? "speaker-mute" : "speaker");
    const auto route = audioRoute();
    const auto outputIcon = route == OutputVolume::Route::Bluetooth ? "bluetooth"
                          : route == OutputVolume::Route::Headphone ? "headphones" : "audio-output";
    volumeButton({volumeZone.x + volumeZone.w, volumeGroup.y, volumeGroup.h, volumeGroup.h},
                 Action::Output, outputIcon);
    groupDivider(volumeInterior, volumeZone.x);
    groupDivider(volumeInterior, volumeZone.x + volumeZone.w);

    const int effVol = isMuted ? 0 : volume.percent;
    const float filled = even(volumeTrack.w * effVol / 100.f);
    const float railRadius = d.vfd() ? 2 : volumeTrack.h / 2;
    d.round(volumeTrack, railRadius, p.border);
    d.round({volumeTrack.x, volumeTrack.y, filled, volumeTrack.h}, railRadius, p.dim);
    hit(volumeZone, Action::Volume);

    constexpr Rect quickGroup{16, 646, 992, 104};
    const auto quickInterior = inset(quickGroup, frameEdge);
    const auto quickZone = [&](int index) {
        constexpr float width = quickGroup.w / 4;
        return Rect{quickGroup.x + index * width, quickGroup.y, width, quickGroup.h};
    };
    d.frame(quickGroup, playbackRadius, p.card, p.border, frameEdge);
    constexpr int quickIconSize = 48;
    const auto stageZone = quickZone(0);
    groupButton(stageZone, quickInterior, Action::Stage, 0, stageIcons[static_cast<size_t>(stage)],
                quickIconSize, quickIconSize, p.text);
    d.icon("keycap-x", {stageZone.x + stageZone.w - 34, stageZone.y + 8, 26, 26}, p.dim, 0);
    groupButton(quickZone(1), quickInterior, Action::Shuffle, 0, "shuffle",
                quickIconSize, quickIconSize, player.shuffle ? p.text : p.muted, player.shuffle);
    groupButton(quickZone(2), quickInterior, Action::Repeat, 0, player.repeat == 2 ? "repeat-one" : "repeat",
                quickIconSize, quickIconSize, player.repeat ? p.text : p.muted, player.repeat != 0);
    groupButton(quickZone(3), quickInterior, Action::Album, player.current, "goto-album",
                quickIconSize, quickIconSize, p.dim);
    for (int i = 1; i < 4; ++i)
        groupDivider(quickInterior, quickZone(i).x);
}

DeckUi::RootCatalog* DeckUi::rootCatalog() const
{
    if (!details.empty() || !query.empty())
        return nullptr;
    switch (tab) {
    case Tab::Albums: return &rootCatalogs[0];
    case Tab::Artists: return &rootCatalogs[1];
    case Tab::Songs: return &rootCatalogs[2];
    default: return nullptr;
    }
}

bool DeckUi::rootCatalogCurrent(const RootCatalog& root) const
{
    return root.libraryRevision == player.libraryRevision() && root.sort == sortField &&
           root.ascending == ascending && root.grid == (tab == Tab::Albums && albumsInGrid);
}

const DeckUi::CatalogRows& DeckUi::list() const
{
    if (auto* root = rootCatalog()) {
        if (!rootCatalogCurrent(*root)) {
            rebuildCatalogCache(root->list);
            root->libraryRevision = player.libraryRevision();
            root->sort = sortField;
            root->ascending = ascending;
            root->grid = tab == Tab::Albums && albumsInGrid;
        }
        return root->list;
    }
    if (!rowsValid || cachedPlayerRevision != player.catalogRevision) {
        rebuildCatalogCache(catalogRows);
        cachedPlayerRevision = player.catalogRevision;
        rowsValid = true;
    }
    return catalogRows;
}

const std::vector<DeckUi::Row>& DeckUi::rows() const
{
    return list().rows;
}

void DeckUi::rebuildCatalogCache(CatalogRows& cache) const
{
    auto& [cachedRows, cachedHeaders, cachedContentHeight, cachedUpNextOffset, cachedArtistAlbumCount] = cache;
    cachedRows.clear();
    cachedHeaders.clear();
    cachedContentHeight = 0;
    cachedUpNextOffset = 0;
    cachedArtistAlbumCount = 0;
    std::map<std::pair<std::string_view, std::string_view>, size_t> groups;
    std::set<std::tuple<std::string_view, std::string_view, std::string_view>> artistAlbums;

    const auto addTrack = [&](int index, int playlist = -1, bool albumMode = false) {
        const auto& t = player.tracks[index];
        Row r;
        r.title = std::string(t.title);
        r.subtitle = std::string(t.artist) + " — " + std::string(t.album);
        r.ids = {index};
        r.cover = index;
        r.track = index;
        r.source = Tab::Songs;
        r.playlist = playlist;
        r.year = t.year;
        r.added = std::string(t.added);
        r.albumTrack = albumMode;
        cachedRows.push_back(std::move(r));
    };
    const auto addGroup = [&](int index, Tab type) {
        const auto& t = player.tracks[index];
        const std::string_view name = type == Tab::Albums ? t.album : t.artist;
        const std::string_view albumArtist = type == Tab::Albums ? t.albumArtist : std::string_view{};
        const auto id = type == Tab::Albums ? t.albumId : t.artistId;
        const auto key = id.empty() ? std::pair{name, albumArtist} : std::pair{id, std::string_view{}};
        const auto [match, inserted] = groups.try_emplace(key, cachedRows.size());
        const bool newArtistAlbum = type == Tab::Artists && artistAlbums.emplace(
            t.artistId.empty() ? t.artist : t.artistId,
            t.albumId.empty() ? t.album : t.albumId,
            t.albumId.empty() ? t.albumArtist : std::string_view{}).second;
        if (inserted) {
            Row r;
            r.title = std::string(name);
            if (type == Tab::Albums)
                r.subtitle = t.albumArtist.empty() ? t.artist : t.albumArtist;
            r.ids = {index};
            r.cover = index;
            r.track = -1;
            r.source = type;
            r.albumCount = 1;
            r.year = t.year;
            r.added = std::string(t.added);
            cachedRows.push_back(std::move(r));
        } else {
            auto& row = cachedRows[match->second];
            if (newArtistAlbum)
                ++row.albumCount;
            row.ids.push_back(index);
            if (t.added > row.added)
                row.added = t.added;
        }
    };

    if (!details.empty()) {
        const auto& detail = details.back().row;
        if (detail.source == Tab::Artists) {
            for (const int index : detail.ids)
                addGroup(index, Tab::Albums);
            cachedArtistAlbumCount = static_cast<int>(cachedRows.size());
            for (const int index : detail.ids)
                addTrack(index, -1, false);
        } else if (detail.source == Tab::Albums) {
            for (const int index : detail.ids)
                addTrack(index, -1, true);
        } else {
            for (const int index : detail.ids)
                addTrack(index, detail.playlist, false);
        }
    } else if (tab == Tab::Queue) {
        float y = 0.f;
        const auto header = [&](std::string_view name) {
            cachedHeaders.push_back({y, std::string(name), false});
            y += 34.f;
        };
        const auto queueRow = [&](int track, QueuePart part, int index = -1) {
            addTrack(track);
            auto& row = cachedRows.back();
            row.queuePart = part;
            row.queueIndex = index;
            row.box = {16.f, y, 916.f, songRowHeight};
            y += songRowHeight + listRowGap;
        };
        if (!player.played.empty()) {
            header("PLAYED");
            for (const int track : player.played)
                queueRow(track, QueuePart::Played);
        }
        if (player.track())
            queueRow(player.current, QueuePart::Current);
        cachedUpNextOffset = y;
        header("UP NEXT");
        for (int i = 0; i < static_cast<int>(player.queue.size()); ++i)
            queueRow(player.queue[i], QueuePart::UpNext, i);
        if (player.queue.empty()) {
            Row& empty = cachedRows.emplace_back();
            empty.queuePart = QueuePart::EmptyUpNext;
            empty.box = {16.f, y, 916.f, songRowHeight};
            y += songRowHeight + listRowGap;
        }
        cachedContentHeight = std::max(0.f, y - listRowGap);
        return;
    } else if (tab == Tab::Playlists) {
        Row starred;
        starred.title = std::string("Starred");
        starred.source = Tab::Playlists;
        starred.playlist = -1;
        for (int i = 0; i < player.librarySize(); ++i)
            if (player.stars[i] && player.canPlayTrack(i))
                starred.ids.push_back(i);
        if (!starred.ids.empty())
            starred.cover = starred.ids.front();
        cachedRows.push_back(std::move(starred));
        for (size_t i = 0; i < player.playlists.size(); ++i) {
            const auto& list = player.playlists[i];
            Row r;
            r.title = list.name;
            std::ranges::copy_if(list.tracks, std::back_inserter(r.ids), [&](int track) { return player.canPlayTrack(track); });
            r.cover = r.ids.empty() ? -1 : r.ids.front();
            r.source = Tab::Playlists;
            r.playlist = static_cast<int>(i);
            cachedRows.push_back(std::move(r));
        }
    } else if (tab != Tab::Deck) {
        for (int i = 0; i < player.librarySize(); ++i) {
            if (!player.canPlayTrack(i))
                continue;
            if (tab == Tab::Songs)
                addTrack(i);
            else
                addGroup(i, tab);
        }
    }

    const auto albumPosition = [&](int index) {
        const auto& track = player.tracks[index];
        return std::pair{track.disc, track.number > 0 ? track.number : std::numeric_limits<int>::max()};
    };
    for (auto& row : cachedRows)
        if (row.source == Tab::Albums)
            std::ranges::stable_sort(row.ids, {}, albumPosition);

    if (details.empty() && tab != Tab::Queue && tab != Tab::Playlists && tab != Tab::Deck) {
        struct SortKey {
            size_t index;
            std::string title, primary;
        };
        std::vector<SortKey> keys;
        keys.reserve(cachedRows.size());
        for (size_t i = 0; i < cachedRows.size(); ++i) {
            const auto& row = cachedRows[i];
            const auto& track = player.tracks[std::max(0, row.cover)];
            const auto primary = sortField == SortField::Artist ? track.artist :
                                 sortField == SortField::Album ? track.album : std::string_view{};
            keys.push_back({i, normalize(row.title), normalize(primary)});
        }
        std::stable_sort(keys.begin(), keys.end(), [&](const SortKey& left, const SortKey& right) {
            int cmp = 0;
            const auto& a = cachedRows[left.index];
            const auto& b = cachedRows[right.index];
            const auto& ta = player.tracks[std::max(0, a.cover)];
            const auto& tb = player.tracks[std::max(0, b.cover)];
            switch (sortField) {
            case SortField::Added:
                cmp = a.added.compare(b.added);
                break;
            case SortField::Year:
                cmp = (a.year != b.year) ? (a.year < b.year ? -1 : 1) : 0;
                break;
            case SortField::Artist:
                cmp = left.primary.compare(right.primary);
                break;
            case SortField::Album:
                cmp = left.primary.compare(right.primary);
                if (cmp == 0)
                    cmp = (ta.disc != tb.disc) ? (ta.disc < tb.disc ? -1 : 1)
                        : (ta.number != tb.number ? (ta.number < tb.number ? -1 : 1) : 0);
                break;
            case SortField::AlbumCount:
                cmp = (a.albumCount != b.albumCount) ? (a.albumCount < b.albumCount ? -1 : 1) : 0;
                break;
            case SortField::SongCount:
                cmp = (a.ids.size() != b.ids.size()) ? (a.ids.size() < b.ids.size() ? -1 : 1) : 0;
                break;
            case SortField::Name:
                break;
            }
            if (cmp == 0)
                cmp = left.title.compare(right.title);
            return ascending ? (cmp < 0) : (cmp > 0);
        });
        std::vector<Row> sorted;
        sorted.reserve(keys.size());
        for (const auto& key : keys)
            sorted.push_back(std::move(cachedRows[key.index]));
        cachedRows = std::move(sorted);
    }

    if (details.empty() && !query.empty()) {
        const auto folded = normalize(query);
        std::erase_if(cachedRows, [&](const Row& row) {
            if (matches(row.title + " " + row.subtitle, folded))
                return false;
            return std::ranges::none_of(row.ids, [&](int i) {
                const auto& track = player.tracks[i];
                return matches(std::string(track.title) + " " + std::string(track.artist) + " " +
                               std::string(track.album), folded);
            });
        });
    }

    // Compute exact per-item layout coordinates (supports 3-col grid, 1-col lists,
    // Album Detail multi-disc dividers, and Artist Detail 2-col Albums + 1-col Songs!)
    if (cachedRows.empty())
        return;

    if (!details.empty()) {
        const auto& detail = details.back().row;
        if (detail.source == Tab::Artists) {
            float curY = 0;
            if (cachedArtistAlbumCount > 0) {
                cachedHeaders.push_back({curY, std::string("ALBUMS (") +
                                         std::to_string(cachedArtistAlbumCount) + ")", false});
                curY += 34;
                for (int i = 0; i < cachedArtistAlbumCount; ++i) {
                    const float x = 16.f + (i % 2) * (450.f + 16.f);
                    const float y = curY + (i / 2) * (160.f + 16.f);
                    cachedRows[i].box = {x, y, 450.f, 160.f};
                }
                const int albRows = (cachedArtistAlbumCount + 1) / 2;
                curY += albRows * 176.f - 16.f + 18.f;
            }
            const int songCount = static_cast<int>(cachedRows.size()) - cachedArtistAlbumCount;
            if (songCount > 0) {
                cachedHeaders.push_back({curY, std::string("SONGS (") +
                                         std::to_string(detail.ids.size()) + ")", false});
                curY += 34;
                for (int i = cachedArtistAlbumCount; i < static_cast<int>(cachedRows.size()); ++i) {
                    cachedRows[i].box = {16.f, curY, 916.f, listRowHeight};
                    curY += listRowHeight + listRowGap;
                }
                curY -= listRowGap;
            }
            cachedContentHeight = curY;
            return;
        }
        if (detail.source == Tab::Albums) {
            bool multiDisc = false;
            const int firstDisc = player.tracks[cachedRows.front().track].disc;
            for (const auto& r : cachedRows)
                if (player.tracks[r.track].disc != firstDisc)
                    multiDisc = true;
            float curY = 0;
            int lastDisc = -1;
            for (auto& r : cachedRows) {
                const int dNo = player.tracks[r.track].disc;
                if (multiDisc && dNo != lastDisc) {
                    lastDisc = dNo;
                    if (curY > 0) curY += 6;
                    cachedHeaders.push_back({curY, "DISC " + std::to_string(dNo), true});
                    curY += 36;
                }
                r.box = {16.f, curY, 916.f, songRowHeight};
                curY += songRowHeight + listRowGap;
            }
            cachedContentHeight = std::max(0.f, curY - listRowGap);
            return;
        }
        // Playlist detail uses the same rows as the Songs tab.
        float curY = 0;
        for (auto& r : cachedRows) {
            r.box = {16.f, curY, 916.f, listRowHeight};
            curY += listRowHeight + listRowGap;
        }
        cachedContentHeight = std::max(0.f, curY - listRowGap);
        return;
    }

    const int cols = gridColumns();
    const float rowH = cols == 3 ? 368.f : tab == Tab::Songs ? songRowHeight : listRowHeight;
    const float gap = cols == 3 ? 14.f : listRowGap;
    const float cellW = cols == 3 ? 296.f : 916.f;
    for (int i = 0; i < static_cast<int>(cachedRows.size()); ++i) {
        cachedRows[i].box = {16.f + (i % cols) * (cellW + gap), (i / cols) * (rowH + gap), cellW, rowH};
    }
    const int totalRows = (static_cast<int>(cachedRows.size()) + cols - 1) / cols;
    cachedContentHeight = std::max(0.f, totalRows * (rowH + gap) - gap);
}

int DeckUi::gridColumns() const
{
    if (!details.empty())
        return details.back().row.source == Tab::Artists ? 2 : 1;
    return tab == Tab::Albums && albumsInGrid ? 3 : 1;
}

void DeckUi::drawScrollbar(Draw& d, Rect rail, float pos, float limit, Action act,
                           const std::vector<std::string>& ticks)
{
    const auto& p = d.p();
    if (rail.h <= 104) {
        d.frame(rail, d.vfd() ? 2 : 12, p.elevated, p.border);
        return;
    }
    const float ratio = limit > 0 ? std::clamp(pos / limit, 0.f, 1.f) : 0.f;
    const bool draggingThis = pressed && pressed->action == act;
    const float radius = d.vfd() ? 2.f : 16.f;
    d.frame(rail, radius, draggingThis ? p.elevated : p.card, draggingThis ? p.accent : p.strong);
    const float thumbTravel = rail.h - railThumbHeight;
    const auto centerAt = [&](float fraction) {
        return rail.y + railThumbCenterInset + std::min(thumbTravel, even(thumbTravel * fraction));
    };
    const Rect thumb{rail.x, centerAt(ratio) - railThumbCenterInset, rail.w, railThumbHeight};
    d.frame(thumb, radius, mix(p.card, p.accent, limit > 0 ? .20f : .07f),
            limit > 0 ? p.accent : mix(p.strong, p.accent, .35f));
    for (size_t i = 0; i < ticks.size(); ++i) {
        const float fraction = static_cast<float>(i) / std::max<size_t>(1, ticks.size() - 1);
        const float center = centerAt(fraction);
        if (ticks[i] == ".") {
            d.circle(rail.x + rail.w / 2, center, 3, p.dim);
        } else {
            d.label(ticks[i], {rail.x, center - 12, rail.w, 24}, Size::Caption, p.dim, Face::Mono, Align::Center, true);
        }
    }
    hit({rail.x, rail.y, fullPanel.w - rail.x, rail.h}, act);
}

void DeckUi::catalog(Draw& d)
{
    const auto& p = d.p();
    const auto& layout = list();
    const auto& entries = layout.rows;
    const bool root = details.empty();
    const bool isQueue = tab == Tab::Queue;
    const float scrollStart = catalogScrollStart();
    const bool scrollToolbar = scrollStart < 0.f;
    // The rail can scrub rows under an open toolbar without moving the toolbar.
    const float toolbarHeight = scrollToolbar ? even(std::max(-scroll, railToolbarHeight)) : 0.f;
    const float top = catalogTop + (root ? toolbarHeight : catalogToolbarHeight);
    const float maxBottom = catalogBottom;
    listBox = {12.f, top, 924.f, std::max(0.f, maxBottom - top)};
    const float oskPad = (input == Input::Search && sheet == Sheet::None && keyboardHeight > 1.f)
                       ? (keyboardHeight + 16.f) : 0.f;
    scrollLimit = catalogScrollLimit(scrollToolbar ? catalogBottom - catalogTop : listBox.h, oskPad);
    scroll = std::clamp(scroll, scrollStart, scrollLimit);
    scrollTarget = std::clamp(scrollTarget, scrollStart, scrollLimit);
    selection = std::clamp(selection, 0, std::max(0, static_cast<int>(entries.size()) - 1));
    const float yPos = std::max(0.f, even(scroll) + toolbarHeight);
    const bool clearView = input == Input::None && sheet == Sheet::None && !showKeys;
    const Row* highlighted = nullptr;
    if (clearView && !entries.empty()) {
        const auto& row = entries[selection];
        const float y = top + catalogInset + row.box.y - yPos;
        const bool focused = keypad ? !toolFocus : row.track >= 0 && row.track == touchSelectedTrack;
        if (focused && row.queuePart != QueuePart::EmptyUpNext && y + row.box.h > top && y < maxBottom)
            highlighted = &row;
    }
    if (!highlighted || marqueeRow != selection || marqueeTitle != highlighted->title) {
        marqueeRow = highlighted ? selection : -1;
        marqueeTitle = highlighted ? highlighted->title : std::string{};
        rowMarqueeTime = 0.f;
    }
    constexpr float leftEdge = 16.f;
    constexpr float rightEdge = fullPanel.w - leftEdge;
    const auto focusedTool = focusedCatalogTool();
    const float headerRadius = d.vfd() ? 2.f : 16.f;
    std::optional<std::pair<Rect, Rect>> headerFocus;
    const auto frameGroup = [&](Rect group) {
        d.frame(group, headerRadius, p.card, p.border, catalogHeaderEdge);
    };
    const auto divider = [&](Rect card, float x) {
        d.rect({x, card.y + catalogHeaderEdge, catalogHeaderEdge, card.h - 2 * catalogHeaderEdge}, p.border);
    };
    const auto headerPress = [&](Rect card, Rect zone, Action action, bool focused) {
        hit(zone, action);
        if (focused)
            headerFocus.emplace(card, zone);
        const bool down = (pressed && pressed->action == action && !dragging) || isUiHeld(action, 0);
        const float amount = down ? 1.f : activePressAmount(action, 0, zone);
        shadePressedZone(d, zone, inset(card, catalogHeaderEdge), headerRadius - catalogHeaderEdge,
                         std::max(amount, focused ? .5f : 0.f));
        return amount;
    };
    const auto headerButton = [&](Rect card, Rect zone, Action action, std::string_view glyph,
                                  std::string_view label = {}, bool focused = false, float reveal = 1.f,
                                  bool primary = false) {
        constexpr float iconSide = 32.f;
        constexpr float gap = 8.f;
        const float amount = headerPress(card, zone, action, focused);
        const float labelWidth = reveal > 0.f && !label.empty()
            ? std::min(d.textWidth(label, Size::Sub, Face::Display, true), zone.w - iconSide - gap - 12.f) : 0.f;
        const float labelSpace = labelWidth > 0.f ? (gap + labelWidth) * reveal : 0.f;
        const float iconX = zone.x + even((zone.w - iconSide - labelSpace) / 2);
        const float iconY = zone.y + even((zone.h - iconSide) / 2);
        const bool accent = primary || (focused && (!root || action != Action::ListShuffle));
        const auto ink = accent ? p.accent : mix(p.text, p.accent, amount);
        d.icon(glyph, {iconX, iconY, iconSide, iconSide}, ink);
        if (labelSpace > 0.f)
            d.label(label, {iconX + iconSide + gap, zone.y, labelWidth * reveal, zone.h},
                    Size::Sub, alpha(ink, reveal), Face::Display, Align::Left, true);
    };
    const auto drawHeaderFocus = [&](std::optional<Rect> toolbarClip = std::nullopt) {
        if (!headerFocus)
            return;
        constexpr float edge = 4.f;
        const auto& [group, zone] = *headerFocus;
        const bool leftDivider = zone.x > group.x;
        const float zoneRight = zone.x + zone.w;
        const bool rightDivider = zoneRight < group.x + group.w;
        const float left = leftDivider ? zone.x : zone.x - edge;
        const float right = rightDivider ? zoneRight : zoneRight + edge;
        Rect clip{left, group.y - edge, right - left, group.h + 2 * edge};
        if (toolbarClip) {
            Rect visible{};
            if (!SDL_GetRectIntersectionFloat(&clip, &*toolbarClip, &visible))
                return;
            clip = visible;
        }
        d.clip(clip);
        d.strokeRound(inset(group, -edge), headerRadius + edge, p.soft, edge);
        d.strokeRound(group, headerRadius, p.accent, edge);
        if (leftDivider)
            d.rect({zone.x, zone.y, edge, zone.h}, p.accent);
        if (rightDivider)
            d.rect({zoneRight - edge, zone.y, edge, zone.h}, p.accent);
        d.unclip();
    };
    if (!root) {
        const float actionsWidth = 3 * catalogPlaybackButtonWidth;
        const Rect playback{rightEdge - actionsWidth, catalogTop, actionsWidth, catalogToolbarCardHeight};
        const Rect heading{leftEdge, playback.y, playback.x - catalogGroupGap - leftEdge, playback.h};
        frameGroup(heading);
        frameGroup(playback);
        const Rect backZone{heading.x, heading.y, heading.h - catalogHeaderEdge, heading.h};
        const float backRight = backZone.x + backZone.w;
        headerButton(heading, backZone, Action::Back, "back");
        divider(heading, backRight);
        const auto& detail = details.back().row;

        constexpr std::string_view labels[]{"Play", "Shuffle", "Queue"};
        constexpr std::string_view icons[]{"play", "shuffle", "queue-add"};
        const auto actions = catalogTools();
        for (size_t i = 0; i < actions.size(); ++i) {
            const Rect zone{playback.x + i * catalogPlaybackButtonWidth, playback.y, catalogPlaybackButtonWidth, playback.h};
            headerButton(playback, zone, actions[i], icons[i], labels[i], focusedTool == actions[i],
                         detailBtnAnim[i], i == 0 && detail.source == Tab::Playlists);
            if (i > 0)
                divider(playback, zone.x);
        }

        float titleX = 114.f;
        std::string headerTitle = detail.playlist < 0 && detail.source == Tab::Playlists
                                ? std::string("Starred") : detail.title;
        std::string headerSub = detail.subtitle;
        if (detail.cover >= 0 && (detail.source == Tab::Albums || detail.source == Tab::Artists)) {
            const float coverSide = heading.h - 2 * catalogHeaderEdge;
            const Rect cover{backRight + catalogHeaderEdge, heading.y + catalogHeaderEdge, coverSide, coverSide};
            d.art(&player.tracks[detail.cover], cover);
            titleX = cover.x + cover.w + 14.f;
        }
        if (detail.source == Tab::Albums && detail.cover >= 0) {
            const auto& ct = player.tracks[detail.cover];
            const auto year = ct.year > 0 ? " (" + std::to_string(ct.year) + ")" : std::string{};
            headerSub = std::string(ct.albumArtist.empty() ? ct.artist : ct.albumArtist) + year + " — " +
                        std::to_string(detail.ids.size()) +
                        (detail.ids.size() == 1 ? " track" : " tracks");
        } else if (detail.source == Tab::Playlists) {
            d.icon(detail.playlist < 0 ? "star-filled" : "playlists", {131, 120, 32, 32}, p.accent);
            titleX = 200.f;
            int totalSec = 0;
            for (const int id : detail.ids)
                totalSec += player.tracks[id].duration;
            headerSub = std::to_string(detail.ids.size()) +
                        (detail.ids.size() == 1 ? " song — " : " songs — ") + timecode(totalSec);
        } else if (detail.source == Tab::Artists) {
            headerSub = std::to_string(layout.artistAlbumCount) +
                        (layout.artistAlbumCount == 1 ? " Album, " : " Albums, ") +
                        std::to_string(detail.ids.size()) + (detail.ids.size() == 1 ? " Song" : " Songs");
        }
        const float maxTextW = heading.x + heading.w - titleX - 16.f;
        d.label(headerTitle, {titleX, 102, maxTextW, 38}, Size::Body, p.text,
                Face::Display, Align::Left, true, true);
        d.label(headerSub, {titleX, 144, maxTextW, 26}, Size::Caption, p.dim,
                Face::Mono, Align::Left, false, true, 600);
        drawHeaderFocus();
    } else if (toolbarHeight > 0.f) {
        constexpr float clearButtonWidth = 64.f;
        constexpr float searchExpandStart = .35f;
        const float y = top - catalogToolbarHeight;
        constexpr float controlHeight = catalogToolbarCardHeight;
        const bool albums = tab == Tab::Albums;
        const bool playlists = tab == Tab::Playlists;
        const bool showGroups = searchAnim < searchExpandStart;
        const float sortWidth = tab == Tab::Artists ? 210.f : 152.f;
        const float playbackWidth = 2 * catalogPlaybackButtonWidth;
        const Rect playback{rightEdge - playbackWidth, y, playbackWidth, controlHeight};
        const Rect sort{playback.x - catalogGroupGap - sortWidth, y, sortWidth, controlHeight};
        const Rect newPlaylist{rightEdge - controlHeight, y, controlHeight, controlHeight};
        const float searchRestWidth = (playlists ? newPlaylist.x : sort.x) - catalogGroupGap - leftEdge;
        const float searchExpansion = std::clamp((searchAnim - searchExpandStart) / (1.f - searchExpandStart), 0.f, 1.f);
        const Rect searchGroup{leftEdge, y, even(std::lerp(searchRestWidth, rightEdge - leftEdge, searchExpansion)),
                               controlHeight};

        const Rect toolbarClip{8, catalogTop, 1008, toolbarHeight};
        d.clip(toolbarClip);
        hitClip = toolbarClip;
        frameGroup(searchGroup);

        const bool searchFocus = input == Input::Search || focusedTool == Action::Search;
        const std::string_view hint = tab == Tab::Songs ? "Search songs…"
                                    : albums ? "Search albums…"
                                    : tab == Tab::Artists ? "Search artists…"
                                    : "Search playlists…";
        const bool showClear = searchAnim > .65f;
        const float trailingWidth = showClear ? clearButtonWidth : albums && showGroups ? controlHeight : 0.f;
        const Rect search{searchGroup.x, y, searchGroup.w - trailingWidth, controlHeight};
        const auto countText = std::to_string(entries.size());
        const float countWidth = std::max(40.f, even(d.textWidth(countText, Size::Sub, Face::Mono, true) + 12.f));
        const float countX = search.x + search.w - countWidth - 12;
        const float textX = search.x + 60;
        const float searchPress = headerPress(searchGroup, search, Action::Search, searchFocus);
        d.icon("search", {search.x + 16, y + (controlHeight - 32) / 2, 32, 32},
               searchFocus ? p.accent : mix(p.dim, p.accent, searchPress));
        d.label(query.empty() ? hint : std::string_view(query),
                {textX, y, std::max(0.f, countX - textX - 8.f), controlHeight},
                Size::Sub, query.empty() ? p.muted : p.text, Face::Display, Align::Left, false, true, 600);
        d.label(countText, {countX, y, countWidth, controlHeight}, Size::Sub, p.dim, Face::Mono, Align::Center, true);
        const Rect trailing{search.x + search.w, y, trailingWidth, controlHeight};
        if (showClear) {
            headerButton(searchGroup, trailing, Action::ClearSearch, "close", {}, focusedTool == Action::ClearSearch);
            divider(searchGroup, trailing.x);
        } else if (albums && showGroups) {
            headerButton(searchGroup, trailing, Action::Grid, albumsInGrid ? "view-grid" : "view-list", {},
                         focusedTool == Action::Grid);
            divider(searchGroup, trailing.x);
        }

        if (showGroups) {
            if (playlists) {
                frameGroup(newPlaylist);
                headerButton(newPlaylist, newPlaylist, Action::NewPlaylist, "playlist-add", {},
                             focusedTool == Action::NewPlaylist);
            } else {
                frameGroup(sort);
                const std::string sortText = std::string(activeSortSpec().label) + (ascending ? " ↑" : " ↓");
                headerButton(sort, sort, Action::Order, "sort", sortText, focusedTool == Action::Order);
                frameGroup(playback);
                const Rect shuffle{playback.x, y, catalogPlaybackButtonWidth, controlHeight};
                const Rect play{shuffle.x + shuffle.w, y, catalogPlaybackButtonWidth, controlHeight};
                headerButton(playback, shuffle, Action::ListShuffle, "shuffle", "Shuffle",
                             focusedTool == Action::ListShuffle, catBtnAnim[0], player.shuffle && playingRootCatalogScope());
                headerButton(playback, play, Action::ListPlay, "play", "Play", focusedTool == Action::ListPlay, catBtnAnim[1]);
                divider(playback, play.x);
            }
        }
        drawHeaderFocus(toolbarClip);
        d.unclip();
        hitClip.reset();
    }

    d.clip(listBox);
    hitClip = listBox;

    for (const auto& hdr : layout.headers) {
        const float hy = top + catalogInset + hdr.y - yPos;
        if (hy + 32.f <= top || hy >= maxBottom)
            continue;
        if (hdr.discDivider) {
            const float tw = even(d.textWidth(hdr.text, Size::Caption, Face::Mono, true));
            d.label(hdr.text, {22, hy + 4, tw + 8, 26}, Size::Caption, p.accent, Face::Mono, Align::Left, true);
            d.rect({22 + tw + 16, hy + 16, std::max(0.f, 926.f - (22 + tw + 16)), 2}, p.border);
        } else {
            d.label(hdr.text, {20, hy + 4, 500, 26}, Size::Caption, p.muted, Face::Mono, Align::Left, true);
        }
    }

    if (entries.empty()) {
        std::string_view emptyMsg;
        if (!query.empty()) {
            emptyMsg = "No matching tracks";
        } else if (!root && details.back().row.source == Tab::Playlists) {
            emptyMsg = details.back().row.playlist < 0 ? "No starred songs yet. Star any track to see it here."
                                                       : "Playlist is empty. Press Y on any track to add.";
        }
        if (!emptyMsg.empty())
            d.label(emptyMsg, {16, top, 914, listBox.h - oskPad}, Size::Body, p.muted, Face::Display, Align::Center);
    }

    const float visibleStart = yPos - catalogInset;
    const auto first = std::ranges::partition_point(entries, [visibleStart](const Row& row) {
        return row.box.y + row.box.h <= visibleStart;
    });
    for (int i = static_cast<int>(first - entries.begin()); i < static_cast<int>(entries.size()); ++i) {
        const auto& row = entries[i];
        const Rect cell{row.box.x, top + catalogInset + row.box.y - yPos, row.box.w, row.box.h};
        if (cell.y >= maxBottom)
            break;
        if (row.queuePart == QueuePart::EmptyUpNext) {
            d.label("Empty", cell, Size::Body, p.muted,
                    Face::Display, Align::Center);
            continue;
        }
        const bool focus = keypad && selection == i && !toolFocus && input == Input::None && sheet == Sheet::None;
        const float marqueeTime = i == marqueeRow ? rowMarqueeTime : -1.f;
        const auto labelTitle = [&](Rect box) {
            d.label(row.title, box, Size::Title, p.text, Face::Display, Align::Left, true, true, 0, marqueeTime);
        };
        const bool down = (pressed && pressed->action == Action::Row && pressed->data == i && !dragging) ||
                          isUiHeld(Action::Row, i);
        const float amount = activePressAmount(Action::Row, i);
        const Rect interactive{cell.x, std::max(cell.y, top), cell.w,
                               std::min(cell.y + cell.h, maxBottom) - std::max(cell.y, top)};
        hit(interactive, Action::Row, i);
        const bool gridCard = cell.w < 600.f;
        const bool threeColumnCard = cell.w < 350.f;
        Rect visual = cell;
        if (threeColumnCard && amount > .01f)
            visual = inset(visual, even(amount * 4.f));
        if (focus)
            d.strokeRound(inset(visual, -4), d.vfd() ? 6 : 18, p.soft, 4);
        const auto fill = threeColumnCard ? (down ? mix(p.card, p.accent, .18f) : p.card)
                                        : mix(p.card, p.raised, down ? 1.f : amount);
        const float radius = d.vfd() ? 2.f : gridCard ? 18.f : 16.f;
        const float edge = focus ? 4.f : 2.f;
        const auto stroke = focus || down ? p.accent : p.border;
        d.frame(visual, radius, fill, stroke, edge);
        const auto* cover = row.cover < 0 ? nullptr : &player.tracks[row.cover];
        const Rect interior = inset(cell, 2.f);
        const Rect leading{interior.x, interior.y, interior.h, interior.h};
        const float leadingRight = leading.x + leading.w;
        const float leadingTextX = leadingRight + 16.f;
        const auto drawLeadingCover = [&] {
            d.art(cover, leading, radius - 2.f, false, ArtCorners::Left);
            if (focus)
                d.strokeRound(visual, radius, stroke, edge);
        };
        const auto divideRow = [&](float x) {
            d.rect({x, cell.y + edge, 2, cell.h - 2 * edge}, p.border);
        };

        if (gridCard) {
            const auto count = std::to_string(row.ids.size());
            const float badgeW = even(d.textWidth(count, Size::Body, Face::Mono, true) + 20);
            if (threeColumnCard) {
                const Rect artwork{cell.x + 20, cell.y + 14, 256, 256};
                d.art(cover, artwork, 12);
                const float textX = cell.x + 14;
                const float titleY = artwork.y + artwork.h + 8;
                const float subtitleY = titleY + listTitleHeight;
                const Rect badge{cell.x + cell.w - 14 - badgeW, subtitleY, badgeW, listSubtitleHeight};
                labelTitle({textX, titleY, cell.w - 28, listTitleHeight});
                d.label(row.subtitle, {textX, subtitleY, badge.x - textX - 12, listSubtitleHeight},
                        Size::Body, p.dim, Face::Display, Align::Left, false, true);
                d.round(badge, d.vfd() ? 2 : 8, p.elevated);
                d.label(count, badge, Size::Body, p.dim, Face::Mono, Align::Center, true);
            } else {
                drawLeadingCover();
                const float textX = leadingTextX;
                const float textW = cell.x + cell.w - 18.f - textX;
                const float titleY = cell.y + 18;
                const float subtitleY = titleY + listTitleHeight;
                labelTitle({textX, titleY, textW, listTitleHeight});
                d.label(row.subtitle, {textX, subtitleY, textW, listSubtitleHeight},
                        Size::Body, p.dim, Face::Display, Align::Left, false, true);
                const Rect badge{textX, subtitleY + listSubtitleHeight + 8, badgeW, listSubtitleHeight};
                d.round(badge, d.vfd() ? 2 : 8, p.elevated);
                d.label(count, badge, Size::Body, p.dim, Face::Mono, Align::Center, true);
            }
        } else if (row.track < 0) {
            const bool artist = row.source == Tab::Artists;
            const bool playlist = row.source == Tab::Playlists;
            const float textX = artist ? cell.x + 24 : leadingTextX;
            if (playlist) {
                divideRow(leadingRight);
                const float padding = (leading.w - 32) / 2;
                d.icon(row.playlist < 0 ? "star-filled" : "tracks",
                       {leading.x + padding, leading.y + padding, 32, 32}, p.accent);
            } else if (!artist) {
                drawLeadingCover();
            }
            float textRight = cell.x + cell.w - 22;
            if (!artist) {
                const auto count = std::to_string(row.ids.size());
                const float badgeW = even(d.textWidth(count, Size::Body, Face::Mono, true) + 28);
                const Rect badge{textRight - badgeW, cell.y + (cell.h - listSubtitleHeight) / 2,
                                 badgeW, listSubtitleHeight};
                d.round(badge, d.vfd() ? 2 : 10, p.elevated);
                d.label(count, badge, Size::Body, p.dim, Face::Mono, Align::Center, true);
                textRight = badge.x - 12;
            }
            const float textW = textRight - textX;
            const float titleY = rowTextTop(cell, !playlist);
            labelTitle({textX, titleY, textW, listTitleHeight});
            if (!playlist) {
                std::string subtitle = row.subtitle;
                if (artist) {
                    subtitle = std::to_string(row.albumCount) + (row.albumCount == 1 ? " Album, " : " Albums, ") +
                               std::to_string(row.ids.size()) + (row.ids.size() == 1 ? " Song" : " Songs");
                }
                d.label(subtitle, {textX, titleY + listTitleHeight, textW, listSubtitleHeight},
                        Size::Body, p.dim, Face::Display, Align::Left, false, true);
            }
        } else {
            const auto& track = player.tracks[row.track];
            const bool currentTrack = isQueue ? row.queuePart == QueuePart::Current : row.track == player.current;
            const auto playbackIcon = player.playing ? "play" : "pause";
            const bool albumMode = row.albumTrack;
            if (albumMode) {
                divideRow(leadingRight);
                if (currentTrack) {
                    const float padding = (leading.w - 32) / 2;
                    d.icon(playbackIcon, {leading.x + padding, leading.y + padding, 32, 32}, p.accent);
                } else {
                    d.label(twoDigits(track.number), leading, Size::Body, p.dim, Face::Mono, Align::Center, true);
                }
            } else {
                drawLeadingCover();
                if (currentTrack) {
                    const Rect playbackBadge{leadingRight - 32, leading.y + leading.h - 32, 28, 28};
                    d.round(playbackBadge, d.vfd() ? 2 : 8, p.accent);
                    d.icon(playbackIcon, {playbackBadge.x + 6, playbackBadge.y + 6, 16, 16}, p.accentInk, 16);
                }
            }
            const float titleX = leadingTextX;
            const Rect menu{cell.x + cell.w - cell.h, cell.y, cell.h, cell.h};
            float textRight = menu.x;
            if (!isQueue) {
                const std::string duration = timecode(track.duration);
                const float durationW = std::max(94.f, even(d.textWidth(duration, Size::Body, Face::Mono, false) + 4));
                textRight = menu.x - 16.f - durationW;
                d.label(duration, {textRight, cell.y, durationW, cell.h}, Size::Body,
                        p.dim, Face::Mono, Align::Right, false, false, 600);
            }
            const bool starred = player.stars[row.track];
            constexpr float starSize = 32.f;
            constexpr float starGap = 8.f;
            const float starReserve = starred ? starSize + starGap : 0.f;
            const float textW = textRight - titleX - 16.f;
            const float availTitleW = std::max(0.f, textW - starReserve);
            const float titleY = rowTextTop(cell, !albumMode);
            labelTitle({titleX, titleY, availTitleW, listTitleHeight});
            if (starred) {
                const float naturalW = d.textWidth(row.title, Size::Title, Face::Display, true);
                const float starX = titleX + even(std::min(naturalW, availTitleW)) + starGap;
                const float starY = titleY + (listTitleHeight - starSize) / 2;
                d.icon("star-filled", {starX, starY, starSize, starSize}, p.text);
            }
            if (!albumMode) {
                d.label(row.subtitle, {titleX, titleY + listTitleHeight, textW, listSubtitleHeight},
                        Size::Body, p.dim, Face::Display, Align::Left, false, true);
            }
            hit(menu, Action::RowMenu, i);
            const bool menuDown = (pressed && pressed->action == Action::RowMenu && pressed->data == i &&
                                   !dragging) || isUiHeld(Action::RowMenu, i);
            const float menuPress = menuDown ? 1.f : activePressAmount(Action::RowMenu, i, menu);
            shadePressedZone(d, menu, inset(cell, edge), radius - edge, menuPress);
            divideRow(menu.x);
            constexpr float iconSide = 32.f;
            const float iconPadding = (menu.w - iconSide) / 2;
            d.icon("more", {menu.x + iconPadding, menu.y + iconPadding, iconSide, iconSide},
                   mix(p.text, p.accent, menuPress));
        }
    }
    d.unclip();
    hitClip.reset();

    const Rect rail{railBox.x, top, railBox.w, listBox.h};
    std::vector<std::string> ticks;
    const bool emptyUpNext = !entries.empty() && entries.back().queuePart == QueuePart::EmptyUpNext;
    const int count = static_cast<int>(entries.size()) - (emptyUpNext ? 1 : 0);
    const bool showNumbers = count > 0 && (!emptyUpNext || yPos < layout.upNextOffset);
    const auto itemNumber = [&](int index) {
        if (!isQueue)
            return index + 1;
        const auto& row = entries[index];
        if (row.queuePart == QueuePart::Played)
            return index - static_cast<int>(player.played.size());
        return row.queuePart == QueuePart::Current ? 0 : row.queueIndex + 1;
    };
    if (root && !isQueue && tab != Tab::Playlists) {
        const auto spec = activeSortSpec();
        if (spec.alphaMode && count > 0) {
            for (const char letter : std::string_view(ascending ? "ADGJMPSVZ" : "ZVSPMJGDA"))
                ticks.emplace_back(1, letter);
        } else if (spec.field == SortField::Year && count > 0) {
            const int indices[5] = {0, count / 4, count / 2, (count * 3) / 4, count - 1};
            for (int k = 0; k < 5; ++k) {
                const std::string yr = std::to_string(entries[indices[k]].year);
                ticks.push_back((k == 0 || k == 4 || yr.size() < 4) ? yr : yr.substr(2));
            }
        }
    }
    if (ticks.empty() && showNumbers) {
        const auto mark = [&](int index) {
            const int number = itemNumber(index);
            const int magnitude = std::abs(number);
            if (magnitude < 1000)
                return std::to_string(number);
            const int tenths = (magnitude + 50) / 100;
            return (number < 0 ? "-" : "") + std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + "k";
        };
        ticks.push_back(mark(0));
        if (count >= 10)
            for (int quarter = 1; quarter < 4; ++quarter)
                ticks.push_back(mark(static_cast<int>(std::lround(count * quarter / 4.f)) - 1));
        if (count > 1)
            ticks.push_back(mark(count - 1));
    }
    catalogRailLimit = scrollToolbar ? catalogScrollLimit(listBox.h, oskPad) : scrollLimit;
    const float railOffset = scrollToolbar ? yPos : scroll;
    drawScrollbar(d, rail, railOffset, catalogRailLimit, Action::Rail, ticks);

    if (railPopup > 0 && showNumbers && catalogRailLimit > 0) {
        const auto numberedRows = std::span(entries).first(count);
        const auto near = std::ranges::partition_point(numberedRows, [railOffset](const Row& row) {
            return row.box.y + row.box.h * .5f < railOffset;
        });
        const int nearIdx = std::min(count - 1, static_cast<int>(near - numberedRows.begin()));
        std::string hero = std::to_string(itemNumber(nearIdx));
        if (root && !isQueue && tab != Tab::Playlists) {
            const auto spec = activeSortSpec();
            if (spec.field == SortField::Year) {
                hero = std::to_string(entries[nearIdx].year);
            } else if (spec.alphaMode && !entries[nearIdx].title.empty()) {
                const unsigned char c0 = static_cast<unsigned char>(entries[nearIdx].title[0]);
                hero = c0 < 128 ? std::string(1, static_cast<char>(std::toupper(c0))) : "#";
            }
        }
        const float y = top + even((listBox.h - 116) / 2);
        const Rect popup{652, y, 276, 116};
        d.round(popup, d.vfd() ? 2 : 22, p.accent);
        d.label(hero, {popup.x, y + 12, popup.w, 56}, Size::Display,
                p.accentInk, Face::Mono, Align::Center, true);
        d.label(entries[nearIdx].title, {popup.x + 16, y + 72, popup.w - 32, 32}, Size::Sub, p.accentInk,
                Face::Display, Align::Center, true, true);
    }
}

void DeckUi::keypadUi(Draw& d)
{
    const auto& p = d.p();
    const auto hitsBefore = hits.size();
    const float y = 752 - even(keyboardHeight);
    d.frame({16, y, 992, 280}, d.vfd() ? 2 : 16, p.elevated, p.strong);
    const auto* selected = referenceKey(symbols, keySelection);
    for (const auto& key : keyAssets) {
        if (key.symbols != symbols)
            continue;
        Rect box{26.f + 98 * key.column, y + 12 + 66 * key.row, 98.f * key.span - 8, 58};
        const int code = key.row * keyColumns + key.column + key.span / 2;
        hit(box, Action::Key, code);
        const bool focus = &key == selected && textInput() && keypad;
        const float amount = activePressAmount(Action::Key, code, box);
        const bool down = (pressed && pressed->action == Action::Key && pressed->data == code) ||
                          isUiHeld(Action::Key, code);
        if (amount > .01f)
            box = inset(box, even(amount * 4));
        if (focus || amount > .01f)
            d.strokeRound(inset(box, -4), d.vfd() ? 6 : 14, p.soft, 4);
        d.frame(box, d.vfd() ? 2 : 10, down ? p.raised : key.done ? p.raised : key.function ? p.bg : p.card,
                focus || down ? p.accent : key.function ? p.strong : p.border, focus ? 4 : 2);
        const std::string_view caption = key.action == "bksp" ? "DEL"
                                       : key.action == "clear" ? "Clear"
                                       : key.action == "space" ? "Space"
                                       : key.action == "done" ? "Done"
                                       : key.label;
        d.label(caption, box, key.function ? Size::Sub : Size::Body,
                key.done ? p.accent : key.function ? p.dim : p.text, Face::Mono, Align::Center, true);
    }
    if (!textInput())
        hits.resize(hitsBefore);
}

std::vector<DeckUi::Option> DeckUi::options() const
{
    switch (sheet) {
    case Sheet::Track: {
        if (contextTrack < 0)
            return {};
        std::vector<Option> items;
        if (tab == Tab::Deck) {
            items.push_back({std::string("Shuffle"),
                             std::string(player.shuffle ? "On" : "Off"),
                             "shuffle", false, player.shuffle, OptShuffle});
            items.push_back({std::string("Repeat"),
                             std::string(player.repeat == 2 ? "One"
                                       : player.repeat == 1 ? "All" : "Off"),
                             player.repeat == 2 ? "repeat-one" : "repeat", false, player.repeat != 0, OptRepeat});
        } else if (contextQueuePart != QueuePart::Current) {
            items.push_back({std::string("Play Next"), "", "play-next", false, false, OptPlayNext});
            if (tab != Tab::Queue)
                items.push_back({std::string("Add to Queue"), "", "queue-add", false, false, OptAddQueue});
        }
        items.push_back({std::string("Go to Album"), "", "goto-album", false, false, OptGoAlbum});
        items.push_back({std::string("Go to Artist"), "", "artist", false, false, OptGoArtist});
        items.push_back({std::string(player.stars[contextTrack]
                                     ? "Unstar" : "Star"),
                         "", player.stars[contextTrack] ? "star-filled" : "star", false, false, OptStar});
        items.push_back({std::string("Add to Playlist"), "", "playlist-add", false, false, OptAddPlaylist});
        items.push_back({std::string("Get Info"), "", "info", false, false, OptGetInfo});
        if (contextQueuePart == QueuePart::UpNext)
            items.push_back({std::string("Remove from Queue"), "", "trash", false, false, OptRemoveQueue});
        else if (contextPlaylist >= 0)
            items.push_back({std::string("Remove from Playlist"), "", "trash", false, false, OptRemovePlaylist});
        return items;
    }
    case Sheet::Order: {
        std::vector<Option> items;
        for (const auto& spec : sortSpecsFor(tab)) {
            const bool active = spec.field == sortField;
            const bool asc = active ? ascending : spec.defaultAsc;
            items.push_back({std::string(spec.label), std::string(asc ? spec.ascLabel : spec.descLabel),
                             asc ? "↑" : "↓", active});
        }
        return items;
    }
    case Sheet::LibrarySync: {
        std::vector<Option> items;
        items.reserve(syncLibraries.size());
        for (const auto& library : syncLibraries)
            items.push_back({library.name, "", "arrow-repeat"});
        return items;
    }
    case Sheet::Playlist: {
        std::vector<Option> items;
        const bool inStar = contextTrack >= 0 && player.stars[contextTrack];
        const std::string addedLbl("Added");
        const std::string addLbl("+ Add");
        items.push_back({std::string("Starred"), inStar ? addedLbl : addLbl, "star-filled", false, inStar});
        for (const auto& list : player.playlists) {
            const bool inPl = contextTrack >= 0 &&
                std::ranges::find(list.tracks, contextTrack) != list.tracks.end();
            items.push_back({list.name + " (" + std::to_string(list.tracks.size()) + ")",
                             inPl ? addedLbl : addLbl, "playlists", false, inPl});
        }
        return items;
    }
    default: return {};
    }
}

OutputVolume::Route DeckUi::audioRoute() const
{
    using Route = OutputVolume::Route;
    const auto route = outputVolume.route();
    return !outputVolume.managesOutput() && bluetoothConnected() ? Route::Bluetooth : route;
}

bool DeckUi::usesBluetoothOutput(const BluetoothPairing::Device& device) const
{
    if (outputVolume.managesOutput())
        return outputVolume.matchesBluetoothOutput(device.id);
    return bluetooth.isConnected(device) && audioRoute() == OutputVolume::Route::Bluetooth;
}

int DeckUi::audioOutputRows() const
{
    return firstBluetoothRow + static_cast<int>(bluetooth.devices().size());
}

const BluetoothPairing::Device* DeckUi::audioDevice(int row) const
{
    const int index = row - firstBluetoothRow;
    const auto& devices = bluetooth.devices();
    return index >= 0 && index < static_cast<int>(devices.size()) ? &devices[index] : nullptr;
}

const BluetoothPairing::Device* DeckUi::audioSettingsDevice() const
{
    const auto& devices = bluetooth.devices();
    const auto found = std::ranges::find_if(devices, [&](const auto& device) {
        return device.airPods && usesBluetoothOutput(device);
    });
    return found != devices.end() ? &*found : nullptr;
}

float DeckUi::audioContentHeight() const
{
    const float outputs = audioHeadingHeight + audioOutputRows() * settingsRowHeight;
    const auto* device = audioSettingsDevice();
    return device ? outputs + settingsGroupGap + settingsHeadingHeight +
                    (device->airPods->noise ? 2 : 1) * settingsRowHeight + audioAboutHeight : outputs;
}

void DeckUi::revealAudioOutputRow()
{
    const int count = audioOutputRows();
    const auto* device = audioSettingsDevice();
    const bool noise = device && device->airPods->noise;
    sheetSelection = std::clamp(sheetSelection, audioHeaderSelection, count - (noise ? 0 : 1));
    const bool header = sheetSelection == audioHeaderSelection;
    const float content = audioContentHeight();
    const float limit = std::max(0.f, content + 8.f - settingsBox.h);
    const float top = header ? 0.f : sheetSelection == count ? content - audioAboutHeight - 2.f * settingsRowHeight
                              : audioHeadingHeight + sheetSelection * settingsRowHeight;
    const float bottom = sheetSelection == count || (sheetSelection == count - 1 && !noise) ? content
                         : top + (header ? audioHeadingHeight : settingsRowHeight);
    sheetListScroll = std::clamp(sheetListScroll, std::max(0.f, bottom + 8.f - settingsBox.h),
                                std::min(top, limit));
}

Rect DeckUi::sheetHeader(Draw& d, Rect card, float radius)
{
    const auto& p = d.p();
    constexpr float edge = 2.f;
    constexpr float height = 96.f;
    constexpr float iconSize = 32.f;
    const auto interior = inset(card, edge);
    const Rect close{interior.x + interior.w - height, interior.y, height, height};
    hit(close, Action::Back);
    const bool down = (pressed && pressed->action == Action::Back && !dragging) || isUiHeld(Action::Back, 0);
    const float amount = down ? 1.f : activePressAmount(Action::Back, 0, close);
    shadePressedZone(d, close, interior, radius - edge, amount);
    d.icon("close", {close.x + (close.w - iconSize) / 2, close.y + (close.h - iconSize) / 2, iconSize, iconSize},
           mix(p.text, p.accent, amount));
    d.rect({close.x, close.y, edge, close.h}, p.border);
    d.rect({interior.x, close.y + close.h, interior.w, edge}, p.border);
    return {interior.x, interior.y, interior.w - close.w, close.h};
}

void DeckUi::sheetControl(Draw& d, Rect box, Action action, int data, bool focus, bool active)
{
    const auto& p = d.p();
    hit(box, action, data);
    const bool down = (pressed && pressed->action == action && pressed->data == data && !dragging) ||
                      isUiHeld(action, data);
    const float amount = down ? 1.f : activePressAmount(action, data, box);
    const float radius = d.vfd() ? 2.f : 16.f;
    if (focus)
        d.strokeRound(inset(box, -4), radius + 4, p.soft, 4);
    d.frame(box, radius, mix(p.card, p.raised, amount), focus || down || active ? p.accent : p.border, focus ? 4 : 2);
}

void DeckUi::sheetOption(Draw& d, Rect box, const Option& item, int index, bool focus, bool showValue)
{
    const auto& p = d.p();
    sheetControl(d, box, Action::Option, index, focus, item.active);
    const float edge = focus ? 4.f : 2.f;
    const Rect leading{box.x, box.y, box.h, box.h};
    const float leadingRight = leading.x + leading.w;
    d.rect({leadingRight, box.y + edge, 2, box.h - 2 * edge}, p.border);
    const float x = leadingRight + 16.f;
    const float right = box.x + box.w - 18.f;
    const auto iconInk = item.icon == "trash" ? p.danger : item.active || item.member ? p.accent : p.dim;
    const auto valueInk = item.active || item.member ? p.accent : p.dim;
    if (sheet == Sheet::Order) {
        d.label(item.icon, leading, Size::Title, iconInk, Face::Mono, Align::Center, true);
        d.label(item.label, {x, box.y + 9, right - x, 32}, Size::Body, p.text,
                Face::Display, Align::Left, true, true);
        d.label(item.value, {x, box.y + 43, right - x, 26}, Size::Sub, valueInk);
        return;
    }
    constexpr float iconSize = 32.f;
    const float iconPadding = (leading.w - iconSize) / 2;
    d.icon(item.icon, {leading.x + iconPadding, leading.y + iconPadding, iconSize, iconSize}, iconInk);
    const float valueW = showValue && !item.value.empty() ? d.textWidth(item.value, Size::Sub, Face::Mono, true) + 4 : 0.f;
    const float titleRight = right - (valueW > 0 ? valueW + 16.f : 0.f);
    d.label(item.label, {x, box.y, titleRight - x, box.h}, Size::Body, p.text,
            Face::Display, Align::Left, true, true);
    if (valueW > 0)
        d.label(item.value, {right - valueW, box.y, valueW, box.h}, Size::Sub,
                valueInk, Face::Mono, Align::Right, true);
}

void DeckUi::audioOutputUi(Draw& d)
{
    using State = BluetoothPairing::State;
    using Route = OutputVolume::Route;
    const auto& p = d.p();
    const auto state = bluetooth.state();
    const auto route = audioRoute();
    const bool busy = bluetooth.busy();
    const bool scanning = state == State::Searching;
    const auto scanLabel = scanning ? "Scanning…" : state == State::Unavailable ? "Scan failed" : "Scan";
    const float radius = d.vfd() ? 2.f : 16.f;
    constexpr float edge = 2.f;
    constexpr float iconSize = 32.f;
    constexpr float hintSize = 26.f, hintMargin = 12.f;
    const int count = audioOutputRows();
    const float listHeight = audioHeadingHeight + count * settingsRowHeight;
    sheetListBox = settingsBox;
    sheetListLimit = std::max(0.f, audioContentHeight() + 8.f - settingsBox.h);
    sheetListScroll = std::clamp(sheetListScroll, 0.f, sheetListLimit);
    const Rect outputs{settingsLeft, settingsBox.y + 4.f - even(sheetListScroll), settingsWidth, listHeight};

    const auto divide = [&](Rect group, Rect zone) {
        fillCardZone(d, {zone.x - 1, zone.y, 2, zone.h}, inset(group, edge), radius - edge, p.border);
    };
    const auto separate = [&](Rect group, float y) {
        d.rect({group.x + edge, y - 1, group.w - 2 * edge, 2}, p.border);
    };
    const auto pressZone = [&](Rect group, Rect zone, Action action, int data) {
        const bool down = (pressed && pressed->action == action && pressed->data == data && !dragging) ||
                          isUiHeld(action, data);
        shadePressedZone(d, zone, inset(group, edge), radius - edge,
                         down ? 1.f : activePressAmount(action, data, zone));
    };

    d.clip(settingsBox);
    hitClip = settingsBox;
    d.frame(outputs, radius, p.card, p.border);
    const Rect scan{outputs.x + outputs.w - audioActionWidth, outputs.y, audioActionWidth, audioHeadingHeight};
    if (!busy && !scanning) {
        hit(scan, Action::Option, audioHeaderSelection);
        pressZone(outputs, scan, Action::Option, audioHeaderSelection);
    }
    d.label("Audio Output", {outputs.x + 20, outputs.y, scan.x - outputs.x - 40, scan.h},
            Size::Sub, p.dim, Face::Display, Align::Left, true);
    divide(outputs, scan);
    d.label(scanLabel, scan, Size::Sub, scanning || busy ? p.dim : p.text, Face::Display, Align::Center, true);
    std::optional<Rect> focused;
    if (keypad && sheetSelection == audioHeaderSelection)
        focused = scan;

    for (int row = 0; row < count; ++row) {
        const Rect box{outputs.x, outputs.y + audioHeadingHeight + row * settingsRowHeight, outputs.w, settingsRowHeight};
        if (box.y + box.h <= settingsBox.y || box.y >= settingsBox.y + settingsBox.h)
            continue;
        separate(outputs, box.y);
        const auto* device = audioDevice(row);
        const auto deviceState = device ? bluetooth.stateFor(*device) : State::Idle;
        const bool paired = device && device->paired;
        const bool active = player.outputReady() &&
                            (device ? usesBluetoothOutput(*device) : route != Route::Bluetooth);
        const bool selected = sheetSelection == row;
        const Rect action{box.x + box.w - unpairActionWidth, box.y, unpairActionWidth, box.h};
        const Rect primary{box.x, box.y, box.w - (device ? action.w : 0.f), box.h};
        if (!busy) {
            hit(primary, Action::Option, row);
            pressZone(outputs, primary, Action::Option, row);
        }
        if (keypad && selected)
            focused = box;

        const float cy = box.y + box.h / 2;
        const Rect icon{box.x + 24, cy - iconSize / 2, iconSize, iconSize};
        const auto iconInk = active ? p.accent : p.dim;
        if (device)
            d.bluetoothIcon(icon, iconInk, device->batteryPercent);
        else
            d.icon(route == Route::Headphone ? "headphones" : "speaker", icon, iconInk);
        if (active)
            d.circle(icon.x + icon.w / 2, icon.y + icon.h + 8.f, 4, p.accent);

        const std::string_view status = device
            ? deviceState == State::Failed ? "Connection failed"
            : deviceState == State::UnpairFailed ? "Unpair failed"
            : ""
            : state == State::Disconnecting ? "Switching…"
            : state == State::DisconnectFailed ? "Switch failed"
            : route == Route::Headphone ? "Headphone" : route == Route::Speaker ? "Speaker" : "";
        const float right = primary.x + primary.w - 24;
        const float statusWidth = d.textWidth(status, Size::Sub, Face::Display);
        if (!status.empty())
            d.label(status, {right - statusWidth - 4, box.y, statusWidth + 4, box.h}, Size::Sub,
                    active ? p.accent : p.dim, Face::Display, Align::Right);
        const std::string_view name = device ? std::string_view(device->name) : "Built-in";
        const auto codec = device && active ? outputVolume.bluetoothCodec(device->id) : std::string_view{};
        const float codecW = codec.empty() ? 0.f : d.textWidth(codec, Size::Sub, Face::Mono) + 4;
        const float nameX = box.x + 82;
        const float nameW = std::max(0.f, right - nameX - statusWidth - 30 - (codecW > 0 ? codecW + 14 : 0.f));
        d.label(name, {nameX, box.y, nameW, box.h}, Size::Body,
                p.text, Face::Display, Align::Left, true, true);
        if (codecW > 0.f) {
            const float x = nameX + std::min(nameW, d.textWidth(name, Size::Body, Face::Display, true)) + 14;
            d.label(codec, {x, box.y, codecW, box.h}, Size::Sub, p.dim, Face::Mono);
        }
        if (!device)
            continue;

        divide(outputs, action);
        if (deviceState == State::Pairing || deviceState == State::Unpairing) {
            d.label(deviceState == State::Pairing ? "Connecting…" : "Unpairing…", action, Size::Sub, p.dim,
                    Face::Display, Align::Center, true);
        } else if (paired) {
            const bool armed = device->id == armedBluetoothDevice;
            if (!busy)
                hit(action, Action::BluetoothUnpair, row);
            if (armed)
                fillCardZone(d, action, inset(outputs, edge), radius - edge, p.danger);
            else if (!busy)
                pressZone(outputs, action, Action::BluetoothUnpair, row);
            const auto ink = armed ? p.accentInk : busy ? p.dim : p.text;
            const float hintX = action.x + action.w - hintSize - hintMargin;
            d.label(armed ? "Unpair?" : "Unpair", action, Size::Sub, ink, Face::Display, Align::Center, true);
            if (selected)
                d.icon("keycap-y", {hintX, cy - hintSize / 2, hintSize, hintSize}, ink, 0);
        } else {
            if (!busy)
                hit(action, Action::Option, row);
            d.label("Pair", action, Size::Sub, busy ? p.dim : p.text, Face::Display, Align::Center, true);
        }
    }

    if (const auto* device = audioSettingsDevice()) {
        const auto& details = *device->airPods;
        const Rect group{outputs.x, outputs.y + outputs.h + settingsGroupGap, outputs.w,
                         settingsHeadingHeight + (details.noise ? 2 : 1) * settingsRowHeight + audioAboutHeight};
        d.frame(group, radius, p.card, p.border);
        const auto noiseState = bluetooth.stateFor(*device);
        const std::string_view detail = noiseState == State::SettingNoise ? "Changing…"
            : noiseState == State::NoiseFailed ? "Could not change noise control"
            : details.noise == NoiseMode::Adaptive ? "Adaptive" : "";
        d.label(device->name, {group.x + 20, group.y, group.w - (detail.empty() ? 40 : 410), settingsHeadingHeight},
                Size::Sub, p.dim, Face::Display, Align::Left, true, true);
        if (!detail.empty())
            d.label(detail, {group.x + group.w - 390, group.y, 370, settingsHeadingHeight},
                    Size::Sub, p.dim, Face::Display, Align::Right);
        const float rowsY = group.y + settingsHeadingHeight;
        const Rect battery{group.x, rowsY + (details.noise ? settingsRowHeight : 0), group.w, settingsRowHeight};
        separate(group, battery.y);
        d.label("Battery", {battery.x + 20, battery.y, settingsLabelWidth - 34, battery.h},
                Size::Body, p.text, Face::Display, Align::Left, true);
        const auto valueCell = [&](Rect row, int index, int cells) {
            const float width = row.w - settingsLabelWidth;
            const float left = row.x + settingsLabelWidth + even(width * index / cells);
            const float right = row.x + settingsLabelWidth + even(width * (index + 1) / cells);
            return Rect{left, row.y, right - left, row.h};
        };
        const auto drawBattery = [&](Rect cell, std::string_view ear,
                                     const std::optional<BluetoothPairing::BatteryReading>& info) {
            divide(group, cell);
            const auto level = info ? std::to_string(info->percent) + "%" : "—";
            constexpr float gap = 12.f;
            const float labelW = ear.empty() ? 0.f : d.textWidth(ear, Size::Sub, Face::Display, true) + gap;
            const float levelW = d.textWidth("100%", Size::Sub, Face::Mono, true) + 4;
            const float x = cell.x + even((cell.w - iconSize - gap - labelW - levelW) / 2.f);
            const float y = cell.y + (cell.h - iconSize) / 2;
            d.icon(info && info->charging ? "battery-charging" : "battery", {x, y, iconSize, iconSize}, p.dim, 0);
            if (info && !info->charging)
                d.rect({x + 4, y + 12, 20.f * info->percent / 100.f, 8}, p.dim);
            if (!ear.empty())
                d.label(ear, {x + iconSize + gap, cell.y, labelW, cell.h},
                        Size::Sub, p.text, Face::Display, Align::Left, true);
            d.label(level, {x + iconSize + gap + labelW, cell.y, levelW, cell.h},
                    Size::Sub, p.dim, Face::Mono, Align::Left, true);
        };
        if (details.headset) {
            drawBattery(valueCell(battery, 0, 1), {}, details.headset);
        } else {
            drawBattery(valueCell(battery, 0, 2), "Left", details.left);
            drawBattery(valueCell(battery, 1, 2), "Right", details.right);
        }

        if (details.noise) {
            const Rect noise{group.x, rowsY, group.w, settingsRowHeight};
            separate(group, noise.y);
            d.label("Noise Control", {noise.x + 20, noise.y, settingsLabelWidth - 32, noise.h},
                    Size::Body, p.text, Face::Display, Align::Left, true);
            for (int i = 0; i < static_cast<int>(noiseModes.size()); ++i) {
                const auto cell = valueCell(noise, i, noiseModes.size());
                if (!busy) {
                    hit(cell, Action::NoiseMode, i);
                    pressZone(group, cell, Action::NoiseMode, i);
                }
                divide(group, cell);
                const bool active = details.noise == noiseModes[i];
                d.label(noiseLabels[i], inset(cell, 6), Size::Sub, active ? p.accent : p.text,
                        Face::Display, Align::Center, true);
                if (active) {
                    d.circle(cell.x + even(cell.w / 2), cell.y + cell.h - 14, 3, p.accent);
                    if (keypad && sheetSelection == count)
                        focused = cell;
                }
            }
            if (keypad && sheetSelection == count && !focused)
                focused = noise;
        }

        const Rect about{group.x, battery.y + battery.h, group.w, audioAboutHeight};
        separate(group, about.y);
        d.label("About", {about.x + 20, about.y, settingsLabelWidth - 34, about.h},
                Size::Body, p.text, Face::Display, Align::Left, true);
        const float left = about.x + settingsLabelWidth;
        const Rect fields{left, about.y, about.w - settingsLabelWidth, about.h};
        divide(group, fields);
        std::string values;
        const auto append = [&](std::string_view value, std::string_view prefix = {}) {
            if (value.empty())
                return;
            if (!values.empty())
                values += ", ";
            values += prefix;
            values += value;
        };
        if (details.info) {
            append(details.info->modelNumber);
            append(details.info->version, "Version ");
            append(details.info->serialNumber);
        }
        d.label(values.empty() ? "—" : values, {fields.x + 18, fields.y, fields.w - 36, fields.h},
                Size::Sub, p.text, Face::Display, Align::Left, false, true);
    }

    if (focused)
        d.strokeRound(inset(*focused, 4), d.vfd() ? 2.f : 10.f, p.accent, 4);
    d.unclip();
    hitClip.reset();
    drawScrollbar(d, {railBox.x, settingsBox.y, railBox.w, settingsBox.h}, sheetListScroll,
                  sheetListLimit, Action::SheetRail, dotRailTicks);
}

void DeckUi::settingsTabBar(Draw& d)
{
    const auto& p = d.p();
    constexpr float edge = 2.f;
    constexpr Rect cover{0, 0, fullPanel.w, tabBarHeight};
    constexpr float closeWidth = 88.f;
    constexpr Rect close{tabBarFrame.x + tabBarFrame.w - closeWidth, 0, closeWidth, tabBarHeight};
    const auto interior = inset(tabBarFrame, edge);
    hits.clear();
    d.rect(cover, p.bg);
    d.round(tabBarFrame, tabBarRadius, p.border);
    d.round(interior, tabBarRadius - edge, p.elevated);
    hit(close, Action::Back);
    const bool closeDown = (pressed && pressed->action == Action::Back && !dragging) || isUiHeld(Action::Back, 0);
    const float closePress = closeDown ? 1.f : activePressAmount(Action::Back, 0, close);
    if (closePress > 0.f)
        fillCardZone(d, close, interior, tabBarRadius - edge, mix(p.elevated, p.raised, closePress));
    d.rect({close.x - edge / 2, close.y, edge, cover.h - edge}, p.border);
    constexpr float iconSize = 32.f;
    d.icon("close", {close.x + (close.w - iconSize) / 2, (close.h - edge - iconSize) / 2, iconSize, iconSize},
           mix(p.text, p.accent, closePress));
    constexpr std::array names{"Settings", "Audio"};
    constexpr std::array icons{"settings", "speaker"};
    constexpr float tabWidth = (tabBarFrame.w - closeWidth) / 2.f;
    constexpr float gap = 12.f;
    for (int i = 0; i < static_cast<int>(names.size()); ++i) {
        const Rect box{tabBarFrame.x + tabWidth * i, 0, tabWidth, cover.h};
        const Rect face{box.x, box.y, box.w, box.h - edge};
        const bool active = (sheet == Sheet::Output) == (i == 1);
        hit(box, Action::PanelTab, i);
        const float press = activePressAmount(Action::PanelTab, i, box);
        if (active || press > 0.f)
            fillCardZone(d, face, interior, tabBarRadius - edge, mix(active ? p.card : p.elevated, p.raised, press));
        const float labelW = d.textWidth(names[i], Size::Sub, Face::Display, true);
        const float x = box.x + even((box.w - iconSize - gap - labelW) / 2.f);
        d.icon(icons[i], {x, (face.h - iconSize) / 2, iconSize, iconSize}, active ? p.accent : p.dim);
        d.label(names[i], {x + iconSize + gap, box.y, labelW + 4, face.h}, Size::Sub,
                active ? p.text : p.dim, Face::Display, Align::Left, true);
    }
    d.rect({tabBarFrame.x + tabWidth - edge / 2, 0, edge, cover.h - edge}, p.border);
}

void DeckUi::settingsUi(Draw& d)
{
    const auto& p = d.p();
    constexpr float edge = 2.f;
    const float radius = d.vfd() ? 2.f : 16.f;

    settingsLimit = std::max(0.f, settingsContentHeight() + 8.f - settingsBox.h);
    settingsScroll = std::clamp(settingsScroll, 0.f, settingsLimit);
    settingsScrollTarget = std::clamp(settingsScrollTarget, 0.f, settingsLimit);
    const float top = settingsBox.y + 4.f - even(settingsScroll);
    d.clip(settingsBox);
    hitClip = settingsBox;

    std::optional<Rect> focused;
    const auto rowBox = [&](int row) {
        return Rect{settingsLeft, top + settingsRowOffset(row), settingsWidth, settingsHeightForRow(row)};
    };
    const auto drawGroup = [&](Rect first, Rect last, std::string_view title) {
        const Rect group{first.x, first.y - settingsHeadingHeight, first.w,
                         last.y + last.h - first.y + settingsHeadingHeight};
        d.frame(group, radius, p.card, p.border);
        d.label(title, {group.x + 20, group.y, group.w - 40, settingsHeadingHeight}, Size::Sub,
                p.dim, Face::Display, Align::Left, true);
        return group;
    };
    const auto rowDivider = [&](Rect group, float y) {
        d.rect({group.x + edge, y - edge / 2, group.w - 2 * edge, edge}, p.border);
    };
    const auto columnDivider = [&](Rect group, Rect zone) {
        if (zone.x <= group.x)
            return;
        const auto interior = inset(group, edge);
        fillCardZone(d, {zone.x - edge / 2, zone.y, edge, zone.h}, interior, radius - edge, p.border);
    };
    const auto rowLabel = [&](Rect row, int index, std::string_view label, std::string_view status = {}) {
        const Rect title{row.x + 20, row.y, settingsLabelWidth - 36, row.h};
        auto labelBox = title;
        if (!status.empty()) {
            labelBox.y += 10;
            labelBox.h = 28;
            d.label(status, {title.x, row.y + 40, title.w, 26}, Size::Sub, p.dim,
                    Face::Display, Align::Left, false, true);
        }
        d.label(label, labelBox, Size::Body, p.text, Face::Display, Align::Left, true);
        if (keypad && sheetSelection == index)
            focused = row;
    };
    const auto optionZone = [&](Rect row, int index, int count, float labelWidth = settingsLabelWidth) {
        const float width = row.w - labelWidth;
        const float left = row.x + labelWidth + even(width * index / count);
        const float right = row.x + labelWidth + even(width * (index + 1) / count);
        return Rect{left, row.y, right - left, row.h};
    };
    const auto segment = [&](Rect group, Rect zone, int option, std::string_view label, bool selected,
                             bool enabled = true, bool focus = false, std::optional<Color> swatch = std::nullopt) {
        if (enabled) {
            hit(zone, Action::Option, option);
            const bool down = (pressed && pressed->action == Action::Option && pressed->data == option && !dragging) ||
                              isUiHeld(Action::Option, option);
            const float press = down ? 1.f : activePressAmount(Action::Option, option, zone);
            shadePressedZone(d, zone, inset(group, edge), radius - edge, press);
        }
        columnDivider(group, zone);
        const Color ink = !enabled ? p.muted : selected ? p.accent : p.text;
        if (swatch) {
            constexpr float dot = 14, gap = 8;
            const float labelWidth = std::min(d.textWidth(label, Size::Sub, Face::Display, true),
                                              zone.w - dot - gap - 16);
            const float x = zone.x + even((zone.w - dot - gap - labelWidth) / 2);
            d.circle(x + dot / 2, zone.y + zone.h / 2, dot / 2, *swatch);
            d.label(label, {x + dot + gap, zone.y, labelWidth, zone.h}, Size::Sub, ink,
                    Face::Display, Align::Left, true, true);
        } else {
            d.label(label, {zone.x + 8, zone.y, zone.w - 16, zone.h}, Size::Sub, ink,
                    Face::Display, Align::Center, true, true);
        }
        if (selected && enabled)
            d.circle(zone.x + even(zone.w / 2), zone.y + zone.h - 14, 3, p.accent);
        if (focus)
            focused = zone;
    };

    const auto brightnessRow = rowBox(BrightnessRow);
    const auto display = drawGroup(brightnessRow, rowBox(WifiRow - 1), "Display");
    rowLabel(brightnessRow, BrightnessRow, "Brightness");
    const auto brightnessControl = optionZone(brightnessRow, 0, 1);
    columnDivider(display, brightnessControl);
    const float trackY = brightnessRow.y + 22.f;
    d.round({brightnessTrackLeft, trackY - 4, brightnessTrackWidth, 8}, 4, p.border);
    const int brightness = brightnessStep();
    for (int i = 0; i < static_cast<int>(std::size(brightnessLevels)); ++i) {
        const float x = brightnessTrackLeft + even(i * brightnessTrackWidth / (std::size(brightnessLevels) - 1));
        const bool selected = brightness == i;
        d.circle(x, trackY, selected ? 10 : 5, selected ? p.accent : p.strong);
        d.label(std::to_string(brightnessLevels[i]) + "%", {x - 30, brightnessRow.y + 36, 60, 28},
                Size::Sub, selected ? p.accent : p.dim, Face::Mono, Align::Center, true);
    }
    hit(brightnessControl, Action::Brightness);

    const auto themeRow = rowBox(VisualThemeRow);
    rowLabel(themeRow, VisualThemeRow, "Theme");
    for (int i = 0; i < static_cast<int>(std::size(themeNames)); ++i)
        segment(display, optionZone(themeRow, i, std::size(themeNames)), i, themeNames[i], static_cast<int>(theme) == i);

    const auto accentRow = rowBox(AccentRow);
    rowLabel(accentRow, AccentRow, "Accent Color");
    const auto presets = accentPresets(theme);
    const int accent = currentAccent();
    for (int i = 0; i < static_cast<int>(presets.size()); ++i)
        segment(display, optionZone(accentRow, i, presets.size()), 10 + i, presets[i].name,
                accent == i, true, false, presets[i].swatch);

    const auto timeRow = rowBox(TimeFormatRow);
    rowLabel(timeRow, TimeFormatRow, "Time Format");
    segment(display, optionZone(timeRow, 0, 2), 50, "12-Hour", !clock24h);
    segment(display, optionZone(timeRow, 1, 2), 51, "24-Hour", clock24h);
#if DECKDS_ENABLE_SET_CLOCK
    const auto clockRow = rowBox(SetClockRow);
    rowLabel(clockRow, SetClockRow, "Set Clock", clockString() + (clockOffsetMinutes == 0 ? " (Auto)" : " (Manual)"));
    constexpr std::array clockLabels{"-1 hr", "+1 hr", "-1 min", "+1 min", "Sync"};
    for (int i = 0; i < static_cast<int>(clockLabels.size()); ++i)
        segment(display, optionZone(clockRow, i, clockLabels.size()), 60 + i, clockLabels[i],
                i == 4 && clockOffsetMinutes == 0, true, keypad && sheetSelection == SetClockRow && clockBtnFocus == i);
#endif
    for (int i = BrightnessRow; i < WifiRow; ++i)
        rowDivider(display, rowBox(i).y);

    const auto wifi = rowBox(WifiRow);
    d.frame(wifi, radius, p.card, p.border);
    rowLabel(wifi, WifiRow, "Wi-Fi", wifiRadioLabel(wifiRadio));
    const bool canSwitchWifi = wifiRadio != WifiRadioState::Unavailable;
    constexpr std::array wifiOffsets{0.f, 144.f, settingsWidth - settingsLabelWidth - 144.f,
                                      settingsWidth - settingsLabelWidth};
    for (int i = 0; i < static_cast<int>(wifiLabels.size()); ++i) {
        const Rect zone{wifi.x + settingsLabelWidth + wifiOffsets[i], wifi.y,
                        wifiOffsets[i + 1] - wifiOffsets[i], wifi.h};
        segment(wifi, zone, firstWifiOption + i, wifiLabels[i], static_cast<int>(wifiMode) == i, canSwitchWifi);
    }

    const auto sfxRow = rowBox(SfxRow);
    const auto sfxVolume = rowBox(SfxVolumeRow);
    const auto sfxOutput = rowBox(SfxOutputRow);
    const auto sound = drawGroup(sfxRow, sfxOutput, "Sound Effects");
    rowLabel(sfxRow, SfxRow, "Feedback");
    segment(sound, optionZone(sfxRow, 0, 2), 5, "On", player.sfx);
    segment(sound, optionZone(sfxRow, 1, 2), 6, "Mute", !player.sfx);
    rowLabel(sfxVolume, SfxVolumeRow, "Volume");
    constexpr std::array volumeLabels{"Low", "Mid", "High"};
    for (int i = 0; i < static_cast<int>(volumeLabels.size()); ++i)
        segment(sound, optionZone(sfxVolume, i, volumeLabels.size()), 20 + i,
                volumeLabels[i], player.sfxVolume == i);
    rowLabel(sfxOutput, SfxOutputRow, "Output");
    segment(sound, optionZone(sfxOutput, 0, 2), 30, "Current Output", !player.sfxSpeaker);
    segment(sound, optionZone(sfxOutput, 1, 2), 31, "Built-in Speaker", player.sfxSpeaker);
    for (int i = SfxRow; i <= SfxOutputRow; ++i)
        rowDivider(sound, rowBox(i).y);

    const auto lidRow = rowBox(LidCloseRow);
    d.frame(lidRow, radius, p.card, p.border);
    rowLabel(lidRow, LidCloseRow, "Lid Close");
    segment(lidRow, optionZone(lidRow, 0, 2), 3, "Continue Playing", pocket);
    segment(lidRow, optionZone(lidRow, 1, 2), 4, "Pause", !pocket);

    if (mediaSupported()) {
        const auto library = rowBox(LibraryScanRow);
        d.frame(library, radius, p.card, p.border);
        const Rect heading{library.x + 20, library.y, library.w - 40, settingsHeadingHeight};
        d.label("Library", heading, Size::Sub, p.dim, Face::Display, Align::Left, true);
        if (musicSync)
            drawLibraryStatus(d, heading, "Syncing", musicSync->checked, musicSync->total, musicSync->started);
        else if (musicScan)
            drawLibraryStatus(d, heading, "Scanning", musicScan->checked, musicScan->total, musicScan->started);
        const bool canScan = canScanMusic();
        const bool canSync = canSyncMusic();
        const int lastAction = canSync ? librarySyncOption : fullScanOption;
        const int focusedAction = std::min(quickScanOption + libraryScanFocus, lastAction);
        const bool canReview = musicRemovalPending() && !removingMissingFiles;
        const bool focus = keypad && sheetSelection == LibraryScanRow;
        const Rect actions{library.x, library.y + settingsHeadingHeight, library.w, settingsRowHeight};
        if (focus && !canScan && !canReview)
            focused = library;
        segment(library, optionZone(actions, 0, 4, 0), quickScanOption, "Quick Scan", false,
                canScan, focus && canScan && focusedAction == quickScanOption);
        segment(library, optionZone(actions, 1, 4, 0), fullScanOption, "Full Scan", false,
                canScan, focus && canScan && focusedAction == fullScanOption);
        segment(library, optionZone(actions, 2, 4, 0), librarySyncOption, "Sync", false,
                canSync, focus && canSync && focusedAction == librarySyncOption);
        segment(library, optionZone(actions, 3, 4, 0), reviewMissingOption,
                removingMissingFiles ? "Removing…" : "Review Missing", false, canReview, focus && canReview);
        rowDivider(library, actions.y);
    }

    if (focused)
        d.strokeRound(inset(*focused, 4), d.vfd() ? 2.f : 10.f, p.accent, 4);
    d.unclip();
    hitClip.reset();
    drawScrollbar(d, {railBox.x, settingsBox.y, railBox.w, settingsBox.h}, settingsScroll,
                  settingsLimit, Action::SettingsRail, dotRailTicks);
}

void DeckUi::overlay(Draw& d)
{
    const auto& p = d.p();
    hits.clear();

    d.rect(fullPanel, color(0x08090c, 214));
    if (sheet == Sheet::MissingFiles) {
        const auto card = centeredSheet(276);
        const float top = card.y;
        d.frame(card, d.vfd() ? 2 : 22, p.card, p.strong);
        d.label("Missing Files", {88, top + 22, 760, 44}, Size::Title, p.text, Face::Display, Align::Left, true);
        const auto count = std::to_string(missingFileCount) +
                           (missingFileCount == 1 ? " file was not found." : " files were not found.");
        d.label(count, {88, top + 82, 848, 36}, Size::Body, p.text, Face::Display, Align::Left, true);
        d.label("Remove the missing entries from the index?", {88, top + 124, 848, 36}, Size::Body, p.dim);
        button(d, {872, top + 26, 64, 64}, Action::Back, 0, "close", {}, false, false, 32, p.elevated);
        button(d, {88, top + 182, 418, 68}, Action::Option, 0, {}, "Keep", sheetSelection == 0,
               false, 32, p.elevated, p.text, 32, 14, false, Size::Body);
        button(d, {518, top + 182, 418, 68}, Action::Option, 1, {}, "Remove", sheetSelection == 1,
               false, 32, p.elevated, p.danger, 32, 14, false, Size::Body);
        return;
    }

    const Track* track = (contextTrack >= 0 && contextTrack < static_cast<int>(player.tracks.size()))
                       ? &player.tracks[contextTrack] : nullptr;
    const auto items = options();

    if (sheet == Sheet::LibrarySync) {
        const int count = static_cast<int>(items.size());
        const float listHeight = std::min(5, count) * sheetOptionPitch;
        const auto card = centeredSheet(116.f + listHeight);
        const float radius = d.vfd() ? 2.f : 22.f;
        d.frame(card, radius, p.card, p.border);
        const auto header = sheetHeader(d, card, radius);
        d.label("Sync Library", {88, header.y, header.w - 48.f, header.h}, Size::Title,
                p.text, Face::Display, Align::Left, true);
        sheetListBox = {84, card.y + 106.f, 856, listHeight};
        sheetListLimit = count * sheetOptionPitch - listHeight;
        d.clip(sheetListBox);
        hitClip = sheetListBox;
        for (int i = 0; i < count; ++i) {
            const float y = sheetListBox.y + 4.f + i * sheetOptionPitch - even(sheetListScroll);
            if (y + syncPickerRowHeight > sheetListBox.y && y < sheetListBox.y + sheetListBox.h)
                sheetOption(d, {92, y, sheetListLimit > 0.f ? 808.f : 840.f, syncPickerRowHeight},
                            items[i], i, keypad && sheetSelection == i);
        }
        d.unclip();
        hitClip.reset();
        if (sheetListLimit > 0.f)
            drawScrollbar(d, {910, sheetListBox.y, 30, sheetListBox.h}, sheetListScroll,
                          sheetListLimit, Action::SheetRail, dotRailTicks);
        return;
    }

    if (sheet == Sheet::Track) {
        const int rows = (static_cast<int>(items.size()) + 1) / 2;
        const auto card = centeredSheet(124.f + rows * sheetOptionPitch);
        const float top = card.y;
        const float radius = d.vfd() ? 2.f : 22.f;
        d.frame(card, radius, p.card, p.border);
        const auto header = sheetHeader(d, card, radius);
        if (track) {
            d.label(track->title, {88, top + 18, header.w - 48.f, 36}, Size::Body,
                    p.text, Face::Display, Align::Left, true, true);
            const std::string subtitle = std::string(track->artist) + " — " + std::string(track->album);
            d.label(subtitle, {88, top + 56, header.w - 48.f, 28}, Size::Sub,
                    p.dim, Face::Mono, Align::Left, false, true);
        }
        constexpr float width = 414.f;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const Rect box{92.f + (i % 2) * (width + 12.f), top + 110.f + (i / 2) * sheetOptionPitch, width, 78};
            sheetOption(d, box, items[i], i, keypad && sheetSelection == i);
        }
        return;
    }

    if (sheet == Sheet::Order) {
        const int fieldRows = (static_cast<int>(items.size()) + 1) / 2;
        const auto card = centeredSheet(124.f + fieldRows * sheetOptionPitch);
        const float radius = d.vfd() ? 2.f : 22.f;
        d.frame(card, radius, p.card, p.border);
        const auto header = sheetHeader(d, card, radius);

        const std::string_view heading = tab == Tab::Songs ? "Order Songs"
                                       : tab == Tab::Artists ? "Order Artists"
                                       : "Order Albums";
        d.label(heading, {88, header.y, header.w - 48.f, header.h}, Size::Title, p.text,
                Face::Display, Align::Left, true);

        constexpr float w = 414.f;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const Rect box{92.f + (i % 2) * (w + 12.f), card.y + 110.f + (i / 2) * sheetOptionPitch, w, 78};
            sheetOption(d, box, items[i], i, keypad && sheetSelection == i);
        }
        return;
    }

    if (sheet == Sheet::Playlist) {
        const bool typing = input == Input::Playlist;
        const int maxVisibleRows = typing ? 2 : 4;
        const int shownRows = std::min(maxVisibleRows, static_cast<int>(items.size()));
        const auto card = typing ? Rect{62, 84, 900, 378} : centeredSheet(204.f + shownRows * sheetOptionPitch);
        const float top = card.y;
        const float radius = d.vfd() ? 2.f : 22.f;
        d.frame(card, radius, p.card, p.border);
        const auto header = sheetHeader(d, card, radius);
        d.label(track ? "Add to Playlist" : "Playlists",
                {88, top + 18, header.w - 48.f, 36}, Size::Title, p.text, Face::Display, Align::Left, true);
        const std::string sub = track ? std::string(track->title) + " — " + std::string(track->artist)
                                      : std::string("Create a new playlist");
        d.label(sub, {88, top + 56, header.w - 48.f, 26}, Size::Sub, p.dim, Face::Mono, Align::Left, false, true);

        const float listTop = top + 110.f;
        const float listH = shownRows * sheetOptionPitch;
        d.clip({84, listTop - 4, 856, listH + 8});
        hitClip = Rect{84, listTop - 4, 856, listH + 8};
        const int startIdx = std::clamp(sheetSelection - shownRows + 1, 0,
                                        std::max(0, static_cast<int>(items.size()) - shownRows));
        for (int i = startIdx; i < std::min(static_cast<int>(items.size()), startIdx + shownRows); ++i) {
            const Rect box{92, listTop + (i - startIdx) * sheetOptionPitch, 840, 78};
            sheetOption(d, box, items[i], i, keypad && !typing && sheetSelection == i, track != nullptr);
        }
        d.unclip();
        hitClip.reset();

        const float inputY = top + card.h - 82.f;
        const Rect inputBox{92, inputY, 692, 62};
        const bool inputFocus = typing || (keypad && sheetSelection == static_cast<int>(items.size()));
        sheetControl(d, inputBox, Action::NewPlaylist, 1, inputFocus);
        d.label(playlistName.empty() ? "New playlist name…" : std::string_view(playlistName),
                {inputBox.x + 18, inputBox.y, inputBox.w - 36, inputBox.h},
                Size::Sub, playlistName.empty() ? p.muted : p.text, Face::Display, Align::Left, false, true, 600);
        const Rect create{796, inputY, 136, 62};
        const bool createFocus = keypad && !typing && sheetSelection == static_cast<int>(items.size()) + 1;
        sheetControl(d, create, Action::CreatePlaylist, 0, createFocus);
        d.label("Create", create, Size::Sub, p.text, Face::Display, Align::Center, true);

        if (typing)
            keypadUi(d);
        return;
    }

    if (sheet == Sheet::Info) {
        const auto card = centeredSheet(612.f);
        const float radius = d.vfd() ? 2.f : 22.f;
        d.frame(card, radius, p.card, p.border);
        const auto header = sheetHeader(d, card, radius);
        const float titleX = 88.f + (track ? header.h : 0.f);
        if (track) {
            d.art(track, {header.x, header.y, header.h, header.h}, radius - 2, false, ArtCorners::TopLeft);
            d.rect({header.x + header.h, header.y, 2, header.h}, p.border);
        }
        d.label("Get Info", {titleX, header.y, header.x + header.w - 24.f - titleX, header.h},
                Size::Title, p.text, Face::Display, Align::Left, true);
        if (!track)
            return;

        struct InfoRow { std::string_view label; std::string value; bool full; bool mono; bool wrap = false; };
        char sizeBuf[32];
        std::snprintf(sizeBuf, sizeof(sizeBuf), "%.1f MB", static_cast<double>(track->bytes) / (1024.0 * 1024.0));
        const std::string depth = track->bitDepth > 0 ? std::to_string(track->bitDepth) + "-bit" : "";
        const std::string codecKind = track->lossless ? "Lossless" : "Lossy";

        std::vector<InfoRow> specs{
            {"TITLE", std::string(track->title), true, false, true},
            {"ARTIST", std::string(track->artist), true, false, true},
            {"ALBUM", std::string(track->album), true, false, true},
            {"YEAR", track->year > 0 ? std::to_string(track->year) : "—", false, true},
            {"TRACK / DISC",
             "Disc " + std::to_string(track->disc) + " / Track " + twoDigits(track->number), false, true},
            {"DURATION", timecode(track->duration), false, true},
            {"FORMAT", std::string(track->format) + " (" + codecKind + ")", false, true},
            {"SAMPLE RATE", std::string(track->rate) + (depth.empty() ? "" : "  " + depth), false, true},
            {"BITRATE", std::string(track->bitrate), false, true},
            {"CHANNELS", std::to_string(track->channels), false, true},
            {"FILE SIZE", sizeBuf, false, true},
            {"MODIFIED DATE", std::string(track->modified), false, true},
        };
        if (track->missing)
            specs.push_back({"FILE STATUS", "Missing", true, false});
        specs.push_back({"FILE PATH", std::string(track->path), true, false, true});

        constexpr float lineHeight = 30.f;
        constexpr float rowHeight = 80.f;
        constexpr float textPadding = 24.f;
        const auto interior = inset(card, 2);
        const float tableTop = header.y + header.h + 2.f;
        sheetListBox = {interior.x, tableTop, interior.w, interior.y + interior.h - tableTop};
        const float halfWidth = sheetListBox.w / 2;
        struct InfoCell {
            Rect box;
            const InfoRow* spec;
            std::vector<std::string> lines;
        };
        std::vector<InfoCell> cells;
        float curY = 0;
        int col = 0;
        for (const auto& sp : specs) {
            if (sp.full) {
                if (col == 1) { curY += rowHeight; col = 0; }
                auto lines = sp.wrap ? d.wrapText(sp.value, sheetListBox.w - 2 * textPadding, Size::Sub, Face::Display, true)
                                     : std::vector<std::string>{};
                const float extraHeight = std::max<std::size_t>(1, lines.size()) - 1;
                const float h = rowHeight + extraHeight * lineHeight;
                cells.push_back({{sheetListBox.x, curY, sheetListBox.w, h}, &sp, std::move(lines)});
                curY += h;
            } else {
                cells.push_back({{sheetListBox.x + col * halfWidth, curY, halfWidth, rowHeight}, &sp, {}});
                if (++col == 2) { curY += rowHeight; col = 0; }
            }
        }
        if (col == 1) curY += rowHeight;
        sheetListLimit = std::max(0.f, curY - sheetListBox.h);
        sheetListScroll = std::clamp(sheetListScroll, 0.f, sheetListLimit);

        d.clip(sheetListBox);
        const float viewBottom = sheetListBox.y + sheetListBox.h;
        for (const auto& [box, sp, lines] : cells) {
            const Rect r{box.x, tableTop + box.y - even(sheetListScroll), box.w, box.h};
            if (r.y + r.h <= sheetListBox.y || r.y >= viewBottom)
                continue;
            if (box.x > sheetListBox.x)
                d.rect({r.x, r.y, 2, r.h}, p.border);
            if (box.x == sheetListBox.x && box.y + box.h < curY)
                fillCardZone(d, {r.x, r.y + r.h - 2, sheetListBox.w, 2}, interior, radius - 2, p.border);
            d.label(sp->label, {r.x + textPadding, r.y + 10, r.w - 2 * textPadding, 24}, Size::Caption,
                    p.muted, Face::Mono, Align::Left, true);
            Rect value{r.x + textPadding, r.y + 38, r.w - 2 * textPadding, lineHeight};
            if (lines.empty()) {
                d.label(sp->value, value, Size::Sub, p.text, sp->mono ? Face::Mono : Face::Display,
                        Align::Left, true, true);
            } else {
                for (const auto& line : lines) {
                    if (value.y >= viewBottom)
                        break;
                    if (value.y + value.h > sheetListBox.y)
                        d.label(line, value, Size::Sub, p.text, Face::Display, Align::Left, true);
                    value.y += lineHeight;
                }
            }
        }
        d.unclip();
    }
}

void DeckUi::targetScroll(float target, bool animate)
{
    settleToolbarAfterWheel = false;
    scrollFrom = scroll;
    scrollTarget = std::clamp(target, catalogScrollStart(), scrollLimit);
    scrollTime = animate ? 0 : 1;
    if (!animate)
        scroll = scrollTarget;
}

void DeckUi::targetSettingsScroll(float target, bool animate)
{
    settingsScrollFrom = settingsScroll;
    settingsScrollTarget = std::clamp(target, 0.f, settingsLimit);
    settingsScrollTime = animate ? 0 : 1;
    if (!animate)
        settingsScroll = settingsScrollTarget;
}

void DeckUi::scrollWithStick(float seconds)
{
    const float tilt = std::abs(analogY);
    if (tilt <= stickDeadZone || displaysOff() || showKeys || textInput())
        return;
    const float deflection = (tilt - stickDeadZone) / (1.f - stickDeadZone);
    const float step = std::copysign(deflection * deflection * seconds, analogY);
    const auto scrollBy = [&](float offset, float limit, float start = 0.f) {
        const float speed = std::max(720.f, (limit - start) / 3.f);
        return std::clamp(offset + step * speed, start, limit);
    };

    if (sheet == Sheet::Settings) {
        targetSettingsScroll(scrollBy(settingsScroll, settingsLimit), false);
    } else if (scrollableSheet()) {
        sheetListScroll = scrollBy(sheetListScroll, sheetListLimit);
    } else if (sheet == Sheet::None && tab != Tab::Deck && tabContent == TabContent::Ready) {
        const float next = scrollBy(scroll, scrollLimit, catalogScrollStart());
        if (next != scroll) {
            targetScroll(next, false);
            railPopup = .75f;
            if (tab == Tab::Queue)
                keypad = false;
        }
    }
}

float DeckUi::catalogScrollStart() const
{
    // The toolbar occupies the scroll range above the first item.
    return details.empty() && tab != Tab::Deck && tab != Tab::Queue ? -catalogToolbarHeight : 0.f;
}

void DeckUi::settleCatalogToolbar()
{
    const float start = catalogScrollStart();
    if (scroll > start && scroll < 0.f)
        targetScroll(scroll <= start / 2.f ? start : 0.f);
}

void DeckUi::finishCatalogPointerScroll()
{
    if (railToolbarHeight > 0.f && scroll > -railToolbarHeight) {
        if (input != Input::Search && scroll < 0.f)
            targetScroll(0.f);
        return;
    }
    railToolbarHeight = 0.f;
    settleCatalogToolbar();
}

float DeckUi::expectedCatalogHeight() const
{
    return catalogBottom - catalogTop - (details.empty() ? 0.f : catalogToolbarHeight);
}

float DeckUi::catalogScrollLimit(float viewHeight, float keyboardPad) const
{
    // Keep Up Next at the top even when the queue is short or empty.
    const auto& layout = list();
    return std::max(layout.upNextOffset, catalogInset + layout.contentHeight + catalogEndPadding + keyboardPad - viewHeight);
}

DeckUi::RowKey::RowKey(const Row& row)
    : source(row.source), queuePart(row.queuePart), track(row.track), playlist(row.playlist), title(row.title),
      subtitle(row.source == Tab::Albums ? row.subtitle : std::string{})
{
}

bool DeckUi::RowKey::matches(const Row& row) const
{
    if (row.source != source)
        return false;
    if (source == Tab::Songs)
        return row.queuePart == queuePart && (queuePart == QueuePart::Current || row.track == track);
    if (source == Tab::Playlists)
        return row.playlist == playlist;
    return row.title == title && (source != Tab::Albums || row.subtitle == subtitle);
}

DeckUi::CatalogPosition DeckUi::catalogPosition(bool useDisplayedRows) const
{
    const auto* root = rootCatalog();
    const auto& entries = useDisplayedRows ? (root ? root->list.rows : catalogRows.rows) : rows();
    CatalogPosition position{scrollTarget, selection, std::nullopt};
    if (selection >= 0 && selection < static_cast<int>(entries.size()))
        position.item.emplace(entries[selection]);
    return position;
}

void DeckUi::rememberRootPosition(bool useDisplayedRows)
{
    // Search clears on a tab change. Keep the position in the unfiltered catalog.
    if (tabContent == TabContent::Ready && tab != Tab::Deck && tab != Tab::Queue &&
        details.empty() && query.empty() && input != Input::Search) {
        const auto* root = rootCatalog();
        if (!useDisplayedRows || (root ? root->libraryRevision.has_value() : rowsValid))
            rootPositions[static_cast<int>(tab)] = catalogPosition(useDisplayedRows);
    }
}

void DeckUi::restoreCatalogPosition(const CatalogPosition& position, bool revealItem)
{
    const auto& entries = rows();
    selection = std::clamp(position.selection, 0, std::max(0, static_cast<int>(entries.size()) - 1));
    const float height = expectedCatalogHeight();
    scrollLimit = catalogScrollLimit(height);
    targetScroll(position.scroll, false);
    if (!position.item || entries.empty())
        return;

    const auto& key = *position.item;
    if (!key.matches(entries[selection])) {
        const auto found = std::ranges::find_if(entries, [&](const Row& row) { return key.matches(row); });
        if (found == entries.end())
            return;
        selection = static_cast<int>(found - entries.begin());
    }
    if (!revealItem)
        return;

    keypad = true;
    const Rect box = entries[selection].box;
    const float top = catalogInset + box.y;
    const float bottom = top + box.h;
    const float visibleTop = even(scroll);
    if (top < visibleTop)
        targetScroll(top);
    else if (bottom > visibleTop + height)
        targetScroll(std::max(0.f, bottom - height));
}

DeckUi::CatalogPosition DeckUi::defaultCatalogPosition() const
{
    CatalogPosition position;
    if (tab != Tab::Queue)
        return position;

    const auto& entries = rows();
    const auto target = std::ranges::find_if(entries, [](const Row& row) {
        return row.queuePart == QueuePart::UpNext || row.queuePart == QueuePart::EmptyUpNext;
    });
    position.selection = static_cast<int>(target - entries.begin());
    position.scroll = catalogRows.upNextOffset;
    return position;
}

void DeckUi::keepSelectedVisible()
{
    const auto& entries = rows();
    if (selection < 0 || selection >= static_cast<int>(entries.size()))
        return;
    const float expectedListH = expectedCatalogHeight();
    const float oskPad = (input == Input::Search && sheet == Sheet::None) ? 296.f : 0.f;
    scrollLimit = catalogScrollLimit(expectedListH, oskPad);

    const auto& row = entries[selection];
    const bool firstUpNext = row.queuePart == QueuePart::UpNext && row.queueIndex == 0;
    if (row.queuePart == QueuePart::EmptyUpNext || firstUpNext) {
        if (scrollTarget != catalogRows.upNextOffset)
            targetScroll(catalogRows.upNextOffset);
        return;
    }
    const Rect box = row.box;
    const float visible = std::max(60.f, expectedListH - oskPad);
    const float firstOffset = row.queuePart == QueuePart::UpNext ? catalogRows.upNextOffset : 0.f;
    float target = firstOffset > 0.f ? std::max(scrollTarget, firstOffset) : scrollTarget;
    if (box.y < target)
        target = std::max(firstOffset, box.y - 4.f);
    else if (box.y + box.h + 16.f > target + visible)
        target = std::max(0.f, box.y + box.h + 16.f - visible);
    if (target != scrollTarget)
        targetScroll(target);
}

void DeckUi::keepSettingsVisible()
{
    const int row = std::clamp(sheetSelection, 0, lastSettingsRow());
    const float rowY = settingsRowOffset(row);
    const float topY = row == BrightnessRow ? 0.f : rowY;
    const float botY = rowY + settingsHeightForRow(row) + 8.f;
    const float viewH = settingsBox.h;
    settingsLimit = std::max(0.f, settingsContentHeight() + 8.f - viewH);
    if (topY < settingsScrollTarget)
        targetSettingsScroll(topY);
    else if (botY > settingsScrollTarget + viewH)
        targetSettingsScroll(botY - viewH);
}

void DeckUi::scrubRail(float y)
{
    const bool scrollToolbar = catalogScrollStart() < 0.f;
    const Rect bounds = scrollToolbar && pressed ? pressed->box : listBox;
    if (bounds.h <= railThumbHeight)
        return;
    const float fraction = scrollRailFraction(bounds, y);
    if (scrollToolbar) {
        if (catalogRailLimit <= 0.f)
            return;
        const float offset = std::clamp(fraction, 0.f, 1.f) * catalogRailLimit;
        targetScroll(offset - railToolbarHeight, false);
    } else {
        targetScroll(fraction * scrollLimit, false);
    }
    railPopup = .75f;
}

void DeckUi::scrubSettingsRail(float y)
{
    if (settingsBox.h <= railThumbHeight)
        return;
    targetSettingsScroll(scrollRailFraction(settingsBox, y) * settingsLimit, false);
}

void DeckUi::scrubSheetRail(float y)
{
    if ((sheet != Sheet::Output && sheet != Sheet::LibrarySync) || sheetListLimit <= 0)
        return;
    const float fraction = std::clamp(scrollRailFraction(sheetListBox, y), 0.f, 1.f);
    sheetListScroll = static_cast<int>(std::lround(fraction * sheetListLimit));
}

void DeckUi::scrubPosition(Action which, float x)
{
    if (which == Action::Brightness) {
        const float step = (x - brightnessTrackLeft) * (std::size(brightnessLevels) - 1) / brightnessTrackWidth;
        activate(Action::Brightness, static_cast<int>(std::lround(step)));
    } else if (which == Action::Scrub) {
        player.seek((x - deckWave.x) / deckWave.w);
    }
}

OutputVolume::Level DeckUi::volumeState() const
{
    return outputVolume.level().value_or(OutputVolume::Level{player.volume, player.mute});
}

void DeckUi::setVolume(int value)
{
    const int percent = std::clamp(value, 0, 100);
    if (outputVolume.level()) {
        outputVolume.setPercent(percent);
    } else {
        player.volume = percent;
        if (percent > 0)
            lastNonZeroVolume = percent;
        player.mute = percent == 0;
    }
}

void DeckUi::adjustVolume(int delta)
{
    if (const auto hardware = outputVolume.level()) {
        setVolume(hardware->percent + delta);
        return;
    }
    player.adjustVolume(delta);
    if (player.volume > 0)
        lastNonZeroVolume = player.volume;
}

void DeckUi::setMuted(bool mute)
{
    if (outputVolume.level()) {
        outputVolume.setMuted(mute);
    } else {
        player.mute = mute;
        if (mute)
            lastNonZeroVolume = player.volume;
        else if (player.volume == 0)
            player.volume = lastNonZeroVolume > 0 ? lastNonZeroVolume : 76;
    }
}

void DeckUi::cycleStage()
{
    outgoingStage = stage;
    stage = static_cast<TopView>((static_cast<int>(stage) + 1) % static_cast<int>(TopView::Count));
    stageTime = 0;
}

void DeckUi::toggleLid()
{
    lid = !lid;
    if (lid) {
        if (!pocket)
            player.pause();
        cancelInput();
    }
}

void DeckUi::power(bool down, bool repeated)
{
    if (repeated)
        return;
    if (down) {
        powerDown = true;
        powerLong = false;
        powerTime = 0;
    } else if (powerDown) {
        const bool longPress = powerLong;
        cancelInput();
        if (!longPress) {
            if (poweredOff) poweredOff = false;
            else screenOff = !screenOff;
        }
    }
}

void DeckUi::setTab(int index, bool deferList)
{
    const int old = static_cast<int>(tab);
    if (index < 0 || index > 5) {
        player.chime("bump");
        return;
    }
    nextListStep = 0;
    rememberRootPosition(deferList);
    marqueeRow = touchSelectedTrack = -1;
    if (index != old) {
        sortFields[old] = sortField;
        sortDirections[old] = ascending;
        sortField = sortFields[index];
        ascending = sortDirections[index];
        tab = static_cast<Tab>(index);
        tabStart = tabWidths;
        tabTime = 0;
    }
    details.clear();
    railToolbarHeight = 0.f;
    query.clear();
    input = Input::None;
    toolFocus = false;
    searchAnim = 0;
    openSheet(Sheet::None);
    rowsValid = false;
    keypad = tab != Tab::Deck;
    if (tab == Tab::Queue)
        queueLabelTime = 0.f;
    if (deferList && (index != old || tabContent != TabContent::Ready)) {
        const auto tabAction = [](Action action) { return action == Action::Tab || action == Action::TabStep; };
        std::erase_if(hits, [&](const Hit& hit) { return !tabAction(hit.action); });
        if (pressed && !tabAction(pressed->action))
            pressed.reset();
        listPointer = false;
        settleToolbarAfterWheel = false;
        const auto* root = rootCatalog();
        if (tab != Tab::Deck && (!root || !rootCatalogCurrent(*root))) {
            // Show the selection this frame. Only the active tab can prepare a list on the next frame.
            tabContent = TabContent::ShowTabs;
            return;
        }
    }
    restoreTabList();
}

void DeckUi::restoreTabList()
{
    tabContent = TabContent::Ready;
    if (tab == Tab::Deck) {
        selection = 0;
        targetScroll(0, false);
    } else if (tab == Tab::Queue) {
        restoreCatalogPosition(defaultCatalogPosition());
    } else {
        restoreCatalogPosition(rootPositions[static_cast<int>(tab)]);
    }
}

void DeckUi::selectRow(int index)
{
    const auto& entries = rows();
    if (index < 0 || index >= static_cast<int>(entries.size()))
        return;
    const auto& row = entries[index];
    if (row.queuePart == QueuePart::EmptyUpNext)
        return;
    marqueeRow = -1;
    touchSelectedTrack = keypad ? -1 : row.track;
    if (row.queuePart != QueuePart::None) {
        if (row.queuePart == QueuePart::Current) {
            player.playToggle();
        } else {
            if (row.queuePart == QueuePart::Played)
                player.playNow(row.track);
            else
                player.playQueued(row.queueIndex);
            focusQueueCurrent();
        }
        return;
    }
    if (row.track >= 0) {
        std::vector<int> order;
        int playIdx = 0;
        for (const auto& entry : entries) {
            if (entry.track >= 0) {
                if (&entry == &row)
                    playIdx = static_cast<int>(order.size());
                order.push_back(entry.track);
            }
        }
        const auto mode = row.albumTrack ? Player::PlayOrder::InOrder : Player::PlayOrder::Current;
        if (player.playFrom(std::move(order), playIdx, mode))
            playbackScope = catalogPlaybackScope();
    } else {
        nextListStep = 0;
        rememberRootPosition();
        details.push_back({row, catalogPosition()});
        railToolbarHeight = 0.f;
        toolFocus = false;
        selection = 0;
        targetScroll(0, false);
    }
    rowsValid = false;
}

void DeckUi::focusQueueCurrent()
{
    const auto& entries = rows();
    const auto current = std::ranges::find(entries, QueuePart::Current, &Row::queuePart);
    selection = current == entries.end() ? 0 : static_cast<int>(current - entries.begin());
    keepSelectedVisible();
}

void DeckUi::followQueuePlaybackChange(int removedIndex, bool prepended)
{
    if (tab != Tab::Queue || tabContent != TabContent::Ready)
        return;

    // A press started before the queue changed carries an old row index.
    const auto queueRowAction = [](Action action) {
        return action == Action::Row || action == Action::RowMenu;
    };
    if (pressed && queueRowAction(pressed->action))
        pressed.reset();
    std::erase_if(heldKeyUi, [&](const auto& key) {
        if (!queueRowAction(key.second.first))
            return false;
        heldKeys.erase(key.first);
        return true;
    });
    if (queueRowAction(lastAction))
        releaseTime = 0;

    if (contextQueueIndex >= 0) {
        if (prepended)
            ++contextQueueIndex;
        else if (contextQueueIndex == removedIndex || player.queue.empty())
            contextQueueIndex = -1;
        else if (removedIndex >= 0 && contextQueueIndex > removedIndex)
            --contextQueueIndex;
    }
    if (selection < 0 || selection >= static_cast<int>(catalogRows.rows.size()))
        return;

    // Read the old cursor and viewport before rebuilding the queue rows.
    const auto& previous = catalogRows.rows[selection];
    const bool inPlayed = previous.queuePart == QueuePart::Played;
    if (inPlayed) {
        if (selection >= static_cast<int>(player.played.size())) {
            restoreCatalogPosition(defaultCatalogPosition());
            return;
        }
        if (scrollTarget < catalogRows.upNextOffset)
            return;
    }

    const int previousIndex = previous.queueIndex;
    const float previousUpNextOffset = catalogRows.upNextOffset;
    const float height = expectedCatalogHeight();
    const bool cursorVisible = keypad && previous.box.y + previous.box.h > scrollTarget &&
                               previous.box.y < scrollTarget + height;
    const auto position = defaultCatalogPosition();
    if (!inPlayed) {
        selection = position.selection;
        if (previousIndex >= 0 && prepended)
            selection += previousIndex + 1;
        else if (previousIndex > 0 && removedIndex >= 0 && removedIndex != previousIndex)
            selection += previousIndex - (removedIndex < previousIndex ? 1 : 0);
    }

    const bool wasAboveUpNext = scrollTarget < previousUpNextOffset;
    if (wasAboveUpNext && !cursorVisible)
        return;

    scrollLimit = catalogScrollLimit(height);
    if (cursorVisible && (wasAboveUpNext || selection == position.selection)) {
        targetScroll(position.scroll, false);
    } else {
        const float shift = position.scroll - previousUpNextOffset;
        scroll = std::clamp(scroll + shift, 0.f, scrollLimit);
        scrollFrom = std::clamp(scrollFrom + shift, 0.f, scrollLimit);
        scrollTarget = std::clamp(scrollTarget + shift, 0.f, scrollLimit);
    }
    if (cursorVisible)
        keepSelectedVisible();
}

void DeckUi::editQueueEntry(int index, bool remove)
{
    if (index < 0 || index >= static_cast<int>(player.queue.size()))
        return;
    if (!remove) {
        player.moveQueuedNext(index);
        restoreCatalogPosition(defaultCatalogPosition());
        return;
    }

    const auto& entries = rows();
    const int selected = selection >= 0 && selection < static_cast<int>(entries.size())
        ? entries[selection].queueIndex : -1;
    player.queue.erase(player.queue.begin() + index);
    if (selected > index || (selected == index && index > 0 && index == static_cast<int>(player.queue.size())))
        --selection;
    ++player.catalogRevision;
    if (selected >= 0 && keypad)
        keepSelectedVisible();
}

void DeckUi::openContext(int index, int playlist, QueuePart queuePart, int queueIndex)
{
    if (index >= 0 && index < static_cast<int>(player.tracks.size())) {
        contextTrack = index;
        contextPlaylist = playlist;
        contextQueuePart = queuePart;
        contextQueueIndex = queueIndex;
        openSheet(Sheet::Track);
    }
}

void DeckUi::openAlbum(int index)
{
    if (index < 0 || index >= static_cast<int>(player.tracks.size()))
        return;
    const auto& current = player.tracks[index];
    setTab(static_cast<int>(Tab::Albums));
    const auto& collection = rows();
    const auto found = std::ranges::find_if(collection, [&](const Row& row) {
        const auto& cover = player.tracks[row.cover];
        if (!current.albumId.empty() && !cover.albumId.empty())
            return current.albumId == cover.albumId;
        return row.title == current.album && cover.albumArtist == current.albumArtist;
    });
    if (found != collection.end())
        selectRow(static_cast<int>(found - collection.begin()));
}

void DeckUi::setSyncLibraries(std::vector<SyncLibrary> libraries)
{
    if (syncLibraries == libraries)
        return;
    if (sheet == Sheet::LibrarySync) {
        cancelInput();
        back();
    }
    syncLibraries = std::move(libraries);
}

void DeckUi::openSheet(Sheet next)
{
    const auto previous = sheet;
    if (sheet == Sheet::Output && next != Sheet::Output && !bluetooth.busy())
        bluetooth.cancel();
    if (next != sheet && sheet == Sheet::Settings)
        settingsSyncRequested = true;
    if (next != previous) {
        if (previous == Sheet::None)
            cancelInput();
        hits.clear();
    }
    if ((next == Sheet::Settings || next == Sheet::Output) && previous == Sheet::None) {
        settingsReturnKeypad = keypad;
        targetSettingsScroll(0.f, false);
    } else if (next == Sheet::None && settingsReturnKeypad) {
        keypad = *std::exchange(settingsReturnKeypad, std::nullopt);
    }
    armedBluetoothDevice.clear();
    sheet = next;
    sheetListScroll = 0;
    if (next == Sheet::Output) {
        sheetListLimit = 0;
        bluetooth.refreshPaired();
        sheetSelection = 0;
        if (audioRoute() == OutputVolume::Route::Bluetooth) {
            const auto& devices = bluetooth.devices();
            const auto active = std::ranges::find_if(devices, [&](const auto& device) {
                return usesBluetoothOutput(device);
            });
            if (active != devices.end())
                sheetSelection = firstBluetoothRow + static_cast<int>(active - devices.begin());
        }
        revealAudioOutputRow();
    } else if (next == Sheet::Settings) {
        sheetSelection = previous == Sheet::LibrarySync ? LibraryScanRow : BrightnessRow;
        if (previous == Sheet::LibrarySync)
            keepSettingsVisible();
    } else if (next == Sheet::Order) {
        const auto specs = sortSpecsFor(tab);
        sheetSelection = 0;
        for (size_t i = 0; i < specs.size(); ++i)
            if (specs[i].field == sortField)
                sheetSelection = static_cast<int>(i);
    } else {
        sheetSelection = 0;
    }
}

bool DeckUi::takeSettingsSyncRequest()
{
    return std::exchange(settingsSyncRequested, false);
}

void DeckUi::openInput(Input field)
{
    nextListStep = 0;
    if (field == Input::Search)
        rememberRootPosition();
    input = field;
    symbols = false;
    keySelection = 0;
    if (field == Input::Search) {
        toolFocus = false;
        targetScroll(catalogScrollStart());
    } else if (field == Input::Playlist) {
        if (sheet != Sheet::Playlist) {
            playlistName.clear();
            openSheet(Sheet::Playlist);
        }
    }
}

void DeckUi::closeInput(bool doConfirm)
{
    if (input == Input::Playlist) {
        if (doConfirm && playlistName.find_first_not_of(" \t") != std::string::npos) {
            Playlist value{playlistName, {}};
            if (contextTrack >= 0)
                value.tracks.push_back(contextTrack);
            player.playlists.push_back(std::move(value));
            ++player.catalogRevision;
            playlistName.clear();
            if (contextTrack < 0)
                openSheet(Sheet::None);
        }
        input = Input::None;
        rowsValid = false;
        return;
    }
    input = Input::None;
    rowsValid = false;
    railToolbarHeight = 0.f;
    targetScroll(catalogScrollStart(), false);
    selection = 0;
}

void DeckUi::back()
{
    nextListStep = 0;
    if (sheet == Sheet::Settings || sheet == Sheet::Output) {
        openSheet(Sheet::None);
        return;
    }
    if (sheet == Sheet::LibrarySync) {
        openSheet(Sheet::Settings);
        return;
    }
    if (tabContent != TabContent::Ready)
        return;
    rowsValid = false;
    if (sheet == Sheet::MissingFiles) {
        answerMissingFiles(false);
    } else if (input != Input::None) {
        closeInput(false);
    } else if (sheet == Sheet::Info || (sheet == Sheet::Playlist && contextTrack >= 0)) {
        openSheet(Sheet::Track);
    } else if (sheet != Sheet::None) {
        openSheet(Sheet::None);
    } else if (!details.empty()) {
        auto detail = std::move(details.back());
        details.pop_back();
        marqueeRow = touchSelectedTrack = -1;
        toolFocus = false;
        if (details.empty())
            searchAnim = query.empty() ? 0.f : 1.f;
        const bool revealAlbum = detail.row.source == Tab::Albums;
        if (revealAlbum)
            detail.parent.item.emplace(detail.row);
        restoreCatalogPosition(detail.parent, revealAlbum);
    } else if (!query.empty()) {
        query.clear();
        toolFocus = false;
        selection = 0;
        targetScroll(0, false);
    } else if (toolFocus || scrollTarget < 0.f) {
        toolFocus = false;
        if (scrollTarget < 0.f)
            targetScroll(0.f);
    } else if (tab != Tab::Deck) {
        const auto position = defaultCatalogPosition();
        if (selection != position.selection || even(scroll) != position.scroll || even(scrollTarget) != position.scroll) {
            keypad = true;
            marqueeRow = touchSelectedTrack = -1;
            railPopup = 0.f;
            restoreCatalogPosition(position);
        }
    } else {
        keypad = false;
    }
}

void DeckUi::activate(Action action, int data)
{
    lastAction = action;
    lastData = data;
    releaseTime = .11f;
    switch (action) {
    case Action::Tab: setTab(data, true); return;
    case Action::TabStep: setTab(static_cast<int>(tab) + data, true); return;
    case Action::Settings: openSheet(Sheet::Settings); break;
    case Action::Context: openContext(data); break;
    case Action::Previous: {
        if (tab == Tab::Queue && tabContent == TabContent::Ready)
            rows();
        const auto revision = player.catalogRevision;
        const auto queueSize = player.queue.size();
        player.previous();
        if (player.catalogRevision != revision)
            followQueuePlaybackChange(-1, player.queue.size() > queueSize);
        break;
    }
    case Action::Play:
        if (tab == Tab::Queue)
            rows();
        if (const auto removedIndex = player.playToggle())
            followQueuePlaybackChange(*removedIndex);
        break;
    case Action::Next:
        if (tab == Tab::Queue)
            rows();
        followQueuePlaybackChange(player.next());
        break;
    case Action::Star:
        if (data >= 0) {
            player.toggleStar(data);
            player.chime(player.stars[data] ? "star" : "unstar");
        }
        break;
    case Action::Mute:
        setMuted(!volumeState().silent());
        break;
    case Action::Output:
        if (displaysOff() || sheet == Sheet::Output || sheet == Sheet::MissingFiles)
            break;
        if (textInput())
            closeInput(false);
        openSheet(Sheet::Output);
        break;
    case Action::PanelTab: {
        const auto next = data == 0 ? Sheet::Settings : Sheet::Output;
        if ((sheet == Sheet::Settings || sheet == Sheet::Output) && sheet != next)
            openSheet(next);
        break;
    }
    case Action::NoiseMode:
        if (sheet == Sheet::Output && data >= 0 && data < static_cast<int>(noiseModes.size())) {
            if (const auto* device = audioSettingsDevice()) {
                sheetSelection = audioOutputRows();
                bluetooth.setNoiseMode(*device, noiseModes[data]);
            }
        }
        break;
    case Action::BluetoothUnpair: {
        const auto* device = audioDevice(data);
        if (sheet != Sheet::Output || bluetooth.busy() || !device || !device->paired)
            break;
        sheetSelection = data;
        if (keypad)
            revealAudioOutputRow();
        if (armedBluetoothDevice == device->id) {
            armedBluetoothDevice.clear();
            bluetooth.unpair(data - firstBluetoothRow);
        } else {
            armedBluetoothDevice = device->id;
        }
        break;
    }
    case Action::Stage:
        cycleStage();
        return;
    case Action::Shuffle:
        player.toggleShuffle();
        break;
    case Action::Repeat:
        player.repeat = (player.repeat + 1) % 3;
        break;
    case Action::Album: openAlbum(data); break;
    case Action::Search: openInput(Input::Search); break;
    case Action::ClearSearch:
        query.clear();
        if (input == Input::Search)
            closeInput(false);
        toolFocus = false;
        selection = 0;
        targetScroll(std::min(0.f, scrollTarget), false);
        break;
    case Action::Grid:
        albumsInGrid = !albumsInGrid;
        selection = 0;
        targetScroll(std::min(0.f, scrollTarget), false);
        break;
    case Action::Order: openSheet(Sheet::Order); break;
    case Action::NewPlaylist:
        if (data == 0) {
            contextTrack = player.current;
            playlistName.clear();
            openSheet(Sheet::Playlist);
        } else {
            openInput(Input::Playlist);
        }
        break;
    case Action::CreatePlaylist:
        if (playlistName.find_first_not_of(" \t") != std::string::npos) {
            Playlist value{playlistName, {}};
            if (contextTrack >= 0)
                value.tracks.push_back(contextTrack);
            player.playlists.push_back(std::move(value));
            ++player.catalogRevision;
            playlistName.clear();
            input = Input::None;
            player.chime("star");
        } else {
            openInput(Input::Playlist);
        }
        break;
    case Action::Back: back(); return;
    case Action::Brightness:
        if (setBrightness(data))
            player.chime("tick");
        break;
    case Action::Row: selection = data; selectRow(data); return;
    case Action::RowMenu: {
        const auto entries = rows();
        if (data >= 0 && data < static_cast<int>(entries.size()))
            openContext(entries[data].track, entries[data].playlist, entries[data].queuePart, entries[data].queueIndex);
        break;
    }
    case Action::ListPlay:
    case Action::ListShuffle:
    case Action::DetailQueue: {
        if (action == Action::ListShuffle && playingRootCatalogScope()) {
            player.toggleShuffle();
            break;
        }
        std::vector<int> ids;
        if (!details.empty()) {
            ids = details.back().row.ids;
        } else {
            std::vector<bool> seen(player.tracks.size());
            for (const auto& row : rows())
                for (const int index : row.ids)
                    if (!seen[index]) {
                        seen[index] = true;
                        ids.push_back(index);
                    }
        }
        if (action == Action::DetailQueue) {
            player.append(ids);
        } else {
            const auto scope = catalogPlaybackScope();
            const auto mode = action == Action::ListShuffle ? Player::PlayOrder::Shuffled
                : scope.source == Tab::Albums ? Player::PlayOrder::InOrder : Player::PlayOrder::Current;
            if (player.playFrom(std::move(ids), 0, mode))
                playbackScope = scope;
        }
        break;
    }
    case Action::Key: {
        const auto* key = referenceKey(symbols, data);
        if (!key)
            break;
        keySelection = key->row * keyColumns + key->column + key->span / 2;
        if (key->action == "mode") {
            symbols = !symbols;
        } else if (key->action == "bksp") {
            eraseCharacter();
        } else if (key->action == "clear") {
            (input == Input::Playlist ? playlistName : query).clear();
            selection = 0;
            targetScroll(input == Input::Search ? catalogScrollStart() : 0.f, false);
        } else if (key->action == "done") {
            closeInput(true);
        } else {
            text(key->action == "space" ? " " : key->text);
        }
        break;
    }
    case Action::Option:
        switch (sheet) {
        case Sheet::Settings:
            if (data >= 0 && data < 3) {
                theme = static_cast<Theme>(data);
            } else if (data >= 10 && data < 14) {
                themeAccents[static_cast<int>(theme)] = data - 10;
            } else if (data == 3 || data == 4) {
                pocket = data == 3;
            } else if (data == 5 || data == 6) {
                player.sfx = data == 5;
            } else if (data >= 20 && data < 23) {
                player.sfxVolume = data - 20;
            } else if (data == 30 || data == 31) {
                player.sfxSpeaker = (data == 31);
            } else if (data >= firstWifiOption && data < firstWifiOption + static_cast<int>(wifiLabels.size())) {
                if (wifiRadio != WifiRadioState::Unavailable) {
                    const auto next = static_cast<WifiMode>(data - firstWifiOption);
                    if (next != wifiMode || wifiRadio == WifiRadioState::Failed) {
                        wifiMode = next;
                        wifiRadio = WifiRadioState::Updating;
                        settingsSyncRequested = true;
                    }
                }
            } else if (data == 50 || data == 51) {
                clock24h = (data == 51);
            } else if (data == quickScanOption || data == fullScanOption) {
                if (canScanMusic()) {
                    libraryScanFocus = data - quickScanOption;
                    musicRescanRequested = data == quickScanOption ? MusicScanMode::Quick : MusicScanMode::Full;
                }
            } else if (data == librarySyncOption && canSyncMusic()) {
                libraryScanFocus = data - quickScanOption;
                if (syncLibraries.size() == 1)
                    musicSyncRequested = syncLibraries.front().id;
                else
                    openSheet(Sheet::LibrarySync);
            } else if (data == reviewMissingOption && musicRemovalPending() && !removingMissingFiles) {
                cancelInput();
                sheetBeforeMissingFiles = sheet;
                selectionBeforeMissingFiles = sheetSelection;
                openSheet(Sheet::MissingFiles);
#if DECKDS_ENABLE_SET_CLOCK
            } else if (data >= 60 && data <= 64) {
                clockBtnFocus = data - 60;
                if (data == 60) clockOffsetMinutes = ((clockOffsetMinutes - 60) % 1440 + 1440) % 1440;
                else if (data == 61) clockOffsetMinutes = (clockOffsetMinutes + 60) % 1440;
                else if (data == 62) clockOffsetMinutes = ((clockOffsetMinutes - 1) % 1440 + 1440) % 1440;
                else if (data == 63) clockOffsetMinutes = (clockOffsetMinutes + 1) % 1440;
                else clockOffsetMinutes = 0;
#endif
            }
            break;
        case Sheet::LibrarySync:
            if (canSyncMusic() && data >= 0 && data < static_cast<int>(syncLibraries.size())) {
                musicSyncRequested = syncLibraries[data].id;
                back();
            }
            break;
        case Sheet::MissingFiles:
            answerMissingFiles(data == 1);
            break;
        case Sheet::Output: {
            if (bluetooth.busy() || data < audioHeaderSelection || data >= audioOutputRows())
                break;
            armedBluetoothDevice.clear();
            sheetSelection = data;
            if (data == audioHeaderSelection) {
                if (bluetooth.state() != BluetoothPairing::State::Searching)
                    bluetooth.scan();
            } else if (data == 0) {
                if (audioRoute() == OutputVolume::Route::Bluetooth)
                    bluetooth.disconnectAudio();
            } else if (const auto* device = audioDevice(data); device && !usesBluetoothOutput(*device)) {
                bluetooth.pair(data - firstBluetoothRow);
            }
            break;
        }
        case Sheet::Order: {
            const auto specs = sortSpecsFor(tab);
            if (data < 0 || data >= static_cast<int>(specs.size()))
                break;
            const auto& spec = specs[data];
            ascending = sortField == spec.field ? !ascending : spec.defaultAsc;
            sortField = spec.field;
            sheetSelection = data;
            sortFields[static_cast<int>(tab)] = sortField;
            sortDirections[static_cast<int>(tab)] = ascending;
            selection = 0;
            targetScroll(std::min(0.f, scrollTarget), false);
            break;
        }
        case Sheet::Playlist:
            if (contextTrack < 0)
                break;
            if (data == 0) {
                player.toggleStar(contextTrack);
                player.chime(player.stars[contextTrack] ? "star" : "unstar");
            } else if (data - 1 < static_cast<int>(player.playlists.size())) {
                auto& list = player.playlists[data - 1].tracks;
                const auto found = std::ranges::find(list, contextTrack);
                if (found != list.end())
                    list.erase(found);
                else
                    list.push_back(contextTrack);
                ++player.catalogRevision;
            }
            break;
        case Sheet::Track: {
            const auto items = options();
            if (data < 0 || data >= static_cast<int>(items.size()))
                break;
            const int optId = items[data].id;
            const int index = contextTrack;
            if (optId == OptPlayNext) {
                if (contextQueuePart == QueuePart::UpNext)
                    editQueueEntry(contextQueueIndex, false);
                else {
                    player.makeNext(index);
                    if (tab == Tab::Queue && !player.queue.empty() && player.queue.front() == index)
                        restoreCatalogPosition(defaultCatalogPosition());
                }
            } else if (optId == OptGoAlbum) {
                openAlbum(index);
            } else if (optId == OptGoArtist) {
                const auto name = player.tracks[index].artist;
                setTab(static_cast<int>(Tab::Artists));
                const auto artists = rows();
                const auto found = std::ranges::find(artists, name, &Row::title);
                if (found != artists.end()) selectRow(static_cast<int>(found - artists.begin()));
            } else if (optId == OptGetInfo) {
                openSheet(Sheet::Info);
                break;
            } else if (optId == OptAddPlaylist) {
                openSheet(Sheet::Playlist);
                break;
            } else if (optId == OptStar) {
                player.toggleStar(index);
                player.chime(player.stars[index] ? "star" : "unstar");
            } else if (optId == OptAddQueue) {
                player.append({index});
            } else if (optId == OptRemoveQueue) {
                editQueueEntry(contextQueueIndex, true);
            } else if (optId == OptRemovePlaylist) {
                if (contextPlaylist >= 0 && contextPlaylist < static_cast<int>(player.playlists.size())) {
                    std::erase(player.playlists[contextPlaylist].tracks, index);
                    ++player.catalogRevision;
                }
                if (!details.empty())
                    std::erase(details.back().row.ids, index);
            } else if (optId == OptShuffle) {
                player.toggleShuffle();
                break;
            } else if (optId == OptRepeat) {
                player.repeat = (player.repeat + 1) % 3;
                break;
            }
            openSheet(Sheet::None);
            break;
        }
        default: break;
        }
        break;
    default: break;
    }
    rowsValid = false;
}

void DeckUi::eraseCharacter()
{
    auto& field = input == Input::Search ? query : playlistName;
    if (field.empty())
        return;
    size_t start = field.size() - 1;
    while (start > 0 && (static_cast<unsigned char>(field[start]) & 0xc0) == 0x80)
        --start;
    field.erase(start);
    rowsValid = false;
    selection = 0;
    targetScroll(input == Input::Search ? catalogScrollStart() : 0.f, false);
}

void DeckUi::text(std::string_view value, bool physicalKeyboard)
{
    if (!textInput() || (physicalKeyboard && value == " " && heldKeys.contains(SDLK_SPACE)))
        return;
    if (physicalKeyboard)
        keypad = false;
    auto& field = input == Input::Search ? query : playlistName;
    const size_t maxLen = input == Input::Playlist ? 28 : 156;
    if (field.size() + value.size() <= maxLen)
        field.append(value);
    rowsValid = false;
    selection = 0;
    targetScroll(input == Input::Search ? catalogScrollStart() : 0.f, false);
}

void DeckUi::analog(float x, float y)
{
    const bool wasScrolling = std::abs(analogY) > stickDeadZone;
    analogX = std::clamp(x, -1.f, 1.f);
    analogY = std::clamp(y, -1.f, 1.f);
    if (wasScrolling && std::abs(analogY) <= stickDeadZone && sheet == Sheet::None &&
        !textInput() && !listPointer && (!pressed || pressed->action != Action::Rail))
        settleCatalogToolbar();
}

void DeckUi::pointer(float x, float y, int phase)
{
    if (displaysOff() || showKeys)
        return;
    const bool scrollToolbar = catalogScrollStart() < 0.f;
    if (phase == 0) {
        pressed.reset();
        dragging = held = false;
        tabSliding = tabSlideMoved = tabSlideCommitted = false;
        const Rect dragBox = scrollToolbar ? Rect{listBox.x, catalogTop, fullPanel.w - listBox.x,
                                                catalogBottom - catalogTop} : listBox;
        listPointer = sheet == Sheet::None && tab != Tab::Deck && tabContent == TabContent::Ready &&
                      !textInput() && inside(dragBox, x, y);
        settingsPointer = sheet == Sheet::Settings && inside(settingsBox, x, y);
        sheetListPointer = scrollableSheet() && inside(sheetListBox, x, y);
        pressTime = 0;
        pointerStartX = pointerLastX = x;
        pointerStartY = pointerLastY = y;
        keypad = false;
        if (scrollToolbar && listPointer)
            targetScroll(scroll, false);

        const auto match = std::find_if(hits.rbegin(), hits.rend(), [=](const Hit& hit) {
            return hit.contains(x, y);
        });
        if (match != hits.rend()) {
            pressed = *match;
            pressVoice = voiceFor(match->action, match->data);
            if (pressed->action == Action::Tab && y < tabBarHeight) {
                tabSliding = true;
                slideTab = pressed->data;
                tabSlideDwell = 0;
                if (slideTab != static_cast<int>(tab)) {
                    tabStart = tabWidths;
                    tabTime = 0;
                }
                player.chime("deck", false);
            } else if (match->action == Action::Volume) {
                const auto volume = volumeState();
                volumeDragPercent = volume.silent() ? 0.f : static_cast<float>(volume.percent);
            } else if (match->action == Action::Scrub || match->action == Action::Brightness) {
                scrubPosition(match->action, x);
            } else if (match->action == Action::Rail) {
                if (scrollToolbar && catalogRailLimit > 0.f)
                    railToolbarHeight = match->box.y - catalogTop;
                scrubRail(y);
            } else if (match->action == Action::SettingsRail) {
                scrubSettingsRail(y);
            } else if (match->action == Action::SheetRail) {
                scrubSheetRail(y);
            } else {
                player.chime(pressVoice, false);
            }
        }
        return;
    }

    if (phase == 1) {
        if (tabSliding) {
            if (std::abs(x - pointerStartX) > 8.f)
                tabSlideMoved = true;
            int hovered = slideTab;
            if (x < tabRects[0].x) {
                hovered = 0;
            } else if (x >= tabRects[5].x + tabRects[5].w) {
                hovered = 5;
            } else {
                for (int i = 0; i < 6; ++i) {
                    const float left = tabRects[i].x;
                    const float right = tabRects[i].x + tabRects[i].w;
                    if (x >= left && x < right) {
                        hovered = i;
                        break;
                    }
                }
            }
            if (hovered != slideTab) {
                slideTab = hovered;
                tabStart = tabWidths;
                tabTime = 0;
                tabSlideDwell = 0;
                tabSlideCommitted = false;
                player.chime("tick");
            } else if (std::hypot(x - pointerLastX, y - pointerLastY) > 2.f) {
                tabSlideDwell = 0;
            }
            pointerLastX = x;
            pointerLastY = y;
            return;
        }

        const bool dragFromToolbar = scrollToolbar && listPointer && (dragging || pointerStartY < listBox.y);
        if (pressed && pressed->action == Action::Volume) {
            if (x != pointerLastX) {
                volumeDragPercent = std::clamp(volumeDragPercent + (x - pointerLastX) * 100.f / volumeTrack.w,
                                               0.f, 100.f);
                const int percent = static_cast<int>(std::lround(volumeDragPercent));
                const auto volume = volumeState();
                if (percent != (volume.silent() ? 0 : volume.percent))
                    setVolume(percent);
            }
        } else if (pressed && (pressed->action == Action::Scrub || pressed->action == Action::Brightness)) {
            scrubPosition(pressed->action, x);
        } else if (pressed && pressed->action == Action::Rail) {
            scrubRail(y);
        } else if (pressed && pressed->action == Action::SettingsRail) {
            scrubSettingsRail(y);
        } else if (pressed && pressed->action == Action::SheetRail) {
            scrubSheetRail(y);
        } else if (sheet == Sheet::Settings && settingsPointer &&
                   (dragging || std::abs(y - pointerStartY) > 12)) {
            dragging = true;
            targetSettingsScroll(settingsScroll + (pointerLastY - y), false);
        } else if (scrollableSheet() && sheetListPointer &&
                   (dragging || std::abs(y - pointerStartY) > 12)) {
            dragging = true;
            const int delta = static_cast<int>(std::lround(pointerLastY - y));
            sheetListScroll = std::clamp(sheetListScroll + delta, 0.f, sheetListLimit);
        } else if (((pressed && pressed->action == Action::Row) || (!pressed && listPointer) || dragFromToolbar) &&
                   (dragging || std::abs(y - pointerStartY) > 12)) {
            dragging = true;
            const float delta = pointerLastY - y;
            if (scrollToolbar && railToolbarHeight > 0.f)
                railToolbarHeight = std::clamp(railToolbarHeight - delta, 0.f, catalogToolbarHeight);
            targetScroll(scroll + delta, false);
        }
        pointerLastX = x;
        pointerLastY = y;
        return;
    }

    if (scrollToolbar && (listPointer || (pressed && pressed->action == Action::Rail)))
        finishCatalogPointerScroll();
    listPointer = settingsPointer = sheetListPointer = false;
    if (tabSliding) {
        const bool tappedActiveList = !tabSlideMoved && tab != Tab::Deck && slideTab == static_cast<int>(tab) &&
                                      pressed && pressed->data == slideTab && inside(pressed->box, x, y);
        tabSliding = false;
        pressed.reset();
        if (!tabSlideCommitted) {
            if (y < 140.f) {
                if (tappedActiveList)
                    back();
                else
                    setTab(slideTab, true);
                player.chime("deck", true);
            } else {
                tabStart = tabWidths;
                tabTime = 0;
            }
        }
        return;
    }

    if (!pressed)
        return;
    const auto item = *pressed;
    pressed.reset();
    lastAction = item.action;
    lastData = item.data;
    releaseTime = .11f;
    if (!dragging && !held && item.contains(x, y) &&
        item.action != Action::Scrub && item.action != Action::Volume &&
        item.action != Action::Rail && item.action != Action::SettingsRail && item.action != Action::SheetRail &&
        item.action != Action::Brightness) {
        const bool isStarOption = item.action == Action::Option &&
            ((sheet == Sheet::Track && item.data >= 0 && item.data < static_cast<int>(options().size()) &&
              options()[item.data].id == OptStar) ||
             (sheet == Sheet::Playlist && item.data == 0));
        activate(item.action, item.data);
        if (item.action != Action::Star && item.action != Action::CreatePlaylist && !isStarOption)
            player.chime(pressVoice, true);
    }
}

std::string_view DeckUi::voiceFor(Action action, int data) const
{
    switch (action) {
    case Action::Tab: return "deck";
    case Action::TabStep: {
        const int target = static_cast<int>(tab) + data;
        return target >= 0 && target < 6 ? "deck" : "NONE";
    }
    case Action::Play: return player.playing ? "pause" : "play";
    case Action::Stage: return "stage";
    case Action::Back:
    case Action::ClearSearch: return "back";
    case Action::DetailQueue: return "add";
    case Action::Row:
    case Action::Album: return "confirm";
    case Action::ListPlay:
    case Action::ListShuffle: return "play";
    case Action::Key:
        if (const auto* k = referenceKey(symbols, data)) {
            if (k->action == "done") return "confirm";
            if (k->action == "bksp" || k->action == "clear") return "back";
        }
        return {};
    case Action::Option:
        if (sheet == Sheet::Settings)
            return {};
        if (sheet == Sheet::Playlist) {
            if (data > 0 && data - 1 < static_cast<int>(player.playlists.size()) && contextTrack >= 0) {
                const auto& trks = player.playlists[data - 1].tracks;
                return std::ranges::find(trks, contextTrack) != trks.end() ? "back" : "add";
            }
            return {};
        }
        if (sheet == Sheet::Track) {
            const auto items = options();
            if (data >= 0 && data < static_cast<int>(items.size())) {
                const int optId = items[data].id;
                if (items[data].icon == "trash") return "back";
                if (optId == OptPlayNext || optId == OptAddQueue) return "add";
                if (optId == OptShuffle || optId == OptRepeat || optId == OptStar) return {};
            }
        }
        return "confirm";
    default: return {};
    }
}

void DeckUi::wheel(float direction)
{
    if (scrollableSheet()) {
        sheetListScroll = std::clamp(sheetListScroll - static_cast<int>(direction * 96), 0.f, sheetListLimit);
        return;
    }
    if (sheet == Sheet::Settings) {
        targetSettingsScroll(settingsScrollTarget - direction * 96);
        return;
    }
    if (sheet != Sheet::None || tab == Tab::Deck || tabContent != TabContent::Ready || textInput())
        return;
    if (tab == Tab::Queue && direction != 0)
        keypad = false;
    targetScroll(scrollTarget - direction * 96);
    settleToolbarAfterWheel = catalogScrollStart() < 0.f;
}

void DeckUi::cancelInput()
{
    if (catalogScrollStart() < 0.f && (listPointer || (pressed && pressed->action == Action::Rail)))
        finishCatalogPointerScroll();
    armedBluetoothDevice.clear();
    pressed.reset();
    heldKeys.clear();
    heldKeyUi.clear();
    heldVolumeKey = SDLK_UNKNOWN;
    heldListDirection = SDLK_UNKNOWN;
    nextListStep = 0;
    tabSliding = tabSlideMoved = tabSlideCommitted = false;
    seekDirection = 0;
    analogX = analogY = 0;
    powerDown = false;
    dragging = false;
    listPointer = settingsPointer = sheetListPointer = false;
}

void DeckUi::libraryKey(SDL_Keycode value)
{
    const auto& entries = rows();
    const bool detail = !details.empty();
    const float scrollStart = catalogScrollStart();
    const bool rootUtility = scrollStart < 0.f;
    const auto tools = catalogTools();
    const auto focusToolbar = [&] {
        toolFocus = true;
        const auto play = std::ranges::find(tools, Action::ListPlay);
        toolSelection = play == tools.end() ? 0 : static_cast<int>(play - tools.begin());
        targetScroll(scrollStart);
    };
    const bool openToolbar = rootUtility && query.empty() && scrollTarget == scrollStart;
    if (!toolFocus && openToolbar && (value == SDLK_UP || value == SDLK_LEFT || value == SDLK_RIGHT)) {
        focusToolbar();
        if (value == SDLK_UP)
            return;
    }
    if (toolFocus && !tools.empty()) {
        const int upper = static_cast<int>(tools.size()) - 1;
        toolSelection = std::clamp(toolSelection, 0, upper);
        if (value == SDLK_LEFT || value == SDLK_RIGHT) {
            const int next = std::clamp(toolSelection + (value == SDLK_LEFT ? -1 : 1), 0, upper);
            if (next == toolSelection) player.chime("bump");
            toolSelection = next;
        } else if (value == SDLK_DOWN) {
            toolFocus = false;
            if (rootUtility && query.empty())
                targetScroll(0.f);
        } else if (value == SDLK_UP) {
            player.chime("bump");
        } else if (confirm(value)) {
            activate(tools[toolSelection], 0);
        }
        return;
    }

    const int count = static_cast<int>(entries.size());
    if (confirm(value)) {
        if (count > 0)
            selectRow(selection);
        else
            player.chime("bump");
        return;
    }

    // Artist Detail mixed 2-col Albums + 1-col Songs navigation!
    if (detail && details.back().row.source == Tab::Artists) {
        const int albCount = catalogRows.artistAlbumCount;
        int next = selection;
        if (value == SDLK_UP) {
            if (selection < albCount) {
                if (selection >= 2) next = selection - 2;
                else {
                    focusToolbar();
                    return;
                }
            } else if (selection == albCount) {
                if (albCount > 0) next = albCount - 1;
                else {
                    focusToolbar();
                    return;
                }
            } else {
                next = selection - 1;
            }
        } else if (value == SDLK_DOWN) {
            if (selection < albCount) {
                if (selection + 2 < albCount) next = selection + 2;
                else if (selection / 2 < (albCount - 1) / 2) next = albCount - 1;
                else if (count > albCount) next = albCount;
            } else {
                next = std::min(count - 1, selection + 1);
            }
        } else if (value == SDLK_LEFT) {
            if (selection < albCount) {
                if (selection % 2 == 1) next = selection - 1;
            } else {
                next = std::max(albCount, selection - 4);
            }
        } else if (value == SDLK_RIGHT) {
            if (selection < albCount) {
                if (selection % 2 == 0 && selection + 1 < albCount) next = selection + 1;
            } else {
                next = std::min(count - 1, selection + 4);
            }
        }
        if (listDirection(value) && next == selection)
            player.chime("bump");
        selection = std::clamp(next, 0, std::max(0, count - 1));
        keepSelectedVisible();
        return;
    }

    const int columns = gridColumns();
    if (value == SDLK_UP && (count == 0 || selection < columns) && (detail || rootUtility)) {
        focusToolbar();
        return;
    }
    const float nomRowH = entries.empty() ? listRowHeight + listRowGap : entries[0].box.h + listRowGap;
    const int page = std::max(4, static_cast<int>(listBox.h / nomRowH));
    int next = selection;
    if (value == SDLK_UP) next -= columns;
    if (value == SDLK_DOWN) next += columns;
    if (value == SDLK_LEFT) next -= columns == 1 ? page : 1;
    if (value == SDLK_RIGHT) next += columns == 1 ? page : 1;
    const int clamped = std::clamp(next, 0, std::max(0, count - 1));
    if (listDirection(value) && clamped == selection)
        player.chime("bump");
    selection = clamped;
    keepSelectedVisible();
}

std::optional<std::pair<DeckUi::Action, int>> DeckUi::settingsAction(SDL_Keycode value) const
{
    const bool activateChoice = confirm(value);
    if (!activateChoice && value != SDLK_LEFT && value != SDLK_RIGHT)
        return std::nullopt;

    const int delta = value == SDLK_LEFT ? -1 : 1;
    const auto option = [](int data) { return std::pair{Action::Option, data}; };
    switch (sheetSelection) {
    case BrightnessRow:
        if (!activateChoice)
            return std::pair{Action::Brightness, brightnessStep() + delta};
        break;
    case VisualThemeRow:
        return option((static_cast<int>(theme) + delta + 3) % 3);
    case AccentRow:
        return option(10 + (currentAccent() + delta + 4) % 4);
    case TimeFormatRow:
        return option((activateChoice ? !clock24h : delta > 0) ? 51 : 50);
#if DECKDS_ENABLE_SET_CLOCK
    case SetClockRow:
        if (activateChoice)
            return option(60 + clockBtnFocus);
        break;
#endif
    case WifiRow:
        if (wifiRadio != WifiRadioState::Unavailable) {
            const int current = static_cast<int>(wifiMode);
            const int count = static_cast<int>(wifiLabels.size());
            const int next = activateChoice ? (current + 1) % count : std::clamp(current + delta, 0, count - 1);
            return option(firstWifiOption + next);
        }
        break;
    case SfxRow:
        return option((activateChoice ? !player.sfx : delta < 0) ? 5 : 6);
    case SfxVolumeRow:
        return option(20 + (activateChoice ? (player.sfxVolume + 1) % 3
                                           : std::clamp(player.sfxVolume + delta, 0, 2)));
    case SfxOutputRow:
        return option((activateChoice ? !player.sfxSpeaker : delta > 0) ? 31 : 30);
    case LidCloseRow:
        return option((activateChoice ? !pocket : delta < 0) ? 3 : 4);
    case LibraryScanRow:
        if (activateChoice) {
            if (musicRemovalPending() && !removingMissingFiles)
                return option(reviewMissingOption);
            if (canScanMusic())
                return option(std::min(quickScanOption + libraryScanFocus,
                                       canSyncMusic() ? librarySyncOption : fullScanOption));
        }
        break;
    }
    return std::nullopt;
}

void DeckUi::sheetKey(SDL_Keycode value)
{
    if (sheet == Sheet::Info) {
        if (value == SDLK_UP || value == SDLK_DOWN) {
            const float next = std::clamp(sheetListScroll + (value == SDLK_UP ? -140.f : 140.f), 0.f, sheetListLimit);
            if (next == sheetListScroll) player.chime("bump");
            sheetListScroll = next;
        }
        if (confirm(value))
            back();
        return;
    }
    if (sheet == Sheet::Settings) {
        if (value == SDLK_UP || value == SDLK_DOWN) {
            const int delta = value == SDLK_UP ? -1 : 1;
            const int last = lastSettingsRow();
            const int next = sheetSelection == BrightnessRow && delta < 0
                           ? last : std::clamp<int>(sheetSelection + delta, BrightnessRow, last);
            if (next == sheetSelection)
                player.chime("bump");
            sheetSelection = next;
            keepSettingsVisible();
        } else if (value == SDLK_LEFT || value == SDLK_RIGHT) {
            const int delta = value == SDLK_LEFT ? -1 : 1;
#if DECKDS_ENABLE_SET_CLOCK
            if (sheetSelection == SetClockRow) {
                const int next = std::clamp(clockBtnFocus + delta, 0, 4);
                if (next == clockBtnFocus)
                    player.chime("bump");
                clockBtnFocus = next;
            }
#endif
            if (sheetSelection == LibraryScanRow && canScanMusic()) {
                const int last = (canSyncMusic() ? librarySyncOption : fullScanOption) - quickScanOption;
                libraryScanFocus = std::clamp(std::min(libraryScanFocus, last) + delta, 0, last);
            }
        }
        return;
    }
    if (sheet == Sheet::Playlist) {
        const int listCount = static_cast<int>(options().size());
        const int maxIdx = listCount + 1; // listCount = input box, listCount + 1 = Create btn
        if (confirm(value)) {
            if (sheetSelection < listCount) activate(Action::Option, sheetSelection);
            else if (sheetSelection == listCount) activate(Action::NewPlaylist, 1);
            else activate(Action::CreatePlaylist, 0);
            return;
        }
        int next = sheetSelection;
        if (value == SDLK_UP) next = sheetSelection >= listCount ? listCount - 1 : sheetSelection - 1;
        if (value == SDLK_DOWN) next = sheetSelection < listCount ? sheetSelection + 1 : maxIdx;
        if (value == SDLK_LEFT && sheetSelection == maxIdx) next = listCount;
        if (value == SDLK_RIGHT && sheetSelection == listCount) next = maxIdx;
        const int clamped = std::clamp(next, 0, maxIdx);
        if ((value == SDLK_UP || value == SDLK_DOWN || value == SDLK_LEFT || value == SDLK_RIGHT) && clamped == sheetSelection)
            player.chime("bump");
        sheetSelection = clamped;
        return;
    }

    const bool audioSheet = sheet == Sheet::Output;
    const auto* accessory = audioSheet ? audioSettingsDevice() : nullptr;
    const bool hasNoise = accessory && accessory->airPods->noise;
    const int count = audioSheet ? audioOutputRows() + hasNoise : static_cast<int>(options().size());
    const int columns = sheet == Sheet::Track || sheet == Sheet::Order ? 2 : 1;
    if (confirm(value) && (count > 0 || (audioSheet && sheetSelection == audioHeaderSelection))) {
        activate(Action::Option, sheetSelection);
        return;
    }
    int next = sheetSelection;
    if (value == SDLK_UP) next -= columns;
    if (value == SDLK_DOWN) next += columns;
    if (value == SDLK_LEFT && columns == 2) --next;
    if (value == SDLK_RIGHT && columns == 2) ++next;
    const int first = audioSheet ? audioHeaderSelection : 0;
    const int clamped = std::clamp(next, first, std::max(0, count - 1));
    if ((value == SDLK_UP || value == SDLK_DOWN || value == SDLK_LEFT || value == SDLK_RIGHT) && clamped == sheetSelection)
        player.chime("bump");
    if (audioSheet && clamped != sheetSelection)
        armedBluetoothDevice.clear();
    sheetSelection = clamped;
    if (audioSheet)
        revealAudioOutputRow();
    else if (sheet == Sheet::LibrarySync && sheetListBox.h > 0.f) {
        const float top = sheetSelection * sheetOptionPitch;
        sheetListScroll = std::clamp(sheetListScroll, std::max(0.f, top + sheetOptionPitch - sheetListBox.h), top);
    }
}

void DeckUi::key(SDL_Keycode value, bool down, bool repeated, bool controller)
{
    const SDL_Keycode rawKey = value;
    if (!controller && !textInput()) {
        switch (value) {
        case SDLK_C: value = SDLK_X; break;
        case SDLK_X:
        case SDLK_BACKSPACE: value = SDLK_B; break;
        case SDLK_V: value = SDLK_Y; break;
        case SDLK_1: value = SDLK_LEFTBRACKET; break;
        case SDLK_2: value = SDLK_RIGHTBRACKET; break;
        case SDLK_D: value = SDLK_G; break;
        default: break;
        }
    }
    if (value == SDLK_POWER || (value == SDLK_P && !textInput())) {
        if (!repeated)
            player.chime("", !down);
        power(down, repeated);
        return;
    }
    if (!down) {
        if (controller && value == heldVolumeKey)
            heldVolumeKey = SDLK_UNKNOWN;
        if (controller && value == heldListDirection) {
            heldListDirection = SDLK_UNKNOWN;
            nextListStep = 0;
        }
        if (const auto uiIt = heldKeyUi.find(rawKey); uiIt != heldKeyUi.end()) {
            lastAction = uiIt->second.first;
            lastData = uiIt->second.second;
            releaseTime = .11f;
            heldKeyUi.erase(uiIt);
        }
        const auto heldIt = heldKeys.find(rawKey);
        if ((value == SDLK_LEFT && seekDirection == -1) || (value == SDLK_RIGHT && seekDirection == 1)) {
            if (heldIt != heldKeys.end())
                heldKeys.erase(heldIt);
            if (seekHold < .32f) {
                if (seekDirection < 0)
                    activate(Action::Previous, 0);
                else
                    activate(Action::Next, 0);
                player.chime("", true);
            }
            seekDirection = 0;
            return;
        }
        if (heldIt != heldKeys.end()) {
            auto key = std::move(heldIt->second);
            heldKeys.erase(heldIt);
            if (key.voice != "NONE")
                player.chime(key.voice, true);
            if (key.onRelease)
                key.onRelease();
        }
        return;
    }

    // The desktop's virtual D-pad emits repeats too. Catalog holds are timed in update().
    if (controller && repeated && listDirection(value) &&
        (value == heldListDirection || !heldKeys.contains(rawKey)))
        return;

    const auto beginTwoStep = [&](std::string_view voice, Action uiAct = Action::None, int uiData = 0,
                                  std::function<void()> onRelease = {}) {
        if (!repeated) {
            if (voice != "NONE")
                player.chime(voice, false);
            heldKeys[rawKey] = {voice, std::move(onRelease)};
            if (uiAct != Action::None)
                heldKeyUi[rawKey] = {uiAct, uiData};
        }
    };
    const auto holdAction = [&](std::string_view voice, Action action, int data = 0) {
        beginTwoStep(voice, action, data, [this, action, data] { activate(action, data); });
    };
    const auto holdBack = [&](Action uiAction) {
        beginTwoStep("back", uiAction, 0, [this, from = tab, shown = sheet, editing = input, started = SDL_GetTicks()] {
            if (tab != from || input != editing)
                return;
            if (shown == Sheet::Settings || shown == Sheet::Output || shown == Sheet::LibrarySync) {
                if (sheet == shown)
                    activate(Action::Back, 0);
            } else if (from != Tab::Deck && SDL_GetTicks() - started >= backHoldMs) {
                activate(Action::Tab, static_cast<int>(Tab::Deck));
            } else {
                activate(Action::Back, 0);
            }
        });
    };

    if (value == SDLK_F1 && !repeated) {
        beginTwoStep({}, Action::None, 0, [this] { showKeys = !showKeys; });
        return;
    }
    if (value == SDLK_F2 && !repeated) {
        beginTwoStep({}, Action::None, 0, [this] {
            scaleMode = static_cast<PreviewScale>((static_cast<int>(scaleMode) + 1) %
                                                 static_cast<int>(PreviewScale::Count));
        });
        return;
    }
    if (showKeys) {
        if (value == SDLK_ESCAPE && !repeated)
            beginTwoStep("back", Action::None, 0, [this] { showKeys = false; });
        return;
    }
    if (value == SDLK_L && !repeated && (controller || !textInput())) {
        beginTwoStep({}, Action::None, 0, [this] { toggleLid(); });
        return;
    }
    if (poweredOff)
        return;
    if (value == SDLK_VOLUMEUP || value == SDLK_VOLUMEDOWN) {
        if (outputVolume.level())
            return;
        if (repeated) player.chime("tick");
        else beginTwoStep({});
        adjustVolume(value == SDLK_VOLUMEUP ? 5 : -5);
        return;
    }
    if (displaysOff() && value != SDLK_SPACE && value != SDLK_LEFTBRACKET && value != SDLK_RIGHTBRACKET)
        return;
    if (displaysOff()) {
        if (!repeated) {
            if (value == SDLK_SPACE) {
                holdAction(voiceFor(Action::Play), Action::Play);
            } else if (value == SDLK_LEFTBRACKET) {
                holdAction({}, Action::Previous);
            } else {
                holdAction({}, Action::Next);
            }
        }
        return;
    }
    if ((controller && value == SDLK_AC_BACK) || (value == SDLK_O && !textInput())) {
        if (!repeated && sheet != Sheet::Output && sheet != Sheet::MissingFiles) {
            beginTwoStep({}, Action::Output, 0, [this] {
                activate(Action::Output, 0);
                if (sheet == Sheet::Output)
                    keypad = true;
            });
        }
        return;
    }
    if (textInput()) {
        if (value == SDLK_SPACE && !repeated) {
            const auto* done = std::ranges::find_if(keyAssets, [this](const KeyAsset& key) {
                return key.symbols == symbols && key.action == "done";
            });
            if (done != std::end(keyAssets)) {
                const int code = done->row * keyColumns + done->column + done->span / 2;
                beginTwoStep("confirm", Action::Key, code, [this, field = input, code] {
                    if (input == field) activate(Action::Key, code);
                });
            }
        } else if (value == SDLK_ESCAPE || (controller && value == SDLK_B)) {
            holdBack(Action::ClearSearch);
        } else if (value == SDLK_BACKSPACE || (controller && value == SDLK_Y)) {
            int bkspCode = 9;
            for (const auto& k : keyAssets)
                if (k.symbols == symbols && k.action == "bksp")
                    bkspCode = k.row * keyColumns + k.column + k.span / 2;
            beginTwoStep("back", Action::Key, bkspCode, [this, field = input] {
                if (input == field) eraseCharacter();
            });
        } else if (value == SDLK_RETURN || value == SDLK_KP_ENTER) {
            if (!repeated) {
                if (controller || keypad) {
                    const auto* k = referenceKey(symbols, keySelection);
                    const int code = k ? (k->row * keyColumns + k->column + k->span / 2) : keySelection;
                    beginTwoStep(voiceFor(Action::Key, code), Action::Key, code,
                                 [this, code, field = input, wasSymbols = symbols] {
                        if (input == field && symbols == wasSymbols) activate(Action::Key, code);
                    });
                } else {
                    beginTwoStep("confirm", Action::None, 0, [this, field = input] {
                        if (input == field) closeInput(true);
                    });
                }
            }
        } else if (value == SDLK_UP || value == SDLK_DOWN || value == SDLK_LEFT || value == SDLK_RIGHT) {
            keypad = true;
            const auto* key = referenceKey(symbols, keySelection);
            if (key) {
                const int row = keySelection / keyColumns;
                int nextSel = keySelection;
                if (value == SDLK_UP || value == SDLK_DOWN) {
                    const int nextRow = std::clamp(row + (value == SDLK_UP ? -1 : 1), 0, 3);
                    nextSel = keySelection % keyColumns + nextRow * keyColumns;
                } else {
                    const int nextCol = value == SDLK_LEFT ? key->column - 1 : key->column + key->span;
                    nextSel = row * keyColumns + std::clamp(nextCol, 0, keyColumns - 1);
                }
                if (nextSel == keySelection) {
                    player.chime("bump");
                    beginTwoStep("NONE");
                } else if (repeated) {
                    player.chime("tick");
                } else {
                    beginTwoStep({});
                }
                keySelection = nextSel;
            }
        }
        return;
    }
    if (value == SDLK_G) {
        if (!repeated && (sheet == Sheet::None || sheet == Sheet::Settings || sheet == Sheet::Output)) {
            const auto action = sheet == Sheet::None ? Action::Settings
                              : sheet == Sheet::Settings ? Action::PanelTab : Action::Back;
            const int data = action == Action::PanelTab ? 1 : 0;
            beginTwoStep(voiceFor(action, data), action, data,
                         [this, shown = sheet, from = tab, depth = details.size(), action, data] {
                if (sheet != shown || tab != from || details.size() != depth || textInput())
                    return;
                activate(action, data);
                if (sheet == Sheet::Settings || sheet == Sheet::Output)
                    keypad = true;
            });
        }
        return;
    }
    if (sheet == Sheet::MissingFiles) {
        if (removingMissingFiles || repeated)
            return;
        if (value == SDLK_ESCAPE || value == SDLK_B) {
            holdAction("back", Action::Back);
        } else if (confirm(value)) {
            beginTwoStep("confirm", Action::Option, sheetSelection, [this, selected = sheetSelection] {
                if (sheet == Sheet::MissingFiles && sheetSelection == selected)
                    activate(Action::Option, selected);
            });
        } else if (value == SDLK_LEFT || value == SDLK_RIGHT) {
            beginTwoStep({});
            sheetSelection = value == SDLK_LEFT ? 0 : 1;
        }
        return;
    }
    if (value == SDLK_SPACE && !repeated) {
        holdAction(voiceFor(Action::Play), Action::Play);
        return;
    }
    if (value == SDLK_LEFTBRACKET && !repeated) { holdAction({}, Action::Previous); return; }
    if (value == SDLK_RIGHTBRACKET && !repeated) { holdAction({}, Action::Next); return; }
    if (value == SDLK_H && !repeated) {
        beginTwoStep("confirm", Action::Album, player.current, [this, index = player.current] {
            if (details.empty())
                openAlbum(index);
            else
                setTab(0);
        });
        return;
    }
    if (value == SDLK_S || value == SDLK_TAB) {
        if (!repeated && player.track()) {
            player.chime("", false);
            holdAction("NONE", Action::Star, player.current);
        }
        return;
    }
    if (value == SDLK_ESCAPE || value == SDLK_B) {
        if (sheet == Sheet::Output && !armedBluetoothDevice.empty()) {
            beginTwoStep("back", Action::None, 0, [this] { armedBluetoothDevice.clear(); });
        } else {
            holdBack(Action::Back);
        }
        return;
    }
    if ((sheet == Sheet::Settings || sheet == Sheet::Output) && (value == SDLK_Q || value == SDLK_E)) {
        const int next = value == SDLK_E ? 1 : 0;
        if (!repeated && next != (sheet == Sheet::Output))
            beginTwoStep({}, Action::PanelTab, next, [this, shown = sheet, next] {
                if (sheet == shown)
                    activate(Action::PanelTab, next);
            });
        return;
    }
    if (sheet == Sheet::Settings) {
        keypad = true;
        if (const auto action = settingsAction(value)) {
            if (!repeated) {
                const auto [command, data] = *action;
                beginTwoStep(voiceFor(command, data), command, data, [this, value, row = sheetSelection, action] {
                    if (sheet == Sheet::Settings && sheetSelection == row && settingsAction(value) == action)
                        activate(action->first, action->second);
                });
            }
        } else if (value == SDLK_UP || value == SDLK_DOWN || value == SDLK_LEFT || value == SDLK_RIGHT) {
            if (repeated) player.chime("tick");
            else beginTwoStep({});
            sheetKey(value);
        }
        return;
    }
    if (sheet != Sheet::None) {
        keypad = true;
        if (sheet == Sheet::Output && sheetSelection == audioOutputRows() &&
            (confirm(value) || value == SDLK_LEFT || value == SDLK_RIGHT)) {
            const auto* device = audioSettingsDevice();
            if (!repeated && !bluetooth.busy() && device && device->airPods->noise) {
                const int count = static_cast<int>(noiseModes.size());
                const auto current = std::ranges::find(noiseModes, *device->airPods->noise) - noiseModes.begin();
                const int next = current == count ? (value == SDLK_LEFT ? count - 1 : 0)
                               : confirm(value) ? (static_cast<int>(current) + 1) % count
                               : std::clamp(static_cast<int>(current) + (value == SDLK_LEFT ? -1 : 1), 0, count - 1);
                beginTwoStep({}, Action::NoiseMode, next, [this, next, id = device->id] {
                    const auto* active = audioSettingsDevice();
                    if (sheet == Sheet::Output && sheetSelection == audioOutputRows() && active && active->id == id)
                        activate(Action::NoiseMode, next);
                });
            }
            return;
        }
        if (sheet == Sheet::Output && value == SDLK_Y) {
            const auto* device = audioDevice(sheetSelection);
            if (!repeated && !bluetooth.busy() && device && device->paired) {
                beginTwoStep("confirm", Action::BluetoothUnpair, sheetSelection,
                             [this, row = sheetSelection, id = device->id] {
                    const auto* current = audioDevice(row);
                    if (sheet == Sheet::Output && sheetSelection == row && current && current->id == id)
                        activate(Action::BluetoothUnpair, row);
                });
            }
            return;
        }
        if (confirm(value)) {
            if (repeated)
                return;
            const int target = sheetSelection;
            const bool isStar = (sheet == Sheet::Track && target >= 0 &&
                target < static_cast<int>(options().size()) && options()[target].id == OptStar) ||
                (sheet == Sheet::Playlist && target == 0);
            const auto voice = sheet == Sheet::Info ? std::string_view("back") : voiceFor(Action::Option, target);
            if (isStar)
                player.chime("", false);
            auto heldAction = Action::Option;
            int heldData = target;
            if (sheet == Sheet::Playlist) {
                const int listCount = static_cast<int>(player.playlists.size()) + 1;
                if (target >= listCount) {
                    heldAction = target == listCount ? Action::NewPlaylist : Action::CreatePlaylist;
                    heldData = target == listCount ? 1 : 0;
                }
            }
            beginTwoStep(isStar ? "NONE" : voice, heldAction, heldData,
                         [this, value, shown = sheet, row = sheetSelection] {
                if (sheet == shown && sheetSelection == row)
                    sheetKey(value);
            });
        } else {
            if (repeated) player.chime("tick");
            else beginTwoStep({});
            sheetKey(value);
        }
        return;
    }
    if (value == SDLK_Q || value == SDLK_E) {
        if (!repeated) {
            const int direction = value == SDLK_Q ? -1 : 1;
            const int target = static_cast<int>(tab) + direction;
            beginTwoStep(voiceFor(Action::TabStep, direction), Action::TabStep, direction,
                         [this, target] { setTab(target, true); });
        }
        return;
    }
    if (value == SDLK_X && !repeated) {
        holdAction("stage", Action::Stage);
        return;
    }
    if (tabContent == TabContent::ShowTabs)
        return;
    if (tabContent == TabContent::PrepareList)
        restoreTabList();
    if (value == SDLK_Y && !repeated) {
        const Action action = tab == Tab::Deck ? Action::Context : Action::RowMenu;
        const int data = tab == Tab::Deck ? player.current : selection;
        beginTwoStep({}, action, data, [this, action, data, from = tab, depth = details.size()] {
            if (tabContent != TabContent::Ready || tab != from || details.size() != depth)
                return;
            activate(action, data);
            if (sheet == Sheet::Track)
                keypad = true;
        });
        return;
    }
    if ((value == SDLK_SLASH || value == SDLK_F) && tab != Tab::Deck && tab != Tab::Queue && details.empty()) {
        holdAction({}, Action::Search);
        return;
    }
    if (tab != Tab::Deck) {
        keypad = true;
        if (!repeated || !confirm(value)) {
            if (confirm(value)) {
                const auto tool = focusedCatalogTool();
                const auto uiAct = toolFocus ? tool : Action::Row;
                const int uiData = toolFocus ? 0 : selection;
                const auto& entries = rows();
                if (!toolFocus && (selection < 0 || selection >= static_cast<int>(entries.size()) ||
                                   entries[selection].queuePart == QueuePart::EmptyUpNext))
                    beginTwoStep("NONE");
                else
                    beginTwoStep(voiceFor(uiAct, uiData), uiAct, uiData,
                                 [this, value, from = tab, depth = details.size(), row = selection,
                                  toolbar = toolFocus, tool] {
                        if (tabContent == TabContent::Ready && sheet == Sheet::None &&
                            tab == from && details.size() == depth && toolFocus == toolbar &&
                            (toolbar ? focusedCatalogTool() == tool : selection == row))
                            libraryKey(value);
                    });
            } else {
                if (controller && listDirection(value)) {
                    if (repeated)
                        return;
                    heldListDirection = value;
                    nextListStep = SDL_GetTicks() + listRepeatDelayMs;
                }
                if (repeated) player.chime("tick");
                else beginTwoStep({});
                libraryKey(value);
            }
        }
        return;
    }
    if (value == SDLK_UP || value == SDLK_DOWN) {
        if (controller && !repeated) {
            heldVolumeKey = value;
            nextVolumeStep = SDL_GetTicks() + 225;
        }
        if (repeated) player.chime("tick");
        else beginTwoStep({});
        adjustVolume(value == SDLK_UP ? 5 : -5);
    } else if ((value == SDLK_LEFT || value == SDLK_RIGHT) && !repeated) {
        beginTwoStep({}, value == SDLK_LEFT ? Action::Previous : Action::Next, 0);
        seekDirection = value == SDLK_LEFT ? -1 : 1;
        seekHold = 0;
    } else if (confirm(value) && !repeated) {
        holdAction(voiceFor(Action::Play), Action::Play);
    }
}

void DeckUi::useMediaLibrary(MediaLibrary library)
{
    cancelInput();
    setTab(static_cast<int>(Tab::Deck));
    player.setMediaLibrary(std::move(library));
    rootPositions = {};
    setTab(static_cast<int>(Tab::Albums));
    settleTab();
}

void DeckUi::reportMissingFiles(size_t count)
{
    missingFileCount = count;
    ++missingReview;
}

void DeckUi::answerMissingFiles(bool remove)
{
    if (!musicRemovalPending() || removingMissingFiles)
        return;
    musicMissingDecision = remove;
    if (remove) {
        removingMissingFiles = true;
        if (sheet == Sheet::MissingFiles) {
            openSheet(sheetBeforeMissingFiles);
            sheetSelection = selectionBeforeMissingFiles;
        }
    } else {
        dismissMissingFiles();
    }
}

void DeckUi::dismissMissingFiles()
{
    if (sheet == Sheet::MissingFiles) {
        openSheet(sheetBeforeMissingFiles);
        sheetSelection = selectionBeforeMissingFiles;
        cancelInput();
    }
    missingFileCount = 0;
    removingMissingFiles = false;
}

void DeckUi::removeMediaTracks(std::span<const std::string> ids)
{
    cancelInput();
    const bool listReady = tabContent == TabContent::Ready;
    auto position = listReady ? catalogPosition() : CatalogPosition{};
    const auto indices = player.removeMediaTracks(ids);
    const auto remap = [&](int old) { return old >= 0 ? indices[old] : -1; };
    const auto remapPosition = [&](CatalogPosition& saved) {
        if (saved.item && saved.item->track >= 0) {
            saved.item->track = remap(saved.item->track);
            if (saved.item->track < 0)
                saved.item.reset();
        }
    };
    remapPosition(position);
    for (auto& saved : rootPositions)
        remapPosition(saved);
    for (auto it = details.begin(); it != details.end(); ++it) {
        remapPosition(it->parent);
        auto& row = it->row;
        for (auto& index : row.ids)
            index = remap(index);
        std::erase(row.ids, -1);
        if (row.ids.empty() && row.source != Tab::Playlists) {
            position = std::move(it->parent);
            details.erase(it, details.end());
            break;
        }
        row.cover = remap(row.cover);
        if (row.cover < 0 && !row.ids.empty())
            row.cover = row.ids.front();
    }
    if (sheet == Sheet::Info || sheet == Sheet::Track || (sheet == Sheet::Playlist && contextTrack >= 0)) {
        if (input != Input::None)
            closeInput(false);
        openSheet(Sheet::None);
    }
    contextTrack = contextPlaylist = contextQueueIndex = -1;
    contextQueuePart = QueuePart::None;
    touchSelectedTrack = remap(touchSelectedTrack);
    marqueeRow = -1;
    rowsValid = false;
    if (tab != Tab::Deck && listReady)
        restoreCatalogPosition(position, true);
}

void DeckUi::useBluetoothFixture()
{
    bluetooth.useDemoDevices();
    openSheet(Sheet::Output);
    keypad = true;
}

WebSettings DeckUi::webSettings() const
{
    return {static_cast<int>(theme), brightnessStep(), clock24h, player.sfx, pocket, currentAccent(),
            player.sfxVolume, player.sfxSpeaker};
}

void DeckUi::setWebSetting(WebSetting setting, int value, int settingTheme)
{
    switch (setting) {
    case WebSetting::Theme: theme = static_cast<Theme>(value); break;
    case WebSetting::Brightness: setBrightness(value); break;
    case WebSetting::Clock: clock24h = value != 0; break;
    case WebSetting::Sfx: player.sfx = value != 0; break;
    case WebSetting::Lid: pocket = value != 0; break;
    case WebSetting::Accent: themeAccents[settingTheme] = value; break;
    case WebSetting::SfxVolume: player.sfxVolume = value; break;
    case WebSetting::SfxOutput: player.sfxSpeaker = value != 0; break;
    case WebSetting::Count: break;
    }
}

WebConfigState::Bluetooth DeckUi::webBluetooth() const
{
    using State = BluetoothPairing::State;
    WebConfigState::Bluetooth state;
    state.supported = bluetooth.supported();
    state.demo = bluetooth.simulated();
    state.busy = bluetooth.busy();
    state.scanning = bluetooth.state() == State::Searching;
    switch (bluetooth.state()) {
    case State::Searching: state.message = "Searching for audio devices…"; break;
    case State::Pairing: state.message = "Connecting…"; break;
    case State::Disconnecting: state.message = "Switching audio output…"; break;
    case State::Unpairing: state.message = "Forgetting device…"; break;
    case State::SettingNoise: state.message = "Changing noise control…"; break;
    case State::NoiseFailed: state.message = "Could not change noise control."; state.error = true; break;
    case State::Failed: state.message = "Could not connect to the Bluetooth device."; state.error = true; break;
    case State::DisconnectFailed: state.message = "Could not switch to built-in audio."; state.error = true; break;
    case State::UnpairFailed: state.message = "Could not forget the Bluetooth device."; state.error = true; break;
    case State::Unavailable: state.message = "No powered Bluetooth adapter available."; state.error = true; break;
    case State::Ready:
        if (bluetooth.devices().empty())
            state.message = "No audio devices found.";
        break;
    default: break;
    }
    for (const auto& device : bluetooth.devices()) {
        const bool selected = usesBluetoothOutput(device);
        const bool connected = selected || bluetooth.isConnected(device);
        const bool active = player.outputReady() && selected;
        const auto codec = active ? outputVolume.bluetoothCodec(device.id) : std::string_view{};
        state.devices.push_back({device.id, device.name, device.paired, connected, std::string(codec), active});
    }
    std::stable_partition(state.devices.begin(), state.devices.end(), [](const auto& device) { return device.paired; });
    if (!state.supported)
        state.message = "Bluetooth setup is unavailable.";
    return state;
}

void DeckUi::applyWebBluetooth(WebConfigCommand::Type action, std::string_view target)
{
    using Type = WebConfigCommand::Type;
    if (!bluetooth.supported() || bluetooth.busy())
        return;
    if (action == Type::BluetoothRefreshPaired) {
        if (bluetooth.state() != BluetoothPairing::State::Searching)
            bluetooth.refreshPaired();
        return;
    }
    if (action == Type::BluetoothScan) {
        if (bluetooth.state() != BluetoothPairing::State::Searching)
            bluetooth.scan();
        return;
    }
    const auto& devices = bluetooth.devices();
    const auto device = std::ranges::find(devices, target, &BluetoothPairing::Device::id);
    if (device == devices.end())
        return;
    const auto index = static_cast<int>(device - devices.begin());
    if (action == Type::BluetoothForget)
        bluetooth.unpair(index);
    else if (!usesBluetoothOutput(*device))
        bluetooth.pair(index);
}

WebConfigState::Playback DeckUi::webPlayback() const
{
    WebConfigState::Playback state;
    const auto* track = player.track();
    if (track) {
        const auto duration = std::max(track->duration, 0);
        state.trackId = track->id;
        state.libraryId = track->libraryId;
        state.albumId = track->albumId;
        state.artistId = track->artistId;
        state.albumArtistId = track->albumArtistId;
        state.durationMs = static_cast<int64_t>(duration) * 1000;
        state.positionMs = std::llround(std::clamp(player.seconds, 0.0, static_cast<double>(duration)) * 1000);
    }
    const auto volume = volumeState();
    state.volume = volume.percent;
    state.queued = player.queue.size();
    state.available = !poweredOff;
    state.playing = player.playing;
    state.muted = volume.silent();
    state.canPlay = track || !player.queue.empty() || !player.played.empty() || !player.history.empty();
    state.canPrevious = track || !player.history.empty();
    state.canNext = track || !player.queue.empty() || (player.repeat == 1 && !player.history.empty());
    return state;
}

void DeckUi::applyWebPlayback(const WebPlaybackCommand& command)
{
    if (poweredOff)
        return;
    using WebAction = WebPlaybackCommand::Action;
    switch (command.action) {
    case WebAction::Previous: activate(Action::Previous, 0); break;
    case WebAction::Play:
        if (!player.playing)
            activate(Action::Play, 0);
        break;
    case WebAction::Pause:
        player.pause();
        break;
    case WebAction::Next: activate(Action::Next, 0); break;
    case WebAction::Seek:
        if (const auto* track = player.track(); track && track->id == command.trackId && track->duration > 0)
            player.seek(static_cast<float>(command.value / (1000.0 * track->duration)));
        break;
    case WebAction::Volume:
        setVolume(static_cast<int>(command.value));
        break;
    case WebAction::Mute:
        if (volumeState().silent() != (command.value != 0))
            activate(Action::Mute, 0);
        break;
    }
}

void DeckUi::configureSnapshot(int preset)
{
    player.sfx = false;
    cancelInput();
    keyboardHeight = 0.f;
    searchAnim = 0.f;
    catBtnAnim = {};
    detailBtnAnim = {};
    settingsScroll = settingsScrollTarget = 0.f;
    settingsScrollTime = 1.f;
    player.playing = false;
    deckPlayheadOpacity = 0.f;
    lastPlayheadProgress = 0.f;
    player.seconds = 0.0;
    theme = Theme::Obsidian;
    clock24h = true;
    clockOffsetMinutes = 0;
    wifiConnected = true;
    clockBtnFocus = 1;
    themeAccents = {0, 0, 0};
    stage = TopView::Cover;
    setTab(0);
    rootPositions = {};

    switch (preset) {
    case 1: // Albums toolbar with Play focused
        setTab(1);
        toolFocus = true;
        toolSelection = static_cast<int>(catalogTools().size()) - 1;
        targetScroll(catalogScrollStart(), false);
        catBtnAnim[1] = 1.f;
        break;
    case 2: // ALBUMS + Search expanded 100% + OSK open
        setTab(1);
        openInput(Input::Search);
        keypad = true;
        targetScroll(catalogScrollStart(), false);
        searchAnim = 1.f;
        keyboardHeight = 280.f;
        break;
    case 3: // Songs list
        setTab(4);
        selection = 1;
        keypad = true;
        break;
    case 4: // SONGS scrolled all the way to the bottom (verify zero bottom clipping!)
        setTab(4);
        keypad = true;
        selection = static_cast<int>(rows().size()) - 1;
        keepSelectedVisible();
        scroll = scrollTarget;
        scrollTime = 1.f;
        break;
    case 5: // ORDER SONGS sheet (ORDER BY + DIRECTION sections + active accent pills!)
        setTab(4);
        openSheet(Sheet::Order);
        keypad = true;
        break;
    case 6:
        setTab(2);
        break;
    case 7:
        setTab(3);
        break;
    case 8:
        setTab(5);
        break;
    case 9: // DECK SETTINGS (Accent Color swatches + SFX Volume + SFX Output)
        setTab(0);
        openSheet(Sheet::Settings);
        keypad = true;
        sheetSelection = AccentRow;
        settingsScroll = settingsScrollTarget = settingsRowOffset(AccentRow) - 96.f;
        settingsScrollTime = 1.f;
        break;
    case 10:
        theme = Theme::Vfd;
        wifiConnected = false;
        themeAccents[2] = 1;
        stage = TopView::Vu;
        break;
    case 11:
        theme = Theme::Ceramic;
        themeAccents[1] = 1;
        break;
    case 12: // DECK SETTINGS (Time Format, 12h AM/PM in top bar)
        clock24h = false;
#if DECKDS_ENABLE_SET_CLOCK
        clockOffsetMinutes = 90;
#endif
        setTab(0);
        openSheet(Sheet::Settings);
        keypad = true;
        sheetSelection = TimeFormatRow;
        keepSettingsVisible();
        settingsScroll = settingsScrollTarget;
        settingsScrollTime = 1.f;
        break;
    case 13: // DECK SETTINGS (Lid Close at the bottom)
        setTab(0);
        openSheet(Sheet::Settings);
        keypad = true;
        sheetSelection = LidCloseRow;
        keepSettingsVisible();
        settingsScroll = settingsScrollTarget;
        settingsScrollTime = 1.f;
        break;
    case 14:
        useBluetoothFixture();
        break;
    default:
        break;
    }
    player.sfx = true;
    settleTab();
}

void DeckUi::settleTab()
{
    tabTime = 1.f;
    deckProgressTransition = tab == Tab::Deck ? 2.f : 0.f;
    for (int i = 0; i < 6; ++i)
        tabWidths[i] = (i == static_cast<int>(tab) ? tabActiveWidth : tabInactiveWidth);
    tabStart = tabWidths;
    rowsValid = false;
}

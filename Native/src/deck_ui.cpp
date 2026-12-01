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
#include <random>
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
    WifiRow,
    TimeFormatRow,
#if DECKDS_ENABLE_SET_CLOCK
    SetClockRow,
#endif
    SfxRow,
    SfxVolumeRow,
    SfxOutputRow,
    LidCloseRow,
    LibraryScanRow,
};
constexpr Rect fullPanel{0, 0, 1024, 768};
constexpr float tabBarHeight = 76.f;
constexpr float tabShoulderWidth = 88.f;
constexpr Rect railBox{944, 0, 64, 0};
const std::vector<std::string> dotRailTicks(5, ".");
constexpr float railThumbHeight = railBox.w;
constexpr float railThumbCenterInset = railThumbHeight / 2;
constexpr int keyColumns = 10;
constexpr Uint64 backHoldMs = 500;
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
constexpr float firstSettingsRowHeight = 152.f;
constexpr float settingsRowHeight = 136.f;
constexpr float settingsRowGap = 14.f;
constexpr float carVolumeLeft = 307.f;
constexpr float carVolumeWidth = 530.f;
constexpr int carSettingsHeaderRow = -1;
constexpr int carPlaySwitchRow = 3;
constexpr int carAudioSwitchRow = carPlaySwitchRow + 1;
constexpr int firstCarAudioRow = carAudioSwitchRow + 1;
constexpr float sheetOptionPitch = 92.f;
constexpr float audioOutputListHeight = 5 * sheetOptionPitch;
constexpr float trailingGlyphPadding = 12.f;
constexpr float trailingGlyphGap = 4.f;
constexpr float buttonPressShrink = .06f;
constexpr float stickDeadZone = .25f;
constexpr int firstBluetoothRow = 1;
constexpr int audioHeaderSelection = -1;
constexpr int quickScanOption = 70, fullScanOption = 71, reviewMissingOption = 72;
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

constexpr float settingsRowOffset(int row)
{
    return row == BrightnessRow ? 0.f : firstSettingsRowHeight + settingsRowGap +
                                       (row - 1) * (settingsRowHeight + settingsRowGap);
}

int lastSettingsRow()
{
    return mediaSupported() ? LibraryScanRow : LidCloseRow;
}

float settingsContentHeight()
{
    return settingsRowOffset(lastSettingsRow()) + settingsRowHeight;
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

std::string_view stripLeadingArrow(std::string_view text)
{
    if (text.size() > 4 && (text.starts_with("↑ ") || text.starts_with("↓ ")))
        return text.substr(4);
    return text;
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

std::vector<int> randomOrder(std::vector<int> ids)
{
    static std::mt19937 rng(std::random_device{}());
    std::shuffle(ids.begin(), ids.end(), rng);
    return ids;
}

bool confirm(SDL_Keycode key)
{
    return key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_Z;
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
            {SortField::Name, "Name", "A–Z", "↑ A → Z", "↓ Z → A", true, true},
            {SortField::AlbumCount, "Album Count", "#",
             "↑ Fewest First", "↓ Most First", false, false},
            {SortField::SongCount, "Song Count", "#",
             "↑ Fewest First", "↓ Most First", false, false},
        };
    case Tab::Songs:
        return {
            {SortField::Added, "Added", "#",
             "↑ Oldest First", "↓ Newest First", false, false},
            {SortField::Name, "Name", "A–Z", "↑ A → Z", "↓ Z → A", true, true},
            {SortField::Year, "Year", "Year",
             "↑ Oldest First", "↓ Newest First", false, false},
            {SortField::Artist, "Artist", "A–Z", "↑ A → Z", "↓ Z → A", true, true},
            {SortField::Album, "Album", "A–Z", "↑ A → Z", "↓ Z → A", true, true},
        };
    default:
        return {
            {SortField::Added, "Added", "#",
             "↑ Oldest First", "↓ Newest First", false, false},
            {SortField::Name, "Name", "A–Z", "↑ A → Z", "↓ Z → A", true, true},
            {SortField::Year, "Year", "Year",
             "↑ Oldest First", "↓ Newest First", false, false},
            {SortField::Artist, "Artist", "A–Z", "↑ A → Z", "↓ Z → A", true, true},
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

DeckUi::Action DeckUi::focusedCatalogTool() const
{
    if (!toolFocus)
        return Action::None;
    const auto tools = catalogTools();
    return tools.empty() ? Action::None : tools[std::clamp(toolSelection, 0, static_cast<int>(tools.size()) - 1)];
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
    if (const auto removedIndex = player.update())
        followQueuePlaybackChange(*removedIndex);
    const bool scrubbing = pressed && pressed->action == Action::Scrub && player.track();
    const bool showPlayhead = player.playing || scrubbing;
    const float playheadStep = step / playheadFadeSeconds;
    deckPlayheadOpacity = std::clamp(deckPlayheadOpacity + (showPlayhead ? playheadStep : -playheadStep), 0.f, 1.f);
    const auto deviceCount = bluetooth.devices().size();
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
        sheetSelection = std::min(sheetSelection, audioOutputRows() - 1);
        if (keypad)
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
        tabWidths[i] = std::lerp(tabStart[i], i == visualTab ? 260.f : 108.f, smooth(tabTime));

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

void DeckUi::MusicScan::draw(Draw& d, Rect area, Size titleSize, Size percentSize) const
{
    constexpr std::string_view labels[] = {"Scanning.", "Scanning..", "Scanning..."};
    const auto phase = (SDL_GetTicks() - started) / 300 % std::size(labels);
    const float width = d.textWidth(labels[2], titleSize, Face::Mono, true);
    const float center = area.x + area.w / 2;
    const float row = area.h / 3;
    d.label(labels[phase], {center - width / 2, area.y, width, row},
            titleSize, d.p().text, Face::Mono, Align::Left, true);
    const int percent = total ? static_cast<int>(std::min(99.0, 100.0 * checked / total)) : 0;
    const float percentWidth = d.textWidth("99%", percentSize, Face::Mono, true);
    d.label(std::to_string(percent) + "%", {center - percentWidth / 2, area.y + row, percentWidth, row},
            percentSize, d.p().dim, Face::Mono, Align::Right, true);

    const auto grouped = [](size_t number) {
        auto text = std::to_string(number);
        for (auto i = text.size(); i > 3; i -= 3)
            text.insert(i - 3, 1, ',');
        return text;
    };
    const float slashWidth = d.textWidth("/", percentSize, Face::Mono);
    const float gap = slashWidth / 4;
    const float column = (area.w - slashWidth) / 2 - gap;
    auto doneLabel = grouped(checked);
    auto totalLabel = total ? grouped(total) : "?";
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
    if (musicScan || preparingWaveform) {
        constexpr Uint64 rotationMs = 1200;
        syncPhase = static_cast<float>(SDL_GetTicks() % rotationMs) / rotationMs;
    }
    const auto connection = carPlayConnected ? TopConnection::CarPlay :
                            wifiConnected ? TopConnection::WiFi : TopConnection::Offline;
    drawTopChrome(d, player, titleOpacity, clockString(), batteryPercent, batteryCharging, connection, bluetoothConnected(),
                  syncPhase, progressSlide, titleMarqueeTime);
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
    tabs(d);
    if (tab == Tab::Deck) {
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
    if (sheet != Sheet::None)
        overlay(d);
    if (!screenBacklight.available())
        d.rect(fullPanel, alpha(color(0x000000), 1 - backlight()));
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
    constexpr float radius = 16.f;
    constexpr float panelHeight = tabBarHeight - edge;
    constexpr float rightShoulderX = fullPanel.w - tabShoulderWidth;
    constexpr Rect frame{0, -radius, fullPanel.w, tabBarHeight + radius};
    const auto interior = inset(frame, edge);
    d.round(frame, radius, p.border);
    d.round(interior, radius - edge, p.elevated);
    const int current = static_cast<int>(tab);
    const int visualTab = tabSliding ? slideTab : current;
    constexpr float iconSize = 32.f;
    constexpr float iconGap = 8.f;
    const auto shoulder = [&](float left, int target, std::string_view label) {
        const Rect box{left, 0, tabShoulderWidth, tabBarHeight};
        const Rect face{left, 0, box.w, panelHeight};
        hit(box, Action::Tab, target);
        const bool available = target >= 0 && target < 6;
        const bool down = (pressed && pressed->action == Action::Tab &&
                           inside(box, pointerStartX, pointerStartY)) || isUiHeld(Action::Tab, target);
        const float amount = down ? 1.f : activePressAmount(Action::Tab, target, box);
        const auto fill = available ? p.card : p.elevated;
        const auto ink = available ? mix(p.dim, p.accent, amount) : alpha(p.dim, .35f);
        d.clip(face);
        d.round(interior, radius - edge, mix(fill, p.raised, amount));
        d.unclip();
        d.label(label, face, Size::Sub, ink, Face::Display, Align::Center, true);
    };
    shoulder(0, current - 1, "L1");
    shoulder(rightShoulderX, current + 1, "R1");

    float x = tabShoulderWidth;
    for (int i = 0; i < 6; ++i) {
        const float left = even(x);
        x += tabWidths[i] + 8.f;
        const float width = even(x) - left;
        const Rect box{left, 0, width, tabBarHeight};
        tabRects[i] = box;
        hit(box, Action::Tab, i);
        const Rect face{left, 0, width, panelHeight};
        const bool isActive = i == visualTab;
        if (isActive) {
            const std::string_view tabLabel = tabNames[i];
            d.rect(face, tabSliding ? p.raised : p.card);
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
    for (const auto& box : tabRects)
        d.rect({box.x - edge / 2, 0, edge, tabBarHeight}, p.border);
    d.rect({rightShoulderX - edge / 2, 0, edge, tabBarHeight}, p.border);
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
                                    float keycapWidth, int iconSize, int vfdSize, Color fill, int corner) {
        hit(r, act, data);
        const bool down = (pressed && pressed->action == act && pressed->data == data && !dragging) ||
                          isUiHeld(act, data);
        const float amount = activePressAmount(act, data, r);
        if (!fill.a)
            shadePressedZone(d, r, cardInterior, playbackRadius - frameEdge, down ? 1.f : amount);
        const float dx = even(.06f * amount * r.w / 2);
        const float dy = even(.06f * amount * r.h / 2);
        r = {r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy};
        if (fill.a) {
            const float radius = d.vfd() ? 2.f : static_cast<float>(corner);
            if (amount > .01f)
                d.strokeRound(inset(r, -4), radius + 4, p.soft, 4);
            d.frame(r, radius, down ? mix(fill, p.raised, .55f) : fill, down ? p.accent : p.strong);
        }

        constexpr float gap = 8;
        constexpr float keycapHeight = 26;
        const float size = static_cast<float>(d.vfd() ? vfdSize : iconSize);
        const bool cornerKeycap = act == Action::Stage;
        const float contentWidth = cornerKeycap ? size : size + gap + keycapWidth;
        const float x = r.x + (r.w - contentWidth) / 2;
        const auto ink = fill.a ? p.text : mix(p.text, p.accent, amount);
        d.icon(glyph, {x, r.y + (r.h - size) / 2, size, size}, ink, vfdSize);
        const Rect keycapBox = cornerKeycap
            ? Rect{r.x + r.w - keycapWidth - gap, r.y + gap, keycapWidth, keycapHeight}
            : Rect{x + size + gap, r.y + (r.h - keycapHeight) / 2, keycapWidth, keycapHeight};
        d.icon(keycap, keycapBox, p.dim, 0);
    };
    const float headerHeight = deckWave.y - cardInterior.y;
    const float shortcutWidth = (cardInterior.x + cardInterior.w - shortcutStart) / 2;
    const Rect contextZone{shortcutStart, cardInterior.y, shortcutWidth, headerHeight};
    const Rect settingsZone{shortcutStart + shortcutWidth, cardInterior.y, shortcutWidth, headerHeight};
    shortcutButton(contextZone, Action::Context, player.current, "more", "keycap-y", 26, 24, 32, {}, 12);
    shortcutButton(settingsZone, Action::Settings, 0, "settings", "keycap-sel", 46, 24, 32, {}, 12);
    d.rect({contextZone.x - 1, contextZone.y, 2, contextZone.h}, p.border);
    d.rect({settingsZone.x - 1, settingsZone.y, 2, settingsZone.h}, p.border);

    const float interiorRadius = playbackRadius - frameEdge;
    d.clip(deckWave);
    d.round(cardInterior, interiorRadius, p.bg);
    d.unclip();
    d.rect({cardInterior.x, deckWave.y, cardInterior.w, frameEdge}, p.border);

    const auto signalArea = inset(deckWave, frameEdge);
    drawWaveform(d, player, deckWaveform, signalArea, interiorRadius, smooth(deckProgressTransition - 1.f),
                 smooth(waveformLoadProgress), deckPlayheadOpacity, lastPlayheadProgress);
    hit(deckWave, Action::Scrub);

    button(d, {16, 348, 172, 172}, Action::Previous, 0, "prev", {}, false, false, 48,
           std::nullopt, std::nullopt, 48, 18);
    const bool playEnabled = !player.callInProgress();
    button(d, {204, 348, 428, 172}, playEnabled ? Action::Play : Action::None, 0,
           player.playing ? "pause" : "play", {}, false, playEnabled, 56,
           std::nullopt, playEnabled ? std::nullopt : std::optional(p.dim), 64, 18);
    button(d, {648, 348, 172, 172}, Action::Next, 0, "next", {}, false, false, 48,
           std::nullopt, std::nullopt, 48, 18);
    button(d, {836, 348, 172, 172}, Action::Star, player.current,
           track && player.stars[player.current] ? "star-filled" : "star", {}, false, false, 48,
           std::nullopt, std::nullopt, 48, 18);

    const float volumeRadius = d.vfd() ? 2.f : 16.f;
    d.frame(volumeGroup, volumeRadius, p.card, p.border, frameEdge);
    const float separatorY = volumeZone.y + frameEdge;
    const float separatorH = volumeZone.h - 2 * frameEdge;

    const auto volumeButton = [&](Rect zone, Action action, std::string_view glyph) {
        hit(zone, action);
        const bool down = (pressed && pressed->action == action && !dragging) || isUiHeld(action, 0);
        const float amount = activePressAmount(action, 0, zone);
        shadePressedZone(d, zone, inset(volumeGroup, frameEdge), volumeRadius - frameEdge, down ? 1.f : amount);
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
    d.rect({volumeZone.x - 1, separatorY, 2, separatorH}, p.border);
    d.rect({volumeZone.x + volumeZone.w - 1, separatorY, 2, separatorH}, p.border);

    const int effVol = isMuted ? 0 : volume.percent;
    const float filled = even(volumeTrack.w * effVol / 100.f);
    const float railRadius = d.vfd() ? 2 : volumeTrack.h / 2;
    d.round(volumeTrack, railRadius, p.border);
    d.round({volumeTrack.x, volumeTrack.y, filled, volumeTrack.h}, railRadius, p.dim);
    hit(volumeZone, Action::Volume);

    constexpr int quickPadIconSize = 48;
    shortcutButton({16, 646, 236, 104}, Action::Stage, 0, stageIcons[static_cast<size_t>(stage)], "keycap-x", 26,
                   quickPadIconSize, quickPadIconSize, p.card, 14);
    button(d, {268, 646, 236, 104}, Action::Shuffle, 0, "shuffle", {}, false, false, quickPadIconSize,
           std::nullopt, player.shuffle ? p.text : p.muted, quickPadIconSize, 14, player.shuffle);
    button(d, {520, 646, 236, 104}, Action::Repeat, 0, player.repeat == 2 ? "repeat-one" : "repeat", {},
           false, false, quickPadIconSize, std::nullopt, player.repeat ? p.text : p.muted,
           quickPadIconSize, 14, player.repeat != 0);
    button(d, {772, 646, 236, 104}, Action::Album, player.current, "goto-album", {},
           false, false, quickPadIconSize, std::nullopt, p.dim, quickPadIconSize);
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
        const auto ink = focused || primary ? p.accent : mix(p.text, p.accent, amount);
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
                             focusedTool == Action::ListShuffle, catBtnAnim[0]);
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
        const auto specs = sortSpecsFor(tab);
        const auto active = activeSortSpec();
        for (const auto& s : specs)
            items.push_back({std::string(s.label), std::string(s.hint), {}, s.field == sortField, false});
        if (active.alphaMode) {
            items.push_back({std::string(active.ascLabel), "", {}, ascending, false});
            items.push_back({std::string(active.descLabel), "", {}, !ascending, false});
        } else {
            items.push_back({std::string(active.descLabel), "", {}, !ascending, false});
            items.push_back({std::string(active.ascLabel), "", {}, ascending, false});
        }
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

void DeckUi::revealAudioOutputRow()
{
    const float top = std::max(0, sheetSelection) * sheetOptionPitch;
    const float bottom = top + sheetOptionPitch;
    const float limit = std::max(0.f, audioOutputRows() * sheetOptionPitch - audioOutputListHeight);
    sheetListScroll = std::clamp(sheetListScroll, std::max(0.f, bottom - audioOutputListHeight),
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

void DeckUi::audioOutputUi(Draw& d)
{
    using State = BluetoothPairing::State;
    using Route = OutputVolume::Route;
    const auto& p = d.p();
    const auto state = bluetooth.state();
    const bool scanning = state == State::Searching;
    const bool busy = bluetooth.busy();
    const auto route = audioRoute();
    const auto scanLabel = scanning ? "Scan…"
                       : state == State::Unavailable ? "Scan failed"
                       : "Scan";

    const int count = audioOutputRows();
    const float contentHeight = count * sheetOptionPitch;
    const float visibleHeight = std::min(contentHeight, audioOutputListHeight);
    const float height = 116.f + visibleHeight;
    const float top = 76.f + even((692.f - height) / 2.f);
    const float listTop = top + 106.f;
    constexpr int unpairHintSize = 26;
    const auto unpairLabel = "Unpair";
    const auto unpairConfirm = "Unpair?";
    const float longestUnpairLabel = std::max(d.textWidth(unpairLabel, Size::Sub, Face::Display, true),
                                              d.textWidth(unpairConfirm, Size::Sub, Face::Display, true));
    const float unpairMargin = trailingGlyphPadding + unpairHintSize + trailingGlyphGap;
    const float actionWidth = std::max(170.f, even(longestUnpairLabel + 2 * unpairMargin + 2.f));
    const Rect card{62, top, 900, height};
    const float radius = d.vfd() ? 2.f : 22.f;
    d.frame(card, radius, p.card, p.border);
    const auto header = sheetHeader(d, card, radius);
    constexpr float scanWidth = 244.f;
    const Rect scan{header.x + header.w - scanWidth, header.y, scanWidth, header.h};
    d.label("Audio Output", {88, header.y, scan.x - 24 - 88, header.h},
            Size::Title, p.text, Face::Display, Align::Left, true);
    hit(scan, Action::Option, audioHeaderSelection);
    const bool focused = keypad && sheetSelection == audioHeaderSelection;
    const bool down = (pressed && pressed->action == Action::Option && pressed->data == audioHeaderSelection &&
                       !dragging) || isUiHeld(Action::Option, audioHeaderSelection);
    const float amount = down ? 1.f : activePressAmount(Action::Option, audioHeaderSelection, scan);
    d.rect(scan, mix(p.card, p.raised, std::max(amount, focused ? .5f : 0.f)));
    d.rect({scan.x, scan.y, 2, scan.h}, p.border);
    constexpr float iconSize = 32.f;
    constexpr float iconGap = 8.f;
    const float labelW = std::min(d.textWidth(scanLabel, Size::Body, Face::Display, true),
                                  scan.w - iconSize - iconGap - 24);
    const float iconX = scan.x + even((scan.w - iconSize - iconGap - labelW) / 2);
    const auto scanInk = scanning || busy ? p.muted : mix(p.text, p.accent, focused ? 1.f : amount);
    d.icon("search", {iconX, scan.y + (scan.h - iconSize) / 2, iconSize, iconSize}, scanInk);
    d.label(scanLabel, {iconX + iconSize + iconGap, scan.y, labelW, scan.h},
            Size::Body, scanInk, Face::Display, Align::Left, true, true);

    sheetListLimit = contentHeight - visibleHeight;
    sheetListScroll = std::clamp(sheetListScroll, 0.f, sheetListLimit);
    constexpr float listRight = 932.f;
    const Rect rail{listRight - railBox.w, listTop, railBox.w, visibleHeight};
    const float rowRight = sheetListLimit > 0 ? rail.x - 12.f : listRight;
    const float rowRadius = d.vfd() ? 2.f : 16.f;
    sheetListBox = {86, listTop, rowRight + 6.f - 86.f, visibleHeight};
    d.clip(sheetListBox);
    hitClip = sheetListBox;
    for (int row = 0; row < count; ++row) {
        const float y = listTop + 4.f + row * sheetOptionPitch - even(sheetListScroll);
        if (y + 82.f <= listTop || y >= listTop + visibleHeight)
            continue;
        const auto* device = audioDevice(row);
        const auto deviceState = device ? bluetooth.stateFor(*device) : State::Idle;
        const bool paired = device && device->paired;
        const bool active = player.outputReady() &&
                            (device ? usesBluetoothOutput(*device) : route != Route::Bluetooth);
        const bool selected = sheetSelection == row;
        const bool focus = keypad && selected;
        const bool armed = device && device->id == armedBluetoothDevice;
        const bool down = (pressed && pressed->action == Action::Option && pressed->data == row && !dragging)
                          || isUiHeld(Action::Option, row);
        const Rect box{92, y, rowRight - 92.f, 78};
        const Rect action{rowRight - actionWidth, y, actionWidth, box.h};
        const Rect primary{box.x, y, paired ? action.x - box.x : box.w, box.h};
        const float edge = focus ? 4.f : 2.f;
        const auto interior = inset(box, edge);
        const float innerRadius = std::max(0.f, rowRadius - edge);
        if (focus)
            d.strokeRound(inset(box, -4), rowRadius + 4, p.soft, 4);
        d.frame(box, rowRadius, p.card, focus || down ? p.accent : p.border, edge);
        const float press = down ? 1.f : activePressAmount(Action::Option, row, primary);
        shadePressedZone(d, primary, interior, innerRadius, press);
        const auto divider = [&](float x) {
            d.rect({x, interior.y, 2, interior.h}, p.border);
        };
        const float cy = y + box.h / 2;
        const auto label = device ? std::string_view(device->name) : "Built-in";
        const auto icon = device ? "bluetooth" : route == Route::Headphone ? "headphones" : "speaker";
        const float leadingRight = box.x + box.h;
        divider(leadingRight);
        d.icon(icon, {box.x + (box.h - iconSize) / 2, cy - iconSize / 2, iconSize, iconSize},
               active ? p.accent : p.dim);
        if (active || !device || paired) {
            const float markerX = leadingRight - 14;
            const float markerY = y + box.h - 16;
            d.circle(markerX, markerY, 5, active ? p.accent : p.muted);
            if (!active)
                d.circle(markerX, markerY, 3, mix(p.card, p.raised, press));
        }
        const auto failure = deviceState == State::Failed ? "Connection failed"
                           : deviceState == State::UnpairFailed ? "Unpair failed"
                           : std::string_view{};
        const float failureWidth = failure.empty() ? 0.f : even(d.textWidth(failure, Size::Sub, Face::Display)) + 16.f;
        const float labelRight = device ? action.x - failureWidth - 16.f : rowRight - 26.f;
        const float labelX = leadingRight + 18.f;
        const auto codec = device && active ? outputVolume.bluetoothCodec(device->id) : std::string_view{};
        const std::string suffix = codec.empty() ? std::string{} : "(" + std::string(codec) + ")";
        const float suffixWidth = suffix.empty() ? 0.f : even(d.textWidth(suffix, Size::Sub, Face::Display) + 4);
        const float labelWidth = std::max(0.f, labelRight - labelX - (suffixWidth > 0 ? suffixWidth + 8.f : 0.f));
        d.label(label, {labelX, y, labelWidth, box.h}, Size::Body,
                p.text, Face::Display, Align::Left, true, true);
        if (suffixWidth > 0) {
            const float textWidth = std::min(labelWidth, d.textWidth(label, Size::Body, Face::Display, true));
            d.label(suffix, {labelX + textWidth + 8.f, y, suffixWidth, box.h}, Size::Sub, p.dim);
        }
        if (!failure.empty())
            d.label(failure, {action.x - failureWidth, y, failureWidth - 8.f, box.h},
                    Size::Sub, p.dim, Face::Display, Align::Right);
        if (!device) {
            const auto detail = state == State::Disconnecting ? "Switching…"
                              : state == State::DisconnectFailed ? "Switch failed"
                              : route == Route::Headphone ? "Headphone"
                              : route == Route::Speaker ? "Speaker" : "";
            d.label(detail, {action.x - 16, y, action.w, box.h},
                    Size::Sub, p.dim, Face::Display, Align::Right);
        }
        if (!busy)
            hit(primary, Action::Option, row);
        if (!device)
            continue;

        if (deviceState == State::Pairing || deviceState == State::Unpairing) {
            const auto progress = deviceState == State::Pairing ? "Connecting…"
                                                               : "Unpairing…";
            d.label(progress, action, Size::Sub, p.dim, Face::Display, Align::Center, true);
        } else if (paired) {
            if (!busy)
                hit(action, Action::BluetoothUnpair, row);
            const bool unpairDown = (pressed && pressed->action == Action::BluetoothUnpair &&
                                     pressed->data == row && !dragging) || isUiHeld(Action::BluetoothUnpair, row);
            const float unpairPress = unpairDown ? 1.f : activePressAmount(Action::BluetoothUnpair, row, action);
            if (armed)
                fillCardZone(d, action, interior, innerRadius, mix(p.danger, p.bg, .12f * unpairPress));
            else
                shadePressedZone(d, action, interior, innerRadius, unpairPress);
            const auto ink = armed ? p.accentInk : busy ? p.muted : mix(p.dim, p.accent, unpairPress);
            d.label(armed ? unpairConfirm : unpairLabel,
                    {action.x + unpairMargin, y, action.w - 2 * unpairMargin, box.h},
                    Size::Sub, ink, Face::Display, Align::Center, true);
            if (selected)
                d.icon("keycap-y", {rowRight - trailingGlyphPadding - unpairHintSize, cy - unpairHintSize / 2.f,
                                    unpairHintSize, unpairHintSize}, ink, 0);
        } else {
            d.label("Pair", action, Size::Sub, busy ? p.muted : p.text, Face::Display, Align::Center, true);
        }
        divider(action.x);
    }
    hitClip.reset();
    d.unclip();
    if (sheetListLimit > 0)
        drawScrollbar(d, rail, sheetListScroll, sheetListLimit, Action::OutputRail, dotRailTicks);
}

void DeckUi::overlay(Draw& d)
{
    const auto& p = d.p();
    hits.erase(std::remove_if(hits.begin(), hits.end(), [](const Hit& h) { return h.box.y >= 76; }), hits.end());

    if (sheet == Sheet::Car) {
        hits.clear();
        const bool managed = carPlaySwitch != CarPlaySwitch::Unmanaged;
        const bool busy = carPlaySwitch == CarPlaySwitch::Busy;
        const bool openProjection = canOpenCarPlay();
        d.rect(fullPanel, p.bg);
        d.frame({16, 16, 992, 88}, d.vfd() ? 2 : 16, p.card, p.strong);
        button(d, {30, 26, 68, 68}, Action::Back, 0, "back", {}, false, false, 32, p.elevated);
        d.label("Car", {114, 16, 420, 88}, Size::Title, p.text, Face::Display, Align::Left, true);
        button(d, {742, 26, 252, 68}, openProjection ? Action::CarPlay : Action::None, 2, "carplay", "CarPlay",
               openProjection && sheetSelection == 2, false, 32, p.elevated, openProjection ? p.text : p.dim, 0);

        if (managed) {
            d.frame({16, 116, 992, 76}, d.vfd() ? 2 : 16, p.card, p.strong);
            d.label("Wireless CarPlay", {40, 116, 600, 76}, Size::Body, p.text, Face::Display, Align::Left, true);
            const auto switchInk = busy ? p.dim : carPlayEnabled ? p.accent : p.text;
            button(d, {786, 124, 198, 60}, busy ? Action::None : Action::CarPlayToggle, 0, {},
                   busy ? "Switching…" : carPlayEnabled ? "On" : "Off",
                   sheetSelection == carPlaySwitchRow, false, 32, p.elevated, switchInk, 0, 14, false, Size::Body);
        }

        const float outputY = managed ? 204.f : 120.f;
        const float outputHeight = managed ? 78.f : 98.f;
        const float outputButtonHeight = managed ? 60.f : 70.f;
        const float outputButtonY = outputY + (outputHeight - outputButtonHeight) / 2;
        d.frame({16, outputY, 992, outputHeight}, d.vfd() ? 2 : 16, p.card, p.strong);
        d.label("Audio output", {40, outputY, 240, outputHeight}, Size::Body, p.text, Face::Display, Align::Left, true);
        button(d, {296, outputButtonY, 324, outputButtonHeight}, Action::CarAudio, 0, "speaker", "Speaker",
               sheetSelection == 0, carPlaySpeaker, 32, p.elevated, std::nullopt, 0, 14, false, Size::Body);
        button(d, {636, outputButtonY, 348, outputButtonHeight}, Action::CarAudio, 1, {}, "System Default",
               sheetSelection == 1, !carPlaySpeaker, 32, p.elevated, std::nullopt, 0, 14, false, Size::Body);
        const float audioY = outputY + outputHeight + 14;
        const float audioHeight = managed ? 70.f : 82.f;
        d.frame({16, audioY, 992, audioHeight}, d.vfd() ? 2 : 16, p.card, p.strong);
        d.label("CarPlay Audio", {40, audioY, 690, audioHeight}, Size::Body, p.text, Face::Display, Align::Left, true);
        button(d, {848, audioY + 8, 136, audioHeight - 16}, Action::CarAudioToggle, 0, {},
               carPlayAudioEnabled ? "On" : "Off",
               sheetSelection == carAudioSwitchRow, carPlayAudioEnabled, 32, p.elevated,
               std::nullopt, 0, 14, false, Size::Body);
        const float volumeHeight = managed ? 70.f : 80.f;
        constexpr std::array<std::string_view, 4> labels{"Media", "Navigation", "Siri", "Phone calls"};
        for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
            const float y = audioY + audioHeight + 14 + (volumeHeight + 10) * i;
            const float sliderY = y + volumeHeight / 2;
            const bool focused = sheetSelection == firstCarAudioRow + i;
            d.frame({16, y, 992, volumeHeight}, d.vfd() ? 2 : 16, p.card, focused ? p.accent : p.strong);
            d.label(labels[i], {40, y, 244, volumeHeight}, Size::Body, p.text, Face::Display, Align::Left, true);
            const auto volumeInk = carPlayAudioEnabled ? p.accent : p.dim;
            const float thumb = carVolumeLeft + even(carVolumeWidth * carPlayVolume[i] / 100.f);
            d.round({carVolumeLeft, sliderY - 6, carVolumeWidth, 12}, 6, p.strong);
            if (thumb > carVolumeLeft)
                d.round({carVolumeLeft, sliderY - 6, thumb - carVolumeLeft, 12}, 6, volumeInk);
            d.frame({thumb - 14, sliderY - 16, 28, 32}, d.vfd() ? 2 : 9, volumeInk, p.card);
            hit({carVolumeLeft - 18, y + 6, carVolumeWidth + 36, volumeHeight - 12}, Action::CarAudioVolume, i);
            d.label(std::to_string(carPlayVolume[i]) + "%", {872, y, 104, volumeHeight},
                    Size::Sub, p.text, Face::Mono, Align::Center, true);
        }
        const bool failed = carPlaySwitch == CarPlaySwitch::Failed;
        d.label(failed ? "Couldn’t switch CarPlay. Try again." : "Audio routing changes when CarPlay reconnects",
                {40, 700, 948, 50}, Size::Sub, failed ? p.danger : p.dim);
        return;
    }

    if (sheet == Sheet::MissingFiles) {
        hits.clear();
        d.rect(fullPanel, color(0x08090c, 214));
        d.frame({62, 284, 900, 276}, d.vfd() ? 2 : 22, p.card, p.strong);
        d.label("Missing Files", {88, 306, 760, 44}, Size::Title, p.text, Face::Display, Align::Left, true);
        const auto count = std::to_string(missingFileCount) +
                           (missingFileCount == 1 ? " file was not found." : " files were not found.");
        d.label(count, {88, 366, 848, 36}, Size::Body, p.text, Face::Display, Align::Left, true);
        d.label("Remove the missing entries from the index?", {88, 408, 848, 36}, Size::Body, p.dim);
        button(d, {872, 310, 64, 64}, Action::Back, 0, "close", {}, false, false, 32, p.elevated);
        button(d, {88, 466, 418, 68}, Action::Option, 0, {}, "Keep", sheetSelection == 0,
               false, 32, p.elevated, p.text, 32, 14, false, Size::Body);
        button(d, {518, 466, 418, 68}, Action::Option, 1, {}, "Remove", sheetSelection == 1,
               false, 32, p.elevated, p.danger, 32, 14, false, Size::Body);
        return;
    }

    if (sheet == Sheet::Settings) {
        d.rect({0, 76, 1024, 692}, p.bg);
        d.frame({16, 92, 992, 88}, d.vfd() ? 2 : 16, p.card, p.strong);
        button(d, {30, 102, 68, 68}, Action::Back, 0, "back", {}, false, false, 32, p.elevated);
        const std::string_view settingsHeading = "Deck Settings";
        const auto titleW = d.textWidth(settingsHeading, Size::Title, Face::Display, true);
        d.label(settingsHeading, {114, 92, titleW + 8, 88}, Size::Title, p.text, Face::Display, Align::Left, true);
        if (carPlayAvailable)
            button(d, {802, 102, 192, 68}, Action::CarSettings, 0, "carplay", "Car",
                   sheetSelection == carSettingsHeaderRow, false, 32, p.elevated, p.text, 0);

        settingsBox = {12, 192, 924, 560};
        settingsLimit = std::max(0.f, 4.f + settingsContentHeight() + 16.f - settingsBox.h);
        settingsScroll = std::clamp(settingsScroll, 0.f, settingsLimit);
        settingsScrollTarget = std::clamp(settingsScrollTarget, 0.f, settingsLimit);
        const float sy = 196.f - even(settingsScroll);

        d.clip(settingsBox);
        hitClip = settingsBox;

        const auto card = [&](Rect box, std::string_view heading, int row, std::string_view rightInfo = {}) {
            const bool focus = keypad && sheetSelection == row;
            if (focus)
                d.strokeRound(inset(box, -4), d.vfd() ? 6 : 20, p.soft, 4);
            d.frame(box, d.vfd() ? 2 : 16, p.card, focus ? p.accent : p.border, focus ? 4 : 2);
            const float infoW = rightInfo.empty() ? 0 : even(d.textWidth(rightInfo, Size::Body, Face::Mono, true) + 2);
            const float infoRight = box.x + box.w - 22;
            d.label(heading, {box.x + 22, box.y + 14, box.w - 60 - infoW, 30},
                    Size::Body, p.dim, Face::Mono, Align::Left, true);
            if (!rightInfo.empty())
                d.label(rightInfo, {infoRight - infoW, box.y + 14, infoW, 30},
                        Size::Body, p.accent, Face::Mono, Align::Right, true);
        };
        const auto segment = [&](Rect box, int option, std::string_view label, bool selected,
                                 std::optional<Color> swatch = std::nullopt, bool subFocused = false, bool enabled = true) {
            if (enabled)
                hit(box, Action::Option, option);
            const float amt = activePressAmount(Action::Option, option, box);
            if (amt > .01f)
                box = inset(box, even(amt * 3));
            if (subFocused)
                d.strokeRound(inset(box, -3), d.vfd() ? 4 : 16, p.soft, 3);
            const Color stroke = subFocused ? (selected ? p.text : p.accent) : (selected ? p.accent : p.strong);
            d.frame(box, d.vfd() ? 2 : 14, selected ? p.accent : p.elevated, stroke, subFocused ? 4 : 2);
            const Color ink = !enabled ? p.muted : selected ? p.accentInk : p.text;
            if (swatch) {
                const float tw = d.textWidth(label, Size::Body, Face::Mono, true);
                const float dotX = box.x + even((box.w - (20 + 10 + tw)) / 2) + 10;
                const float dotY = box.y + even(box.h / 2);
                d.circle(dotX, dotY, 10, selected ? p.accentInk : p.strong);
                d.circle(dotX, dotY, 8, *swatch);
                d.label(label, {dotX + 18, box.y, tw + 8, box.h}, Size::Body, ink, Face::Mono, Align::Left, true);
            } else {
                d.label(label, box, Size::Body, ink, Face::Mono, Align::Center, true);
            }
        };

        const Rect bBox{16, sy, 916, firstSettingsRowHeight};
        card(bBox, "SCREEN BRIGHTNESS", BrightnessRow);
        d.frame({38, sy + 58, 872, 24}, d.vfd() ? 2 : 12, p.bg, p.strong);
        for (int i = 0; i < 7; ++i) {
            const float x = 58 + even(i * 832 / 6.f);
            d.round({x - 2, sy + 92, 4, 12}, 2, p.strong);
            d.label(std::to_string(brightnessLevels[i]) + "%", {x - 30, sy + 110, 60, 26},
                    Size::Sub, p.muted, Face::Mono, Align::Center, true);
        }
        const float thumb = 58 + even(brightnessStep() * 832 / 6.f);
        d.frame({thumb - 22, sy + 48, 44, 44}, d.vfd() ? 2 : 12, p.accent, p.card);
        hit({38, sy + 44, 872, 54}, Action::Brightness);

        float cy = sy + settingsRowOffset(VisualThemeRow);
        card({16, cy, 916, settingsRowHeight}, "VISUAL THEME", VisualThemeRow);
        for (int i = 0; i < 3; ++i)
            segment({38.f + i * 294.f, cy + 54, 284, 64}, i,
                    themeNames[i], static_cast<int>(theme) == i);

        cy = sy + settingsRowOffset(AccentRow);
        card({16, cy, 916, settingsRowHeight}, "ACCENT COLOR", AccentRow);
        const auto presets = accentPresets(theme);
        const int curAcc = currentAccent();
        for (int i = 0; i < 4; ++i)
            segment({38.f + i * 220.f, cy + 54, 210, 64}, 10 + i,
                    presets[i].name, curAcc == i, presets[i].swatch);

        cy = sy + settingsRowOffset(WifiRow);
        card({16, cy, 916, settingsRowHeight}, "WI-FI", WifiRow, wifiRadioLabel(wifiRadio));
        const bool canSwitchWifi = wifiRadio != WifiRadioState::Unavailable;
        constexpr std::array<float, 3> wifiLeft{38.f, 252.f, 706.f};
        constexpr std::array<float, 3> wifiWidth{204.f, 444.f, 204.f};
        for (int i = 0; i < static_cast<int>(wifiLabels.size()); ++i)
            segment({wifiLeft[i], cy + 54, wifiWidth[i], 64}, firstWifiOption + i,
                    wifiLabels[i], static_cast<int>(wifiMode) == i, std::nullopt, false, canSwitchWifi);

        cy = sy + settingsRowOffset(TimeFormatRow);
        card({16, cy, 916, settingsRowHeight}, "TIME FORMAT", TimeFormatRow);
        segment({38, cy + 54, 430, 64}, 50, "12-Hour (12h)", !clock24h);
        segment({480, cy + 54, 430, 64}, 51, "24-Hour (24h)", clock24h);

#if DECKDS_ENABLE_SET_CLOCK
        cy = sy + settingsRowOffset(SetClockRow);
        const std::string clockStatus = clockString() + "  " +
            std::string(clockOffsetMinutes == 0 ? "(AUTO)" : "(MANUAL)");
        card({16, cy, 916, settingsRowHeight}, "SET CLOCK", SetClockRow, clockStatus);
        const std::string_view clkLabels[5] = {
            "-1 hr", "+1 hr",
            "-1 min", "+1 min", "Sync"
        };
        float clkX = 38.f;
        for (int i = 0; i < 5; ++i) {
            const float bw = (i == 4) ? 152.f : 168.f;
            const bool subFoc = keypad && sheetSelection == SetClockRow && clockBtnFocus == i;
            segment({clkX, cy + 54, bw, 64}, 60 + i, clkLabels[i], i == 4 && clockOffsetMinutes == 0,
                    std::nullopt, subFoc);
            clkX += bw + 12.f;
        }
#endif

        cy = sy + settingsRowOffset(SfxRow);
        card({16, cy, 916, settingsRowHeight}, "UI SOUND FX", SfxRow);
        segment({38, cy + 54, 430, 64}, 5, "SFX On", player.sfx);
        segment({480, cy + 54, 430, 64}, 6, "Mute", !player.sfx);

        cy = sy + settingsRowOffset(SfxVolumeRow);
        card({16, cy, 916, settingsRowHeight}, "SOUND FX VOLUME", SfxVolumeRow);
        const std::string_view volLabels[3] = {"Low", "Mid", "High"};
        for (int i = 0; i < 3; ++i)
            segment({38.f + i * 294.f, cy + 54, 284, 64}, 20 + i, volLabels[i], player.sfxVolume == i);

        cy = sy + settingsRowOffset(SfxOutputRow);
        card({16, cy, 916, settingsRowHeight}, "SOUND FX PLAY THROUGH", SfxOutputRow);
        segment({38, cy + 54, 430, 64}, 30, "Current Output", !player.sfxSpeaker);
        segment({480, cy + 54, 430, 64}, 31, "Built-in Speaker", player.sfxSpeaker);

        cy = sy + settingsRowOffset(LidCloseRow);
        card({16, cy, 916, settingsRowHeight}, "LID CLOSE (HALL)", LidCloseRow);
        segment({38, cy + 54, 430, 64}, 3, "Continue Playing", pocket);
        segment({480, cy + 54, 430, 64}, 4, "Pause", !pocket);

        if (mediaSupported()) {
            cy = sy + settingsRowOffset(LibraryScanRow);
            card({16, cy, 916, settingsRowHeight}, "MUSIC LIBRARY", LibraryScanRow);
            if (musicScan) {
                musicScan->draw(d, {38, cy + 45, 872, 85}, Size::Body, Size::Sub);
            } else {
                const bool enabled = canScanMusic();
                const bool focus = enabled && keypad && sheetSelection == LibraryScanRow;
                segment({38, cy + 54, 284, 64}, quickScanOption, "Quick Scan", false,
                        std::nullopt, focus && libraryScanFocus == 0, enabled);
                segment({332, cy + 54, 284, 64}, fullScanOption, "Full Scan", false,
                        std::nullopt, focus && libraryScanFocus == 1, enabled);
                const bool canReview = musicRemovalPending() && !removingMissingFiles;
                const std::string_view label = removingMissingFiles ? "Removing…" : canReview ? "Review Missing" : "Sync";
                segment({626, cy + 54, 284, 64}, reviewMissingOption, label, false, std::nullopt,
                        canReview && keypad && sheetSelection == LibraryScanRow, canReview);
            }
        }
        d.unclip();
        hitClip.reset();

        const Rect sRail{railBox.x, 192, railBox.w, 560};
        drawScrollbar(d, sRail, settingsScroll, settingsLimit, Action::SettingsRail, dotRailTicks);
        return;
    }

    d.rect({0, 76, 1024, 692}, color(0x08090c, 214));
    if (sheet == Sheet::Output) {
        audioOutputUi(d);
        return;
    }
    const Track* track = (contextTrack >= 0 && contextTrack < static_cast<int>(player.tracks.size()))
                       ? &player.tracks[contextTrack] : nullptr;
    const auto items = options();
    const auto closeSheet = [&](float top) {
        button(d, {872, top + 26, 64, 64}, Action::Back, 0, "close", {}, false, false, 32, p.elevated);
    };

    if (sheet == Sheet::Order) {
        const auto specs = sortSpecsFor(tab);
        const auto active = activeSortSpec();
        const int fieldRows = (static_cast<int>(specs.size()) + 1) / 2;
        const float height = 114.f + 28.f + fieldRows * 88.f + 34.f + 88.f + 16.f;
        const float top = 76.f + even((692.f - height) / 2);
        d.frame({62, top, 900, height}, d.vfd() ? 2 : 22, p.card, p.strong);

        const std::string_view heading = tab == Tab::Songs ? "Order Songs"
                                       : tab == Tab::Artists ? "Order Artists"
                                       : "Order Albums";
        const std::string sub = std::string(active.label) + " (" +
            std::string(stripLeadingArrow(ascending ? active.ascLabel : active.descLabel)) + ")";
        d.label(heading, {88, top + 22, 770, 36}, Size::Body, p.text, Face::Display, Align::Left, true);
        d.label(sub, {88, top + 60, 770, 28}, Size::Sub, p.dim, Face::Mono, Align::Left);
        closeSheet(top);

        d.label("ORDER BY", {92, top + 104, 400, 24}, Size::Caption, p.muted, Face::Mono, Align::Left, true);
        const float w = 414.f;
        float y = top + 134.f;
        for (int i = 0; i < static_cast<int>(specs.size()); ++i) {
            Rect r{92.f + (i % 2) * (w + 12.f), y + (i / 2) * 88.f, w, 76.f};
            hit(r, Action::Option, i);
            const bool focus = keypad && sheetSelection == i;
            const bool sel = items[i].active;
            const float amt = activePressAmount(Action::Option, i, r);
            if (amt > .01f) r = inset(r, even(amt * 4));
            if (focus) d.strokeRound(inset(r, -4), d.vfd() ? 6 : 20, p.soft, 4);
            d.frame(r, d.vfd() ? 2 : 16, sel ? p.accent : p.elevated,
                    focus ? (sel ? p.text : p.accent) : (sel ? p.accent : p.strong), focus ? 4 : 2);
            const Color ink = sel ? p.accentInk : p.text;
            d.label(items[i].label, {r.x + 22, r.y, r.w - 110, r.h}, Size::Body, ink, Face::Display, Align::Left, true);
            d.label(items[i].value, {r.x + r.w - 90, r.y, 68, r.h}, Size::Caption,
                    alpha(ink, .74f), Face::Mono, Align::Right, true);
        }

        const float dirY = y + fieldRows * 88.f + 6.f;
        d.label("DIRECTION", {92, dirY, 400, 24}, Size::Caption, p.muted, Face::Mono, Align::Left, true);
        for (int j = 0; j < 2; ++j) {
            const int idx = static_cast<int>(specs.size()) + j;
            Rect r{92.f + j * (w + 12.f), dirY + 30.f, w, 76.f};
            hit(r, Action::Option, idx);
            const bool focus = keypad && sheetSelection == idx;
            const bool sel = items[idx].active;
            const float amt = activePressAmount(Action::Option, idx, r);
            if (amt > .01f) r = inset(r, even(amt * 4));
            if (focus) d.strokeRound(inset(r, -4), d.vfd() ? 6 : 20, p.soft, 4);
            d.frame(r, d.vfd() ? 2 : 16, sel ? p.accent : p.elevated,
                    focus ? (sel ? p.text : p.accent) : (sel ? p.accent : p.strong), focus ? 4 : 2);
            d.label(items[idx].label, r, Size::Body, sel ? p.accentInk : p.text, Face::Display, Align::Center, true);
        }
        return;
    }

    if (sheet == Sheet::Playlist) {
        const bool typing = input == Input::Playlist;
        const int maxVisibleRows = typing ? 2 : 4;
        const int shownRows = std::min(maxVisibleRows, static_cast<int>(items.size()));
        const float height = typing ? 378.f : (116.f + shownRows * 86.f + 88.f);
        const float top = typing ? 84.f : 76.f + even((692.f - height) / 2);
        d.frame({62, top, 900, height}, d.vfd() ? 2 : 22, p.card, p.strong);
        d.label(track ? "Add to Playlist" : "Playlists",
                {88, top + 20, 770, 36}, Size::Body, p.text, Face::Display, Align::Left, true);
        const std::string sub = track ? std::string(track->title) + " — " + std::string(track->artist)
                                      : std::string("Create a new playlist");
        d.label(sub, {88, top + 58, 770, 26}, Size::Sub, p.dim, Face::Mono, Align::Left, false, true);
        closeSheet(top);

        const float listTop = top + 98.f;
        const float listH = shownRows * 86.f;
        d.clip({84, listTop - 4, 856, listH + 8});
        hitClip = Rect{84, listTop - 4, 856, listH + 8};
        const int startIdx = std::clamp(sheetSelection - shownRows + 1, 0,
                                        std::max(0, static_cast<int>(items.size()) - shownRows));
        for (int i = startIdx; i < std::min(static_cast<int>(items.size()), startIdx + shownRows); ++i) {
            Rect r{92, listTop + (i - startIdx) * 86.f, 840, 76};
            hit(r, Action::Option, i);
            const auto& opt = items[i];
            const bool focus = keypad && !typing && sheetSelection == i;
            const float amt = activePressAmount(Action::Option, i, r);
            if (amt > .01f) r = inset(r, even(amt * 4));
            if (focus) d.strokeRound(inset(r, -4), d.vfd() ? 6 : 18, p.soft, 4);
            d.frame(r, d.vfd() ? 2 : 14, opt.member ? mix(p.elevated, p.accent, .18f) : p.elevated,
                    focus || opt.member ? p.accent : p.strong, focus ? 4 : 2);
            const Color ink = opt.member ? p.accent : p.text;
            d.icon(opt.icon, {r.x + 20, r.y + 22, 32, 32}, opt.member ? p.accent : p.dim, 32);
            d.label(opt.label, {r.x + 66, r.y, r.w - 200, r.h}, Size::Body, ink, Face::Display, Align::Left, true, true);
            if (track)
                d.label(opt.value, {r.x + r.w - 130, r.y, 108, r.h}, Size::Sub,
                        opt.member ? p.accent : p.dim, Face::Mono, Align::Right, true);
        }
        d.unclip();
        hitClip.reset();

        const float inputY = top + height - 82.f;
        const Rect inputBox{92, inputY, 692, 62};
        const bool inputFocus = typing || (keypad && sheetSelection == static_cast<int>(items.size()));
        if (inputFocus)
            d.strokeRound(inset(inputBox, -4), d.vfd() ? 6 : 18, p.soft, 4);
        d.frame(inputBox, d.vfd() ? 2 : 14, p.bg, inputFocus ? p.accent : p.strong, inputFocus ? 4 : 2);
        d.label(playlistName.empty() ? "New playlist name…" : std::string_view(playlistName),
                {inputBox.x + 18, inputBox.y, inputBox.w - 36, inputBox.h},
                Size::Sub, playlistName.empty() ? p.muted : p.text, Face::Display, Align::Left, false, true, 600);
        hit(inputBox, Action::NewPlaylist, 1);
        button(d, {796, inputY, 136, 62}, Action::CreatePlaylist, 0, {}, "Create",
               keypad && !typing && sheetSelection == static_cast<int>(items.size()) + 1, false, 24,
               p.accent, p.accentInk, 24, 14);

        if (typing)
            keypadUi(d);
        return;
    }

    const bool context = sheet == Sheet::Track;
    const int columns = context ? 2 : 1;
    const int count = (static_cast<int>(items.size()) + columns - 1) / columns;
    const float height = sheet == Sheet::Info ? 612.f
        : std::min(620.f, (context ? 124.f : 118.f) + count * sheetOptionPitch);
    const float top = 76.f + even((692.f - height) / 2);
    const Rect card{62, top, 900, height};
    const float radius = d.vfd() ? 2.f : 22.f;
    d.frame(card, radius, p.card, context ? p.border : p.strong);

    const bool subline = context && track;
    const bool info = sheet == Sheet::Info && track;
    const std::string_view title = subline ? track->title : "Get Info";
    const float headingX = info ? 180.f : 88.f;
    float headingRight = 852.f;
    if (context) {
        const auto header = sheetHeader(d, card, radius);
        headingRight = header.x + header.w - (headingX - header.x);
    } else {
        closeSheet(top);
    }
    const float headingH = subline ? 36.f : info ? 76.f : 60.f;
    if (info)
        d.art(track, {88, top + 24, 76, 76}, 12);
    d.label(title, {headingX, top + (context ? 18 : 24), headingRight - headingX, headingH},
            Size::Body, p.text, Face::Display, Align::Left, true, true);
    if (subline) {
        const std::string sub = std::string(track->artist) + " — " + std::string(track->album);
        d.label(sub, {headingX, top + 56, headingRight - headingX, 28}, Size::Sub,
                p.dim, Face::Mono, Align::Left, false, true);
    }

    if (info) {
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
        constexpr float fullWidth = 848.f;
        struct InfoCard {
            Rect box;
            const InfoRow* spec;
            std::vector<std::string> lines;
        };
        std::vector<InfoCard> placed;
        float curY = 0;
        int col = 0;
        for (const auto& sp : specs) {
            if (sp.full) {
                if (col == 1) { curY += 90.f; col = 0; }
                auto lines = sp.wrap ? d.wrapText(sp.value, fullWidth - 36.f, Size::Sub, Face::Display, true)
                                     : std::vector<std::string>{};
                const float extraHeight = std::max<std::size_t>(1, lines.size()) - 1;
                const float h = 80.f + extraHeight * lineHeight;
                placed.push_back({{88.f, curY, fullWidth, h}, &sp, std::move(lines)});
                curY += h + 10.f;
            } else {
                placed.push_back({{88.f + col * 430.f, curY, 418.f, 80.f}, &sp, {}});
                if (++col == 2) { curY += 90.f; col = 0; }
            }
        }
        if (col == 1) curY += 90.f;
        sheetListBox = {86, top + 114, 852, 472};
        sheetListLimit = std::max(0, static_cast<int>(std::ceil(curY - sheetListBox.h)));
        sheetListScroll = std::clamp(sheetListScroll, 0.f, sheetListLimit);

        d.clip(sheetListBox);
        const float viewBottom = sheetListBox.y + sheetListBox.h;
        for (const auto& [box, sp, lines] : placed) {
            const Rect r{box.x, top + 116.f + box.y - even(sheetListScroll), box.w, box.h};
            if (r.y + r.h <= sheetListBox.y || r.y >= viewBottom)
                continue;
            d.frame(r, d.vfd() ? 2 : 12, p.elevated, p.border);
            d.label(sp->label, {r.x + 18, r.y + 10, r.w - 36, 24}, Size::Caption,
                    p.muted, Face::Mono, Align::Left, true);
            Rect value{r.x + 18, r.y + 38, r.w - 36, lineHeight};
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
    } else {
        const float w = columns == 2 ? 414.f : 840.f;
        const float baseY = top + (context ? 110.f : 104.f);
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const float y = baseY + (i / columns) * sheetOptionPitch;
            if (y + 78.f > top + height - 16.f)
                break;
            Rect r{92.f + (i % columns) * (w + 12.f), y, w, 78.f};
            const auto& option = items[i];
            const bool focus = keypad && sheetSelection == i;
            const bool down = (pressed && pressed->action == Action::Option && pressed->data == i) ||
                              isUiHeld(Action::Option, i);
            const float amt = activePressAmount(Action::Option, i, r);
            if (amt > .01f)
                r = inset(r, even(amt * 4));
            const bool danger = option.icon == "trash";
            if (focus)
                d.strokeRound(inset(r, -4), d.vfd() ? 6 : 20, p.soft, 4);
            const Color fill = down ? p.raised : danger ? mix(p.elevated, p.danger, .14f) : p.elevated;
            const Color stroke = focus || down ? p.accent : danger ? p.danger : p.strong;
            const Color ink = danger ? p.danger : p.text;
            d.frame(r, d.vfd() ? 2 : 16, fill, stroke, focus ? 4 : 2);
            d.icon(option.icon, {r.x + 22, r.y + (r.h - 32) / 2, 32, 32}, ink, 32);
            const float valueW = even(d.textWidth(option.value, Size::Sub, Face::Mono, true));
            const float labelW = r.w - 96 - valueW - (valueW > 0 ? 16.f : 0.f);
            d.label(option.label, {r.x + 70, r.y, labelW, r.h}, Size::Body,
                    ink, Face::Display, Align::Left, true, true);
            d.label(option.value, {r.x + r.w - 24 - valueW, r.y, valueW + 4, r.h}, Size::Sub,
                    option.member ? p.text : p.muted, Face::Mono, Align::Right, true);
            hit(r, Action::Option, i);
        }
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
    } else if (sheet == Sheet::Output || sheet == Sheet::Info) {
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
    const float topY = settingsRowOffset(row);
    const float botY = topY + (row == BrightnessRow ? firstSettingsRowHeight : settingsRowHeight) + 16.f;
    const float viewH = settingsBox.h;
    settingsLimit = std::max(0.f, 4.f + settingsContentHeight() + 16.f - viewH);
    if (topY < settingsScrollTarget)
        targetSettingsScroll(std::max(0.f, topY - 4.f));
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

void DeckUi::scrubOutputRail(float y)
{
    if (sheet != Sheet::Output || sheetListLimit <= 0)
        return;
    const float fraction = std::clamp(scrollRailFraction(sheetListBox, y), 0.f, 1.f);
    sheetListScroll = static_cast<int>(std::lround(fraction * sheetListLimit));
}

void DeckUi::scrubPosition(Action which, float x)
{
    if (which == Action::Brightness) {
        activate(Action::Brightness, static_cast<int>(std::lround((x - 58) * 6 / 832)));
    } else if (which == Action::Scrub) {
        player.seek((x - deckWave.x) / deckWave.w);
    } else {
        const float fraction = std::clamp((x - volumeTrack.x) / volumeTrack.w, 0.f, 1.f);
        setVolume(static_cast<int>(std::round(fraction * 100)));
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
        std::erase_if(hits, [](const Hit& hit) { return hit.action != Action::Tab; });
        if (pressed && pressed->action != Action::Tab)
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
        if (row.albumTrack)
            player.shuffle = false;
        player.playFrom(std::move(order), playIdx);
    } else {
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
    auto begin = player.queue.begin();
    if (!remove) {
        if (index > 0) {
            std::rotate(begin, begin + index, begin + index + 1);
            ++player.catalogRevision;
        }
        restoreCatalogPosition(defaultCatalogPosition());
        return;
    }

    const auto& entries = rows();
    const int selected = selection >= 0 && selection < static_cast<int>(entries.size())
        ? entries[selection].queueIndex : -1;
    player.queue.erase(begin + index);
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

void DeckUi::openSheet(Sheet next)
{
    if (sheet == Sheet::Output && next != Sheet::Output && !bluetooth.busy())
        bluetooth.cancel();
    if (next != sheet && (sheet == Sheet::Settings || sheet == Sheet::Car))
        settingsSyncRequested = true;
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

void DeckUi::showCarSettings(bool fromCarPlay)
{
    if (input != Input::None)
        closeInput(false);
    openSheet(Sheet::Car);
    carSettingsFromCarPlay = fromCarPlay;
    sheetSelection = carPlaySwitch != CarPlaySwitch::Unmanaged ? carPlaySwitchRow : (carPlaySpeaker ? 0 : 1);
}

void DeckUi::closeCarSettings()
{
    if (sheet == Sheet::Car)
        openSheet(Sheet::None);
}

bool DeckUi::takeSettingsSyncRequest()
{
    return std::exchange(settingsSyncRequested, false);
}

void DeckUi::openInput(Input field)
{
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
                sheet = Sheet::None;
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
    if (tabContent != TabContent::Ready)
        return;
    rowsValid = false;
    if (sheet == Sheet::MissingFiles) {
        answerMissingFiles(false);
    } else if (input != Input::None) {
        closeInput(false);
    } else if (sheet == Sheet::Car) {
        if (carSettingsFromCarPlay && canOpenCarPlay())
            carPlayResumeRequested = true;
        else
            openSheet(Sheet::Settings);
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
    case Action::Settings: openSheet(Sheet::Settings); break;
    case Action::CarSettings: showCarSettings(false); break;
    case Action::CarAudio:
        carPlaySpeaker = data == 0;
        sheetSelection = data;
        break;
    case Action::CarAudioToggle:
        carPlayAudioEnabled = !carPlayAudioEnabled;
        sheetSelection = carAudioSwitchRow;
        break;
    case Action::CarAudioVolume: break;
    case Action::CarPlay: carPlayResumeRequested = canOpenCarPlay(); break;
    case Action::CarPlayToggle:
        if (carPlaySwitch == CarPlaySwitch::Ready || carPlaySwitch == CarPlaySwitch::Failed) {
            carPlayToggleRequested = true;
            sheetSelection = carPlaySwitchRow;
        }
        break;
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
    case Action::Output: openSheet(Sheet::Output); break;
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
        std::vector<int> ids;
        if (!details.empty()) {
            ids = details.back().row.ids;
        } else {
            for (const auto& row : rows())
                for (const int index : row.ids)
                    if (std::ranges::find(ids, index) == ids.end())
                        ids.push_back(index);
        }
        if (ids.empty())
            break;
        if (action == Action::DetailQueue) {
            player.append(ids);
        } else {
            if (action == Action::ListShuffle)
                ids = randomOrder(std::move(ids));
            else if ((details.empty() ? tab : details.back().row.source) == Tab::Albums)
                player.shuffle = false;
            player.playFrom(std::move(ids));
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
            } else if (data == reviewMissingOption && musicRemovalPending() && !removingMissingFiles) {
                cancelInput();
                sheetBeforeMissingFiles = sheet;
                selectionBeforeMissingFiles = sheetSelection;
                sheet = Sheet::MissingFiles;
                sheetSelection = 0;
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
            const int nFields = static_cast<int>(specs.size());
            if (data >= 0 && data < nFields) {
                const bool wasSame = (sortField == specs[data].field);
                sortField = specs[data].field;
                if (!wasSame)
                    ascending = specs[data].defaultAsc;
            } else if (data == nFields || data == nFields + 1) {
                const auto active = activeSortSpec();
                ascending = active.alphaMode ? (data == nFields) : (data == nFields + 1);
            }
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
            sheet = Sheet::None;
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
        sheetListPointer = (sheet == Sheet::Info || sheet == Sheet::Output) && inside(sheetListBox, x, y);
        pressTime = 0;
        pointerStartX = pointerLastX = x;
        pointerStartY = pointerLastY = y;
        keypad = false;
        if (scrollToolbar && listPointer)
            targetScroll(scroll, false);

        const auto match = std::find_if(hits.rbegin(), hits.rend(), [=](const Hit& hit) {
            return inside(hit.box, x, y);
        });
        if (match != hits.rend()) {
            pressed = *match;
            if (pressed->action == Action::Tab && y < tabBarHeight) {
                if (x < tabShoulderWidth)
                    pressed->data = static_cast<int>(tab) - 1;
                else if (x >= fullPanel.w - tabShoulderWidth)
                    pressed->data = static_cast<int>(tab) + 1;
            }
            pressVoice = voiceFor(match->action, match->data);
            if (pressed->action == Action::Tab && pressed->data >= 0 && pressed->data < 6 && y < tabBarHeight) {
                tabSliding = true;
                slideTab = pressed->data;
                tabSlideDwell = 0;
                if (slideTab != static_cast<int>(tab)) {
                    tabStart = tabWidths;
                    tabTime = 0;
                }
                player.chime("deck", false);
            } else if (match->action == Action::CarAudioVolume) {
                scrubCarVolume(match->data, x);
            } else if (match->action == Action::Scrub || match->action == Action::Volume || match->action == Action::Brightness) {
                scrubPosition(match->action, x);
            } else if (match->action == Action::Rail) {
                if (scrollToolbar && catalogRailLimit > 0.f)
                    railToolbarHeight = match->box.y - catalogTop;
                scrubRail(y);
            } else if (match->action == Action::SettingsRail) {
                scrubSettingsRail(y);
            } else if (match->action == Action::OutputRail) {
                scrubOutputRail(y);
            } else if (pressed->action == Action::Tab && (pressed->data < 0 || pressed->data >= 6)) {
                player.chime("bump");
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
        if (pressed && pressed->action == Action::CarAudioVolume) {
            scrubCarVolume(pressed->data, x);
        } else if (pressed && (pressed->action == Action::Volume || pressed->action == Action::Scrub || pressed->action == Action::Brightness)) {
            scrubPosition(pressed->action, x);
        } else if (pressed && pressed->action == Action::Rail) {
            scrubRail(y);
        } else if (pressed && pressed->action == Action::SettingsRail) {
            scrubSettingsRail(y);
        } else if (pressed && pressed->action == Action::OutputRail) {
            scrubOutputRail(y);
        } else if (sheet == Sheet::Settings && settingsPointer &&
                   (dragging || std::abs(y - pointerStartY) > 12)) {
            dragging = true;
            targetSettingsScroll(settingsScroll + (pointerLastY - y), false);
        } else if ((sheet == Sheet::Info || sheet == Sheet::Output) && sheetListPointer &&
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
    if (!dragging && !held && inside(item.box, x, y) &&
        item.action != Action::Scrub && item.action != Action::Volume &&
        item.action != Action::Rail && item.action != Action::SettingsRail && item.action != Action::OutputRail &&
        item.action != Action::Brightness && item.action != Action::CarAudioVolume) {
        if (item.action == Action::Tab && (item.data < 0 || item.data >= 6))
            return;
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
    if (sheet == Sheet::Info || sheet == Sheet::Output) {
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
        if ((value == SDLK_UP || value == SDLK_DOWN || value == SDLK_LEFT || value == SDLK_RIGHT) && next == selection)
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
    if ((value == SDLK_UP || value == SDLK_DOWN || value == SDLK_LEFT || value == SDLK_RIGHT) && clamped == selection)
        player.chime("bump");
    selection = clamped;
    keepSelectedVisible();
}

void DeckUi::scrubCarVolume(int channel, float x)
{
    sheetSelection = firstCarAudioRow + channel;
    carPlayVolume[channel] = std::clamp(static_cast<int>(std::lround((x - carVolumeLeft) * 100.f / carVolumeWidth)), 0, 100);
}

void DeckUi::sheetKey(SDL_Keycode value)
{
    if (sheet == Sheet::Car) {
        const bool onAudioOutput = sheetSelection < 2;
        const bool hasSwitch = carPlaySwitch != CarPlaySwitch::Unmanaged;
        const int selectedOutput = carPlaySpeaker ? 0 : 1;
        if (value == SDLK_UP) {
            if (onAudioOutput) sheetSelection = hasSwitch ? carPlaySwitchRow : 2;
            else if (sheetSelection == carPlaySwitchRow && canOpenCarPlay()) sheetSelection = 2;
            else if (sheetSelection == carAudioSwitchRow) sheetSelection = selectedOutput;
            else if (sheetSelection >= firstCarAudioRow) --sheetSelection;
        } else if (value == SDLK_DOWN) {
            if (sheetSelection == 2) sheetSelection = hasSwitch ? carPlaySwitchRow : selectedOutput;
            else if (sheetSelection == carPlaySwitchRow) sheetSelection = selectedOutput;
            else if (onAudioOutput) sheetSelection = carAudioSwitchRow;
            else if (sheetSelection < firstCarAudioRow + static_cast<int>(carPlayVolume.size()) - 1) ++sheetSelection;
        } else if (value == SDLK_LEFT || value == SDLK_RIGHT) {
            if (onAudioOutput) sheetSelection = value == SDLK_LEFT ? 0 : 1;
            else if (sheetSelection >= firstCarAudioRow) {
                auto& volume = carPlayVolume[sheetSelection - firstCarAudioRow];
                volume = std::clamp(volume + (value == SDLK_LEFT ? -5 : 5), 0, 100);
            }
        } else if (confirm(value)) {
            if (onAudioOutput) activate(Action::CarAudio, sheetSelection);
            else if (sheetSelection == 2) activate(Action::CarPlay, 2);
            else if (sheetSelection == carPlaySwitchRow) activate(Action::CarPlayToggle, 0);
            else if (sheetSelection == carAudioSwitchRow) activate(Action::CarAudioToggle, 0);
        }
        return;
    }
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
            const int first = carPlayAvailable ? carSettingsHeaderRow : 0;
            const int next = std::clamp(sheetSelection + (value == SDLK_UP ? -1 : 1), first, lastSettingsRow());
            if (next == sheetSelection) player.chime("bump");
            sheetSelection = next;
            keepSettingsVisible();
            return;
        }
        if (sheetSelection == carSettingsHeaderRow) {
            if (confirm(value))
                activate(Action::CarSettings, 0);
            return;
        }
        if (value == SDLK_LEFT || value == SDLK_RIGHT || confirm(value)) {
            const int delta = value == SDLK_LEFT ? -1 : 1;
            if (sheetSelection == BrightnessRow && !confirm(value)) {
                const int prev = brightnessStep();
                activate(Action::Brightness, prev + delta);
                if (brightnessStep() == prev) player.chime("bump");
            } else if (sheetSelection == TimeFormatRow) {
                activate(Action::Option, confirm(value) ? (clock24h ? 50 : 51) : (delta < 0 ? 50 : 51));
#if DECKDS_ENABLE_SET_CLOCK
            } else if (sheetSelection == SetClockRow) {
                if (confirm(value)) {
                    activate(Action::Option, 60 + std::clamp(clockBtnFocus, 0, 4));
                } else {
                    const int next = std::clamp(clockBtnFocus + delta, 0, 4);
                    if (next == clockBtnFocus) player.chime("bump");
                    clockBtnFocus = next;
                }
#endif
            } else if (sheetSelection == VisualThemeRow) {
                const int next = (static_cast<int>(theme) + delta + 3) % 3;
                activate(Action::Option, next);
            } else if (sheetSelection == AccentRow) {
                const int cur = currentAccent();
                activate(Action::Option, 10 + (cur + delta + 4) % 4);
            } else if (sheetSelection == WifiRow && wifiRadio != WifiRadioState::Unavailable) {
                const int current = static_cast<int>(wifiMode);
                const int count = static_cast<int>(wifiLabels.size());
                const int next = confirm(value) ? (current + 1) % count : std::clamp(current + delta, 0, count - 1);
                activate(Action::Option, firstWifiOption + next);
            } else if (sheetSelection == SfxRow) {
                activate(Action::Option, confirm(value) ? (player.sfx ? 6 : 5) : (delta < 0 ? 5 : 6));
            } else if (sheetSelection == SfxVolumeRow) {
                const int next = confirm(value) ? ((player.sfxVolume + 1) % 3)
                                                : std::clamp(player.sfxVolume + delta, 0, 2);
                activate(Action::Option, 20 + next);
            } else if (sheetSelection == SfxOutputRow) {
                activate(Action::Option, confirm(value) ? (player.sfxSpeaker ? 30 : 31) : (delta < 0 ? 30 : 31));
            } else if (sheetSelection == LidCloseRow) {
                activate(Action::Option, confirm(value) ? (pocket ? 4 : 3) : (delta < 0 ? 3 : 4));
            } else if (sheetSelection == LibraryScanRow) {
                if (confirm(value)) {
                    const int option = musicRemovalPending() ? reviewMissingOption : quickScanOption + libraryScanFocus;
                    activate(Action::Option, option);
                } else if (canScanMusic()) {
                    libraryScanFocus = value == SDLK_LEFT ? 0 : 1;
                }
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
    const int count = audioSheet ? audioOutputRows() : static_cast<int>(options().size());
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
        beginTwoStep("back", uiAction, 0, [this, from = tab, editing = input, started = SDL_GetTicks()] {
            if (tab != from || input != editing)
                return;
            if (from != Tab::Deck && SDL_GetTicks() - started >= backHoldMs)
                activate(Action::Tab, static_cast<int>(Tab::Deck));
            else
                activate(Action::Back, 0);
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
    if (value == SDLK_G && !repeated) {
        player.chime("", false);
        holdAction("NONE", Action::Star, player.current);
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
    if (sheet != Sheet::None) {
        keypad = true;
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
        const bool isConfirm = confirm(value);
        bool clockRow = false;
#if DECKDS_ENABLE_SET_CLOCK
        clockRow = sheet == Sheet::Settings && sheetSelection == SetClockRow;
#endif
        const bool libraryRow = sheet == Sheet::Settings && sheetSelection == LibraryScanRow;
        const int libraryOption = musicRemovalPending() ? reviewMissingOption : quickScanOption + libraryScanFocus;
        const bool adjustsSetting = sheet == Sheet::Settings && !clockRow && !libraryRow &&
                                    (value == SDLK_LEFT || value == SDLK_RIGHT);
        if (isConfirm || adjustsSetting) {
            if (repeated)
                return;
            const int target = clockRow ? 60 + clockBtnFocus
                                        : libraryRow ? libraryOption : sheetSelection;
            const bool isStar = isConfirm && ((sheet == Sheet::Track && target >= 0 &&
                target < static_cast<int>(options().size()) && options()[target].id == OptStar) ||
                (sheet == Sheet::Playlist && target == 0));
            const auto voice = sheet == Sheet::Info ? std::string_view("back") : voiceFor(Action::Option, target);
            if (isStar)
                player.chime("", false);
            beginTwoStep(isStar ? "NONE" : voice, isConfirm ? Action::Option : Action::None, target,
                         [this, value, shown = sheet, row = sheetSelection, clockRow, clockFocus = clockBtnFocus,
                          libraryRow, libraryOption] {
                const int currentLibraryOption = musicRemovalPending() ? reviewMissingOption : quickScanOption + libraryScanFocus;
                if (sheet == shown && sheetSelection == row && (!clockRow || clockBtnFocus == clockFocus) &&
                    (!libraryRow || currentLibraryOption == libraryOption))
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
            const int cur = static_cast<int>(tab);
            const int index = cur + (value == SDLK_Q ? -1 : 1);
            holdAction(index >= 0 && index < 6 ? "deck" : "NONE", Action::Tab, index);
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
    if (value == SDLK_S || value == SDLK_TAB) {
        if (tab == Tab::Deck) holdAction({}, Action::Settings);
        else if (tab == Tab::Playlists) holdAction({}, Action::NewPlaylist);
        else if (tab != Tab::Queue) holdAction({}, Action::Order);
        return;
    }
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
            sheet = sheetBeforeMissingFiles;
            sheetSelection = selectionBeforeMissingFiles;
        }
    } else {
        dismissMissingFiles();
    }
}

void DeckUi::dismissMissingFiles()
{
    if (sheet == Sheet::MissingFiles) {
        sheet = sheetBeforeMissingFiles;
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
    state.canPlay = !player.callInProgress() &&
                    (track || !player.queue.empty() || !player.played.empty() || !player.history.empty());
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
    for (int i = 0; i < 6; ++i)
        tabWidths[i] = (i == 0 ? 260.f : 108.f);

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
        tabWidths[i] = (i == static_cast<int>(tab) ? 260.f : 108.f);
    tabStart = tabWidths;
    rowsValid = false;
}

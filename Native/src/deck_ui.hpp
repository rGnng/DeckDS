#pragma once

#include "backlight.hpp"
#include "bluetooth.hpp"
#include "output_volume.hpp"
#include "stage.hpp"
#include "web_config.hpp"

#include <functional>
#include <iosfwd>
#include <optional>

enum class PreviewScale { Fit, Integer, Studio, PixelOne, PixelTwo, Count };

class DeckUi {
public:
    enum class Tab { Deck, Albums, Artists, Playlists, Songs, Queue };
    enum class WifiRadioState { Unavailable, Updating, Off, On, Failed };
    struct MusicScan {
        MusicScanMode mode;
        size_t checked = 0, total = 0;
        Uint64 started = SDL_GetTicks();

        void draw(Draw& draw, Rect area, Size titleSize, Size percentSize) const;
    };
    struct MusicSync {
        size_t checked = 0, total = 0;
        Uint64 started = SDL_GetTicks();
    };
    struct SyncLibrary {
        std::string id, name;
        bool operator==(const SyncLibrary&) const = default;
    };
    Theme theme = Theme::Obsidian;
    std::array<int, 3> themeAccents{0, 0, 0};
    bool clock24h = true;
    int clockOffsetMinutes = 0;
    int batteryPercent = 100;
    bool batteryCharging = false;
    bool wifiConnected = false;
    WifiRadioState wifiRadio = WifiRadioState::Unavailable;
    static constexpr char noMediaFile[] = "No media file";
    std::string mediaStatus;
    std::optional<MusicScan> musicScan;
    std::optional<MusicSync> musicSync;
    std::optional<std::string> musicSyncRequested;
    std::optional<MusicScanMode> musicRescanRequested;
    std::optional<bool> musicMissingDecision;
    bool musicFolderSelected = false, musicFolderRequested = false;
    bool enabledMusicFolders = false;
    bool libraryActionsBusy = false;
    Player player;
    bool lid = false;
    bool showKeys = false;
    PreviewScale scaleMode = PreviewScale::Fit;

    int currentAccent() const { return themeAccents[static_cast<int>(theme)]; }
    std::string clockString() const;
    bool textInput() const;
    bool displaysOff() const;
    bool needsAnimationFrame() const;
    bool bluetoothConnected() const { return !bluetooth.connectedDevice().empty(); }
    std::optional<bool> desiredWifiEnabled() const;
    std::string_view sleepMessage() const;
    float backlight() const;
    void enableHardwareBacklight() { screenBacklight.enable(); }
    void restoreHardwareBacklight() { screenBacklight.restore(); }
    void refreshHardwareBacklight() { screenBacklight.refresh(); }
    void enableHardwareVolume() { outputVolume.enable(); }
    void update(double dt);
    void upper(Draw& draw, SDL_Texture* fadeLayer);
    void lower(Draw& draw);
    void key(SDL_Keycode key, bool down, bool repeated = false, bool controller = false);
    void text(std::string_view value, bool physicalKeyboard = false);
    void analog(float x, float y);
    void pointer(float x, float y, int phase);
    void wheel(float y);
    void cancelInput();
    bool takeSettingsSyncRequest();
    bool loadSettings(std::istream& settings, const MusicIdAliases& aliases = {});
    void saveSettings(std::ostream& settings) const;
    void useMediaLibrary(MediaLibrary library);
    bool musicRemovalPending() const { return missingFileCount != 0; }
    bool canScanMusic() const { return enabledMusicFolders && !libraryActionsBusy && !musicScan &&
                                       !musicSync && !musicRemovalPending(); }
    void setSyncLibraries(std::vector<SyncLibrary> libraries);
    size_t missingMusicFiles() const { return missingFileCount; }
    uint64_t missingMusicReview() const { return missingReview; }
    bool removingMusicFiles() const { return removingMissingFiles; }
    void reportMissingFiles(size_t count);
    void answerMissingFiles(bool remove);
    void dismissMissingFiles();
    void removeMediaTracks(std::span<const std::string> ids);
    WebSettings webSettings() const;
    void setWebSetting(WebSetting setting, int value, int settingTheme);
    WebConfigState::Bluetooth webBluetooth() const;
    void refreshBluetoothDevices() { bluetooth.refreshPaired(); }
    void applyWebBluetooth(WebConfigCommand::Type action, std::string_view target);
    WebConfigState::Playback webPlayback() const;
    void applyWebPlayback(const WebPlaybackCommand& command);
    void useBluetoothFixture();
    void configureSnapshot(int preset);

private:
    enum class WifiMode { Off, OffWithBluetooth, On };
    WifiMode wifiMode = WifiMode::On;
    enum class Action {
        None, Tab, TabStep, Settings, Context, Scrub, Previous, Play, Next, Star, Volume, Mute, Output,
        Stage, Shuffle, Repeat, Album, ClearSearch, Search, Grid, Order, NewPlaylist, CreatePlaylist,
        ListPlay, ListShuffle, Row, RowMenu, Back, Rail, SettingsRail, SheetRail, Option, Key,
        DetailQueue, Brightness, PanelTab, BluetoothUnpair, NoiseMode
    };
    enum class Sheet { None, Settings, Track, Info, Order, Output, Playlist, MissingFiles, LibrarySync };
    std::vector<SyncLibrary> syncLibraries;
    bool canSyncMusic() const { return canScanMusic() && !syncLibraries.empty(); }
    bool scrollableSheet() const { return sheet == Sheet::Info || sheet == Sheet::Output || sheet == Sheet::LibrarySync; }
    enum class TabContent { Ready, ShowTabs, PrepareList };
    enum class Input { None, Search, Playlist };
    enum class QueuePart { None, Played, Current, UpNext, EmptyUpNext };
    enum class SortField { Added, Name, Year, Artist, Album, AlbumCount, SongCount };
    struct SortSpec {
        SortField field;
        std::string_view label, ascLabel, descLabel;
        bool alphaMode, defaultAsc;
    };
    struct Hit {
        Rect box;
        Action action;
        int data;
        bool contains(float x, float y) const;
    };
    struct LayoutHeader { float y; std::string text; bool discDivider; };
    struct Row {
        std::string title, subtitle;
        std::vector<int> ids;
        int cover = -1;
        int track = -1;
        Tab source = Tab::Deck;
        int playlist = -1;
        int albumCount = 0;
        int year = 0;
        std::string added;
        Rect box{};
        bool albumTrack = false;
        QueuePart queuePart = QueuePart::None;
        int queueIndex = -1;
    };
    struct CatalogRows {
        std::vector<Row> rows;
        std::vector<LayoutHeader> headers;
        float contentHeight = 0, upNextOffset = 0;
        int artistAlbumCount = 0;
    };
    struct RootCatalog {
        CatalogRows list;
        std::optional<unsigned> libraryRevision;
        SortField sort = SortField::Added;
        bool ascending = false, grid = false;
    };
    struct RowKey {
        explicit RowKey(const Row& row);
        bool matches(const Row& row) const;

        Tab source;
        QueuePart queuePart;
        int track, playlist;
        std::string title, subtitle;
    };
    struct CatalogPosition {
        float scroll = 0.f;
        int selection = 0;
        std::optional<RowKey> item;
    };
    struct Detail {
        Row row;
        CatalogPosition parent;
    };
    struct PlaybackScope {
        Tab source = Tab::Deck;
        bool detail = false;
        int playlist = -1;
        std::string group, albumArtist, parentArtist, filter;

        bool operator==(const PlaybackScope&) const = default;
    };
    struct Option {
        std::string label, value;
        std::string_view icon;
        bool active = false, member = false;
        int id = 0;
    };

    static constexpr int brightnessLevels[] = {15, 30, 45, 60, 75, 90, 100};
    static constexpr Rect deckPlaybackCard{16, 92, 992, 428};
    static constexpr float tabBarHeight = 76.f, tabBarRadius = 16.f;
    static constexpr Rect tabBarFrame{deckPlaybackCard.x, -tabBarRadius, deckPlaybackCard.w,
                                      tabBarHeight + tabBarRadius};
    static constexpr float tabActiveWidth = 292.f;
    static constexpr float tabInactiveWidth = (deckPlaybackCard.w - tabActiveWidth) / 5;
    static constexpr float deckWaveTop = 166.f;
    static constexpr float deckTransportTop = 348.f;
    static constexpr Rect deckWave{deckPlaybackCard.x, deckWaveTop, deckPlaybackCard.w,
                                   deckTransportTop - deckWaveTop};
    static constexpr Rect volumeGroup{16, 536, 992, 94};
    static constexpr Rect volumeZone{volumeGroup.x + volumeGroup.h, volumeGroup.y,
                                     volumeGroup.w - 2 * volumeGroup.h, volumeGroup.h};
    static constexpr Rect volumeTrack{volumeZone.x + 16, volumeZone.y + (volumeZone.h - 18) / 2,
                                      volumeZone.w - 32, 18};

    Tab tab = Tab::Deck;
    TabContent tabContent = TabContent::Ready;
    TopView stage = TopView::Cover, outgoingStage = TopView::Cover;
    float stageTime = 1, tabTime = 1;
    float queueLabelTime = 0.f;
    // The first phase moves the upper strip. The second phase reveals the lower waveform.
    float deckProgressTransition = 2.f;
    std::string waveformTrackKey;
    std::optional<TrackDetailTags> detailTags;
    float titleMarqueeTime = 0.f;
    std::optional<MediaWaveform> deckWaveform;
    float waveformLoadProgress = 1.f;
    float deckPlayheadOpacity = 0.f;
    float lastPlayheadProgress = 0.f;
    std::array<float, 6> tabWidths{tabActiveWidth, tabInactiveWidth, tabInactiveWidth,
                                   tabInactiveWidth, tabInactiveWidth, tabInactiveWidth};
    std::array<float, 6> tabStart = tabWidths;
    std::array<Rect, 6> tabRects{};
    bool tabSliding = false, tabSlideMoved = false, tabSlideCommitted = false;
    int slideTab = 0;
    float tabSlideDwell = 0;

    Meter meter;
    BluetoothPairing bluetooth;
    ScreenBacklight screenBacklight;
    OutputVolume outputVolume;
    bool usingBluetoothOutput = false;
    int brightness = 6, lastNonZeroVolume = 76;
    int brightnessStep() const;
    bool setBrightness(int step);
    bool pocket = true, albumsInGrid = true;
    bool screenOff = false, poweredOff = false, powerDown = false, powerLong = false;
    double powerTime = 0;
    SDL_Keycode heldVolumeKey = SDLK_UNKNOWN;
    Uint64 nextVolumeStep = 0;
    SDL_Keycode heldListDirection = SDLK_UNKNOWN;
    Uint64 nextListStep = 0;
    SortField sortField = SortField::Added;
    bool ascending = false;
    std::array<SortField, 6> sortFields{
        SortField::Added, SortField::Added, SortField::Name, SortField::Added, SortField::Added, SortField::Added
    };
    std::array<bool, 6> sortDirections{false, false, true, false, false, false};

    Sheet sheet = Sheet::None;
    bool settingsSyncRequested = false;
    std::optional<bool> settingsReturnKeypad;
    Sheet sheetBeforeMissingFiles = Sheet::None;
    size_t missingFileCount = 0;
    uint64_t missingReview = 0;
    int selectionBeforeMissingFiles = 0, libraryScanFocus = 0;
    bool removingMissingFiles = false;
    Input input = Input::None;
    bool symbols = false, toolFocus = false, keypad = false;
    float searchAnim = 0, keyboardHeight = 0;
    std::array<float, 2> catBtnAnim{};
    std::array<float, 3> detailBtnAnim{};
    std::string query, playlistName;
    int selection = 0, toolSelection = 0, keySelection = 0, sheetSelection = 0, clockBtnFocus = 1;
    int marqueeRow = -1, touchSelectedTrack = -1;
    std::string marqueeTitle;
    float rowMarqueeTime = 0.f;
    int contextTrack = -1, contextPlaylist = -1, contextQueueIndex = -1;
    QueuePart contextQueuePart = QueuePart::None;
    std::string armedBluetoothDevice;
    std::vector<Detail> details;
    PlaybackScope playbackScope;
    std::array<CatalogPosition, 6> rootPositions{};
    std::vector<Hit> hits;
    std::optional<Hit> pressed;
    Action lastAction = Action::None;
    int lastData = 0;
    float releaseTime = 0, pressTime = 0, keyPressTime = 0;
    float pointerStartX = 0, pointerStartY = 0, pointerLastX = 0, pointerLastY = 0;
    float volumeDragPercent = 0;
    std::string_view pressVoice;
    struct HeldKey {
        std::string_view voice;
        std::function<void()> onRelease;
    };
    std::map<SDL_Keycode, HeldKey> heldKeys;
    std::map<SDL_Keycode, std::pair<Action, int>> heldKeyUi;
    bool dragging = false, held = false, listPointer = false, settingsPointer = false, sheetListPointer = false;
    int seekDirection = 0;
    float seekHold = 0;
    float analogX = 0, analogY = 0;
    static constexpr Rect settingsBox{12, 88, 924, 664};
    Rect listBox{}, sheetListBox{};
    float scroll = 0, scrollFrom = 0, scrollTarget = 0, scrollTime = 1, scrollLimit = 0;
    bool settleToolbarAfterWheel = false;
    float catalogRailLimit = 0, railToolbarHeight = 0;
    float settingsScroll = 0, settingsScrollFrom = 0, settingsScrollTarget = 0, settingsScrollTime = 1, settingsLimit = 0;
    float railPopup = 0;
    float sheetListScroll = 0, sheetListLimit = 180;
    mutable CatalogRows catalogRows;
    mutable std::array<RootCatalog, 3> rootCatalogs;
    mutable unsigned cachedPlayerRevision = 0;
    mutable bool rowsValid = false;
    std::optional<Rect> hitClip;

    std::vector<SortSpec> sortSpecsFor(Tab which) const;
    SortSpec activeSortSpec() const;
    std::span<const Action> catalogTools() const;
    PlaybackScope catalogPlaybackScope() const;
    bool playingRootCatalogScope() const;
    Action focusedCatalogTool() const;
    RootCatalog* rootCatalog() const;
    bool rootCatalogCurrent(const RootCatalog& root) const;
    const CatalogRows& list() const;
    const std::vector<Row>& rows() const;
    void rebuildCatalogCache(CatalogRows& cache) const;
    std::vector<Option> options() const;
    int gridColumns() const;
    bool isUiHeld(Action action, int data) const;
    float activePressAmount(Action action, int data, std::optional<Rect> checkBox = std::nullopt) const;
    void tabs(Draw& d);
    void transport(Draw& d);
    void catalog(Draw& d);
    void keypadUi(Draw& d);
    void overlay(Draw& d);
    void settingsUi(Draw& d);
    void settingsTabBar(Draw& d);
    Rect sheetHeader(Draw& d, Rect card, float radius);
    void sheetControl(Draw& d, Rect box, Action action, int data, bool focus, bool active = false);
    void sheetOption(Draw& d, Rect box, const Option& item, int index, bool focus, bool showValue = true);
    void audioOutputUi(Draw& d);
    OutputVolume::Route audioRoute() const;
    bool usesBluetoothOutput(const BluetoothPairing::Device& device) const;
    int audioOutputRows() const;
    const BluetoothPairing::Device* audioSettingsDevice() const;
    float audioContentHeight() const;
    const BluetoothPairing::Device* audioDevice(int row) const;
    void revealAudioOutputRow();
    void drawScrollbar(Draw& d, Rect rail, float pos, float limit, Action act,
                       const std::vector<std::string>& ticks);
    void button(Draw& d, Rect r, Action action, int value, std::string_view glyph = {},
                std::string_view label = {}, bool focus = false, bool hero = false,
                int iconSize = 32, std::optional<Color> background = std::nullopt,
                std::optional<Color> ink = std::nullopt, int vfdSize = 32, int corner = 14,
                bool marker = false, Size labelSize = Size::Sub, Align glyphAlign = Align::Left);
    void hit(Rect r, Action action, int data = 0);
    std::string_view voiceFor(Action action, int data = 0) const;
    void activate(Action action, int data);
    void targetScroll(float target, bool animate = true);
    void targetSettingsScroll(float target, bool animate = true);
    void scrollWithStick(float seconds);
    float catalogScrollStart() const;
    void settleCatalogToolbar();
    void finishCatalogPointerScroll();
    float expectedCatalogHeight() const;
    float catalogScrollLimit(float viewHeight, float keyboardPad = 0) const;
    CatalogPosition catalogPosition(bool useDisplayedRows = false) const;
    void rememberRootPosition(bool useDisplayedRows = false);
    void restoreCatalogPosition(const CatalogPosition& position, bool revealItem = false);
    CatalogPosition defaultCatalogPosition() const;
    void keepSelectedVisible();
    void keepSettingsVisible();
    void scrubRail(float y);
    void scrubSettingsRail(float y);
    void scrubSheetRail(float y);
    void scrubPosition(Action action, float x);
    OutputVolume::Level volumeState() const;
    void setVolume(int value);
    void adjustVolume(int delta);
    void setMuted(bool mute);
    void openInput(Input field);
    void closeInput(bool confirm);
    void setTab(int index, bool deferList = false);
    void restoreTabList();
    void settleTab();
    void selectRow(int index);
    void focusQueueCurrent();
    void followQueuePlaybackChange(int removedIndex, bool prepended = false);
    void editQueueEntry(int index, bool remove);
    void openContext(int index, int playlist = -1, QueuePart queuePart = QueuePart::None, int queueIndex = -1);
    void openAlbum(int index);
    void openSheet(Sheet next);
    void cycleStage();
    void toggleLid();
    void power(bool down, bool repeated);
    void back();
    void libraryKey(SDL_Keycode key);
    void sheetKey(SDL_Keycode key);
    std::optional<std::pair<Action, int>> settingsAction(SDL_Keycode key) const;
    void eraseCharacter();
};

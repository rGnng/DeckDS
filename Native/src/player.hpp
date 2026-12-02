#pragma once

#include "media.hpp"
#include "media_playback.hpp"
#include <SDL3/SDL.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct Track {
    std::string_view id, title, artist, album, format, rate, bitrate, added;
    int disc, number, year, duration;
    std::string_view path{}, albumArtist{}, modified{}, visualKey{};
    uintmax_t bytes = 0;
    int channels = 0, bitDepth = 0;
    bool lossless = false, missing = false;
    std::string_view libraryId{}, albumId{}, artistId{}, albumArtistId{};
    bool disabled = false;
    bool multiDiscAlbum = false;
};

struct IconAsset { std::string_view name, svg; };
struct KeyAsset {
    bool symbols;
    int row, column, span;
    std::string_view label, text, action;
    bool function, done;
};
struct PixelAsset { std::string_view name; int size; std::string_view dots; };
struct SfxAsset { std::string_view cue; double start, end, duration, gain, delay; bool triangle; };

struct Playlist {
    std::string name;
    std::vector<int> tracks;
};

class Player {
public:
    enum class PlayOrder { Current, InOrder, Shuffled };
    struct ShuffleOrder {
        std::vector<int> scope, priority, appended;
    };

    Player();
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    std::vector<Track> tracks;
    std::vector<Playlist> playlists;
    std::vector<int> queue, history, played;
    std::vector<bool> stars;
    int current = -1;
    int volume = 76;
    int repeat = 0;
    int sfxVolume = 1; // 0 = Low, 1 = Mid, 2 = High
    bool sfxSpeaker = false; // false = Current Output, true = Built-in Speaker
    bool shuffle = false, playing = false, mute = false, sfx = true;
    bool currentStarted = false;
    unsigned catalogRevision = 0;
    unsigned libraryRevision() const { return mediaLibraryRevision; }
    double seconds = 0;
    void useBluetoothAudio(bool active) { bluetoothAudio = active; }

    void setMediaLibrary(MediaLibrary library);
    void refreshMediaLibrary(MediaLibrary library);
    std::vector<int> removeMediaTracks(std::span<const std::string> ids);
    bool hasMediaLibrary() const { return mediaLibraryActive; }
    const Track* track() const;
    float progress() const;
    // Reports the queue index consumed on advance, or -1 if playback reaches the end.
    std::optional<int> update();
    std::optional<int> playToggle();
    void pause();
    void setPhoneCallActive(bool active);
    bool callInProgress() const { return phoneCallActive; }
    bool playFrom(std::vector<int> order, int index = 0, PlayOrder mode = PlayOrder::Current);
    void playNow(int trackIndex);
    void playQueued(int index);
    int next();
    void previous();
    void makeNext(int trackIndex);
    void moveQueuedNext(int index);
    void append(const std::vector<int>& ids);
    void seek(float fraction);
    void seekSeconds(float delta);
    void adjustVolume(int delta);
    void useSystemVolume(bool active) { systemVolume = active; }
    bool systemOutputChanged(const OutputVolume::Sink* sink) const;
    void useSystemOutput(const OutputVolume::Sink* sink);
    bool outputReady() const;
    void toggleStar(int index);
    void toggleShuffle();
    const ShuffleOrder& orderBeforeShuffle() const { return originalOrder; }
    void restoreShuffleOrder(ShuffleOrder order);
    void chime(std::string_view cue);
    void chime(std::string_view cue, bool release);
    int librarySize() const;
    int activeLibrarySize() const { return librarySize() - disabledTrackCount; }
    bool canPlayTrack(int index) const;
    std::array<float, 2> sample(double time) const;
    MediaPlayback::SpectrumInput readSpectrum(std::span<MediaPlayback::Sample> buffer) const;
    MediaPlayback::AudioFormat audioFormat() const;

private:
    SDL_AudioStream* output = nullptr;
    SDL_AudioStream* speakerStream = nullptr;
    bool mediaLibraryActive = false;
    unsigned mediaLibraryRevision = 0;
    int disabledTrackCount = 0;
    std::vector<MediaFile> mediaFiles;
    ShuffleOrder originalOrder;
    std::unique_ptr<MediaPlayback> mediaPlayback;
    MediaPlayback::Snapshot currentMedia;
    struct Tone { std::span<const float> samples; int age; };
    std::vector<Tone> tones;
    Uint64 lastDownNs = 0;
    int lastDownQueuedFrames = 0;
    bool audioUnavailable = false, speakerUnavailable = false, systemVolume = false;
    bool bluetoothAudio = false;
    bool phoneCallActive = false;
    bool resumeAfterPhoneCall = false;
    bool useSystemRoute = false;
    std::optional<OutputVolume::Sink> systemOutput;
    float musicGain() const;
    void rebuildMediaTracks();
    int queuedFrames(SDL_AudioStream* stream) const;
    void feedAudio();
    void recordPlayed();
    void prioritizeInOriginalOrder(int index);
    void selectTrack(int index, bool play);
    int advance(bool play);
    void stop();
    void setPlaying(bool active);
    void resetAudio(bool flushStream = true);
};

std::string timecode(double seconds);

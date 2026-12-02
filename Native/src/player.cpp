#include "player.hpp"
#include "design_assets.inc"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
constexpr int sampleRate = 48000;
constexpr double tau = 2 * std::numbers::pi;

std::mt19937& randomSource()
{
    static std::mt19937 engine(std::random_device{}());
    return engine;
}

std::span<const float> soundEffectSamples(size_t index)
{
    static std::array<std::vector<float>, std::size(sfxAssets)> effects;
    auto& samples = effects[index];
    if (!samples.empty())
        return samples;
    const auto& sound = sfxAssets[index];
    const double ramp = std::log(sound.end / sound.start) / sound.duration;
    samples.resize(static_cast<int>(sound.duration * sampleRate));
    for (size_t i = 0; i < samples.size(); ++i) {
        const double elapsed = static_cast<double>(i) / sampleRate;
        const double phase = std::abs(ramp) < 1.e-8 ? sound.start * elapsed
            : sound.start * std::expm1(ramp * elapsed) / ramp;
        const double amplitude = elapsed < .006 ? std::lerp(.0001, sound.gain, elapsed / .006)
            : sound.gain * std::pow(.0001 / sound.gain, (elapsed - .006) / sound.duration);
        const double wave = sound.triangle ? (2 / std::numbers::pi) * std::asin(std::sin(phase * tau))
            : std::sin(phase * tau);
        samples[i] = static_cast<float>(amplitude * wave);
    }
    return samples;
}
}

Player::Player() = default;

Player::~Player()
{
    mediaPlayback.reset();
    if (speakerStream)
        SDL_DestroyAudioStream(speakerStream);
    if (output)
        SDL_DestroyAudioStream(output);
}

void Player::setMediaLibrary(MediaLibrary library)
{
    stop();
    currentStarted = false;
    mediaLibraryActive = true;
    mediaFiles = std::move(library.files);
    rebuildMediaTracks();
    stars.assign(mediaFiles.size(), false);
    playlists.clear();
    queue.clear();
    history.clear();
    played.clear();
    originalOrder = {};
}

void Player::refreshMediaLibrary(MediaLibrary library)
{
    // Keep existing track indices valid for playback, queue entries and open views.
    std::unordered_map<std::string, size_t> incoming;
    incoming.reserve(library.files.size());
    for (size_t i = 0; i < library.files.size(); ++i)
        incoming.emplace(library.files[i].id, i);
    for (auto& file : mediaFiles) {
        if (const auto match = incoming.find(file.id); match != incoming.end()) {
            file = std::move(library.files[match->second]);
            incoming.erase(match);
        }
    }
    mediaFiles.reserve(mediaFiles.size() + incoming.size());
    for (auto& file : library.files)
        if (incoming.contains(file.id))
            mediaFiles.push_back(std::move(file));
    stars.resize(mediaFiles.size(), false);
    rebuildMediaTracks();
    ++catalogRevision;
}

std::vector<int> Player::removeMediaTracks(std::span<const std::string> ids)
{
    const std::unordered_set<std::string_view> removed(ids.begin(), ids.end());
    std::vector<int> indices(mediaFiles.size(), -1);
    std::vector<MediaFile> retained;
    std::vector<bool> retainedStars;
    retained.reserve(mediaFiles.size());
    retainedStars.reserve(stars.size());
    for (size_t i = 0; i < mediaFiles.size(); ++i) {
        if (removed.contains(mediaFiles[i].id))
            continue;
        indices[i] = static_cast<int>(retained.size());
        retained.push_back(std::move(mediaFiles[i]));
        retainedStars.push_back(stars[i]);
    }

    const auto remap = [&](std::vector<int>& list) {
        for (auto& index : list)
            index = indices[index];
        std::erase(list, -1);
    };
    remap(queue);
    remap(history);
    remap(played);
    remap(originalOrder.scope);
    remap(originalOrder.priority);
    remap(originalOrder.appended);
    for (auto& playlist : playlists)
        remap(playlist.tracks);
    if (current >= 0) {
        current = indices[current];
        if (current < 0) {
            stop();
            currentStarted = false;
        }
    }

    mediaFiles = std::move(retained);
    stars = std::move(retainedStars);
    rebuildMediaTracks();
    ++catalogRevision;
    return indices;
}

void Player::rebuildMediaTracks()
{
    ++mediaLibraryRevision;
    tracks.clear();
    tracks.reserve(mediaFiles.size());
    disabledTrackCount = 0;
    std::unordered_set<std::string_view> multiDiscAlbums;
    for (const auto& file : mediaFiles)
        if (file.disc > 1 && !file.albumId.empty() && !file.disabled)
            multiDiscAlbums.insert(file.albumId);
    for (auto& file : mediaFiles) {
        disabledTrackCount += file.disabled;
        file.visualKey = mediaKey("visual-v1|" + file.path + "|" + std::to_string(file.modificationStamp) +
                                  "|" + std::to_string(file.bytes));
        tracks.push_back({file.id, file.title, file.artist, file.album, file.format, file.rate, file.bitrate,
                          file.added, file.disc, file.number, file.year, file.duration,
                          file.path, file.albumArtist, file.modified, file.visualKey, file.bytes, file.channels, file.bitDepth,
                          file.lossless, file.missing, file.libraryId, file.albumId, file.artistId, file.albumArtistId,
                          file.disabled, multiDiscAlbums.contains(file.albumId)});
    }
}

const Track* Player::track() const
{
    return (current < 0 || current >= static_cast<int>(tracks.size())) ? nullptr : &tracks[current];
}
float Player::progress() const
{
    const auto* t = track();
    return (t && t->duration > 0) ? static_cast<float>(std::clamp(seconds / t->duration, 0.0, 1.0)) : 0.f;
}
int Player::librarySize() const
{
    return static_cast<int>(tracks.size());
}

bool Player::canPlayTrack(int index) const
{
    return index >= 0 && index < static_cast<int>(tracks.size()) && !tracks[index].disabled;
}

std::optional<int> Player::update()
{
    std::optional<int> removedIndex;
    if (playing && track() && (!useSystemRoute || systemOutput)) {
        if (!mediaPlayback)
            resetAudio();
        mediaPlayback->setGain(musicGain());
        currentMedia = mediaPlayback->snapshot();
        seconds = std::max(seconds, currentMedia.seconds);
        if (currentMedia.status == MediaPlayback::Status::Failed) {
            SDL_Log("Unable to play the selected audio file");
            playing = false;
            resetAudio(false);
        } else if (currentMedia.status == MediaPlayback::Status::Finished) {
            if (repeat == 2)
                seek(0);
            else
                removedIndex = next();
        }
    }
    if (playing && mediaPlayback) {
        const int index = queue.empty() ? -1 : queue.front();
        if (canPlayTrack(index) && !tracks[index].missing) {
            const auto& next = tracks[index];
            mediaPlayback->preload(next.path, next.visualKey);
        } else {
            mediaPlayback->preload({}, {});
        }
    }
    feedAudio();
    return removedIndex;
}

void Player::selectTrack(int index, bool play)
{
    ++catalogRevision;
    current = index;
    seconds = 0;
    resumeAfterPhoneCall = false;
    playing = play && !phoneCallActive;
    currentStarted = playing;
    resetAudio();
}

void Player::stop()
{
    ++catalogRevision;
    current = -1;
    seconds = 0;
    resumeAfterPhoneCall = false;
    playing = false;
    resetAudio(tones.empty());
}

void Player::recordPlayed()
{
    if (currentStarted && track())
        played.push_back(current);
    currentStarted = false;
}

std::optional<int> Player::playToggle()
{
    if (phoneCallActive)
        return std::nullopt;
    if (!track()) {
        if (!queue.empty())
            return advance(true);
        if (!played.empty())
            playFrom(played);
        else if (!history.empty())
            playFrom(history);
        else
            return std::nullopt;
        return -1;
    }
    setPlaying(!playing);
    return std::nullopt;
}

void Player::setPlaying(bool active)
{
    if (playing == active)
        return;
    if (playing && mediaPlayback)
        seconds = std::max(seconds, mediaPlayback->snapshot().seconds);
    playing = active;
    if (playing)
        currentStarted = true;
    resetAudio(playing && tones.empty());
}

void Player::pause()
{
    resumeAfterPhoneCall = false;
    setPlaying(false);
}

void Player::setPhoneCallActive(bool active)
{
    if (phoneCallActive == active)
        return;
    phoneCallActive = active;
    if (active) {
        resumeAfterPhoneCall = playing;
        setPlaying(false);
    } else if (std::exchange(resumeAfterPhoneCall, false) && canPlayTrack(current)) {
        setPlaying(true);
    }
}

bool Player::playFrom(std::vector<int> order, int index, PlayOrder mode)
{
    const bool randomStart = mode == PlayOrder::Shuffled;
    if (randomStart) {
        std::erase_if(order, [&](int track) { return !canPlayTrack(track); });
        if (order.empty())
            return false;
        index = std::uniform_int_distribution<int>(0, static_cast<int>(order.size()) - 1)(randomSource());
    } else if (index < 0 || index >= static_cast<int>(order.size()) || !canPlayTrack(order[index])) {
        return false;
    } else if (disabledTrackCount) {
        const auto disabled = [&](int track) { return !canPlayTrack(track); };
        index -= static_cast<int>(std::count_if(order.begin(), order.begin() + index, disabled));
        std::erase_if(order, disabled);
    }
    if (mode != PlayOrder::Current)
        shuffle = randomStart;

    const int selected = order[index];
    played.clear();
    if (randomStart) {
        history.clear();
        queue = order;
        queue.erase(queue.begin() + index);
    } else {
        history.assign(order.begin(), order.begin() + index);
        queue.assign(order.begin() + index + 1, order.end());
    }
    originalOrder = {};
    if (shuffle) {
        originalOrder.scope = std::move(order);
        std::shuffle(queue.begin(), queue.end(), randomSource());
    }
    selectTrack(selected, true);
    return true;
}

void Player::playNow(int trackIndex)
{
    if (!canPlayTrack(trackIndex))
        return;
    if (track())
        history.push_back(current);
    recordPlayed();
    selectTrack(trackIndex, true);
}

void Player::playQueued(int index)
{
    if (index < 0 || index >= static_cast<int>(queue.size()))
        return;
    const int trackIndex = queue[index];
    if (!canPlayTrack(trackIndex))
        return;
    queue.erase(queue.begin() + index);
    playNow(trackIndex);
}

int Player::next()
{
    return advance(playing);
}

int Player::advance(bool play)
{
    if (queue.empty() && repeat == 1) {
        queue = history;
        if (current >= 0)
            queue.push_back(current);
        if (shuffle)
            std::shuffle(queue.begin(), queue.end(), randomSource());
        history.clear();
        played.clear();
        currentStarted = false;
        current = -1;
    }
    if (current >= 0)
        history.push_back(current);
    recordPlayed();
    if (queue.empty()) {
        stop();
        return -1;
    }
    const int index = queue.front();
    queue.erase(queue.begin());
    selectTrack(index, play);
    return 0;
}

void Player::previous()
{
    constexpr double restartAfterSeconds = 3.0;
    if (history.empty() || (track() && seconds >= restartAfterSeconds)) {
        seek(0);
        return;
    }
    if (current >= 0)
        queue.insert(queue.begin(), current);
    const int index = history.back();
    history.pop_back();
    recordPlayed();
    selectTrack(index, playing);
}

void Player::makeNext(int trackIndex)
{
    if (!canPlayTrack(trackIndex) || trackIndex == current)
        return;
    const auto queued = std::ranges::find(queue, trackIndex);
    if (queued == queue.end()) {
        queue.insert(queue.begin(), trackIndex);
        prioritizeInOriginalOrder(trackIndex);
        ++catalogRevision;
    } else {
        moveQueuedNext(static_cast<int>(queued - queue.begin()));
    }
}

void Player::moveQueuedNext(int index)
{
    if (index <= 0 || index >= static_cast<int>(queue.size()))
        return;
    prioritizeInOriginalOrder(queue[index]);
    std::rotate(queue.begin(), queue.begin() + index, queue.begin() + index + 1);
    ++catalogRevision;
}

void Player::prioritizeInOriginalOrder(int index)
{
    if (!shuffle)
        return;
    auto& priority = originalOrder.priority;
    std::erase(priority, index);
    priority.insert(priority.begin(), index);
}

void Player::append(const std::vector<int>& ids)
{
    for (const int index : ids)
        if (canPlayTrack(index) && index != current &&
            std::ranges::find(queue, index) == queue.end()) {
            queue.push_back(index);
            if (shuffle)
                originalOrder.appended.push_back(index);
            ++catalogRevision;
        }
}

void Player::seek(float fraction)
{
    if (const auto* t = track()) {
        seconds = std::clamp(fraction, 0.f, .998f) * t->duration;
        resetAudio(tones.empty());
    }
}

void Player::seekSeconds(float delta)
{
    if (const auto* t = track(); t && t->duration > 0)
        seek(static_cast<float>((seconds + delta) / t->duration));
}

void Player::adjustVolume(int delta)
{
    volume = std::clamp(volume + delta, 0, 100);
    mute = false;
}

void Player::toggleStar(int index)
{
    if (index >= 0 && index < static_cast<int>(stars.size())) {
        stars[index] = !stars[index];
        ++catalogRevision;
    }
}

void Player::toggleShuffle()
{
    shuffle = !shuffle;
    if (shuffle) {
        originalOrder.scope = history;
        if (track())
            originalOrder.scope.push_back(current);
        originalOrder.scope.insert(originalOrder.scope.end(), queue.begin(), queue.end());
        std::shuffle(queue.begin(), queue.end(), randomSource());
    } else {
        // Continue from the current track's original position and wrap through Up Next once.
        std::unordered_map<int, size_t> pending;
        for (const int index : queue)
            ++pending[index];
        std::vector<int> ordered;
        ordered.reserve(queue.size());
        const auto scope = std::span<const int>(originalOrder.scope);
        const auto currentPosition = std::ranges::find(scope, current);
        const size_t next = currentPosition == scope.end() ? 0 : currentPosition - scope.begin() + 1;
        for (const auto sequence : {std::span<const int>(originalOrder.priority), scope.subspan(next),
                                    scope.first(next), std::span<const int>(originalOrder.appended),
                                    std::span<const int>(queue)}) {
            for (const int index : sequence) {
                const auto found = pending.find(index);
                if (found != pending.end() && found->second > 0) {
                    ordered.push_back(index);
                    --found->second;
                }
            }
        }
        queue = std::move(ordered);
        originalOrder = {};
    }
    ++catalogRevision;
}

void Player::restoreShuffleOrder(ShuffleOrder order)
{
    originalOrder = shuffle ? std::move(order) : ShuffleOrder{};
}

void Player::resetAudio(bool flushStream)
{
    currentMedia = {};
    if (const auto* selected = track(); playing && selected && (!useSystemRoute || systemOutput)) {
        if (!mediaPlayback)
            mediaPlayback = std::make_unique<MediaPlayback>();
        mediaPlayback->play(selected->path, selected->visualKey, seconds, musicGain(),
                            systemOutput ? &*systemOutput : nullptr);
    } else if (mediaPlayback) {
        mediaPlayback->stop();
    }
    if (output && flushStream)
        SDL_ClearAudioStream(output);
}

bool Player::systemOutputChanged(const OutputVolume::Sink* sink) const
{
    return !useSystemRoute || (sink ? systemOutput != *sink : systemOutput.has_value());
}

void Player::useSystemOutput(const OutputVolume::Sink* sink)
{
    if (!systemOutputChanged(sink))
        return;
    useSystemRoute = true;
    systemOutput = sink ? std::optional(*sink) : std::nullopt;
    if (playing)
        resetAudio(false);
}

bool Player::outputReady() const
{
    return !useSystemRoute || (systemOutput && (!playing || currentMedia.status == MediaPlayback::Status::Playing));
}

float Player::musicGain() const
{
    if (systemVolume)
        return 1.f;
    return mute ? 0.f : volume / 100.f;
}

int Player::queuedFrames(SDL_AudioStream* stream) const
{
    if (!stream)
        return 0;
    const int bytes = SDL_GetAudioStreamQueued(stream);
    return bytes > 0 ? bytes / static_cast<int>(2 * sizeof(float)) : 0;
}

void Player::chime(std::string_view cue)
{
    if (!sfx || cue.empty())
        return;
    const Uint64 nowNs = SDL_GetTicksNS();
    SDL_AudioStream* fxTarget = sfxSpeaker ? speakerStream : output;
    const int curQueued = queuedFrames(fxTarget);
    const bool isUp = cue == "release" || cue.ends_with(":up") || cue == "star" || cue == "unstar";
    const bool isDown = cue == "press" || cue.ends_with(":down");
    int extraDelay = 0;
    if (isUp && lastDownNs > 0) {
        constexpr int minStepSamples = sampleRate * 52 / 1000; // 52 ms distinct two-step spacing
        const auto elapsedSamples = static_cast<Sint64>((nowNs - lastDownNs) * sampleRate / 1'000'000'000ULL);
        const Sint64 audibleGap = elapsedSamples + (curQueued - lastDownQueuedFrames);
        if (audibleGap < minStepSamples)
            extraDelay = static_cast<int>(minStepSamples - std::max<Sint64>(0, audibleGap));
    }
    if (isDown) {
        lastDownNs = nowNs;
        lastDownQueuedFrames = curQueued;
    }
    for (size_t index = 0; index < std::size(sfxAssets) && tones.size() < 32; ++index)
        if (const auto& tone = sfxAssets[index]; tone.cue == cue)
            tones.push_back({soundEffectSamples(index), -static_cast<int>(tone.delay * sampleRate) - extraDelay});
    feedAudio();
}

void Player::chime(std::string_view cue, bool release)
{
    if (cue.empty())
        chime(release ? "release" : "press");
    else
        chime(std::string(cue) + (release ? ":up" : ":down"));
}

std::array<float, 2> Player::sample(double t) const
{
    if (!playing || !track())
        return {};

    const auto behind = std::llround((currentMedia.seconds - t) * MediaPlayback::scopeRate);
    if (behind <= 0 || static_cast<size_t>(behind) > currentMedia.scope.size())
        return {};
    return currentMedia.scope[currentMedia.scope.size() - static_cast<size_t>(behind)];
}

MediaPlayback::SpectrumInput Player::readSpectrum(std::span<MediaPlayback::Sample> buffer) const
{
    return playing && track() && mediaPlayback ? mediaPlayback->readSpectrum(buffer)
                                                : MediaPlayback::SpectrumInput{};
}

void Player::feedAudio()
{
    if (tones.empty())
        return;
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, sampleRate};
    auto*& stream = sfxSpeaker ? speakerStream : output;
    auto& unavailable = sfxSpeaker ? speakerUnavailable : audioUnavailable;
    const bool opening = !stream && !unavailable;
    if (opening) {
        SDL_AudioDeviceID chosen = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
        if (sfxSpeaker) {
            int count = 0;
            if (SDL_AudioDeviceID* devices = SDL_GetAudioPlaybackDevices(&count)) {
                for (int i = 0; i < count; ++i) {
                    const char* name = SDL_GetAudioDeviceName(devices[i]);
                    if (name && SDL_strcasestr(name, "speaker")) {
                        chosen = devices[i];
                        break;
                    }
                }
                SDL_free(devices);
            }
        }
        stream = SDL_OpenAudioDeviceStream(chosen, &spec, nullptr, nullptr);
        unavailable = !stream;
        if (!stream)
            SDL_Log("Sound effects output unavailable: %s", SDL_GetError());
    }
    if (!stream) {
        tones.clear();
        return;
    }
    constexpr int frames = 240;
    constexpr int chunkBytes = frames * 2 * sizeof(float);
    // The built-in PipeWire quantum alone is longer than the former 20 ms queue.
    const int targetBytes = chunkBytes * (bluetoothAudio && !sfxSpeaker ? 16 : 8);
    const float sfxGain = sfxVolume == 0 ? 0.45f : sfxVolume == 2 ? 1.75f : 1.0f;
    int queued = SDL_GetAudioStreamQueued(stream);
    while (!tones.empty() && queued >= 0 && queued < targetBytes) {
        std::array<float, frames * 2> data{};
        for (int i = 0; i < frames; ++i) {
            float mixed = 0;
            for (auto& tone : tones) {
                const int index = tone.age++;
                if (index >= 0 && index < static_cast<int>(tone.samples.size()))
                    mixed += tone.samples[index];
            }
            data[i * 2] = data[i * 2 + 1] = std::clamp(mixed * sfxGain, -1.f, 1.f);
        }
        std::erase_if(tones, [](const Tone& tone) { return tone.age >= static_cast<int>(tone.samples.size()); });
        if (!SDL_PutAudioStreamData(stream, data.data(), chunkBytes))
            break;
        queued += chunkBytes;
    }
    if (opening && !SDL_ResumeAudioStreamDevice(stream)) {
        SDL_Log("Unable to start sound effects output: %s", SDL_GetError());
        SDL_DestroyAudioStream(stream);
        stream = nullptr;
        unavailable = true;
    }
}

MediaPlayback::AudioFormat Player::audioFormat() const
{
    return playing && track() ? currentMedia.format : MediaPlayback::AudioFormat{};
}

std::string timecode(double seconds)
{
    const int whole = std::max(0, static_cast<int>(seconds));
    char out[24];
    std::snprintf(out, sizeof(out), "%02d:%02d", whole / 60, whole % 60);
    return out;
}

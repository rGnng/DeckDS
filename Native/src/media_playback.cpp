#include "media_playback.hpp"
#include "media.hpp"

#include <SDL3/SDL.h>
#ifdef DECKDS_PULSE_VOLUME
#include <pulse/pulseaudio.h>
#endif

#include <algorithm>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <future>
#include <mutex>
#include <new>
#include <thread>
#include <utility>

namespace {
constexpr int frameBytes = 2 * sizeof(float);
constexpr auto refillDelay = std::chrono::milliseconds(5);
constexpr size_t maxBufferedTrackBytes = 128 * 1024 * 1024;

struct BufferedAudio {
    std::vector<uint8_t> data;
    size_t requiredBytes = 0;
};

BufferedAudio bufferAudioFile(const std::string& path, size_t limit, std::stop_token cancel)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error))
        return {};
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(maxBufferedTrackBytes) || cancel.stop_requested())
        return {};
    if (size > static_cast<std::streamoff>(limit))
        return {{}, static_cast<size_t>(size)};
    file.seekg(0);

    std::vector<uint8_t> bytes;
    try {
        bytes.resize(static_cast<size_t>(size));
    } catch (const std::bad_alloc&) {
        return {};
    }

    constexpr size_t chunkSize = 256 * 1024;
    for (size_t offset = 0; offset < bytes.size();) {
        if (cancel.stop_requested())
            return {};
        const size_t count = std::min(chunkSize, bytes.size() - offset);
        if (!file.read(reinterpret_cast<char*>(bytes.data() + offset), static_cast<std::streamsize>(count)))
            return {};
        offset += count;
    }
    if (cancel.stop_requested() || file.peek() != std::char_traits<char>::eof() || file.bad())
        return {};
    return {std::move(bytes)};
}

struct AudioSource {
    std::string path, key;

    bool matches(std::string_view file, std::string_view sourceKey) const
    {
        return path == file && key == sourceKey;
    }
};

// Playback owns the cache slots. A single background job can fill the next slot.
class EncodedTrackCache {
public:
    ~EncodedTrackCache() { preloadCancel.request_stop(); }

    std::span<const uint8_t> open(std::string_view file, std::string_view key, std::stop_token cancel)
    {
        if (current.contains(file, key))
            return current.data;

        attempted.reset();
        if (previous.contains(file, key)) {
            std::swap(previous, current);
            return current.data;
        }
        if (loading) {
            const bool selected = loading->matches(file, key) && !preloadCancel.stop_requested();
            if (!selected)
                preloadCancel.request_stop();
            const std::stop_callback interrupt(cancel, [this] { preloadCancel.request_stop(); });
            finishPreload(selected);
        }
        if (cancel.stop_requested())
            return {};
        if (next.contains(file, key)) {
            previous = std::move(current);
            current = std::exchange(next, {});
            return current.data;
        }

        next = {};
        if (!current.data.empty())
            previous = std::move(current);
        current = {AudioSource{std::string(file), std::string(key)}, {}};

        auto buffered = bufferAudioFile(current.source.path, maxBufferedTrackBytes - previous.data.size(), cancel);
        if (buffered.requiredBytes && !cancel.stop_requested()) {
            previous = {};
            buffered = bufferAudioFile(current.source.path, maxBufferedTrackBytes, cancel);
        }
        current.data = std::move(buffered.data);
        return current.data;
    }

    void preload(const std::shared_ptr<const AudioSource>& wanted)
    {
        if (loading) {
            if (wanted != loading)
                preloadCancel.request_stop();
            if (task.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return;
            const size_t required = finishPreload(wanted == loading && !preloadCancel.stop_requested());
            const size_t available = maxBufferedTrackBytes - current.data.size();
            if (required && required <= available) {
                previous = {};
                startPreload(wanted, available);
                return;
            }
        }
        if (wanted && next.contains(wanted->path, wanted->key))
            return;
        next = {};
        if (attempted == wanted)
            return;
        attempted = wanted;
        if (!wanted || current.data.empty() || current.contains(wanted->path, wanted->key) ||
            previous.contains(wanted->path, wanted->key))
            return;
        const size_t available = maxBufferedTrackBytes - current.data.size();
        if (available > 0)
            startPreload(wanted, available - previous.data.size());
    }

private:
    struct Entry {
        AudioSource source;
        std::vector<uint8_t> data;

        bool contains(std::string_view file, std::string_view key) const
        {
            return !data.empty() && source.matches(file, key);
        }
    };

    void startPreload(const std::shared_ptr<const AudioSource>& source, size_t limit)
    {
        try {
            preloadCancel = std::stop_source{};
            task = std::async(std::launch::async, [source, limit, stop = preloadCancel.get_token()] {
                return bufferAudioFile(source->path, limit, stop);
            });
            loading = source;
        } catch (const std::exception&) {
            // Playback can still open the next file when it is selected.
        }
    }

    size_t finishPreload(bool keep)
    {
        const auto source = std::exchange(loading, {});
        try {
            auto buffered = task.get();
            if (keep && !buffered.data.empty())
                next = {*source, std::move(buffered.data)};
            return keep ? buffered.requiredBytes : 0;
        } catch (const std::exception&) {
            return 0;
        }
    }

    Entry previous, current, next;
    std::shared_ptr<const AudioSource> attempted, loading;
    std::stop_source preloadCancel;
    std::future<BufferedAudio> task;
};

#ifdef DECKDS_PULSE_VOLUME
class PulseMusic {
public:
    explicit PulseMusic(const OutputVolume::Sink& output) : sink(output) {}

    ~PulseMusic()
    {
        if (stream) {
            pa_stream_disconnect(stream);
            pa_stream_unref(stream);
        }
        if (context) {
            pa_context_disconnect(context);
            pa_context_unref(context);
        }
        if (loop)
            pa_mainloop_free(loop);
    }

    bool open(int rate, std::stop_token cancel)
    {
        loop = pa_mainloop_new();
        context = loop ? pa_context_new(pa_mainloop_get_api(loop), "DeckDS") : nullptr;
        if (!context || pa_context_connect(context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0 ||
            !waitFor(cancel, [&] { return pa_context_get_state(context) == PA_CONTEXT_READY; }))
            return false;

        const pa_sample_spec spec{PA_SAMPLE_FLOAT32NE, static_cast<uint32_t>(rate), 2};
        pa_proplist* properties = pa_proplist_new();
        if (!properties)
            return false;
        pa_proplist_sets(properties, PA_PROP_APPLICATION_ID, "org.deckds.native");
        pa_proplist_sets(properties, PA_PROP_MEDIA_ROLE, "music");
        stream = pa_stream_new_with_proplist(context, "DeckDS Music", &spec, nullptr, properties);
        pa_proplist_free(properties);
        if (!stream)
            return false;
        const pa_buffer_attr buffer{UINT32_MAX, static_cast<uint32_t>(rate * frameBytes / 4),
                                    0, static_cast<uint32_t>(rate * frameBytes / 100), UINT32_MAX};
        constexpr auto flags = static_cast<pa_stream_flags_t>(PA_STREAM_START_CORKED | PA_STREAM_DONT_MOVE |
            PA_STREAM_AUTO_TIMING_UPDATE | PA_STREAM_INTERPOLATE_TIMING | PA_STREAM_START_UNMUTED);
        return pa_stream_connect_playback(stream, sink.name.c_str(), &buffer, flags, nullptr, nullptr) >= 0 &&
               waitFor(cancel, [&] { return pa_stream_get_state(stream) == PA_STREAM_READY; }) &&
               attached();
    }

    bool update() const { return dispatch() && attached(); }

    int writableFrames() const
    {
        const auto bytes = pa_stream_writable_size(stream);
        return bytes == static_cast<size_t>(-1) ? -1 : static_cast<int>(bytes / frameBytes);
    }

    bool write(const float* samples, int frames)
    {
        return pa_stream_write(stream, samples, frames * frameBytes, nullptr, 0, PA_SEEK_RELATIVE) >= 0;
    }

    uint64_t playedFrames(int rate, uint64_t submitted) const
    {
        pa_usec_t elapsed = 0;
        if (pa_stream_get_time(stream, &elapsed) < 0)
            return 0;
        return std::min(submitted, elapsed * rate / PA_USEC_PER_SEC);
    }

    bool start()
    {
        if (auto* operation = pa_stream_cork(stream, 0, nullptr, nullptr)) {
            pa_operation_unref(operation);
            return true;
        }
        return false;
    }

    bool drain()
    {
        if (drainState == Drain::Idle) {
            auto* operation = pa_stream_drain(stream, [](pa_stream*, int success, void* data) {
                *static_cast<Drain*>(data) = success ? Drain::Done : Drain::Failed;
            }, &drainState);
            if (!operation)
                return false;
            pa_operation_unref(operation);
            drainState = Drain::Pending;
        }
        return drainState != Drain::Failed;
    }

    bool drained() const { return drainState == Drain::Done; }

private:
    const OutputVolume::Sink& sink;
    pa_mainloop* loop = nullptr;
    pa_context* context = nullptr;
    pa_stream* stream = nullptr;
    enum class Drain { Idle, Pending, Done, Failed };
    Drain drainState = Drain::Idle;

    bool attached() const
    {
        return pa_stream_get_state(stream) == PA_STREAM_READY && pa_stream_get_device_index(stream) == sink.index;
    }

    bool dispatch() const
    {
        for (int events = 0; events < 16; ++events) {
            const int result = pa_mainloop_iterate(loop, 0, nullptr);
            if (result <= 0)
                return result == 0;
        }
        return true;
    }

    template<class Ready> bool waitFor(std::stop_token cancel, Ready ready) const
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!cancel.stop_requested() && dispatch() && PA_CONTEXT_IS_GOOD(pa_context_get_state(context)) &&
               (!stream || PA_STREAM_IS_GOOD(pa_stream_get_state(stream)))) {
            if (ready())
                return true;
            if (std::chrono::steady_clock::now() >= deadline)
                break;
            std::this_thread::sleep_for(refillDelay);
        }
        return false;
    }
};
#endif

class PlaybackOutput {
public:
    enum class Drain { Pending, Done, Failed };

    bool open(int sourceRate, const std::optional<OutputVolume::Sink>& sink, std::stop_token cancel)
    {
        rate = sourceRate;
        if (sink) {
#ifdef DECKDS_PULSE_VOLUME
            pulse.emplace(*sink);
            device.freq = sink->rate;
            device.channels = sink->channels;
            return pulse->open(rate, cancel);
#else
            (void)cancel;
            return false;
#endif
        }
        const SDL_AudioSpec input{SDL_AUDIO_F32, 2, rate};
        sdl.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &input, nullptr, nullptr));
        if (!sdl)
            return false;
        SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(sdl.get()), &device, &deviceFrames);
        return true;
    }

    MediaPlayback::AudioFormat format() const
    {
        return {rate, device.freq, device.channels, deviceFrames};
    }

    double period() const
    {
        return device.freq > 0 && deviceFrames > 0 ? static_cast<double>(deviceFrames) / device.freq : .02;
    }

    SDL_AudioStream* sdlStream() const { return sdl.get(); }

    bool update() const
    {
#ifdef DECKDS_PULSE_VOLUME
        if (pulse)
            return pulse->update();
#endif
        return true;
    }

    int bufferedFrames(uint64_t submitted) const
    {
#ifdef DECKDS_PULSE_VOLUME
        if (pulse)
            return static_cast<int>(submitted - pulse->playedFrames(rate, submitted));
#endif
        (void)submitted;
        const int bytes = SDL_GetAudioStreamQueued(sdl.get());
        return bytes < 0 ? -1 : bytes / frameBytes;
    }

    int availableFrames(int requested) const
    {
#ifdef DECKDS_PULSE_VOLUME
        if (pulse)
            return std::min(requested, pulse->writableFrames());
#endif
        return requested;
    }

    bool write(const float* samples, int frames)
    {
#ifdef DECKDS_PULSE_VOLUME
        if (pulse)
            return pulse->write(samples, frames);
#endif
        return SDL_PutAudioStreamData(sdl.get(), samples, frames * frameBytes);
    }

    bool flush()
    {
        return !sdl || SDL_FlushAudioStream(sdl.get());
    }

    bool start(float gain)
    {
#ifdef DECKDS_PULSE_VOLUME
        if (pulse)
            return pulse->start(); // The selected output already applies its hardware volume.
#endif
        SDL_SetAudioStreamGain(sdl.get(), gain);
        return SDL_ResumeAudioStreamDevice(sdl.get());
    }

    Drain drain(bool empty)
    {
#ifdef DECKDS_PULSE_VOLUME
        if (pulse) {
            if (!pulse->drain())
                return Drain::Failed;
            return pulse->drained() ? Drain::Done : Drain::Pending;
        }
#endif
        if (!empty)
            return Drain::Pending;
        if (!emptySince)
            emptySince = std::chrono::steady_clock::now();
        return std::chrono::steady_clock::now() - *emptySince >= std::chrono::duration<double>(period())
               ? Drain::Done : Drain::Pending;
    }

private:
    int rate = 0, deviceFrames = 0;
    SDL_AudioSpec device{};
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> sdl{nullptr, SDL_DestroyAudioStream};
#ifdef DECKDS_PULSE_VOLUME
    std::optional<PulseMusic> pulse;
#endif
    std::optional<std::chrono::steady_clock::time_point> emptySince;
};
}

struct MediaPlayback::Impl {
    struct Request {
        std::string file, sourceKey;
        double seconds;
        std::stop_token cancel;
        std::optional<OutputVolume::Sink> output;
    };

    mutable std::mutex mutex;
    std::condition_variable_any changed;
    std::optional<Request> pending;
    std::stop_source cancellation;
    Snapshot state;
    std::vector<Sample> history;
    int historyRate = 0;
    uint64_t playedFrames = 0, writtenFrames = 0;
    float gain = 1.f;
    SDL_AudioStream* active = nullptr;
    std::shared_ptr<const AudioSource> upcoming;
    EncodedTrackCache encodedTracks;
    std::jthread worker{[this](std::stop_token stop) { run(stop); }};

    ~Impl()
    {
        stop();
        worker.request_stop();
    }

    void play(std::string_view file, std::string_view sourceKey, double seconds, float level,
              const OutputVolume::Sink* output)
    {
        const std::lock_guard lock(mutex);
        cancellation.request_stop();
        if (active)
            SDL_PauseAudioStreamDevice(active);
        cancellation = std::stop_source{};
        gain = level;
        state = {Status::Loading, seconds, {}};
        pending = Request{std::string(file), std::string(sourceKey), seconds, cancellation.get_token(),
                          output ? std::optional(*output) : std::nullopt};
        changed.notify_one();
    }

    void stop()
    {
        const std::lock_guard lock(mutex);
        cancellation.request_stop();
        pending.reset();
        if (active)
            SDL_PauseAudioStreamDevice(active);
        state = {};
    }

    void preload(std::string_view file, std::string_view key)
    {
        const std::lock_guard lock(mutex);
        if (file.empty())
            upcoming.reset();
        else if (!upcoming || !upcoming->matches(file, key))
            upcoming = std::make_shared<AudioSource>(AudioSource{std::string(file), std::string(key)});
    }

    void setGain(float level)
    {
        const std::lock_guard lock(mutex);
        if (gain != level) {
            gain = level;
            if (active)
                SDL_SetAudioStreamGain(active, gain);
        }
    }

    void run(std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            Request request;
            {
                std::unique_lock lock(mutex);
                changed.wait(lock, stop, [&] { return pending.has_value(); });
                if (stop.stop_requested())
                    return;
                request = std::move(*pending);
                pending.reset();
            }
            playFile(request);
        }
    }

    std::shared_ptr<const AudioSource> publish(const Request& request, const Snapshot& next, uint64_t consumed = 0)
    {
        const std::lock_guard lock(mutex);
        if (!request.cancel.stop_requested()) {
            state = next;
            playedFrames = consumed;
            return upcoming;
        }
        return {};
    }

    SpectrumInput readSpectrum(std::span<Sample> buffer) const
    {
        const std::lock_guard lock(mutex);
        if (state.status != Status::Playing)
            return {};

        // Use the longest power-of-two window up to 100 ms at the native sample rate.
        const size_t length = std::bit_floor(std::min(buffer.size(), static_cast<size_t>(historyRate / 10)));
        const auto samples = buffer.first(length);
        const uint64_t oldest = writtenFrames - std::min<uint64_t>(writtenFrames, history.size());
        const size_t count = std::min<uint64_t>(playedFrames - std::min(playedFrames, oldest), length);
        const size_t offset = (playedFrames - count) % history.size();
        const size_t first = std::min(count, history.size() - offset);
        const auto destination = samples.end() - count;
        std::fill(samples.begin(), destination, Sample{});
        std::copy_n(history.begin() + offset, first, destination);
        std::copy_n(history.begin(), count - first, destination + first);
        return {samples, historyRate};
    }

    void playFile(const Request& request)
    {
        if (request.cancel.stop_requested())
            return;
        const auto encoded = encodedTracks.open(request.file, request.sourceKey, request.cancel);
        if (request.cancel.stop_requested())
            return;
        MediaDecoder decoder(request.file, request.seconds, 0, request.cancel, encoded);
        if (!decoder.valid()) {
            publish(request, {Status::Failed, request.seconds, {}});
            return;
        }
        const int rate = decoder.sampleRate();
        PlaybackOutput output;
        if (!output.open(rate, request.output, request.cancel)) {
            if (request.cancel.stop_requested())
                return;
            if (request.output)
                SDL_Log("Unable to attach playback to the system audio output '%s'", request.output->name.c_str());
            else
                SDL_Log("Unable to open the audio output: %s", SDL_GetError());
            publish(request, {Status::Failed, request.seconds, {}});
            return;
        }

        const int targetFrames = static_cast<int>(rate * std::max(.25, 4 * output.period()));
        {
            const std::lock_guard lock(mutex);
            history.resize(static_cast<size_t>(targetFrames + rate / 10));
            historyRate = rate;
            writtenFrames = 0;
        }
        uint64_t submitted = 0;
        bool started = false, eof = false, failed = false;
        Snapshot next{Status::Loading, request.seconds, {}, output.format()};
        std::array<float, 4096> block{};

        while (!request.cancel.stop_requested()) {
            if (!output.update()) {
                next.status = Status::Failed;
                break;
            }
            int queued = output.bufferedFrames(submitted);
            while (queued >= 0 && queued < targetFrames && !eof && !request.cancel.stop_requested()) {
                const int wanted = output.availableFrames(std::min<int>(block.size() / 2, targetFrames - queued));
                if (wanted <= 0) {
                    failed = wanted < 0;
                    break;
                }
                const int frames = decoder.read(std::span(block).first(wanted * 2));
                if (request.cancel.stop_requested())
                    break;
                if (frames > 0) {
                    if (!output.write(block.data(), frames)) {
                        failed = true;
                        break;
                    }
                    {
                        const std::lock_guard lock(mutex);
                        for (int i = 0; i < frames; ++i)
                            history[(submitted++) % history.size()] = {block[i * 2], block[i * 2 + 1]};
                        writtenFrames = submitted;
                    }
                    queued = output.bufferedFrames(submitted);
                }
                if (frames < wanted) {
                    eof = true;
                    failed = !output.flush();
                }
            }
            if (request.cancel.stop_requested())
                break;
            if (queued < 0 || failed) {
                next.status = Status::Failed;
                break;
            }
            if (!started && submitted > 0) {
                const std::lock_guard lock(mutex);
                if (request.cancel.stop_requested())
                    break;
                active = output.sdlStream();
                if (!output.start(gain)) {
                    next.status = Status::Failed;
                    break;
                }
                started = true;
            }

            const auto remaining = std::min(submitted, static_cast<uint64_t>(queued));
            const auto consumed = submitted - remaining;
            next.status = started ? Status::Playing : Status::Loading;
            next.seconds = request.seconds + static_cast<double>(consumed) / rate;
            for (size_t i = 0; i < next.scope.size(); ++i) {
                const auto before = (next.scope.size() - i) * rate / scopeRate;
                next.scope[i] = consumed >= before ? history[(consumed - before) % history.size()] : Sample{};
            }
            if (eof) {
                const auto drain = started ? output.drain(remaining == 0) : PlaybackOutput::Drain::Done;
                if (drain != PlaybackOutput::Drain::Pending) {
                    next.status = drain == PlaybackOutput::Drain::Done ? Status::Finished : Status::Failed;
                    break;
                }
            }
            const auto preload = publish(request, next, consumed);
            if (started && !request.cancel.stop_requested())
                encodedTracks.preload(preload);
            std::this_thread::sleep_for(refillDelay);
        }
        const std::lock_guard lock(mutex);
        active = nullptr;
        if (!request.cancel.stop_requested())
            state = next;
    }
};

MediaPlayback::MediaPlayback() : impl(std::make_unique<Impl>()) {}
MediaPlayback::~MediaPlayback() = default;
void MediaPlayback::play(std::string_view file, std::string_view sourceKey, double seconds, float gain,
                         const OutputVolume::Sink* output)
{
    impl->play(file, sourceKey, seconds, gain, output);
}
void MediaPlayback::preload(std::string_view file, std::string_view sourceKey)
{
    impl->preload(file, sourceKey);
}
void MediaPlayback::stop() { impl->stop(); }
void MediaPlayback::setGain(float gain) { impl->setGain(gain); }
MediaPlayback::Snapshot MediaPlayback::snapshot() const
{
    const std::lock_guard lock(impl->mutex);
    return impl->state;
}

MediaPlayback::SpectrumInput MediaPlayback::readSpectrum(std::span<Sample> buffer) const
{
    return impl->readSpectrum(buffer);
}

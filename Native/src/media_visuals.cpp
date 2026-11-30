#include "media.hpp"

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <list>
#include <map>
#include <mutex>
#include <thread>

namespace {
std::mutex cacheDirectoryMutex;
std::filesystem::path cacheDirectory;
std::atomic<uint64_t> cacheRevision{0};

std::filesystem::path visualDirectory(const char* folder)
{
    std::filesystem::path root;
    {
        const std::lock_guard lock(cacheDirectoryMutex);
        root = cacheDirectory;
    }
    if (root.empty())
        return {};
    const auto directory = root / folder;
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    return error ? std::filesystem::path{} : directory;
}

struct VisualRequest {
    std::string key, audioPath;
    bool prefetch;
    uint64_t revision;
};

template<class Value>
class VisualCache {
public:
    using Loader = Value (*)(const std::filesystem::path&, const VisualRequest&, std::stop_token);
    VisualCache(const char* folder, Loader load)
        : worker([this, folder, load](std::stop_token stop) { run(folder, load, stop); }) {}

    std::optional<Value> get(std::string_view key, std::string_view audioPath, uint64_t revision = 0)
    {
        std::lock_guard lock(mutex);
        if (revision != cacheVersion) {
            cacheVersion = revision;
            entries.clear();
            requests.clear();
            if (active)
                active->stop.request_stop();
        }
        const auto found = entries.find(key);
        if (found != entries.end()) {
            found->second.use = ++generation;
            if (found->second.result)
                return found->second.result;
        }
        if (active) {
            if (active->key == key)
                active->prefetch = false;
            else if (active->prefetch)
                active->stop.request_stop();
        }
        if (found == entries.end()) {
            enqueue(key, audioPath, false);
        } else {
            const auto queued = std::ranges::find_if(requests, [&](const auto& request) {
                return request.prefetch && request.key == key;
            });
            if (queued != requests.end()) {
                auto request = std::move(*queued);
                requests.erase(queued);
                request.prefetch = false;
                requests.push_front(std::move(request));
            }
        }
        return std::nullopt;
    }

    void prefetch(const std::array<WaveformSource, 2>& sources)
    {
        std::lock_guard lock(mutex);
        const auto wanted = [&](std::string_view key) {
            return std::ranges::any_of(sources, [&](const auto& source) { return source.key == key; });
        };
        std::erase_if(requests, [&](const auto& request) {
            if (!request.prefetch || wanted(request.key))
                return false;
            entries.erase(request.key);
            return true;
        });
        if (active && active->prefetch && !wanted(active->key))
            active->stop.request_stop();
        for (const auto& [key, path] : sources) {
            if (key.empty())
                continue;
            if (auto found = entries.find(key); found != entries.end())
                found->second.use = ++generation;
            else if (requests.size() < 64)
                enqueue(key, path, true);
        }
    }

private:
    struct Entry { std::optional<Value> result; uint64_t use; };
    struct ActiveRequest { std::string_view key; bool prefetch; std::stop_source stop; };
    std::mutex mutex;
    std::condition_variable_any ready;
    std::deque<VisualRequest> requests;
    std::map<std::string, Entry, std::less<>> entries;
    std::optional<ActiveRequest> active;
    uint64_t generation = 0;
    uint64_t cacheVersion = 0;
    std::jthread worker;

    void enqueue(std::string_view key, std::string_view audioPath, bool prefetch)
    {
        if (requests.size() >= 64) {
            entries.erase(requests.back().key);
            requests.pop_back();
        }
        if (entries.size() >= 256) {
            auto oldest = entries.end();
            for (auto it = entries.begin(); it != entries.end(); ++it)
                if (it->second.result && (oldest == entries.end() || it->second.use < oldest->second.use))
                    oldest = it;
            if (oldest != entries.end())
                entries.erase(oldest);
        }
        VisualRequest request{std::string(key), std::string(audioPath), prefetch, cacheVersion};
        entries.emplace(request.key, Entry{std::nullopt, ++generation});
        if (prefetch)
            requests.push_back(std::move(request));
        else
            requests.push_front(std::move(request));
        ready.notify_one();
    }

    void run(const char* folder, Loader load, std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            VisualRequest request;
            std::stop_source loading;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock, stop, [&] { return !requests.empty(); });
                if (stop.stop_requested())
                    return;
                request = std::move(requests.front());
                requests.pop_front();
                active.emplace(request.key, request.prefetch, loading);
            }
            std::stop_callback cancelLoading(stop, [&] { loading.request_stop(); });
            Value value{};
            try {
                value = load(folder ? visualDirectory(folder) : std::filesystem::path{}, request, loading.get_token());
            } catch (const std::exception&) {
                // Leave the placeholder available if the source or cache cannot be read.
            }
            std::lock_guard lock(mutex);
            if (request.revision == cacheVersion) {
                if (loading.stop_requested())
                    entries.erase(request.key);
                else
                    entries.at(request.key).result = std::move(value);
            }
            active.reset();
        }
    }
};

std::filesystem::path temporaryVisualPath(std::filesystem::path path)
{
    path += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
    return path;
}

bool saveVisual(const std::filesystem::path& path, std::span<const std::byte> bytes)
{
    const auto temp = temporaryVisualPath(path);
    std::ofstream output(temp, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    std::error_code error;
    if (output) {
        std::filesystem::rename(temp, path, error);
        if (!error)
            return true;
    }
    std::filesystem::remove(temp, error);
    return false;
}

constexpr int thumbnailSide = 256;
constexpr size_t maxArtworkBytes = 12 * 1024 * 1024;
constexpr std::array sidecarNames{"cover.jpg", "folder.jpg", "front.jpg", "cover.png", "folder.png", "front.png"};
using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;

Surface decodeArtwork(SDL_IOStream* input)
{
    return {input ? IMG_Load_IO(input, true) : nullptr, SDL_DestroySurface};
}

Surface readArtwork(const std::filesystem::path& file)
{
    std::error_code error;
    const auto bytes = std::filesystem::file_size(file, error);
    return decodeArtwork(!error && bytes > 0 && bytes <= maxArtworkBytes
                         ? SDL_IOFromFile(file.string().c_str(), "rb") : nullptr);
}

Surface readOriginalArtwork(const std::filesystem::path& directory, const std::string& key,
                            std::string_view path, std::stop_token stop)
{
    if (!directory.empty())
        if (auto image = readArtwork(directory / (key + ".cover")))
            return image;
    const auto picture = readEmbeddedArtwork(path, maxArtworkBytes, stop);
    if (stop.stop_requested())
        return decodeArtwork(nullptr);
    if (!picture.empty())
        if (auto image = decodeArtwork(SDL_IOFromConstMem(picture.data(), picture.size())))
            return image;
    const auto album = std::filesystem::path(path).parent_path();
    for (const auto name : sidecarNames)
        if (auto image = readArtwork(album / name))
            return image;
    return decodeArtwork(nullptr);
}

Surface squareArtwork(Surface source, int side)
{
    if (!source)
        return source;
    if (source->format != SDL_PIXELFORMAT_RGBA32)
        source.reset(SDL_ConvertSurface(source.get(), SDL_PIXELFORMAT_RGBA32));
    if (!source || (source->w == side && source->h == side))
        return source;
    Surface image(SDL_CreateSurface(side, side, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface);
    const int size = std::min(source->w, source->h);
    const SDL_Rect crop{(source->w - size) / 2, (source->h - size) / 2, size, size};
    SDL_SetSurfaceBlendMode(source.get(), SDL_BLENDMODE_NONE);
    if (image && !SDL_BlitSurfaceScaled(source.get(), &crop, image.get(), nullptr, SDL_SCALEMODE_LINEAR))
        image.reset();
    return image;
}

bool hasTransparency(const SDL_Surface& image)
{
    const auto* pixels = static_cast<const Uint8*>(image.pixels);
    for (int y = 0; y < image.h; ++y)
        for (int x = 0; x < image.w; ++x)
            if (pixels[y * image.pitch + x * 4 + 3] != 255)
                return true;
    return false;
}

bool saveThumbnail(const std::filesystem::path& path, SDL_Surface& image)
{
    const auto temp = temporaryVisualPath(path);
    const auto file = temp.string();
    const bool saved = hasTransparency(image) ? IMG_SavePNG(&image, file.c_str()) : IMG_SaveJPG(&image, file.c_str(), 80);
    std::error_code error;
    if (saved) {
        std::filesystem::rename(temp, path, error);
        if (!error)
            return true;
    }
    std::filesystem::remove(temp, error);
    return false;
}

bool thumbnailCurrent(const std::filesystem::path& thumbnail, std::string_view audioPath)
{
    std::error_code error;
    const auto cachedAt = std::filesystem::last_write_time(thumbnail, error);
    if (error)
        return false;
    const auto newer = [&](const std::filesystem::path& path) {
        const auto modified = std::filesystem::last_write_time(path, error);
        return !error && modified > cachedAt;
    };
    const auto album = std::filesystem::path(audioPath).parent_path();
    // Changes to the directory timestamp also catch deleted or renamed sidecars.
    return !newer(album) && std::ranges::none_of(sidecarNames, [&](const char* name) { return newer(album / name); });
}

std::shared_ptr<SDL_Surface> loadCover(const std::filesystem::path& directory, const CoverLoader::Key& key,
                                      std::string_view path, std::stop_token stop)
{
    const auto& [sourceKey, side] = key;
    const auto thumbnail = directory / (sourceKey + ".256-v1.thumb");
    if (side <= thumbnailSide && !directory.empty() && thumbnailCurrent(thumbnail, path)) {
        auto image = readArtwork(thumbnail);
        if (image && image->w == thumbnailSide && image->h == thumbnailSide)
            return squareArtwork(std::move(image), side);
    }
    auto original = readOriginalArtwork(directory, sourceKey, path, stop);
    if (stop.stop_requested())
        return {};
    if (!original && side > thumbnailSide && !directory.empty())
        original = readArtwork(thumbnail);
    if (side > thumbnailSide || directory.empty())
        return squareArtwork(std::move(original), side);

    auto image = squareArtwork(std::move(original), thumbnailSide);
    if (image && !stop.stop_requested() && saveThumbnail(thumbnail, *image)) {
        // Retire the old cached original only once its replacement is on disk.
        std::error_code error;
        std::filesystem::remove(directory / (sourceKey + ".cover"), error);
    }
    return squareArtwork(std::move(image), side);
}

std::filesystem::path loadRemoteCover(const std::filesystem::path& directory, const VisualRequest& request,
                                      std::stop_token stop)
{
    if (directory.empty())
        return {};
    // AVRCP cover-art thumbnails use 200 × 200 JPEGs.
    const auto path = directory / (request.key + ".remote-v1.jpg");
    if (thumbnailCurrent(path, request.audioPath))
        return path;
    auto image = loadCover(directory, {request.key, 200}, request.audioPath, stop);
    if (!image || stop.stop_requested())
        return {};
    const auto temporary = temporaryVisualPath(path);
    std::error_code error;
    if (IMG_SaveJPG(image.get(), temporary.string().c_str(), 85)) {
        std::filesystem::rename(temporary, path, error);
        if (!error)
            return path;
    }
    std::filesystem::remove(temporary, error);
    return {};
}

MediaWaveform loadWaveform(const std::filesystem::path& directory, const VisualRequest& request,
                           std::stop_token stop)
{
    MediaWaveform waveform{};
    const auto path = directory / (request.key + ".rms-v1");
    if (!directory.empty()) {
        std::ifstream file(path, std::ios::binary);
        if (file.read(reinterpret_cast<char*>(waveform.data()), sizeof(waveform)) &&
            file.peek() == std::char_traits<char>::eof() &&
            std::ranges::all_of(waveform, [](float value) { return std::isfinite(value) && value >= 0.f && value <= 1.f; }))
            return waveform;
    }

    // Bucket short windows after decoding so the bars span the actual track length.
    MediaDecoder decoder(request.audioPath, 0, 12000, stop);
    if (!decoder.valid())
        return {};
    struct Window {
        double energy = 0;
        int samples;
    };
    std::vector<Window> windows;
    std::array<float, 480> block{};
    while (!stop.stop_requested()) {
        const int frames = decoder.read(block);
        if (frames == 0)
            break;
        Window window{.samples = frames * 2};
        for (int i = 0; i < window.samples; ++i)
            if (std::isfinite(block[i]))
                window.energy += static_cast<double>(block[i]) * block[i];
        windows.push_back(window);
    }
    if (windows.empty() || stop.stop_requested())
        return {};
    for (size_t i = 0; i < waveform.size(); ++i) {
        const size_t begin = i * windows.size() / waveform.size();
        const size_t end = std::max(begin + 1, (i + 1) * windows.size() / waveform.size());
        double energy = 0;
        size_t samples = 0;
        for (size_t j = begin; j < end; ++j) {
            energy += windows[j].energy;
            samples += windows[j].samples;
        }
        waveform[i] = static_cast<float>(std::min(1.0, std::sqrt(energy / samples)));
    }
    if (!directory.empty())
        saveVisual(path, std::as_bytes(std::span(waveform)));
    return waveform;
}

VisualCache<MediaWaveform>& waveformCache()
{
    static VisualCache<MediaWaveform> waveforms("Waveforms", loadWaveform);
    return waveforms;
}
}

void setMediaCacheDirectory(std::filesystem::path directory)
{
    const std::lock_guard lock(cacheDirectoryMutex);
    if (directory != cacheDirectory) {
        cacheDirectory = std::move(directory);
        cacheRevision.fetch_add(1, std::memory_order_release);
    }
}

uint64_t mediaCacheRevision()
{
    return cacheRevision.load(std::memory_order_acquire);
}

struct CoverLoader::Impl {
    using Clock = std::chrono::steady_clock;
    static constexpr size_t maxQueued = 16, maxDecoded = 16;
    static constexpr auto visibilityTimeout = std::chrono::milliseconds(250);

    struct Request { Key key; std::string path; Clock::time_point lastVisible; };
    struct Result { Key key; std::shared_ptr<SDL_Surface> image; };

    std::mutex mutex;
    std::condition_variable_any ready;
    std::deque<Request> pending;
    std::optional<Key> loading;
    std::list<Result> decoded;
    // Join before destroying the queue and completed surfaces.
    std::jthread worker{[this](std::stop_token stop) { run(stop); }};

    void run(std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            Request request;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock, stop, [&] { return !pending.empty(); });
                if (stop.stop_requested())
                    return;
                request = std::move(pending.front());
                pending.pop_front();
                if (Clock::now() - request.lastVisible > visibilityTimeout)
                    continue;
                loading = request.key;
            }

            std::shared_ptr<SDL_Surface> image;
            try {
                image = loadCover(visualDirectory("Artwork"), request.key, request.path, stop);
            } catch (const std::exception&) {
                // Keep the placeholder when artwork cannot be read.
            }

            std::lock_guard lock(mutex);
            loading.reset();
            decoded.push_front({std::move(request.key), std::move(image)});
            if (decoded.size() > maxDecoded)
                decoded.pop_back();
        }
    }
};

CoverLoader::CoverLoader() : impl(std::make_unique<Impl>()) {}
CoverLoader::~CoverLoader() = default;

std::optional<std::shared_ptr<SDL_Surface>> CoverLoader::get(const Key& key, std::string_view path)
{
    std::unique_lock lock(impl->mutex, std::try_to_lock);
    if (!lock)
        return std::nullopt;
    const auto decoded = std::ranges::find(impl->decoded, key, &Impl::Result::key);
    if (decoded != impl->decoded.end()) {
        impl->decoded.splice(impl->decoded.begin(), impl->decoded, decoded);
        return decoded->image;
    }
    if (impl->loading == key)
        return std::nullopt;
    const auto now = Impl::Clock::now();
    const auto queued = std::ranges::find(impl->pending, key, &Impl::Request::key);
    if (queued != impl->pending.end()) {
        queued->lastVisible = now;
    } else {
        if (impl->pending.size() == Impl::maxQueued)
            impl->pending.pop_front();
        impl->pending.push_back({key, std::string(path), now});
        impl->ready.notify_one();
    }
    return std::nullopt;
}

std::optional<MediaWaveform> cachedWaveform(std::string_view key, std::string_view path)
{
    return waveformCache().get(key, path);
}

std::optional<TrackDetailTags> cachedTrackDetailTags(std::string_view key, std::string_view path)
{
    static VisualCache<TrackDetailTags> details(nullptr,
        [](const std::filesystem::path&, const VisualRequest& request, std::stop_token stop) {
            return readTrackDetailTags(request.audioPath, stop);
        });
    return details.get(key, path);
}

void prefetchWaveforms(WaveformSource next, WaveformSource previous)
{
    waveformCache().prefetch({next, previous});
}

std::optional<std::filesystem::path> cachedRemoteCover(std::string_view key, std::string_view path)
{
    static VisualCache<std::filesystem::path> covers("Artwork", loadRemoteCover);
    return covers.get(key, path, mediaCacheRevision());
}

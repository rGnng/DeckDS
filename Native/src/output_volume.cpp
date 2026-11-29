#include "output_volume.hpp"

#if defined(DECKDS_PULSE_VOLUME)
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>
#include <pulse/pulseaudio.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>

namespace {
bool queued(pa_operation* operation)
{
    if (!operation)
        return false;
    pa_operation_unref(operation);
    return true;
}

OutputVolume::Route sinkRoute(const pa_sink_info& sink)
{
    using Route = OutputVolume::Route;
    const std::string_view name = sink.name ? sink.name : "";
    const auto* bus = sink.proplist ? pa_proplist_gets(sink.proplist, PA_PROP_DEVICE_BUS) : nullptr;
    if ((bus && std::string_view(bus) == "bluetooth") || name.starts_with("bluez_output.") ||
        name.starts_with("bluez_sink."))
        return Route::Bluetooth;
    // The nibOS headphone sink has an ALSA port named "[Out] Speaker".
    if (name.starts_with("alsa_output.platform-sound-speakers.") ||
        (sink.description && SDL_strcasecmp(sink.description, "Speakers") == 0))
        return Route::Speaker;
    if (name.starts_with("alsa_output.platform-sound.") ||
        (sink.description && SDL_strcasecmp(sink.description, "Headphones") == 0))
        return Route::Headphone;
    if (const auto* port = sink.active_port) {
        if (port->name && (SDL_strcasestr(port->name, "headphone") || SDL_strcasestr(port->name, "headset")))
            return Route::Headphone;
        if (port->name && SDL_strcasestr(port->name, "speaker"))
            return Route::Speaker;
    }
    return Route::Unknown;
}

std::string sinkBluetoothCodec(const pa_sink_info& sink)
{
    if (!sink.proplist)
        return {};
    const char* codec = pa_proplist_gets(sink.proplist, "api.bluez5.codec");
    if (!codec || !*codec)
        codec = pa_proplist_gets(sink.proplist, PA_PROP_BLUETOOTH_CODEC);
    if (!codec || !*codec)
        return {};
    if (SDL_strcasecmp(codec, "msbc") == 0)
        return "mSBC";
    std::string label(codec);
    std::ranges::transform(label, label.begin(), [](char ch) {
        return ch == '_' ? ' ' : static_cast<char>(SDL_toupper(ch));
    });
    if (label.starts_with("APTX"))
        label.replace(0, 4, "aptX");
    return label;
}

std::string sinkBluetoothAddress(const pa_sink_info& sink)
{
    const char* address = sink.proplist ? pa_proplist_gets(sink.proplist, "api.bluez5.address") : nullptr;
    std::string_view value = address ? address : "";
    if (value.empty() && sink.name) {
        const std::string_view name = sink.name;
        if (name.starts_with("bluez_output.") || name.starts_with("bluez_sink."))
            value = name.substr(name.find('.') + 1, 17);
    }
    if (value.size() != 17)
        return {};
    std::string result(value);
    std::ranges::transform(result, result.begin(), [](char ch) {
        return ch == ':' ? '_' : static_cast<char>(SDL_toupper(ch));
    });
    return result;
}
}

struct OutputVolume::Connection {
    pa_mainloop* loop = pa_mainloop_new();
    pa_context* context = loop ? pa_context_new(pa_mainloop_get_api(loop), "DeckDS volume") : nullptr;
    std::optional<Level> current;
    Route route = Route::Unknown;
    std::string codec, bluetoothAddress;
    Sink output{{}, PA_INVALID_INDEX};
    std::optional<Level> pending, requested, submitted;
    pa_cvolume channels{};
    Uint64 requestDeadline = 0;
    int lastAudiblePercent = 50;
    bool subscribed = false, routingChanged = true, refresh = false, reading = false;

    Connection()
    {
        if (context && pa_context_connect(context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) {
            pa_context_unref(context);
            context = nullptr;
        }
    }

    ~Connection()
    {
        if (context) {
            pa_context_disconnect(context);
            pa_context_unref(context);
        }
        if (loop)
            pa_mainloop_free(loop);
    }

    bool connected() const
    {
        return context && PA_CONTEXT_IS_GOOD(pa_context_get_state(context));
    }

    void update()
    {
        for (int i = 0; i < 8 && pa_mainloop_iterate(loop, 0, nullptr) > 0; ++i) {}
        if (pa_context_get_state(context) != PA_CONTEXT_READY)
            return;
        if (!subscribed) {
            pa_context_set_subscribe_callback(context, changed, this);
            subscribed = queued(pa_context_subscribe(context,
                static_cast<pa_subscription_mask_t>(PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SERVER),
                nullptr, nullptr));
        }
        if (const auto next = std::exchange(pending, std::nullopt); next && current) {
            const auto previous = submitted.value_or(*current);
            auto volume = channels;
            pa_cvolume_scale(&volume, static_cast<pa_volume_t>(next->percent) * PA_VOLUME_NORM / 100);
            if (next->percent != previous.percent)
                queued(pa_context_set_sink_volume_by_index(context, output.index, &volume, written, this));
            if (next->muted != previous.muted)
                queued(pa_context_set_sink_mute_by_index(context, output.index, next->muted, written, this));
            submitted = next;
            refresh = true;
        }
        if (routingChanged && !reading) {
            reading = queued(pa_context_get_server_info(context, defaultSink, this));
            routingChanged = !reading;
            refresh = false;
        } else if (refresh && !reading && output.index != PA_INVALID_INDEX) {
            reading = queued(pa_context_get_sink_info_by_index(context, output.index, received, this));
            refresh = !reading;
        }
        if (requested && SDL_GetTicks() >= requestDeadline) {
            requested.reset();
            submitted.reset();
        }
    }

    static void changed(pa_context*, pa_subscription_event_type_t event, std::uint32_t index, void* data)
    {
        auto& self = *static_cast<Connection*>(data);
        if ((event & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) == PA_SUBSCRIPTION_EVENT_SERVER ||
            (event & PA_SUBSCRIPTION_EVENT_TYPE_MASK) != PA_SUBSCRIPTION_EVENT_CHANGE || !self.current)
            self.routingChanged = true;
        else if (index == self.output.index)
            self.refresh = true;
    }

    static void defaultSink(pa_context* context, const pa_server_info* info, void* data)
    {
        auto& self = *static_cast<Connection*>(data);
        self.reading = info && info->default_sink_name &&
            queued(pa_context_get_sink_info_by_name(context, info->default_sink_name, received, data));
        if (!self.reading)
            self.current.reset();
    }

    static void received(pa_context*, const pa_sink_info* info, int end, void* data)
    {
        auto& self = *static_cast<Connection*>(data);
        if (end) {
            self.reading = false;
            if (end < 0)
                self.current.reset();
            return;
        }
        if (!info || !pa_cvolume_valid(&info->volume)) {
            self.current.reset();
            return;
        }
        const auto raw = static_cast<std::uint64_t>(pa_cvolume_max(&info->volume));
        const int percent = std::min(100, static_cast<int>((raw * 100 + PA_VOLUME_NORM / 2) / PA_VOLUME_NORM));
        if (self.output.index != info->index) {
            self.lastAudiblePercent = 50;
            self.pending.reset();
            self.requested.reset();
            self.submitted.reset();
        }
        if (percent > 0)
            self.lastAudiblePercent = percent;
        self.output = {info->name ? info->name : "", info->index,
                       static_cast<int>(info->sample_spec.rate), info->sample_spec.channels};
        self.route = sinkRoute(*info);
        self.codec = self.route == Route::Bluetooth ? sinkBluetoothCodec(*info) : std::string{};
        self.bluetoothAddress = self.route == Route::Bluetooth ? sinkBluetoothAddress(*info) : std::string{};
        self.channels = info->volume;
        self.current = Level{percent, info->mute != 0};
        if (self.current == self.submitted)
            self.submitted.reset();
        if (!self.pending && self.current == self.requested)
            self.requested.reset();
    }

    static void written(pa_context*, int success, void* data)
    {
        if (!success)
            SDL_Log("Unable to change the system audio output volume");
        static_cast<Connection*>(data)->refresh = true;
    }

    void request(Level next)
    {
        if (next == requested.value_or(*current))
            return;
        pending = requested = next;
        requestDeadline = SDL_GetTicks() + 200;
    }
};

void OutputVolume::enable()
{
    std::error_code error;
    enabled = std::filesystem::exists("/usr/lib/nibos/board.conf", error);
}

void OutputVolume::update()
{
    if (!enabled)
        return;
    if (connection && !connection->connected())
        connection.reset();
    if (!connection && SDL_GetTicks() >= nextConnect) {
        connection = std::make_unique<Connection>();
        nextConnect = SDL_GetTicks() + 1000;
    }
    if (connection && connection->connected())
        connection->update();
}

std::optional<OutputVolume::Level> OutputVolume::level() const
{
    if (connection && connection->current)
        return connection->requested.value_or(*connection->current);
    return std::nullopt;
}

const OutputVolume::Sink* OutputVolume::defaultOutput() const
{
    return connection && connection->current && !connection->output.name.empty() ? &connection->output : nullptr;
}

OutputVolume::Route OutputVolume::route() const
{
    return connection && connection->current ? connection->route : Route::Unknown;
}

bool OutputVolume::matchesBluetoothOutput(std::string_view deviceId) const
{
    return route() == Route::Bluetooth && !connection->bluetoothAddress.empty() &&
           deviceId.ends_with(connection->bluetoothAddress);
}

std::string_view OutputVolume::bluetoothCodec(std::string_view deviceId) const
{
    return matchesBluetoothOutput(deviceId) ? std::string_view(connection->codec) : std::string_view{};
}

void OutputVolume::setPercent(int percent)
{
    if (const auto current = level())
        connection->request({percent, percent == 0 && current->muted});
}

void OutputVolume::setMuted(bool mute)
{
    if (const auto value = level()) {
        const int percent = !mute && value->percent == 0 ? connection->lastAudiblePercent : value->percent;
        connection->request({percent, mute});
    }
}
#else
struct OutputVolume::Connection {};
void OutputVolume::enable() {}
void OutputVolume::update() {}
const OutputVolume::Sink* OutputVolume::defaultOutput() const { return nullptr; }
std::optional<OutputVolume::Level> OutputVolume::level() const { return std::nullopt; }
OutputVolume::Route OutputVolume::route() const { return Route::Unknown; }
bool OutputVolume::matchesBluetoothOutput(std::string_view) const { return false; }
std::string_view OutputVolume::bluetoothCodec(std::string_view) const { return {}; }
void OutputVolume::setPercent(int) {}
void OutputVolume::setMuted(bool) {}
#endif

OutputVolume::OutputVolume() = default;
OutputVolume::~OutputVolume() = default;

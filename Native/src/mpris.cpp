#include "mpris.hpp"

#if defined(DECKDS_BLUEZ)
#include "deck_ui.hpp"

#include <gio/gio.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace {
constexpr auto playerName = "org.mpris.MediaPlayer2.DeckDS";
constexpr auto playerPath = "/org/mpris/MediaPlayer2";
constexpr auto rootInterface = "org.mpris.MediaPlayer2";
constexpr auto playerInterface = "org.mpris.MediaPlayer2.Player";
constexpr auto noTrack = "/org/mpris/MediaPlayer2/TrackList/NoTrack";
constexpr auto interfaceXml = R"(
<node>
  <interface name="org.mpris.MediaPlayer2">
    <method name="Raise"/>
    <method name="Quit"/>
    <property name="CanQuit" type="b" access="read"/>
    <property name="CanRaise" type="b" access="read"/>
    <property name="HasTrackList" type="b" access="read"/>
    <property name="Identity" type="s" access="read"/>
    <property name="SupportedUriSchemes" type="as" access="read"/>
    <property name="SupportedMimeTypes" type="as" access="read"/>
  </interface>
  <interface name="org.mpris.MediaPlayer2.Player">
    <method name="Next"/>
    <method name="Previous"/>
    <method name="Pause"/>
    <method name="PlayPause"/>
    <method name="Stop"/>
    <method name="Play"/>
    <method name="Seek"><arg type="x" direction="in"/></method>
    <method name="SetPosition">
      <arg type="o" direction="in"/><arg type="x" direction="in"/>
    </method>
    <method name="OpenUri"><arg type="s" direction="in"/></method>
    <signal name="Seeked"><arg type="x"/></signal>
    <property name="PlaybackStatus" type="s" access="read"/>
    <property name="LoopStatus" type="s" access="readwrite"/>
    <property name="Rate" type="d" access="readwrite"/>
    <property name="Shuffle" type="b" access="readwrite"/>
    <property name="Metadata" type="a{sv}" access="read"/>
    <property name="Volume" type="d" access="readwrite"/>
    <property name="Position" type="x" access="read">
      <annotation name="org.freedesktop.DBus.Property.EmitsChangedSignal" value="false"/>
    </property>
    <property name="MinimumRate" type="d" access="read"/>
    <property name="MaximumRate" type="d" access="read"/>
    <property name="CanGoNext" type="b" access="read"/>
    <property name="CanGoPrevious" type="b" access="read"/>
    <property name="CanPlay" type="b" access="read"/>
    <property name="CanPause" type="b" access="read"/>
    <property name="CanSeek" type="b" access="read"/>
    <property name="CanControl" type="b" access="read"/>
  </interface>
</node>
)";
constexpr std::array loopValues{"None", "Playlist", "Track"};

GVariant* utf8String(const std::string& text)
{
    return g_variant_new_take_string(g_utf8_make_valid(text.data(), text.size()));
}

std::string objectPath(std::string_view id)
{
    if (id.empty())
        return noTrack;
    std::string path = "/org/deckds/Track/";
    for (unsigned char c : id)
        path += g_ascii_isalnum(c) ? static_cast<char>(c) : '_';
    return path;
}

struct TrackMetadata {
    std::string id = noTrack, title, artist, album, artwork;
    int64_t durationMs = 0;
    int trackNumber = 0;
    bool operator==(const TrackMetadata&) const = default;

    GVariant* values() const
    {
        GVariantBuilder fields;
        g_variant_builder_init(&fields, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&fields, "{sv}", "mpris:trackid", g_variant_new_object_path(id.c_str()));
        if (id != noTrack) {
            g_variant_builder_add(&fields, "{sv}", "xesam:title", utf8String(title));
            GVariant* artists[] = {utf8String(artist)};
            g_variant_builder_add(&fields, "{sv}", "xesam:artist", g_variant_new_array(G_VARIANT_TYPE_STRING, artists, 1));
            g_variant_builder_add(&fields, "{sv}", "xesam:album", utf8String(album));
            g_variant_builder_add(&fields, "{sv}", "mpris:length", g_variant_new_int64(durationMs * 1000));
            if (trackNumber > 0)
                g_variant_builder_add(&fields, "{sv}", "xesam:trackNumber", g_variant_new_int32(trackNumber));
            if (!artwork.empty())
                g_variant_builder_add(&fields, "{sv}", "mpris:artUrl", g_variant_new_string(artwork.c_str()));
        }
        return g_variant_builder_end(&fields);
    }
};

struct PlayerState {
    TrackMetadata metadata;
    double volume = 0;
    int64_t positionMs = 0;
    int repeat = 0;
    bool shuffle = false, controls = false, playing = false, stopped = true;
    bool canPlay = false, canPause = false, canNext = false, canPrevious = false, canSeek = false;

    GVariant* property(std::string_view name) const
    {
        if (name == "Metadata") return metadata.values();
        if (name == "PlaybackStatus") return g_variant_new_string(playing ? "Playing" : stopped ? "Stopped" : "Paused");
        if (name == "LoopStatus") return g_variant_new_string(loopValues[repeat]);
        if (name == "Shuffle") return g_variant_new_boolean(shuffle);
        if (name == "Volume") return g_variant_new_double(volume);
        if (name == "Position") return g_variant_new_int64(positionMs * 1000);
        if (name == "CanControl") return g_variant_new_boolean(controls);
        if (name == "CanPlay") return g_variant_new_boolean(canPlay);
        if (name == "CanPause") return g_variant_new_boolean(canPause);
        if (name == "CanGoNext") return g_variant_new_boolean(canNext);
        if (name == "CanGoPrevious") return g_variant_new_boolean(canPrevious);
        if (name == "CanSeek") return g_variant_new_boolean(canSeek);
        if (name == "Rate" || name == "MinimumRate" || name == "MaximumRate") return g_variant_new_double(1.0);
        return nullptr;
    }
};
}

struct MprisPlayer::Impl {
    DeckUi& app;
    GMainContext* context = g_main_context_new();
    GDBusNodeInfo* interfaces = g_dbus_node_info_new_for_xml(interfaceXml, nullptr);
    GDBusConnection* bus = nullptr;
    guint owner = 0, rootId = 0, playerId = 0;
    PlayerState state;
    std::string stoppedTrack;
    std::string artworkKey, artworkUri;
    uint64_t artworkCacheRevision = 0;
    bool artworkPending = false, canControl = true;

    bool ready() const { return rootId && playerId; }

    explicit Impl(DeckUi& ui) : app(ui)
    {
        if (interfaces) {
            g_main_context_push_thread_default(context);
            owner = g_bus_own_name(G_BUS_TYPE_SESSION, playerName, G_BUS_NAME_OWNER_FLAGS_NONE,
                                   busAcquired, nullptr, nullptr, this, nullptr);
            g_main_context_pop_thread_default(context);
        }
    }

    ~Impl()
    {
        if (owner)
            g_bus_unown_name(owner);
        if (bus) {
            if (rootId)
                g_dbus_connection_unregister_object(bus, rootId);
            if (playerId)
                g_dbus_connection_unregister_object(bus, playerId);
            g_object_unref(bus);
        }
        if (interfaces)
            g_dbus_node_info_unref(interfaces);
        g_main_context_unref(context);
    }

    static void busAcquired(GDBusConnection* connection, const gchar*, gpointer data)
    {
        auto& self = *static_cast<Impl*>(data);
        static const GDBusInterfaceVTable vtable{call, get, set, {}};
        self.bus = G_DBUS_CONNECTION(g_object_ref(connection));
        self.rootId = g_dbus_connection_register_object(connection, playerPath, self.interfaces->interfaces[0],
                                                        &vtable, data, nullptr, nullptr);
        self.playerId = g_dbus_connection_register_object(connection, playerPath, self.interfaces->interfaces[1],
                                                          &vtable, data, nullptr, nullptr);
        if (!self.rootId || !self.playerId)
            SDL_Log("Could not export DeckDS playback controls on the session bus");
    }

    void sync(bool allowControls)
    {
        const auto playback = app.webPlayback();
        const auto* track = app.player.track();
        if (playback.playing || stoppedTrack != playback.trackId)
            stoppedTrack.clear();
        TrackMetadata metadata;
        if (track) {
            const auto revision = mediaCacheRevision();
            if (artworkKey != track->visualKey || artworkCacheRevision != revision) {
                artworkKey = track->visualKey;
                artworkCacheRevision = revision;
                artworkUri.clear();
                artworkPending = !artworkKey.empty();
            }
            if (artworkPending) {
                if (const auto file = cachedRemoteCover(track->visualKey, track->path)) {
                    artworkPending = false;
                    if (!file->empty()) {
                        const std::unique_ptr<char, decltype(&g_free)> uri(g_filename_to_uri(file->c_str(), nullptr, nullptr), g_free);
                        if (uri)
                            artworkUri = uri.get();
                    }
                }
            }
            metadata = {objectPath(track->id), std::string(track->title), std::string(track->artist),
                        std::string(track->album), artworkUri, playback.durationMs, track->number};
        }
        const bool controls = allowControls && playback.available;
        PlayerState next{
            .metadata = std::move(metadata),
            .volume = playback.muted ? 0.0 : playback.volume / 100.0,
            .positionMs = playback.positionMs,
            .repeat = std::clamp(app.player.repeat, 0, 2),
            .shuffle = app.player.shuffle,
            .controls = controls,
            .playing = playback.playing,
            .stopped = !track || !stoppedTrack.empty(),
            .canPlay = controls && playback.canPlay,
            .canPause = controls && track != nullptr,
            .canNext = controls && playback.canNext,
            .canPrevious = controls && playback.canPrevious,
            .canSeek = controls && playback.durationMs > 0
        };
        GVariantBuilder changed;
        g_variant_builder_init(&changed, G_VARIANT_TYPE_VARDICT);
        bool anyChanged = false;
        const auto add = [&](bool different, const char* property) {
            if (different) {
                g_variant_builder_add(&changed, "{sv}", property, next.property(property));
                anyChanged = true;
            }
        };
        add(next.metadata != state.metadata, "Metadata");
        add(next.playing != state.playing || next.stopped != state.stopped, "PlaybackStatus");
        add(next.volume != state.volume, "Volume");
        add(next.repeat != state.repeat, "LoopStatus");
        add(next.shuffle != state.shuffle, "Shuffle");
        add(next.controls != state.controls, "CanControl");
        add(next.canPlay != state.canPlay, "CanPlay");
        add(next.canPause != state.canPause, "CanPause");
        add(next.canNext != state.canNext, "CanGoNext");
        add(next.canPrevious != state.canPrevious, "CanGoPrevious");
        add(next.canSeek != state.canSeek, "CanSeek");
        state = std::move(next);
        if (anyChanged)
            g_dbus_connection_emit_signal(bus, nullptr, playerPath, "org.freedesktop.DBus.Properties",
                "PropertiesChanged", g_variant_new("(sa{sv}as)", playerInterface, &changed, nullptr), nullptr);
        else
            g_variant_builder_clear(&changed);
    }

    void update(bool allowControls)
    {
        if (!owner)
            return;
        canControl = allowControls;
        g_main_context_push_thread_default(context);
        for (int count = 0; count < 16 && g_main_context_iteration(context, false); ++count) {}
        g_main_context_pop_thread_default(context);
        if (bus && playerId)
            sync(allowControls);
    }

    static GVariant* get(GDBusConnection*, const gchar*, const gchar*, const gchar* interface,
                         const gchar* property, GError**, gpointer data)
    {
        const std::string_view name(property);
        if (std::string_view(interface) == playerInterface)
            return static_cast<Impl*>(data)->state.property(name);
        if (name == "Identity") return g_variant_new_string("DeckDS");
        if (name == "SupportedUriSchemes" || name == "SupportedMimeTypes") return g_variant_new_strv(nullptr, 0);
        return g_variant_new_boolean(false);
    }

    static gboolean set(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* property,
                         GVariant* value, GError** error, gpointer data)
    {
        auto& self = *static_cast<Impl*>(data);
        auto& app = self.app;
        if (!self.canControl || !app.webPlayback().available) {
            g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_NOT_SUPPORTED, "Playback controls are unavailable");
            return false;
        }
        const std::string_view name(property);
        if (name == "LoopStatus") {
            const auto loop = std::ranges::find(loopValues, std::string_view(g_variant_get_string(value, nullptr)));
            if (loop != loopValues.end()) {
                app.player.repeat = static_cast<int>(loop - loopValues.begin());
                return true;
            }
        } else if (name == "Shuffle") {
            if (app.player.shuffle != static_cast<bool>(g_variant_get_boolean(value)))
                app.player.toggleShuffle();
            return true;
        } else if (name == "Rate" && g_variant_get_double(value) == 1.0) {
            return true;
        } else if (name == "Volume" && std::isfinite(g_variant_get_double(value))) {
            const auto volume = std::llround(std::clamp(g_variant_get_double(value), 0.0, 1.0) * 100.0);
            app.applyWebPlayback({WebPlaybackCommand::Action::Volume, volume});
            return true;
        }
        g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "Unsupported playback property value");
        return false;
    }

    static void call(GDBusConnection*, const gchar*, const gchar*, const gchar* interface, const gchar* method,
                     GVariant* parameters, GDBusMethodInvocation* invocation, gpointer data)
    {
        auto& self = *static_cast<Impl*>(data);
        auto& app = self.app;
        const auto playback = app.webPlayback();
        const std::string_view name(method);
        if (std::string_view(interface) != playerInterface || name == "OpenUri" ||
            !self.canControl || !playback.available) {
            g_dbus_method_invocation_return_error_literal(invocation, G_DBUS_ERROR, G_DBUS_ERROR_NOT_SUPPORTED,
                                                         "Playback command is unavailable");
            return;
        }
        using Action = WebPlaybackCommand::Action;
        const auto skip = [&](Action action) {
            app.applyWebPlayback({action});
            if (!playback.playing)
                app.applyWebPlayback({Action::Pause});
        };
        const auto seek = [&](int64_t targetMs) {
            app.applyWebPlayback({Action::Seek, targetMs, playback.trackId});
            g_dbus_connection_emit_signal(self.bus, nullptr, playerPath, playerInterface, "Seeked",
                g_variant_new("(x)", app.webPlayback().positionMs * 1000), nullptr);
        };
        if (name == "Play" || name == "Pause" || name == "PlayPause") {
            const bool play = name == "Play" || (name == "PlayPause" && !playback.playing);
            app.applyWebPlayback({play ? Action::Play : Action::Pause});
        } else if (name == "Next" && playback.canNext) {
            skip(Action::Next);
        } else if (name == "Previous" && playback.canPrevious) {
            skip(Action::Previous);
        } else if (name == "Stop") {
            app.applyWebPlayback({Action::Pause});
            if (!playback.trackId.empty()) {
                self.stoppedTrack = playback.trackId;
                seek(0);
            }
        } else if (name == "Seek" && playback.durationMs > 0) {
            gint64 offset = 0;
            g_variant_get(parameters, "(x)", &offset);
            const int64_t target = playback.positionMs + offset / 1000;
            if (target >= playback.durationMs && playback.canNext)
                skip(Action::Next);
            else
                seek(std::clamp<int64_t>(target, 0, playback.durationMs - 1));
        } else if (name == "SetPosition" && playback.durationMs > 0) {
            const char* trackId = nullptr;
            gint64 position = 0;
            g_variant_get(parameters, "(&ox)", &trackId, &position);
            if (objectPath(playback.trackId) == trackId && position >= 0 && position / 1000 < playback.durationMs)
                seek(position / 1000);
        }
        g_dbus_method_invocation_return_value(invocation, nullptr);
    }
};

#else
struct MprisPlayer::Impl {
    explicit Impl(DeckUi&) {}
    void update(bool) {}
    bool ready() const { return false; }
};
#endif

MprisPlayer::MprisPlayer(DeckUi& app) : impl(std::make_unique<Impl>(app)) {}
MprisPlayer::~MprisPlayer() = default;
void MprisPlayer::update(bool canControl) { impl->update(canControl); }
bool MprisPlayer::ready() const { return impl->ready(); }

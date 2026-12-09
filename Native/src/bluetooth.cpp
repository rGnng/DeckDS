#include "bluetooth.hpp"

#include <algorithm>
#include <utility>

namespace {
void keepAccessoryDetails(const BluetoothPairing::Device& previous, BluetoothPairing::Device& current)
{
    if (!previous.connected || !current.connected || !previous.airPods || !current.airPods)
        return;
    if (!current.airPods->noise)
        current.airPods->noise = previous.airPods->noise;
    if (!current.airPods->info)
        current.airPods->info = previous.airPods->info;
}

void mergeDevice(std::vector<BluetoothPairing::Device>& devices, BluetoothPairing::Device device)
{
    const auto existing = std::ranges::find(devices, device.id, &BluetoothPairing::Device::id);
    if (existing == devices.end())
        devices.push_back(std::move(device));
    else {
        keepAccessoryDetails(*existing, device);
        *existing = std::move(device);
    }
}
}

namespace {
constexpr std::string_view demoHeadphones = "demo-headphones";
constexpr std::string_view demoSpeaker = "demo-speaker";
constexpr auto headphonesName = "Demo Headphones";
constexpr auto speakerName = "Demo Speaker";
constexpr std::string_view demoAirPodsId = "demo-audio-1";

void setDemoAirPodsReadings(BluetoothPairing::Device& device)
{
    using Battery = BluetoothPairing::BatteryReading;
    device.batteryPercent = 65;
    device.airPods = BluetoothPairing::AirPodsStatus{Battery{72, false}, Battery{65, false}, std::nullopt,
                                                   BluetoothPairing::NoiseMode::Cancellation,
                                                   BluetoothPairing::AirPodsInfo{"A3048", "7A305", "DEMO123456"}};
}
}

#if defined(DECKDS_BLUEZ)
#include <gio/gio.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <future>
#include <mutex>
#include <span>
#include <optional>
#include <thread>

namespace {
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
using Connection = std::unique_ptr<GDBusConnection, decltype(&g_object_unref)>;
using Cancellable = std::unique_ptr<GCancellable, decltype(&g_object_unref)>;
constexpr auto adapterInterface = "org.bluez.Adapter1";
constexpr auto deviceInterface = "org.bluez.Device1";
constexpr auto objectManager = "org.freedesktop.DBus.ObjectManager";
constexpr auto stereoSink = "0000110b-0000-1000-8000-00805f9b34fb";
constexpr auto stereoSource = "0000110a-0000-1000-8000-00805f9b34fb";
constexpr double batteryRefreshInterval = 60;

constexpr std::array<guint8, 6> airPodsBatteryHeader{0x04, 0, 0x04, 0, 0x04, 0};
constexpr std::array<guint8, 7> airPodsNoiseHeader{0x04, 0, 0x04, 0, 0x09, 0, 0x0d};
constexpr std::array<guint8, 6> airPodsInfoHeader{0x04, 0, 0x04, 0, 0x1d, 0};
using AirPodsStatus = BluetoothPairing::AirPodsStatus;
using NoiseMode = BluetoothPairing::NoiseMode;

bool startsWith(std::span<const guint8> packet, std::span<const guint8> prefix)
{
    return packet.size() >= prefix.size() && std::ranges::equal(packet.first(prefix.size()), prefix);
}

bool readBatteryPacket(std::span<const guint8> packet, AirPodsStatus& result)
{
    constexpr size_t countOffset = airPodsBatteryHeader.size();
    constexpr size_t entriesOffset = countOffset + 1;
    constexpr size_t entrySize = 5;
    if (!startsWith(packet, airPodsBatteryHeader) || packet.size() < entriesOffset ||
        packet[countOffset] > (packet.size() - entriesOffset) / entrySize)
        return false;

    result.left.reset();
    result.right.reset();
    result.headset.reset();
    for (size_t i = 0; i < packet[countOffset]; ++i) {
        const auto entry = packet.subspan(entriesOffset + i * entrySize, entrySize);
        const auto component = entry[0];
        const auto status = entry[3];
        if (status < 1 || status > 3 || entry[2] > 100)
            continue;
        const BluetoothPairing::BatteryReading reading{entry[2], status == 1};
        switch (component) {
        case 1: result.headset = reading; break;
        case 2: result.right = reading; break;
        case 4: result.left = reading; break;
        }
    }
    return true;
}

std::optional<BluetoothPairing::AirPodsInfo> readAirPodsInfo(std::span<const guint8> packet)
{
    constexpr auto fieldsOffset = airPodsInfoHeader.size() + 5;
    if (packet.size() <= fieldsOffset || !startsWith(packet, airPodsInfoHeader))
        return std::nullopt;

    // Use the model, serial and firmware fields from the accessory metadata.
    auto fields = packet.subspan(fieldsOffset);
    std::array<std::string_view, 5> values;
    for (auto& value : values) {
        const auto end = std::ranges::find(fields, 0);
        if (end == fields.end())
            return std::nullopt;
        const auto size = static_cast<size_t>(end - fields.begin());
        if (size != 0 && size <= 248 && std::ranges::none_of(fields.first(size), [](guint8 byte) {
                return byte < 32 || byte == 127;
            }) && g_utf8_validate(reinterpret_cast<const char*>(fields.data()), static_cast<gssize>(size), nullptr))
            value = std::string_view(reinterpret_cast<const char*>(fields.data()), size);
        fields = fields.subspan(size + 1);
    }
    // Calvados documents the reported metadata for these firmware releases.
    using FirmwareVersion = std::pair<std::string_view, std::string_view>;
    constexpr FirmwareVersion firmwareVersions[]{
        {"90.3431000025000000.6807", "9A348"},
        {"91.3431046004000000.29", "9B47"},
    };
    const auto version = std::ranges::find(firmwareVersions, values[4], &FirmwareVersion::first);
    const auto displayVersion = version != std::end(firmwareVersions) ? version->second : values[4];
    return BluetoothPairing::AirPodsInfo{std::string(values[1]), std::string(displayVersion), std::string(values[3])};
}

bool hasAirPodsAccessory(GVariant* device)
{
    constexpr std::string_view accessoryUuid = "74ec2172-0bad-4d01-8f77-997b2be0722a";
    const Variant uuids(g_variant_lookup_value(device, "UUIDs", G_VARIANT_TYPE_STRING_ARRAY), g_variant_unref);
    if (!uuids)
        return false;
    GVariantIter iter;
    g_variant_iter_init(&iter, uuids.get());
    const char* uuid = nullptr;
    while (g_variant_iter_next(&iter, "&s", &uuid) && uuid != accessoryUuid) {}
    return uuid && uuid == accessoryUuid;
}

std::optional<AirPodsStatus> readAirPods(GVariant* device, GCancellable* cancel,
                                      std::optional<NoiseMode> requested = std::nullopt)
{
    const char* address = nullptr;
    if (!g_variant_lookup(device, "Address", "&s", &address) || g_cancellable_is_cancelled(cancel))
        return std::nullopt;

    // Linux's sockaddr_l2 layout for a BR/EDR socket.
    struct L2capAddress {
        sa_family_t family = AF_BLUETOOTH;
        guint16 psm = GUINT16_TO_LE(0x1001);
        guint8 address[6]{};
        guint16 cid = 0;
        guint8 addressType = 0;
    } remote;
    static_assert(sizeof(L2capAddress) == 14);
    auto& bytes = remote.address;
    if (std::sscanf(address, "%2hhx:%2hhx:%2hhx:%2hhx:%2hhx:%2hhx",
                    &bytes[5], &bytes[4], &bytes[3], &bytes[2], &bytes[1], &bytes[0]) != 6)
        return std::nullopt;

    constexpr int l2capProtocol = 0;
    const int fd = socket(AF_BLUETOOTH, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, l2capProtocol);
    if (fd < 0)
        return std::nullopt;
    struct SocketCloser {
        int fd;
        ~SocketCloser() { close(fd); }
    } socketCloser{fd};
    GPollFD cancelled{};
    if (!g_cancellable_make_pollfd(cancel, &cancelled))
        return std::nullopt;
    struct CancelFdRelease {
        GCancellable* cancel;
        ~CancelFdRelease() { g_cancellable_release_fd(cancel); }
    } cancelFdRelease{cancel};
    using Clock = std::chrono::steady_clock;
    auto deadline = Clock::now() + std::chrono::seconds(4);
    const auto wait = [&](gushort events) {
        for (;;) {
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
            if (remaining <= 0)
                return false;
            GPollFD pollFds[]{{fd, events, 0}, cancelled};
            const int ready = g_poll(pollFds, 2, static_cast<int>(remaining));
            if (ready < 0 && errno == EINTR)
                continue;
            return ready > 0 && !pollFds[1].revents && (pollFds[0].revents & events);
        }
    };
    if (connect(fd, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) != 0) {
        int error = 0;
        socklen_t size = sizeof(error);
        if (errno != EINPROGRESS || !wait(G_IO_OUT) ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error != 0)
            return std::nullopt;
    }

    // Accessory handshake and battery notifications are documented by LibrePods.
    constexpr std::array<guint8, 16> hello{0, 0, 4, 0, 1, 0, 2};
    constexpr std::array<guint8, 14> features{4, 0, 4, 0, 0x4d, 0, 0xd7};
    constexpr std::array<guint8, 10> subscribe{4, 0, 4, 0, 0x0f, 0, 0xff, 0xff, 0xff, 0xff};
    constexpr std::array<guint8, 4> helloAck{1, 0, 4, 0};
    constexpr std::array<guint8, 6> featuresAck{4, 0, 4, 0, 0x2b, 0};
    const auto sendPacket = [&](std::span<const guint8> packet) {
        return wait(G_IO_OUT) && send(fd, packet.data(), packet.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(packet.size());
    };
    if (!sendPacket(hello))
        return std::nullopt;
    std::array<guint8, 2048> buffer{};
    AirPodsStatus result;
    bool hasBattery = false, commandSent = false;
    while (wait(G_IO_IN)) {
        const auto received = recv(fd, buffer.data(), buffer.size(), 0);
        if (received <= 0)
            break;
        const auto packet = std::span(buffer).first(static_cast<size_t>(received));
        if (startsWith(packet, helloAck)) {
            if (!sendPacket(features))
                break;
        } else if (startsWith(packet, featuresAck)) {
            if (!sendPacket(subscribe))
                break;
            if (requested && !commandSent) {
                const std::array<guint8, 11> command{4, 0, 4, 0, 9, 0, 0x0d,
                                                     static_cast<guint8>(*requested), 0, 0, 0};
                if (!sendPacket(command))
                    break;
                commandSent = true;
            }
        } else if (packet.size() == 11 && startsWith(packet, airPodsNoiseHeader)) {
            const auto mode = packet[airPodsNoiseHeader.size()];
            if (mode >= static_cast<guint8>(NoiseMode::Off) && mode <= static_cast<guint8>(NoiseMode::Adaptive)) {
                result.noise = static_cast<NoiseMode>(mode);
                if (requested && commandSent && result.noise == requested)
                    return result;
            }
        } else if (startsWith(packet, airPodsInfoHeader)) {
            if (auto info = readAirPodsInfo(packet))
                result.info = std::move(info);
        } else if (readBatteryPacket(packet, result) && !hasBattery &&
                   (result.left || result.right || result.headset)) {
            hasBattery = true;
            if (!requested)
                deadline = std::min(deadline, Clock::now() + std::chrono::milliseconds(650));
        }
        if (!requested && hasBattery && result.noise && result.info)
            break;
    }
    return hasBattery || result.noise || result.info ? std::optional(std::move(result)) : std::nullopt;
}

Variant call(GDBusConnection* bus, const char* path, const char* interface, const char* method,
             GCancellable* cancel, int timeout = 2500, GVariant* args = nullptr)
{
    return {g_dbus_connection_call_sync(bus, "org.bluez", path, interface, method, args,
                                        nullptr, G_DBUS_CALL_FLAGS_NONE, timeout, cancel, nullptr),
            g_variant_unref};
}

bool pairAudioDevice(GDBusConnection* bus, const char* device, GCancellable* cancel)
{
    constexpr auto agentPath = "/org/deckds/PairingAgent";
    constexpr auto agentManager = "org.bluez.AgentManager1";
    constexpr auto agentXml = R"(
        <node><interface name="org.bluez.Agent1">
            <method name="Release"/>
            <method name="Cancel"/>
            <method name="RequestAuthorization"><arg type="o" direction="in"/></method>
        </interface></node>)";
    const GDBusInterfaceVTable handler{
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* method,
           GVariant* args, GDBusMethodInvocation* invocation, gpointer target) {
            if (std::string_view(method) == "RequestAuthorization") {
                const char* path = nullptr;
                g_variant_get(args, "(&o)", &path);
                if (std::string_view(path) != static_cast<const char*>(target)) {
                    g_dbus_method_invocation_return_dbus_error(invocation, "org.bluez.Error.Rejected", "Device not selected");
                    return;
                }
            }
            g_dbus_method_invocation_return_value(invocation, nullptr);
        }, nullptr, nullptr, {}
    };
    const std::unique_ptr<GMainContext, decltype(&g_main_context_unref)> context(g_main_context_new(), g_main_context_unref);
    const std::unique_ptr<GDBusNodeInfo, decltype(&g_dbus_node_info_unref)> node(
        g_dbus_node_info_new_for_xml(agentXml, nullptr), g_dbus_node_info_unref);
    g_main_context_push_thread_default(context.get());
    const guint agent = g_dbus_connection_register_object(bus, agentPath, node->interfaces[0], &handler,
                                                           const_cast<char*>(device), nullptr, nullptr);
    const bool registered = agent && static_cast<bool>(call(bus, "/org/bluez", agentManager, "RegisterAgent",
                                             cancel, 2500, g_variant_new("(os)", agentPath, "NoInputNoOutput")));
    bool paired = false;
    if (registered) {
        std::optional<bool> result;
        g_dbus_connection_call(bus, "org.bluez", device, deviceInterface, "Pair", nullptr, nullptr,
                               G_DBUS_CALL_FLAGS_NONE, 30000, cancel,
                               [](GObject* connection, GAsyncResult* response, gpointer state) {
            GError* error = nullptr;
            const Variant reply(g_dbus_connection_call_finish(G_DBUS_CONNECTION(connection), response, &error), g_variant_unref);
            const std::unique_ptr<gchar, decltype(&g_free)> name(error ? g_dbus_error_get_remote_error(error) : nullptr, g_free);
            *static_cast<std::optional<bool>*>(state) = reply || (name && std::string_view(name.get()) == "org.bluez.Error.AlreadyExists");
            g_clear_error(&error);
        }, &result);
        while (!result)
            g_main_context_iteration(context.get(), true);
        paired = *result;
        if (!paired)
            call(bus, device, deviceInterface, "CancelPairing", nullptr, 300);
        call(bus, "/org/bluez", agentManager, "UnregisterAgent", nullptr, 300, g_variant_new("(o)", agentPath));
    }
    if (agent)
        g_dbus_connection_unregister_object(bus, agent);
    g_main_context_pop_thread_default(context.get());
    return paired;
}

Variant managedObjects(GDBusConnection* bus, GCancellable* cancel)
{
    const auto reply = call(bus, "/", objectManager, "GetManagedObjects", cancel);
    return {reply ? g_variant_get_child_value(reply.get(), 0) : nullptr, g_variant_unref};
}

Variant deviceProperty(GDBusConnection* bus, const char* device, const char* name, GCancellable* cancel)
{
    const auto reply = call(bus, device, "org.freedesktop.DBus.Properties", "Get", cancel, 2500,
                            g_variant_new("(ss)", deviceInterface, name));
    if (!reply || !g_variant_is_of_type(reply.get(), G_VARIANT_TYPE("(v)")))
        return {nullptr, g_variant_unref};
    const Variant value(g_variant_get_child_value(reply.get(), 0), g_variant_unref);
    return {g_variant_get_variant(value.get()), g_variant_unref};
}

bool hasStereoTransport(GDBusConnection* bus, std::string_view device, GCancellable* cancel)
{
    const auto objects = managedObjects(bus, cancel);
    if (!objects)
        return false;
    GVariantIter entries;
    g_variant_iter_init(&entries, objects.get());
    const char* path = nullptr;
    GVariant* interfaces = nullptr;
    while (g_variant_iter_next(&entries, "{&o@a{sa{sv}}}", &path, &interfaces)) {
        const Variant values(interfaces, g_variant_unref);
        const Variant transport(g_variant_lookup_value(values.get(), "org.bluez.MediaTransport1", G_VARIANT_TYPE_VARDICT),
                                g_variant_unref);
        const char* target = nullptr;
        const char* uuid = nullptr;
        if (transport && g_variant_lookup(transport.get(), "Device", "&o", &target) && device == target &&
            g_variant_lookup(transport.get(), "UUID", "&s", &uuid) &&
            (std::string_view(uuid) == stereoSink || std::string_view(uuid) == stereoSource))
            return true;
    }
    return false;
}

bool connectAudioDevice(GDBusConnection* bus, const char* device, GCancellable* cancel)
{
    const auto profiles = deviceProperty(bus, device, "UUIDs", cancel);
    if (profiles && g_variant_is_of_type(profiles.get(), G_VARIANT_TYPE_STRING_ARRAY)) {
        GVariantIter values;
        g_variant_iter_init(&values, profiles.get());
        const char* uuid = nullptr;
        while (g_variant_iter_next(&values, "&s", &uuid)) {
            if (std::string_view(uuid) == stereoSink) {
                // Music playback only needs the remote A2DP sink profile.
                return call(bus, device, deviceInterface, "ConnectProfile", cancel, 15000,
                            g_variant_new("(s)", stereoSink)) || hasStereoTransport(bus, device, cancel);
            }
        }
    }
    if (call(bus, device, deviceInterface, "Connect", cancel, 15000))
        return true;
    const auto connected = deviceProperty(bus, device, "Connected", cancel);
    return connected && g_variant_is_of_type(connected.get(), G_VARIANT_TYPE_BOOLEAN) &&
           g_variant_get_boolean(connected.get());
}

std::string poweredAdapter(GVariant* objects)
{
    if (!objects)
        return {};
    GVariantIter entries;
    g_variant_iter_init(&entries, objects);
    const char* path = nullptr;
    GVariant* interfaces = nullptr;
    while (g_variant_iter_next(&entries, "{&o@a{sa{sv}}}", &path, &interfaces)) {
        const Variant values(interfaces, g_variant_unref);
        const Variant adapter(g_variant_lookup_value(values.get(), adapterInterface, G_VARIANT_TYPE_VARDICT),
                              g_variant_unref);
        gboolean powered = false;
        if (adapter && g_variant_lookup(adapter.get(), "Powered", "b", &powered) && powered)
            return path;
    }
    return {};
}

std::vector<BluetoothPairing::Device> audioDevices(GVariant* objects, const std::string& adapter,
                                                  bool pairedOnly = false, GCancellable* batteryRead = nullptr)
{
    std::vector<BluetoothPairing::Device> devices;
    if (!objects)
        return devices;
    GVariantIter entries;
    g_variant_iter_init(&entries, objects);
    const char* path = nullptr;
    GVariant* interfaces = nullptr;
    while (g_variant_iter_next(&entries, "{&o@a{sa{sv}}}", &path, &interfaces)) {
        const Variant values(interfaces, g_variant_unref);
        if (!std::string_view(path).starts_with(adapter + "/"))
            continue;
        const Variant device(g_variant_lookup_value(values.get(), deviceInterface, G_VARIANT_TYPE_VARDICT),
                             g_variant_unref);
        if (!device)
            continue;
        gboolean paired = false;
        g_variant_lookup(device.get(), "Paired", "b", &paired);
        gboolean connected = false;
        g_variant_lookup(device.get(), "Connected", "b", &connected);
        gint16 rssi = 0;
        if (!paired && (pairedOnly || (!connected && !g_variant_lookup(device.get(), "RSSI", "n", &rssi))))
            continue;

        const char* icon = "";
        guint32 deviceClass = 0;
        const char* name = "";
        g_variant_lookup(device.get(), "Icon", "&s", &icon);
        g_variant_lookup(device.get(), "Class", "u", &deviceClass);
        g_variant_lookup(device.get(), "Alias", "&s", &name);
        if (*name && (std::string_view(icon).starts_with("audio-") || (deviceClass & 0x1f00) == 0x0400)) {
            auto& audio = devices.emplace_back(path, name, paired != FALSE, connected != FALSE);
            if (connected) {
                const Variant battery(g_variant_lookup_value(values.get(), "org.bluez.Battery1", G_VARIANT_TYPE_VARDICT),
                                      g_variant_unref);
                guchar percent = 0;
                if (battery && g_variant_lookup(battery.get(), "Percentage", "y", &percent) && percent <= 100)
                    audio.batteryPercent = percent;
                if (paired && hasAirPodsAccessory(device.get())) {
                    audio.airPods.emplace();
                    if (batteryRead) {
                        if (const auto readings = readAirPods(device.get(), batteryRead))
                            audio.airPods = readings;
                    }
                    std::optional<int> lowest;
                    for (const auto& reading : {audio.airPods->left, audio.airPods->right, audio.airPods->headset}) {
                        if (reading)
                            lowest = std::min(lowest.value_or(100), reading->percent);
                    }
                    if (lowest)
                        audio.batteryPercent = lowest;
                }
            }
        }
    }
    std::ranges::sort(devices, {}, &BluetoothPairing::Device::name);
    return devices;
}

bool disconnectAudioDevices(GDBusConnection* bus, GCancellable* cancel, std::string_view keep = {})
{
    const auto objects = managedObjects(bus, cancel);
    if (!objects)
        return false;
    const auto adapter = poweredAdapter(objects.get());
    if (adapter.empty())
        return true;
    bool disconnected = true;
    for (const auto& device : audioDevices(objects.get(), adapter)) {
        if (device.connected && device.id != keep &&
            !call(bus, device.id.c_str(), deviceInterface, "Disconnect", cancel, 2500))
            disconnected = false;
    }
    return disconnected;
}
}
#endif

struct BluetoothPairing::Operation {
#if defined(DECKDS_BLUEZ)
    enum class Kind { ListPaired, Scan, Connect, Disconnect, Remove, Noise };
    struct Result {
        State state;
        bool paired = false;
        std::optional<std::vector<Device>> pairedDevices{};
        std::optional<NoiseMode> noise{};
    };
    std::future<Result> result;
    std::mutex discoveryMutex;
    std::vector<Device> discoveries;
    std::jthread worker;

    std::vector<Device> takeDiscoveries()
    {
        const std::lock_guard lock(discoveryMutex);
        return std::exchange(discoveries, {});
    }

    explicit Operation(Kind kind = Kind::Scan, Device target = {}, std::optional<NoiseMode> mode = std::nullopt)
    {
        std::promise<Result> reply;
        result = reply.get_future();
        worker = std::jthread([this, kind, target = std::move(target), mode, reply = std::move(reply)](std::stop_token stop) mutable {
            const Cancellable cancel(g_cancellable_new(), g_object_unref);
            const std::stop_callback onStop(stop, [&] { g_cancellable_cancel(cancel.get()); });
            std::unique_ptr<gchar, decltype(&g_free)> address(
                g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SYSTEM, cancel.get(), nullptr), g_free);
            const Connection bus(address ? g_dbus_connection_new_for_address_sync(
                address.get(), static_cast<GDBusConnectionFlags>(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION), nullptr, cancel.get(), nullptr) : nullptr,
                g_object_unref);
            if (!bus) {
                reply.set_value({kind == Kind::ListPaired ? State::Idle :
                                 kind == Kind::Connect ? State::Failed :
                                 kind == Kind::Noise ? State::NoiseFailed :
                                 kind == Kind::Disconnect ? State::DisconnectFailed :
                                 kind == Kind::Remove ? State::UnpairFailed : State::Unavailable});
                return;
            }
            if (kind == Kind::Noise) {
                const auto response = call(bus.get(), target.id.c_str(), "org.freedesktop.DBus.Properties",
                                           "GetAll", cancel.get(), 2500, g_variant_new("(s)", deviceInterface));
                const Variant props(response ? g_variant_get_child_value(response.get(), 0) : nullptr, g_variant_unref);
                gboolean active = false;
                const auto readings = props && g_variant_lookup(props.get(), "Connected", "b", &active) &&
                    active && hasAirPodsAccessory(props.get()) ? readAirPods(props.get(), cancel.get(), mode) : std::nullopt;
                Result changed{readings && readings->noise == mode ? State::Idle : State::NoiseFailed};
                if (readings)
                    changed.noise = readings->noise;
                reply.set_value(std::move(changed));
                return;
            }
            if (kind == Kind::Remove) {
                const auto adapter = target.id.substr(0, target.id.rfind('/'));
                const bool removed = static_cast<bool>(call(bus.get(), adapter.c_str(), adapterInterface, "RemoveDevice",
                                                           cancel.get(), 2500, g_variant_new("(o)", target.id.c_str())));
                reply.set_value({removed ? State::Removed : State::UnpairFailed});
                return;
            }
            if (kind == Kind::Connect) {
                const char* path = target.id.c_str();
                const bool paired = target.paired || pairAudioDevice(bus.get(), path, cancel.get());
                if (paired) {
                    // An explicitly selected audio device can reconnect without a pairing agent.
                    call(bus.get(), path, "org.freedesktop.DBus.Properties", "Set", cancel.get(), 2500,
                         g_variant_new("(ssv)", deviceInterface, "Trusted", g_variant_new_boolean(true)));
                }
                const bool connected = paired && connectAudioDevice(bus.get(), path, cancel.get());
                // nibOS prefers a connected Bluetooth sink over either built-in output.
                const bool selected = connected && disconnectAudioDevices(bus.get(), cancel.get(), target.id);
                reply.set_value({selected ? State::Connected : State::Failed, paired});
                return;
            }
            if (kind == Kind::Disconnect) {
                const bool disconnected = disconnectAudioDevices(bus.get(), cancel.get());
                reply.set_value({disconnected ? State::Disconnected : State::DisconnectFailed});
                return;
            }

            const auto initial = managedObjects(bus.get(), cancel.get());
            const auto adapter = poweredAdapter(initial.get());
            if (kind == Kind::ListPaired) {
                Result listed{State::Idle};
                if (initial) {
                    listed.pairedDevices = adapter.empty() ? std::vector<Device>{} :
                        audioDevices(initial.get(), adapter, true, cancel.get());
                }
                reply.set_value(std::move(listed));
                return;
            }
            const auto publish = [&](std::vector<Device> devices) {
                const std::lock_guard lock(discoveryMutex);
                for (auto& device : devices)
                    mergeDevice(discoveries, std::move(device));
            };
            if (!adapter.empty())
                publish(audioDevices(initial.get(), adapter, true));
            if (adapter.empty() || !call(bus.get(), adapter.c_str(), adapterInterface, "StartDiscovery", cancel.get())) {
                reply.set_value({State::Unavailable});
                return;
            }
            using namespace std::chrono_literals;
            // Mixed discovery may spend about five seconds on LE before a Classic inquiry.
            const auto deadline = std::chrono::steady_clock::now() + 15s;
            bool refreshed = false;
            for (int i = 0; !stop.stop_requested() && std::chrono::steady_clock::now() < deadline; ++i) {
                if (i % 3 == 0) {
                    const auto objects = managedObjects(bus.get(), cancel.get());
                    if (objects) {
                        publish(audioDevices(objects.get(), adapter));
                        refreshed = true;
                    }
                }
                std::this_thread::sleep_for(100ms);
            }
            call(bus.get(), adapter.c_str(), adapterInterface, "StopDiscovery", nullptr, 300);
            reply.set_value({refreshed ? State::Ready : State::Unavailable});
        });
    }
#endif
};

BluetoothPairing::BluetoothPairing()
{
#if defined(__APPLE__)
    demo = true;
#endif
}
BluetoothPairing::~BluetoothPairing() = default;

bool BluetoothPairing::supported() const
{
#if defined(DECKDS_BLUEZ)
    return true;
#else
    return demo;
#endif
}

void BluetoothPairing::useDemoDevices()
{
    demo = true;
    constexpr std::string_view names[]{
        "AirPods Pro", "Bose QuietComfort", "Pocket Earbuds", "Desk Speaker",
        "Travel Headphones", "Kitchen Speaker", "Bedroom Speaker", "Workshop Radio",
        "Portable Speaker", "Wireless Over-Ear Headphones with Active Noise Cancellation",
    };
    found.clear();
    for (const auto name : names)
        found.push_back({"demo-audio-" + std::to_string(found.size() + 1), std::string(name), true});
    found.front().connected = true;
    setDemoAirPodsReadings(found.front());
    connected = found.front();
}

void BluetoothPairing::refreshPaired()
{
    if (busy())
        return;
    cancel();
    std::erase_if(found, [](const Device& device) { return !device.paired; });
#if defined(DECKDS_BLUEZ)
    if (!demo)
        operation = std::make_unique<Operation>(Operation::Kind::ListPaired);
#endif
}

void BluetoothPairing::scan()
{
    if (busy())
        return;
    cancel();
    if (demo) {
        status = State::Searching;
        demoTime = .8;
        return;
    }
#if defined(DECKDS_BLUEZ)
    status = State::Searching;
    operation = std::make_unique<Operation>();
#else
    status = State::Unavailable;
#endif
}

void BluetoothPairing::pair(int index)
{
    if (busy() || index < 0 || index >= static_cast<int>(found.size()))
        return;
    cancel();
    pending = found[index];
    status = State::Pairing;
    if (demo) {
        demoTime = .7;
        return;
    }
#if defined(DECKDS_BLUEZ)
    operation = std::make_unique<Operation>(Operation::Kind::Connect, pending);
#endif
}

void BluetoothPairing::unpair(int index)
{
    if (busy() || index < 0 || index >= static_cast<int>(found.size()) || !found[index].paired)
        return;
    cancel();
    pending = found[index];
    status = State::Unpairing;
    if (demo) {
        demoTime = .25;
        return;
    }
#if defined(DECKDS_BLUEZ)
    operation = std::make_unique<Operation>(Operation::Kind::Remove, pending);
#endif
}

void BluetoothPairing::setNoiseMode(const Device& device, NoiseMode mode)
{
    if (busy() || !device.connected || !device.airPods || !device.airPods->noise || device.airPods->noise == mode)
        return;
    const auto selected = std::ranges::find(found, device.id, &Device::id);
    if (selected == found.end())
        return;
    if (demo) {
        selected->airPods->noise = mode;
        return;
    }
#if defined(DECKDS_BLUEZ)
    const auto target = *selected;
    cancel();
    pending = target;
    status = State::SettingNoise;
    operation = std::make_unique<Operation>(Operation::Kind::Noise, pending, mode);
#endif
}

void BluetoothPairing::disconnectAudio()
{
    if (!supported() || busy())
        return;
    cancel();
    pending = {};
    status = State::Disconnecting;
    if (demo) {
        demoTime = .25;
        return;
    }
#if defined(DECKDS_BLUEZ)
    operation = std::make_unique<Operation>(Operation::Kind::Disconnect);
#endif
}

void BluetoothPairing::cancel()
{
    if (status == State::Unpairing || status == State::Disconnecting || status == State::SettingNoise)
        return;
    operation.reset();
    readingBatteries = false;
    status = State::Idle;
    demoTime = 0;
}

void BluetoothPairing::update(double dt)
{
    if (demo) {
        if (demoTime <= 0)
            return;
        demoTime = std::max(0.0, demoTime - dt);
        if (status == State::Searching) {
            if (demoTime <= .6 && std::ranges::find(found, demoHeadphones, &Device::id) == found.end())
                found.push_back({std::string(demoHeadphones), headphonesName});
            if (demoTime <= .3 && std::ranges::find(found, demoSpeaker, &Device::id) == found.end())
                found.push_back({std::string(demoSpeaker), speakerName});
            if (demoTime == 0)
                status = State::Ready;
        } else if (status == State::Pairing && demoTime == 0) {
            status = State::Connected;
        } else if (status == State::Disconnecting && demoTime == 0) {
            status = State::Disconnected;
        } else if (status == State::Unpairing && demoTime == 0) {
            status = State::Removed;
        }
    } else {
#if defined(DECKDS_BLUEZ)
        if (!connected.id.empty() && !busy()) {
            batteryRefreshTime = std::max(0.0, batteryRefreshTime - dt);
            if (!operation && batteryRefreshTime == 0) {
                // Refresh connected accessories without starting radio discovery.
                operation = std::make_unique<Operation>(Operation::Kind::ListPaired);
                readingBatteries = true;
                batteryRefreshTime = batteryRefreshInterval;
            }
        }
        if (!operation)
            return;
        const bool ready = operation->result.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        for (auto& device : operation->takeDiscoveries()) {
            if (device.connected && (connected.id.empty() || connected.id == device.id))
                connected = device;
            else if (connected.id == device.id)
                connected = {};
            mergeDevice(found, std::move(device));
        }
        if (!ready)
            return;
        auto result = operation->result.get();
        operation.reset();
        if (std::exchange(readingBatteries, false)) {
            if (result.pairedDevices) {
                for (auto& device : found) {
                    const auto snapshot = std::ranges::find(*result.pairedDevices, device.id, &Device::id);
                    if (snapshot != result.pairedDevices->end()) {
                        keepAccessoryDetails(device, *snapshot);
                        device.batteryPercent = snapshot->batteryPercent;
                        device.airPods = snapshot->airPods;
                    } else {
                        device.batteryPercent.reset();
                        device.airPods.reset();
                    }
                }
            }
            return;
        }
        status = result.state;
        if (result.noise) {
            const auto target = std::ranges::find(found, pending.id, &Device::id);
            if (target != found.end() && target->connected && target->airPods)
                target->airPods->noise = result.noise;
        }
        if (result.pairedDevices) {
            for (auto& device : *result.pairedDevices) {
                const auto previous = std::ranges::find(found, device.id, &Device::id);
                if (previous != found.end())
                    keepAccessoryDetails(*previous, device);
            }
            found = std::move(*result.pairedDevices);
            const auto active = std::ranges::find_if(found, [&](const Device& device) {
                return device.connected && device.id == connected.id;
            });
            const auto selected = active != found.end() ? active : std::ranges::find(found, true, &Device::connected);
            connected = selected != found.end() ? *selected : Device{};
            batteryRefreshTime = batteryRefreshInterval;
        }
        if (result.paired) {
            pending.paired = true;
            mergeDevice(found, pending);
        }
#endif
    }
    if (status == State::Connected) {
        for (auto& device : found) {
            device.connected = device.id == pending.id;
            if (!device.connected) {
                device.batteryPercent.reset();
                device.airPods.reset();
            }
        }
        pending.paired = true;
        pending.connected = true;
        if (demo && pending.id == demoAirPodsId)
            setDemoAirPodsReadings(pending);
        mergeDevice(found, pending);
        connected = pending;
        batteryRefreshTime = 0;
    } else if (status == State::Disconnected) {
        for (auto& device : found) {
            device.connected = false;
            device.batteryPercent.reset();
            device.airPods.reset();
        }
        connected = {};
        status = State::Idle;
    } else if (status == State::Removed) {
        std::erase_if(found, [&](const Device& device) { return device.id == pending.id; });
        if (connected.id == pending.id)
            connected = {};
        status = State::Idle;
    }
}

void BluetoothPairing::restoreDemoDevice(std::string_view id, bool active)
{
#if defined(__APPLE__)
    const auto* name = id == demoHeadphones ? headphonesName : id == demoSpeaker ? speakerName : nullptr;
    if (name) {
        Device device{std::string(id), name, true};
        mergeDevice(found, device);
        if (active)
            connected = std::move(device);
    }
#else
    (void)id;
    (void)active;
#endif
}

std::string_view BluetoothPairing::demoDevice() const
{
#if defined(__APPLE__)
    if (connected.id == demoHeadphones)
        return demoHeadphones;
    if (connected.id == demoSpeaker)
        return demoSpeaker;
#endif
    return {};
}

std::vector<std::string_view> BluetoothPairing::demoPairedDevices() const
{
    std::vector<std::string_view> ids;
#if defined(__APPLE__)
    for (const auto& device : found)
        if (device.paired)
            ids.emplace_back(device.id);
#endif
    return ids;
}

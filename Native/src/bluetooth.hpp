#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class BluetoothPairing {
public:
    enum class State {
        Idle, Searching, Ready, Pairing, Connected, Disconnecting, Disconnected, Unpairing, Removed,
        Failed, DisconnectFailed, UnpairFailed, Unavailable, SettingNoise, NoiseFailed
    };
    enum class NoiseMode { Off = 1, Cancellation, Transparency, Adaptive };
    struct BatteryReading {
        int percent;
        bool charging;
    };
    struct AirPodsInfo {
        std::string modelNumber, version, serialNumber;
    };
    struct AirPodsStatus {
        std::optional<BatteryReading> left, right, headset;
        std::optional<NoiseMode> noise;
        std::optional<AirPodsInfo> info{};
    };
    struct Device {
        std::string id, name;
        bool paired = false, connected = false;
        std::optional<int> batteryPercent{};
        std::optional<AirPodsStatus> airPods{};
    };

    BluetoothPairing();
    ~BluetoothPairing();
    void useDemoDevices();
    void refreshPaired();
    void scan();
    void pair(int index);
    void disconnectAudio();
    void unpair(int index);
    void setNoiseMode(const Device& device, NoiseMode mode);
    void cancel();
    void update(double dt);
    void restoreDemoDevice(std::string_view id, bool active);
    std::string_view demoDevice() const;
    std::vector<std::string_view> demoPairedDevices() const;

    State state() const { return status; }
    bool simulated() const { return demo; }
    bool supported() const;
    bool refreshingPaired() const { return status == State::Idle && operation && !readingBatteries; }
    bool busy() const { return status == State::Pairing || status == State::Disconnecting ||
                               status == State::Unpairing || status == State::SettingNoise; }
    const std::vector<Device>& devices() const { return found; }
    State stateFor(const Device& device) const { return device.id == pending.id ? status : State::Idle; }
    bool isConnected(const Device& device) const { return device.id == connected.id; }
    const std::string& connectedDevice() const { return connected.name; }

private:
    struct Operation;
    std::unique_ptr<Operation> operation;
    State status = State::Idle;
    std::vector<Device> found;
    Device pending, connected;
    bool demo = false;
    bool readingBatteries = false;
    double demoTime = 0;
    double batteryRefreshTime = 0;
};

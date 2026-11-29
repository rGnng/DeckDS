#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class OutputVolume {
public:
    enum class Route { Unknown, Speaker, Headphone, Bluetooth };

    struct Sink {
        std::string name;
        std::uint32_t index = 0;
        int rate = 0, channels = 0;

        bool operator==(const Sink& other) const { return index == other.index && name == other.name; }
    };

    struct Level {
        int percent;
        bool muted;

        bool silent() const { return muted || percent == 0; }
        bool operator==(const Level&) const = default;
    };

    OutputVolume();
    ~OutputVolume();
    void enable();
    void update();
    bool managesOutput() const { return enabled; }
    const Sink* defaultOutput() const;
    std::optional<Level> level() const;
    Route route() const;
    bool matchesBluetoothOutput(std::string_view deviceId) const;
    std::string_view bluetoothCodec(std::string_view deviceId) const;
    void setPercent(int percent);
    void setMuted(bool mute);

private:
    struct Connection;
    std::unique_ptr<Connection> connection;
    bool enabled = false;
    std::uint64_t nextConnect = 0;
};

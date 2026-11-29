#pragma once

#include <cstdint>
#include <memory>
#include <optional>

class OutputVolume {
public:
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
    std::optional<Level> level() const;
    void setPercent(int percent);
    void setMuted(bool mute);

private:
    struct Connection;
    std::unique_ptr<Connection> connection;
    bool enabled = false;
    std::uint64_t nextConnect = 0;
};

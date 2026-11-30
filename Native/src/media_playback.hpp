#pragma once

#include "output_volume.hpp"

#include <array>
#include <memory>
#include <span>
#include <string_view>

class MediaPlayback {
public:
    enum class Status { Idle, Loading, Playing, Finished, Failed };
    static constexpr int scopeRate = 8192;
    using Sample = std::array<float, 2>;
    struct SpectrumInput {
        std::span<const Sample> samples;
        int rate = 0;
    };
    struct AudioFormat {
        int decoderHz = 0, deviceHz = 0, deviceChannels = 0, deviceBufferFrames = 0;
    };
    struct Snapshot {
        Status status = Status::Idle;
        double seconds = 0;
        std::array<Sample, 256> scope{};
        AudioFormat format{};
    };

    MediaPlayback();
    ~MediaPlayback();
    void play(std::string_view file, std::string_view sourceKey, double seconds, float gain,
              const OutputVolume::Sink* output = nullptr);
    void preload(std::string_view file, std::string_view sourceKey);
    void stop();
    void setGain(float gain);
    Snapshot snapshot() const;
    SpectrumInput readSpectrum(std::span<Sample> buffer) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

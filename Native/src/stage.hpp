#pragma once

#include "draw.hpp"

struct Meter {
    std::array<float, 2> needle{}, peak{};
    std::array<float, 2> mediaPower{};
    std::array<float, 28> band{}, bandPeak{};
    std::array<float, 256> wave{};
    void update(const Player& player, double dt, bool analyzeSpectrum = false);
};

void drawStage(Draw& draw, const Player& player, const Meter& meter, int stage, float stageCentering);
enum class TopConnection { Offline, WiFi, CarPlay };
void drawTopChrome(Draw& draw, const Player& player, float dockTitle, std::string_view clockText,
                   int batteryPercent, bool batteryCharging, TopConnection connection, bool bluetoothConnected,
                   std::optional<float> syncPhase, float progressSlide, float stageCentering);
void drawWaveform(Draw& draw, const Player& player, const std::optional<MediaWaveform>& decoded,
                  Rect area, float reveal, float loadReveal);

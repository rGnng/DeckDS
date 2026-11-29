#pragma once

#include <array>

class ScreenBacklight {
public:
    void enable();
    void restore();
    bool available() const { return maximum[0] > 0 && maximum[1] > 0; }
    bool refresh();
    int percent() const { return (levels[0] + levels[1] + 1) / 2; }
    bool setPercent(int percent);

private:
    std::array<int, 2> maximum{}, levels{};
    int minimumPercent = 2;
};

#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <memory>
#include <string>

class StartupScreen {
public:
    enum class Step { Display, Audio, Folders, Library, Playback, Bluetooth, Web, Network, Gamepad, Media, SdCard, Count };
    enum class Status { Pending, Checking, Ok, Warning, Failed };

    void set(Step step, Status status, std::string text = {});
    bool present(SDL_Renderer* renderer);
    unsigned frames() const { return presented; }

private:
    struct Row {
        Status status = Status::Pending;
        std::string text;
    };

    std::array<Row, static_cast<size_t>(Step::Count)> rows;
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> atlas{nullptr, SDL_DestroyTexture};
    unsigned presented = 0;
};

std::string startupNetworkAddress();

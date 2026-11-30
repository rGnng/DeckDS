#include "config_directory.hpp"
#include "studio.hpp"
#include "mpris.hpp"
#include "startup.hpp"
#include "wifi.hpp"

#ifdef DECKDS_CARPLAY
#include "panel.hpp"
#endif

#include <SDL3/SDL_main.h>
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <future>
#include <iterator>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <type_traits>
#include <utility>
#include <tuple>
#include <vector>

#if defined(__APPLE__) || defined(__linux__)
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif

namespace {
std::string textOrEmpty(const char* text)
{
    return text ? text : "";
}

#ifdef DECKDS_CARPLAY
struct CarPlayModeResult {
    std::optional<bool> enabled;
    bool success = false;
};

CarPlayModeResult changeCarPlayMode(const std::string& helper, const char* command)
{
    const char* args[]{helper.c_str(), command, nullptr};
    std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> process(SDL_CreateProcess(args, true),
                                                                       SDL_DestroyProcess);
    if (!process) {
        SDL_Log("CarPlay mode helper could not start: %s", SDL_GetError());
        return {};
    }
    int exitCode = -1;
    std::unique_ptr<char, decltype(&SDL_free)> output(
        static_cast<char*>(SDL_ReadProcess(process.get(), nullptr, &exitCode)), SDL_free);
    const std::string_view mode = output ? output.get() : "";
    if (mode != "on\n" && mode != "off\n") {
        SDL_Log("CarPlay mode helper did not report the receiver state (exit %d)", exitCode);
        return {};
    }
    return {mode == "on\n", exitCode == 0};
}
#endif

class DebugLog {
public:
    explicit DebugLog(bool enabled) : enabled(enabled)
    {
        if (enabled) {
            SDL_GetLogOutputFunction(&previous, &userdata);
            SDL_SetLogOutputFunction(record, this);
        }
    }

    ~DebugLog()
    {
        if (enabled)
            SDL_SetLogOutputFunction(previous, userdata);
    }

    std::vector<WebDebugState::Log> recent()
    {
        const std::lock_guard lock(mutex);
        return {entries.begin(), entries.end()};
    }

private:
    static void SDLCALL record(void* context, int category, SDL_LogPriority priority, const char* message)
    {
        auto& log = *static_cast<DebugLog*>(context);
        {
            const std::lock_guard lock(log.mutex);
            constexpr size_t limit = 96;
            if (log.entries.size() == limit)
                log.entries.pop_front();
            log.entries.push_back({SDL_GetTicks(), category, priority,
                                   std::string(std::string_view(message).substr(0, 768))});
        }
        if (log.previous)
            log.previous(log.userdata, category, priority, message);
    }

    bool enabled;
    SDL_LogOutputFunction previous = nullptr;
    void* userdata = nullptr;
    std::mutex mutex;
    std::deque<WebDebugState::Log> entries;
};

void collectSystemDebug(WebDebugState& state)
{
    state.platform = textOrEmpty(SDL_GetPlatform());
    state.logicalCpus = SDL_GetNumLogicalCPUCores();
    state.ramMiB = SDL_GetSystemRAM();
#if defined(__APPLE__) || defined(__linux__)
    utsname host{};
    if (uname(&host) == 0) {
        state.machine = host.machine;
        state.kernel = host.release;
    }
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0)
        state.peakRssBytes = usage.ru_maxrss;
    double load = 0;
    if (getloadavg(&load, 1) == 1)
        state.loadAverage = load;
#endif
#if defined(__APPLE__)
    char model[256]{};
    size_t length = sizeof(model);
    if (sysctlbyname("hw.model", model, &length, nullptr, 0) == 0)
        state.model = model;
#elif defined(__linux__)
    state.peakRssBytes *= 1024;
    std::ifstream model("/proc/device-tree/model");
    char name[256]{};
    model.getline(name, sizeof(name), '\0');
    state.model = name;
#endif
}

std::string_view debugPowerState(SDL_PowerState state)
{
    switch (state) {
    case SDL_POWERSTATE_ON_BATTERY: return "onBattery";
    case SDL_POWERSTATE_NO_BATTERY: return "noBattery";
    case SDL_POWERSTATE_CHARGING: return "charging";
    case SDL_POWERSTATE_CHARGED: return "charged";
    case SDL_POWERSTATE_ERROR: return "error";
    case SDL_POWERSTATE_UNKNOWN: return "unknown";
    }
    return "unknown";
}

using CaptureSurface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;

struct DebugScreens {
    CaptureSurface top{nullptr, SDL_DestroySurface};
    CaptureSurface bottom{nullptr, SDL_DestroySurface};
};

std::string encodeScreenshot(DebugScreens screens)
{
    CaptureSurface combined{SDL_CreateSurface(1024, 1536, SDL_PIXELFORMAT_RGB24), SDL_DestroySurface};
    const SDL_Rect top{0, 0, 1024, 768};
    const SDL_Rect bottom{0, 768, 1024, 768};
    if (!combined || !screens.top || !screens.bottom ||
        !SDL_SetSurfaceBlendMode(screens.top.get(), SDL_BLENDMODE_NONE) ||
        !SDL_SetSurfaceBlendMode(screens.bottom.get(), SDL_BLENDMODE_NONE) ||
        !SDL_BlitSurfaceScaled(screens.top.get(), nullptr, combined.get(), &top, SDL_SCALEMODE_LINEAR) ||
        !SDL_BlitSurfaceScaled(screens.bottom.get(), nullptr, combined.get(), &bottom, SDL_SCALEMODE_LINEAR))
        return {};

    const std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)> stream{SDL_IOFromDynamicMem(), SDL_CloseIO};
    if (!stream || !IMG_SavePNG_IO(combined.get(), stream.get(), false))
        return {};
    const auto size = SDL_GetIOSize(stream.get());
    const auto* bytes = static_cast<const char*>(SDL_GetPointerProperty(
        SDL_GetIOProperties(stream.get()), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr));
    // SDL_image writes RGB samples without a profile. Tag the PNG after its IHDR chunk.
    constexpr int pngHeaderSize = 33;
    constexpr char srgbChunk[] = "\0\0\0\1sRGB\0\xae\xce\x1c\xe9"; // Perceptual intent and its CRC.
    if (!bytes || size < pngHeaderSize)
        return {};
    std::string png(bytes, static_cast<size_t>(size));
    png.insert(pngHeaderSize, srgbChunk, sizeof(srgbChunk) - 1);
    return png;
}

class Window {
public:
    enum class Pane { Both, Upper, Lower };

    Window(Pane pane, SDL_DisplayID display, bool fullscreen)
        : kind(pane)
    {
        SDL_Rect displayRect{};
        if (display)
            SDL_GetDisplayUsableBounds(display, &displayRect);
        const int width = pane == Pane::Both ? (displayRect.w > 0 ? std::clamp(displayRect.w - 48, 600, 1080) : 1024) : 768;
        const int height = pane == Pane::Both ? (displayRect.h > 0 ? std::clamp(displayRect.h - 44, 580, 980) : 940) : 576;
        const char* title = pane == Pane::Both ? "DeckDS — SDL3 preview" :
                            pane == Pane::Upper ? "DeckDS — Top" : "DeckDS — Bottom";
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, !fullscreen);
        if (display) {
            SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
            SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        }
        window = SDL_CreateWindowWithProperties(props);
        SDL_DestroyProperties(props);
        if (!window)
            return;
        SDL_SetWindowMinimumSize(window, pane == Pane::Both ? 600 : 340, pane == Pane::Both ? 570 : 252);
        if (fullscreen && !SDL_SetWindowFullscreen(window, true))
            return;
        renderer = SDL_CreateRenderer(window, nullptr);
        if (!renderer)
            return;
        if (pane != Pane::Upper)
            SDL_SetRenderVSync(renderer, 1);
    }

    bool prepareUi(const std::filesystem::path& fontPath, CoverLoader& covers)
    {
        if (!renderer)
            return false;
        draw = std::make_unique<Draw>(renderer, fontPath, covers);
        if (kind != Pane::Lower) {
            top = surface();
            fade = surface();
            if (fade)
                SDL_SetTextureBlendMode(fade, SDL_BLENDMODE_BLEND);
        }
        if (kind != Pane::Upper)
            bottom = surface();
        return (kind == Pane::Lower || (top && fade)) && (kind == Pane::Upper || bottom);
    }

    ~Window()
    {
#ifdef DECKDS_CARPLAY
        carPlay.reset();
#endif
        draw.reset();
        for (auto* texture : {top, bottom, fade})
            if (texture) SDL_DestroyTexture(texture);
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
    }

    WebDebugState::Window debugState() const
    {
        WebDebugState::Window result;
        result.panel = kind == Pane::Both ? "both" : kind == Pane::Upper ? "upper" : "lower";
        result.renderer = textOrEmpty(SDL_GetRendererName(renderer));
        SDL_GetRenderOutputSize(renderer, &result.width, &result.height);
        return result;
    }

    SDL_Window* window = nullptr;
    Pane kind;
    Rect upper{}, lower{};
    Studio studio;
    bool pointerDown = false;

    bool presentStartup(StartupScreen& startup)
    {
        return renderer && startup.present(renderer);
    }

    bool blankForStartup()
    {
        return renderer && SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) &&
               SDL_RenderClear(renderer) && SDL_RenderPresent(renderer);
    }

#ifdef DECKDS_CARPLAY
    bool showingCarPlay = false;
    bool carPlayFramePresented = false;
    std::array<int, 4> carPlayWindowSize{};
    std::unique_ptr<carplayds::Panel> carPlay;
    std::array<int, 2> carPlayStick{};

    void toggleCarPlay(DeckUi& ui)
    {
        ui.cancelInput();
        pointerDown = false;
        carPlayFramePresented = false;
        carPlayStick = {};
        if (showingCarPlay)
            carPlay->hide();
        else {
            ui.closeCarSettings();
            carPlay->show();
        }
        showingCarPlay = !showingCarPlay;
        SDL_Log("Lower panel: %s", showingCarPlay ? "CarPlay" : "DeckDS");
    }

    void carPlayKey(SDL_Keycode key)
    {
        using Key = carplayds::Panel::Key;
        switch (key) {
        case SDLK_UP: carPlay->press(Key::PreviousItem); break;
        case SDLK_DOWN: carPlay->press(Key::NextItem); break;
        case SDLK_LEFT: carPlay->press(Key::Left); break;
        case SDLK_RIGHT: carPlay->press(Key::Right); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: carPlay->press(Key::Select); break;
        case SDLK_B:
        case SDLK_BACKSPACE:
        case SDLK_ESCAPE: carPlay->press(Key::Back); break;
        case SDLK_X:
        case SDLK_HOME: carPlay->press(Key::Home); break;
        case SDLK_Y: carPlay->press(Key::Siri); break;
        case SDLK_SPACE: carPlay->press(Key::PlayPause); break;
        case SDLK_Q: carPlay->press(Key::Previous); break;
        case SDLK_E: carPlay->press(Key::Next); break;
        default: break;
        }
    }

    void carPlayAxis(Uint8 axis, Sint16 value)
    {
        using Key = carplayds::Panel::Key;
        const bool horizontal = axis == SDL_GAMEPAD_AXIS_LEFTX;
        if (!horizontal && axis != SDL_GAMEPAD_AXIS_LEFTY)
            return;
        auto& previous = carPlayStick[horizontal ? 0 : 1];
        const int direction = value < -18000 ? -1 : value > 18000 ? 1 : 0;
        if (direction != 0 && direction != previous) {
            carPlay->press(horizontal ? (direction < 0 ? Key::Left : Key::Right)
                                      : (direction < 0 ? Key::Up : Key::Down));
            previous = direction;
        } else if (std::abs(static_cast<int>(value)) < 10000) {
            previous = 0;
        }
    }
#endif

    bool render(DeckUi& ui, DebugScreens* screenshot = nullptr)
    {
        int width = 0, height = 0, pixelWidth = 0, pixelHeight = 0;
        SDL_GetWindowSize(window, &width, &height);
        SDL_GetRenderOutputSize(renderer, &pixelWidth, &pixelHeight);
        if (width <= 0 || height <= 0)
            return false;
        const float pixelRatio = static_cast<float>(pixelWidth) / width;
        const float verticalPixelRatio = static_cast<float>(pixelHeight) / height;
        const float scale = std::min(width / 1024.f, height / 768.f);
        const Rect placement{std::round((width - 1024 * scale) / 2), std::round((height - 768 * scale) / 2),
                             1024 * scale, 768 * scale};
        const auto captureOutput = [&](CaptureSurface& screen) {
            const SDL_Rect area{static_cast<int>(std::lround(placement.x * pixelRatio)),
                                static_cast<int>(std::lround(placement.y * verticalPixelRatio)),
                                static_cast<int>(std::lround(placement.w * pixelRatio)),
                                static_cast<int>(std::lround(placement.h * verticalPixelRatio))};
            screen.reset(SDL_RenderReadPixels(renderer, &area));
        };
#ifdef DECKDS_CARPLAY
        const bool projecting = showingCarPlay && !ui.displaysOff();
        if (projecting) {
            const std::array size{width, height, pixelWidth, pixelHeight};
            if (!screenshot && carPlayFramePresented && carPlayWindowSize == size && !carPlay->needsRedraw())
                return true;

            SDL_SetRenderTarget(renderer, nullptr);
            SDL_SetRenderScale(renderer, pixelRatio, verticalPixelRatio);
            draw->clear(color(0x0c0d11));
            if (carPlay->render(renderer, placement)) {
                if (screenshot)
                    captureOutput(screenshot->bottom);
                lower = placement;
                carPlayWindowSize = size;
                carPlayFramePresented = SDL_RenderPresent(renderer);
                return carPlayFramePresented;
            }
        }
        carPlayFramePresented = false;
#endif
        draw->beginFrame();
        if (top) {
            SDL_SetRenderTarget(renderer, top);
            SDL_SetRenderScale(renderer, 1.f, 1.f);
            ui.upper(*draw, fade);
            if (screenshot && kind == Pane::Both)
                screenshot->top.reset(SDL_RenderReadPixels(renderer, nullptr));
        }
        if (bottom) {
            SDL_SetRenderTarget(renderer, bottom);
            SDL_SetRenderScale(renderer, 1.f, 1.f);
#ifdef DECKDS_CARPLAY
            if (projecting) {
                draw->theme = Theme::Obsidian;
                draw->clear(color(0x08090c));
                draw->label("CarPlay", {0, 282, 1024, 62}, Size::Title, draw->p().text, Face::Display, Align::Center);
                draw->label(carPlay->status(), {0, 352, 1024, 58}, Size::Body, draw->p().dim,
                            Face::Display, Align::Center);
            } else
#endif
                ui.lower(*draw);
            if (screenshot && kind == Pane::Both)
                screenshot->bottom.reset(SDL_RenderReadPixels(renderer, nullptr));
        }
        SDL_SetRenderTarget(renderer, nullptr);
        SDL_SetRenderScale(renderer, pixelRatio, verticalPixelRatio);
        draw->theme = Theme::Obsidian;
        draw->clear(color(0x0c0d11));
        if (kind == Pane::Both)
            studio.render(*draw, ui, window, top, bottom, static_cast<float>(width), static_cast<float>(height),
                          pixelRatio, verticalPixelRatio);
        else {
            if (kind == Pane::Lower) lower = placement;
            else upper = placement;
            auto* panel = bottom ? bottom : top;
            const float backingScale = scale * pixelRatio;
            const bool integerScale = std::abs(backingScale - std::round(backingScale)) < .01f && backingScale >= 1.f;
            SDL_SetTextureScaleMode(panel, integerScale ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
            draw->texture(panel, placement);
            if (screenshot)
                captureOutput(kind == Pane::Lower ? screenshot->bottom : screenshot->top);
        }
        return SDL_RenderPresent(renderer);
    }

private:
    SDL_Renderer* renderer = nullptr;
    SDL_Texture *top = nullptr, *bottom = nullptr, *fade = nullptr;
    std::unique_ptr<Draw> draw;

    SDL_Texture* surface()
    {
        auto* value = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, 1024, 768);
        if (value)
            SDL_SetTextureBlendMode(value, SDL_BLENDMODE_NONE);
        return value;
    }


};

bool isRgDsPlusGamepad(SDL_Gamepad* pad)
{
    const char* name = pad ? SDL_GetGamepadName(pad) : nullptr;
    return name && std::string_view(name) == "Anbernic RG DS+ Gamepad";
}

SDL_Keycode controllerKey(SDL_Gamepad* pad, Uint8 button)
{
    if (button == SDL_GAMEPAD_BUTTON_SOUTH || button == SDL_GAMEPAD_BUTTON_EAST ||
        button == SDL_GAMEPAD_BUTTON_WEST || button == SDL_GAMEPAD_BUTTON_NORTH) {
        if ((button == SDL_GAMEPAD_BUTTON_EAST || button == SDL_GAMEPAD_BUTTON_SOUTH) && isRgDsPlusGamepad(pad)) {
            // nibOS's built-in controller needs its A/B actions assigned by position.
            return button == SDL_GAMEPAD_BUTTON_EAST ? SDLK_RETURN : SDLK_B;
        }
        const auto label = pad
            ? SDL_GetGamepadButtonLabel(pad, static_cast<SDL_GamepadButton>(button))
            : SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
        switch (label) {
        case SDL_GAMEPAD_BUTTON_LABEL_A: return SDLK_RETURN;
        case SDL_GAMEPAD_BUTTON_LABEL_B: return SDLK_B;
        case SDL_GAMEPAD_BUTTON_LABEL_X: return SDLK_X;
        case SDL_GAMEPAD_BUTTON_LABEL_Y: return SDLK_Y;
        default: break;
        }
        // Default Nintendo layout when SDL has no button label.
        switch (button) {
        case SDL_GAMEPAD_BUTTON_EAST: return SDLK_RETURN;
        case SDL_GAMEPAD_BUTTON_SOUTH: return SDLK_B;
        case SDL_GAMEPAD_BUTTON_NORTH: return SDLK_X;
        case SDL_GAMEPAD_BUTTON_WEST: return SDLK_Y;
        default: break;
        }
    }
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return SDLK_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return SDLK_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return SDLK_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return SDLK_RIGHT;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return SDLK_Q;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return SDLK_E;
    case SDL_GAMEPAD_BUTTON_START: return SDLK_SPACE;
    case SDL_GAMEPAD_BUTTON_BACK: return SDLK_S;
    case SDL_GAMEPAD_BUTTON_GUIDE: return isRgDsPlusGamepad(pad) ? SDLK_G : SDLK_UNKNOWN;
    case SDL_GAMEPAD_BUTTON_MISC1: return SDLK_G;
    case SDL_GAMEPAD_BUTTON_MISC2: return SDLK_H;
    default: return SDLK_UNKNOWN;
    }
}

std::filesystem::path availableMusicPath(const std::filesystem::path& path)
{
    std::error_code error;
    const auto resolved = std::filesystem::canonical(path, error);
    return !error && std::filesystem::is_directory(resolved, error) ? resolved : std::filesystem::path{};
}

struct FolderChoice {
    std::filesystem::path path;
    std::string error;
};

struct FolderPicker {
    std::mutex mutex;
    std::optional<FolderChoice> choice;
};

class WebWifiSetup {
public:
    const WebConfigState::Wifi& state() const { return status; }

    void refreshLink(bool connected)
    {
        fallbackConnected = connected;
        if (!status.supported) {
            status.connected = connected;
        } else if (!status.busy && !linkTask.valid()) {
            linkTask = std::async(std::launch::async, activeWifi);
        }
    }

    void start(WebConfigCommand command)
    {
        if (!status.supported || status.busy)
            return;
        const bool scan = command.type == WebConfigCommand::Type::WifiScan;
        if (!scan) {
            WifiNetwork network;
            if (command.type == WebConfigCommand::Type::WifiConnectManual) {
                network.name = command.target;
                network.ssidBytes = std::move(command.target);
                network.security = command.wifiPassword.empty() ? WifiNetwork::Security::Open : WifiNetwork::Security::Personal;
                network.manual = true;
            } else {
                const auto selected = std::ranges::find(status.networks, command.target, &WifiNetwork::id);
                if (selected == status.networks.end() || selected->connected) {
                    status.message = "This network is no longer available to join. Scan again.";
                    status.error = true;
                    return;
                }
                network = *selected;
            }
            connecting = network;
            status.message = network.manual ? "Connecting to Wi-Fi…" : "Connecting to " + network.name + "…";
            task = std::async(std::launch::async,
                [network = std::move(network), password = std::move(command.wifiPassword)] { return connectWifi(network, password); });
        } else {
            status.message = "Scanning for Wi-Fi networks…";
            task = std::async(std::launch::async, scanWifi);
        }
        status.busy = true;
        status.error = false;
    }

    void update()
    {
        if (linkTask.valid() && linkTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto link = linkTask.get();
            if (!status.busy) {
                status.connected = link.has_value() || fallbackConnected;
                status.accessPoint = std::move(link);
                for (auto& network : status.networks) {
                    if (status.accessPoint && !status.accessPoint->id.empty())
                        network.connected = network.id == status.accessPoint->id;
                    else if (!status.connected)
                        network.connected = false;
                }
            }
        }
        if (!task.valid() || task.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        auto result = task.get();
        if (!connecting) {
            status.networks = std::move(result.networks);
        } else if (!result.error) {
            status.connected = true;
            for (auto& network : status.networks) {
                network.connected = network.id == connecting->id;
            }
            status.accessPoint = WifiConnection{connecting->name, connecting->id,
                connecting->manual ? std::nullopt : std::optional(connecting->strength)};
        }
        connecting.reset();
        status.message = std::move(result.message);
        status.error = result.error;
        status.busy = false;
        if (!result.error)
            refreshLink(status.connected);
    }

private:
    WebConfigState::Wifi status{.message = wifiSetupSupported() ? "" : "Wi-Fi setup is unavailable.",
                                .supported = wifiSetupSupported()};
    std::optional<WifiNetwork> connecting;
    bool fallbackConnected = false;
    std::future<std::optional<WifiConnection>> linkTask;
    std::future<WifiResult> task;
};

void SDLCALL musicFolderChosen(void* data, const char* const* files, int)
{
    const std::unique_ptr<std::shared_ptr<FolderPicker>> picker(static_cast<std::shared_ptr<FolderPicker>*>(data));
    FolderChoice choice;
    if (!files)
        choice.error = SDL_GetError();
    else if (*files)
        choice.path = *files;
    const std::lock_guard lock((*picker)->mutex);
    (*picker)->choice = std::move(choice);
}

void loadClockSettings(const std::filesystem::path& path, DeckUi& app)
{
    std::ifstream settings(path);
    int hours = 0, offset = 0;
    if (!(settings >> hours >> offset) || (hours != 12 && hours != 24) || offset < 0 || offset >= 24 * 60)
        return;
    settings >> std::ws;
    if (settings.eof()) {
        app.clock24h = hours == 24;
        app.clockOffsetMinutes = offset;
    }
}

bool saveConfigFile(const std::filesystem::path& path, std::string_view settings)
{
    auto temporary = path;
    temporary += "." + std::to_string(SDL_rand_bits()) + ".tmp";
    std::ofstream output(temporary, std::ios::binary);
    output.write(settings.data(), static_cast<std::streamsize>(settings.size()));
    output.close();
    std::error_code error;
    if (output) {
        std::filesystem::rename(temporary, path, error);
        if (!error)
            return true;
        SDL_Log("Cannot replace %s: %s", path.string().c_str(), error.message().c_str());
    } else {
        SDL_Log("Cannot write settings: %s", path.string().c_str());
    }
    std::filesystem::remove(temporary, error);
    return false;
}

void syncConfigFile(const std::filesystem::path& path)
{
#if defined(__APPLE__) || defined(__linux__)
    const auto sync = [](const std::filesystem::path& entry) {
        const int fd = open(entry.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            if (errno != ENOENT)
                SDL_Log("Cannot open %s for sync: %s", entry.c_str(), std::strerror(errno));
            return false;
        }
        int result;
        do {
            result = fsync(fd);
        } while (result != 0 && errno == EINTR);
        if (result != 0)
            SDL_Log("Cannot sync %s: %s", entry.c_str(), std::strerror(errno));
        close(fd);
        return result == 0;
    };
    // The directory entry must also reach disk after the atomic replacement.
    if (sync(path))
        sync(path.parent_path());
#else
    (void)path;
#endif
}

WebConfigState::UrlSetting loadWebUrl(const std::filesystem::path& path, bool (*valid)(std::string_view))
{
    WebConfigState::UrlSetting setting;
    if (std::ifstream input(path, std::ios::binary); input) {
        std::string url(webUrlLimit + 1, '\0');
        input.read(url.data(), url.size());
        url.resize(input.gcount());
        if (!input.bad() && valid(url))
            setting.url = std::move(url);
    }
    return setting;
}

void saveWebUrl(WebConfigState::UrlSetting& setting, const std::filesystem::path& path,
                const std::string& url, std::string_view error)
{
    ++setting.revision;
    setting.error.clear();
    if (url == setting.url)
        return;
    if (!path.empty() && saveConfigFile(path, url))
        setting.url = url;
    else
        setting.error = error;
}

WebConfigState::LibraryConfig::Cache loadMediaCache(const std::filesystem::path& file,
                                                   const std::filesystem::path& preferences)
{
    WebConfigState::LibraryConfig::Cache setting;
    setting.defaultPath = preferences.string();
    if (std::ifstream input(file, std::ios::binary); input) {
        std::string value(webCachePathLimit + 1, '\0');
        input.read(value.data(), value.size());
        value.resize(input.gcount());
        if (!input.bad() && value == "tf2") {
            setting.path = "/mnt/ds/.deckds-cache";
            saveConfigFile(file, setting.path);
        } else if (!input.bad() && validLibraryCachePath(value)) {
            setting.path = std::move(value);
        }
    }
    return setting;
}

void applyMediaCachePath(const WebConfigState::LibraryConfig::Cache& setting)
{
    const auto path = std::filesystem::path(setting.path.empty() ? setting.defaultPath : setting.path).lexically_normal();
    setMediaCacheDirectory(path);
}

struct LibraryConfigResult {
    std::vector<MusicFolder> folders;
    std::optional<MusicRelocation> relocation{};
    std::optional<MediaLibrary> catalog{};
    MusicIdAliases aliases{};
    std::string backup, message;
    bool rescan = false;
};

int run(bool separate, bool kiosk, bool swapDisplays, bool bluetoothDemo,
        std::filesystem::path musicPath, bool showStartup, [[maybe_unused]] bool carPlayPreview,
        const std::string& startupCardStatus)
{
    const char* base = SDL_GetBasePath();
    if (!base) {
        SDL_Log("Cannot find app resources: %s", SDL_GetError());
        return 1;
    }
    const auto fonts = std::filesystem::path(base) / "fonts";
    DebugLog debugLog(WebConfig::supported());
    CoverLoader covers;
    std::vector<std::unique_ptr<Window>> windows;
    std::optional<StartupScreen> startup;
    const auto addWindow = [&](Window::Pane pane, SDL_DisplayID display, bool fullscreen) {
        auto& window = windows.emplace_back(std::make_unique<Window>(pane, display, fullscreen));
        if (startup && pane != Window::Pane::Lower && window->presentStartup(*startup))
            SDL_Log("DeckDS startup screen presented at %llu ms", static_cast<unsigned long long>(SDL_GetTicks()));
    };
    const auto openWindows = [&] {
        const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
        if (separate) {
            int count = 0;
            SDL_DisplayID* displays = SDL_GetDisplays(&count);
            if (kiosk && count < 2) {
                SDL_free(displays);
                SDL_Log("Two displays are required for kiosk mode");
                return false;
            }
            SDL_DisplayID upper = count > 0 ? displays[0] : primary;
            SDL_DisplayID lower = count > 1 ? displays[1] : primary;
            if (swapDisplays)
                std::swap(upper, lower);
            addWindow(Window::Pane::Upper, upper, kiosk);
            addWindow(Window::Pane::Lower, lower, kiosk);
            SDL_free(displays);
            if (!kiosk && count < 2 && windows.front()->window && windows.back()->window) {
                int x = 0, y = 0;
                SDL_GetWindowPosition(windows.front()->window, &x, &y);
                SDL_SetWindowPosition(windows.front()->window, std::max(0, x - 184), std::max(0, y - 54));
                SDL_SetWindowPosition(windows.back()->window, std::max(0, x + 184), std::max(0, y + 54));
            }
        } else {
            addWindow(Window::Pane::Both, primary, false);
        }
        return true;
    };
    const auto prepareUi = [&] {
        for (const auto& view : windows) {
            if (!view->prepareUi(fonts, covers)) {
                SDL_Log("Cannot initialize a DeckDS window: %s", SDL_GetError());
                return false;
            }
        }
        return true;
    };
    using Step = StartupScreen::Step;
    using Status = StartupScreen::Status;
    const auto bootStatus = [&](Step step, Status status, std::string text = {}) {
        if (startup)
            startup->set(step, status, std::move(text));
    };
    const auto presentBoot = [&] {
        return startup && windows.front()->presentStartup(*startup);
    };
    const auto updateCardStatus = [&] {
        std::ifstream input(startupCardStatus);
        std::string result;
        if (!(input >> result))
            return false;
        if (result == "mounted")
            bootStatus(Step::SdCard, Status::Ok, "MOUNTED");
        else if (result == "absent")
            bootStatus(Step::SdCard, Status::Warning, "NO CARD");
        else
            bootStatus(Step::SdCard, Status::Warning, "UNAVAILABLE");
        SDL_Log("Startup SD card: %s", result.c_str());
        return true;
    };
    if (showStartup) {
        if (kiosk)
            SDL_HideCursor();
        // Paint as soon as the upper output is acquired, before setting up the other pane.
        startup.emplace();
        const bool cardPending = !startupCardStatus.empty() && !updateCardStatus();
        if (cardPending)
            bootStatus(Step::SdCard, Status::Checking, "MOUNTING");
        if (!openWindows())
            return 1;
        const bool upperReady = startup->frames() != 0;
        const bool lowerReady = windows.size() == 1 || windows.back()->blankForStartup();
        bootStatus(Step::Display, upperReady && lowerReady ? Status::Ok : Status::Warning,
                   upperReady && lowerReady ? "" : "WAITING");
        const std::string_view bluetoothAtLaunch = textOrEmpty(std::getenv("DECKDS_STARTUP_BLUETOOTH"));
        if (bluetoothAtLaunch == "active")
            bootStatus(Step::Bluetooth, Status::Ok);
        else if (bluetoothAtLaunch == "starting")
            bootStatus(Step::Bluetooth, Status::Checking, "STARTING");
        bootStatus(Step::Audio, Status::Checking);
        presentBoot();
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
            SDL_Log("SDL audio/gamepad initialization failed: %s", SDL_GetError());
            bootStatus(Step::Audio, Status::Failed);
            presentBoot();
            return 1;
        }
        bootStatus(Step::Audio, Status::Ok);
        if (cardPending) {
            const Uint64 deadline = SDL_GetTicks() + 12'000;
            while (!updateCardStatus()) {
                if (SDL_GetTicks() >= deadline) {
                    bootStatus(Step::SdCard, Status::Warning, "TIMED OUT");
                    SDL_Log("Startup SD card: timed out");
                    break;
                }
                presentBoot();
                SDL_Event event;
                if (SDL_WaitEventTimeout(&event, 16) &&
                    (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED))
                    return 0;
            }
            presentBoot();
        }
    }
    if (!startupCardStatus.empty() && !musicPath.empty()) {
        musicPath = availableMusicPath(musicPath);
        if (musicPath.empty()) {
            std::cerr << "Music path must be a readable directory.\n";
            return 2;
        }
    }
    DeckUi app;
    std::error_code boardError;
    const bool nibosShortcuts = kiosk && std::filesystem::exists("/usr/lib/nibos/board.conf", boardError);
    const bool manageWifiRadio = kiosk && !bluetoothDemo && wifiRadioSupported();
    if (manageWifiRadio)
        app.wifiRadio = DeckUi::WifiRadioState::Updating;
    if (kiosk) {
        app.enableHardwareBacklight();
        app.enableHardwareVolume();
    }
    WebConfig web;
    MprisPlayer mpris(app);
#if defined(DECKDS_BLUEZ)
    bootStatus(Step::Media, Status::Checking, "STARTING");
#else
    bootStatus(Step::Media, Status::Warning, "UNAVAILABLE");
#endif
    WebWifiSetup webWifi;
    std::filesystem::path preferences;
    try {
        preferences = deckdsConfigDirectory();
        SDL_Log("DeckDS configuration: %s", preferences.string().c_str());
    } catch (const std::exception& error) {
        SDL_Log("Cannot open the DeckDS configuration: %s", error.what());
        return 1;
    }
    const auto configFile = [&preferences](const char* name) {
        return preferences / name;
    };
    const auto cacheFile = configFile("cache-storage");
    const auto otaFile = configFile("ota-url");
    const auto syncFile = configFile("library-sync-url");
    auto ota = loadWebUrl(otaFile, validOtaUrl);
    const auto previousSyncUrl = loadWebUrl(syncFile, validLibrarySyncUrl).url;
    const auto database = configFile("library.sqlite");
    std::filesystem::path previousRoot;
    if (std::ifstream input(configFile("music-folder"), std::ios::binary); input)
        previousRoot = std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    const auto settingsPath = bluetoothDemo ? std::filesystem::path{} : configFile("settings.conf");
    std::error_code settingsError;
    const bool hadSettings = !settingsPath.empty() && std::filesystem::exists(settingsPath, settingsError);
    MusicIdAliases aliases;
    WebConfigState::LibraryConfig libraryConfig;
    libraryConfig.cache = loadMediaCache(cacheFile, preferences);
    applyMediaCachePath(libraryConfig.cache);
    libraryConfig.supported = !bluetoothDemo && mediaSupported() && !database.empty();
    const auto setFolders = [&](std::vector<MusicFolder> folders) {
        libraryConfig.folders = std::move(folders);
        app.musicFolderSelected = !libraryConfig.folders.empty();
        app.enabledMusicFolders = std::ranges::any_of(libraryConfig.folders, &MusicFolder::enabled);
        musicPath = app.musicFolderSelected ? libraryConfig.folders.front().root : "";
    };
    const auto settingsSnapshot = [&] {
        std::ostringstream settings;
        app.saveSettings(settings);
        return std::move(settings).str();
    };
    const auto readSettings = [&](const std::filesystem::path& path) {
        std::ifstream settings(path);
        return app.loadSettings(settings, aliases);
    };
    const auto loadSettings = [&] {
        if (hadSettings)
            return readSettings(settingsPath);
        const auto combinedSettings = configFile("preview-libraries.conf");
        if (app.musicFolderSelected) {
            if (readSettings(combinedSettings))
                return true;
            const auto& origin = libraryConfig.folders.front().originalRoot;
            if (readSettings(preferences / ("preview-music-" + mediaKey(origin) + ".conf")))
                return true;
        }
        if (readSettings(configFile("preview.conf")) || (!app.musicFolderSelected && readSettings(combinedSettings)))
            return true;
        loadClockSettings(configFile("clock.conf"), app);
        return false;
    };
    MediaScanProgress scanProgress, rekeyProgress;
    std::future<MediaLibrary> musicScan;
    std::future<std::vector<std::string>> missingCleanup;
    std::future<LibraryConfigResult> libraryJob;
    std::vector<MusicPath> pendingMissingPaths;
    std::optional<MusicRelocation> relocationPreview;
    bool rekeying = false;
    uint64_t nextPreviewToken = 0;
    std::string libraryMessage;
    std::jthread scanThread;
    const auto startMusicJob = [&scanThread](auto work) {
        using Result = std::invoke_result_t<decltype(work), std::stop_token>;
        std::packaged_task<Result(std::stop_token)> task(std::move(work));
        auto result = task.get_future();
        scanThread = std::jthread(std::move(task));
        return result;
    };
    const auto clearLibraryPreview = [&] {
        relocationPreview.reset();
        libraryConfig.preview.reset();
        web.publishLibraryReport(0, {});
    };
    const auto startMusicScan = [&](MusicScanMode mode = MusicScanMode::Quick) {
        if (!app.enabledMusicFolders || musicScan.valid() || missingCleanup.valid() || libraryJob.valid())
            return false;
        clearLibraryPreview();
        app.mediaStatus.clear();
        libraryMessage.clear();
        app.musicScan = DeckUi::MusicScan{mode};
        scanProgress.checked.store(0, std::memory_order_relaxed);
        scanProgress.total.store(0, std::memory_order_relaxed);
        musicScan = startMusicJob([&scanProgress, database](std::stop_token stop) {
            return scanMusic(scanProgress, stop, database);
        });
        return true;
    };
    bool initializedNamespaces = false;
    bool catalogLoaded = false;
    if (libraryConfig.supported) {
        Step libraryStep = Step::Folders;
        bootStatus(libraryStep, Status::Checking);
        presentBoot();
        try {
            auto explicitRoot = musicPath;
            initializedNamespaces = initializeMusicIndex(database, previousRoot, previousSyncUrl);
            if (!explicitRoot.empty())
                addMusicFolder(database, explicitRoot, {}, previousSyncUrl);
            setFolders(musicFolders(database));
            if (app.enabledMusicFolders) {
                bootStatus(Step::Folders, Status::Ok);
            } else {
                bootStatus(Step::Folders, Status::Warning, app.musicFolderSelected ? "DISABLED" : "NONE SET");
            }
            if (app.musicFolderSelected) {
                libraryStep = Step::Library;
                bootStatus(libraryStep, Status::Checking);
                presentBoot();
                auto catalog = loadMusicIndex(database);
                app.useMediaLibrary(std::move(catalog));
                bootStatus(libraryStep, Status::Ok, std::to_string(app.player.activeLibrarySize()) + " TRACKS");
                aliases = musicIdAliases(database);
                catalogLoaded = true;
            }
        } catch (const std::exception& error) {
            bootStatus(libraryStep, Status::Failed);
            libraryConfig.error = error.what();
            libraryMessage = "Unable to open the music library.";
            SDL_Log("Unable to open the music library: %s", error.what());
        }
    }
    if (bluetoothDemo) {
        app.useBluetoothFixture();
    } else {
        const bool loaded = loadSettings();
        bootStatus(Step::Playback, loaded ? Status::Ok : Status::Warning, loaded ? "" : "NO SAVED STATE");
        if (catalogLoaded)
            startMusicScan();
    }
    auto savedSettings = settingsSnapshot();
    bool settingsNeedWrite = !hadSettings || (initializedNamespaces && catalogLoaded);
    const auto saveChangedSettings = [&] {
        auto current = settingsSnapshot();
        if ((settingsNeedWrite || current != savedSettings) && saveConfigFile(settingsPath, current)) {
            savedSettings = std::move(current);
            settingsNeedWrite = false;
        }
    };
    if (!settingsPath.empty() && settingsNeedWrite)
        saveChangedSettings();
    const auto canManageLibrary = [&] {
        return libraryConfig.supported && !musicScan.valid() && !missingCleanup.valid() && !libraryJob.valid() &&
               !app.musicRemovalPending();
    };
    const auto startLibraryCommand = [&](const WebConfigCommand& command) {
        using Type = WebConfigCommand::Type;
        libraryConfig.error.clear();
        libraryConfig.message.clear();
        libraryConfig.backup.clear();
        const auto failure = [&](std::string message) {
            libraryConfig.error = std::move(message);
            ++libraryConfig.revision;
        };
        if (!canManageLibrary()) {
            failure("Wait for the current library operation to finish.");
            return;
        }
        const auto type = command.type;
        const auto target = command.target;
        const auto text = command.url;
        if (type == Type::LibraryApply || type == Type::LibraryRekey || type == Type::LibraryDelete) {
            const bool rekey = type == Type::LibraryRekey;
            const bool deleting = type == Type::LibraryDelete;
            if (type == Type::LibraryApply && (!relocationPreview || !libraryConfig.preview || libraryConfig.preview->token != command.review)) {
                failure("Open a current library preview before applying changes.");
                return;
            }
            if (deleting) {
                const auto folder = std::ranges::find(libraryConfig.folders, target, &MusicFolder::id);
                if (folder == libraryConfig.folders.end() || folder->enabled) {
                    failure("Disable the library before deleting it.");
                    return;
                }
            }
            if (rekey && libraryConfig.folders.empty()) {
                failure("Add a music folder first.");
                return;
            }
            const auto backup = preferences / "Library Backups" /
                (std::to_string(SDL_GetTicksNS()) + "-" + std::to_string(SDL_rand_bits()));
            auto relocation = type == Type::LibraryApply ? std::move(relocationPreview) : std::nullopt;
            clearLibraryPreview();
            app.player.playing = false;
            const auto snapshot = settingsSnapshot();
            if (rekey) {
                rekeyProgress.checked.store(0, std::memory_order_relaxed);
                rekeyProgress.total.store(0, std::memory_order_relaxed);
            }
            libraryJob = startMusicJob([database, backup, snapshot, relocation = std::move(relocation),
                                        deleting, target, &rekeyProgress](std::stop_token stop) {
                std::filesystem::create_directories(backup);
                if (!saveConfigFile(backup / "playback.conf", snapshot))
                    throw std::runtime_error("DeckDS could not back up playback settings.");
                if (relocation)
                    relocateMusicLibrary(database, *relocation, backup / "library.sqlite", stop);
                else if (deleting)
                    deleteMusicFolder(database, target, backup / "library.sqlite", stop);
                else
                    rekeyMusicIndex(database, backup / "library.sqlite", rekeyProgress, stop);
                LibraryConfigResult result;
                result.folders = musicFolders(database);
                result.catalog = loadMusicIndex(database);
                result.aliases = musicIdAliases(database);
                result.backup = backup.string();
                result.rescan = relocation.has_value();
                result.message = result.rescan ? "Library relocated." : deleting ? "Library deleted." : "ReKey complete.";
                return result;
            });
            rekeying = rekey;
            return;
        }
        clearLibraryPreview();
        libraryJob = startMusicJob([database, type, target, text, settings = command.librarySettings,
                                    enabled = command.value != 0, &previousSyncUrl](std::stop_token stop) {
            LibraryConfigResult result;
            const auto syncUrl = settings ? std::optional<std::string_view>(settings->syncUrl) : std::nullopt;
            if (type == Type::LibraryAdd) {
                addMusicFolder(database, target, text, previousSyncUrl, syncUrl.value_or(std::string_view{}));
                result.rescan = true;
                result.message = "Music folder added.";
            } else if (type == Type::LibraryRename) {
                renameMusicFolder(database, target, text, syncUrl);
                result.message = "Library settings saved.";
            } else if (type == Type::LibrarySyncUrl) {
                setMusicSyncUrl(database, target, text);
                result.message = text.empty() ? "Sync URL cleared." : "Sync URL saved.";
            } else if (type == Type::LibrarySetEnabled) {
                setMusicFolderEnabled(database, target, enabled);
                result.catalog = loadMusicIndex(database);
                result.aliases = musicIdAliases(database);
                result.rescan = enabled;
                result.message = enabled ? "Library enabled." : "Library disabled.";
            } else {
                result.relocation = previewMusicRelocation(database, target, text, stop, settings);
            }
            result.folders = musicFolders(database);
            return result;
        });
    };
    if ((!showStartup && !openWindows()) || !prepareUi())
        return 1;
    auto* textWindow = windows.back()->window;
    const auto picker = std::make_shared<FolderPicker>();
    bool choosingMusicFolder = false;
    const auto webState = [&] {
        WebConfigState state;
        state.folder = libraryConfig.folders.size() <= 1 ? musicPath.string()
            : std::to_string(libraryConfig.folders.size()) + " music folders";
        state.tracks = app.player.hasMediaLibrary() ? app.player.activeLibrarySize() : 0;
        state.message = libraryMessage;
        state.canScan = !choosingMusicFolder && !libraryJob.valid() && app.canScanMusic();
        state.review = app.missingMusicReview();
        state.missing = app.missingMusicFiles();
        state.removing = app.removingMusicFiles();
        state.settings = app.webSettings();
        const auto accents = accentPresets(app.theme);
        std::ranges::transform(accents, state.accents.begin(), &AccentPreset::name);
        state.playback = app.webPlayback();
        if (libraryJob.valid())
            state.playback.available = false;
        state.ota = ota;
        state.wifi = webWifi.state();
        state.bluetooth = app.webBluetooth();
        state.libraryConfig = libraryConfig;
        state.libraryConfig.busy = choosingMusicFolder || !canManageLibrary();
        if (rekeying)
            state.libraryConfig.rekey = WebConfigState::Scan{rekeyProgress.checked.load(std::memory_order_acquire),
                                                           rekeyProgress.total.load(std::memory_order_relaxed), false};
        if (const auto* track = app.player.track()) {
            state.track = track->title;
            state.artist = track->artist;
        }
        if (app.musicScan)
            state.scan = WebConfigState::Scan{app.musicScan->checked, app.musicScan->total,
                                            app.musicScan->mode == MusicScanMode::Full};
        return state;
    };
    app.refreshBluetoothDevices();
    if (startup) {
        const auto ip = startupNetworkAddress();
        bootStatus(Step::Network, ip.empty() ? Status::Warning : Status::Ok, ip.empty() ? "NO IPV4" : ip);
    }
    if (WebConfig::supported()) {
        bootStatus(Step::Web, Status::Checking);
        presentBoot();
        if (web.start(preferences, webState())) {
            bootStatus(Step::Web, Status::Ok);
            SDL_Log("Web Config is listening on 0.0.0.0:8080");
        } else {
            bootStatus(Step::Web, Status::Failed);
            SDL_Log("Web Config: %s", web.error().c_str());
        }
    } else {
        bootStatus(Step::Web, Status::Warning, "UNAVAILABLE");
    }
    if (kiosk)
        SDL_HideCursor();

    const auto findWindow = [&](SDL_WindowID id) -> Window* {
        for (const auto& window : windows)
            if (SDL_GetWindowID(window->window) == id)
                return window.get();
        return nullptr;
    };

    std::map<SDL_JoystickID, SDL_Gamepad*> gamepads;
    const auto openPad = [&](SDL_JoystickID id) {
        if (!gamepads.contains(id))
            if (auto* pad = SDL_OpenGamepad(id)) {
                gamepads.emplace(id, pad);
                SDL_Log("Gamepad connected: %s", textOrEmpty(SDL_GetGamepadName(pad)).c_str());
            }
    };
    if (int count = 0; auto* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; ++i)
            openPad(ids[i]);
        SDL_free(ids);
    }
    unsigned startupFrames = 0;
    if (startup) {
        bootStatus(Step::Gamepad, gamepads.empty() ? Status::Warning : Status::Ok,
                   gamepads.empty() ? "NONE FOUND" : "");
        mpris.update(!libraryJob.valid());
        if (mpris.ready())
            bootStatus(Step::Media, Status::Ok);
        presentBoot();
        startupFrames = startup->frames();
        startup.reset();
    }

    bool running = true, enteringText = false;
    bool triggerLeft = false, triggerRight = false;
    bool restoreBacklight = nibosShortcuts;
    constexpr Uint64 activeFrameNs = 15'500'000ULL;
    Uint64 tick = SDL_GetTicksNS();
    Uint64 nextBatteryPoll = 0;
    Uint64 nextBrightnessPoll = 0;
    Uint64 nextWifiPoll = 0;
    std::future<std::optional<bool>> wifiRadioTask;
    std::optional<bool> requestedWifiRadio;
    constexpr Uint64 saveInterval = 3'000'000'000ULL;
    Uint64 nextSettingsSave = tick + saveInterval;
    Uint64 nextWebPublish = 0;
    Uint64 nextDebugPublish = 0;
    std::future<std::string> screenshotEncoding;
    double frameMs = 0;
    int batteryPercent = -1;
    SDL_PowerState powerState = SDL_POWERSTATE_UNKNOWN;
    std::optional<WebDebugState::ControllerEvent> lastControllerEvent;
#ifdef DECKDS_CARPLAY
    Window* const carPlayWindow = nibosShortcuts || carPlayPreview ? windows.back().get() : nullptr;
    const auto carPlayVisible = [carPlayWindow] { return carPlayWindow && carPlayWindow->showingCarPlay; };
    const Uint32 carPlayFrameEvent = carPlayWindow ? SDL_RegisterEvents(1) : 0;
    const auto carAudioFile = configFile("car-audio.conf");
    bool carVolumesLoaded = false;
    const auto configureCarAudio = [&] {
        if (nibosShortcuts && carPlayWindow->carPlay)
            carPlayWindow->carPlay->configureAudio(app.carPlaySpeaker, app.carPlayAudioEnabled,
                carVolumesLoaded ? std::optional(app.carPlayVolume) : std::nullopt);
    };
    const auto setCarPlayEnabled = [&](bool enabled) {
        if (app.carPlayEnabled == enabled)
            return;
        app.carPlayEnabled = enabled;
        if (enabled) {
            carPlayWindow->carPlay = std::make_unique<carplayds::Panel>(carPlayFrameEvent);
            configureCarAudio();
        } else {
            if (carPlayVisible())
                carPlayWindow->toggleCarPlay(app);
            carPlayWindow->carPlay.reset();
            app.carPlayConnected = false;
            if (app.player.callInProgress()) {
                app.player.pause();
                app.player.setPhoneCallActive(false);
            }
        }
    };
    const auto carAudioSettings = [&] {
        return std::tuple{app.carPlaySpeaker, app.carPlayAudioEnabled, app.carPlayVolume};
    };
    const auto saveCarAudio = [&] {
        if (carAudioFile.empty())
            return false;
        std::ostringstream settings;
        settings << (app.carPlaySpeaker ? "speaker" : "system") << '\n'
                 << (app.carPlayAudioEnabled ? "audio-on" : "audio-off") << '\n';
        for (const int volume : app.carPlayVolume)
            settings << volume << ' ';
        settings << '\n';
        return saveConfigFile(carAudioFile, settings.str());
    };
    std::string carPlayModeHelper;
    std::future<CarPlayModeResult> carPlayModeTask;
    if (carPlayWindow) {
        app.carPlayAvailable = true;
        if (std::ifstream route(carAudioFile); route) {
            std::string output, audioMode;
            route >> output >> audioMode;
            app.carPlaySpeaker = output != "system";
            app.carPlayAudioEnabled = audioMode != "audio-off";
            std::array<int, 4> volumes{};
            if (route >> volumes[0] >> volumes[1] >> volumes[2] >> volumes[3]) {
                carVolumesLoaded = true;
                for (size_t i = 0; i < volumes.size(); ++i)
                    app.carPlayVolume[i] = std::clamp(volumes[i], 0, 100);
                if (audioMode == "calls-off") {
                    bool media = true, navigation = true, siri = true;
                    if (route >> media >> navigation >> siri)
                        app.carPlayAudioEnabled = media || navigation || siri;
                }
            }
        }
        if (const auto* helper = std::getenv("CARPLAYDS_MODE_HELPER"); helper && *helper)
            carPlayModeHelper = helper;
        else if (nibosShortcuts)
            carPlayModeHelper = "/usr/local/libexec/carplayds-mode";
        std::error_code helperError;
        if (!carPlayModeHelper.empty() && std::filesystem::is_regular_file(carPlayModeHelper, helperError)) {
            app.carPlaySwitch = DeckUi::CarPlaySwitch::Busy;
            carPlayModeTask = std::async(std::launch::async, changeCarPlayMode, carPlayModeHelper, "status");
        } else {
            setCarPlayEnabled(true);
        }
    }
    auto savedCarAudio = carAudioSettings();
    Uint64 carAudioSaveDue = 0;
    Uint64 nextCarPlayPoll = 0;
    bool switchPressed = false;
#endif
    while (running) {
        bool settingsInput = false;
        SDL_Event event;
#ifdef DECKDS_CARPLAY
        if (carPlayWindow && carPlayWindow->carPlay) {
            if (const auto call = carPlayWindow->carPlay->phoneCallActive())
                app.player.setPhoneCallActive(*call);
        }
        const Uint64 frameDeadline = tick + activeFrameNs;
        bool presentedCarPlayEarly = false;
        const auto pollEvent = [&] {
            if (SDL_PollEvent(&event))
                return true;
            if (!running || !carPlayVisible() || app.displaysOff())
                return false;
            const Uint64 now = SDL_GetTicksNS();
            const auto waitMs = now < frameDeadline ? static_cast<int>((frameDeadline - now) / 1'000'000ULL) : 0;
            return waitMs > 0 && SDL_WaitEventTimeout(&event, waitMs);
        };
        while (pollEvent()) {
            if (carPlayFrameEvent && event.type == carPlayFrameEvent) {
                if (carPlayWindow->carPlay)
                    carPlayWindow->carPlay->acknowledgeFrameEvent();
                // Keep the DeckDS update on schedule even when frames arrive in bursts.
                if (running && !presentedCarPlayEarly && carPlayVisible() && !app.displaysOff() &&
                    SDL_GetTicksNS() < frameDeadline) {
                    carPlayWindow->render(app);
                    presentedCarPlayEarly = true;
                }
                continue;
            }
#else
        while (SDL_PollEvent(&event)) {
#endif
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                running = false;
                break;
#ifdef DECKDS_CARPLAY
            case SDL_EVENT_WINDOW_EXPOSED:
            case SDL_EVENT_WINDOW_RESTORED:
                if (carPlayVisible() && SDL_GetWindowID(carPlayWindow->window) == event.window.windowID)
                    carPlayWindow->carPlayFramePresented = false;
                break;
#endif
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                app.cancelInput();
#ifdef DECKDS_CARPLAY
                switchPressed = false;
                if (carPlayVisible() && SDL_GetWindowID(carPlayWindow->window) == event.window.windowID)
                    carPlayWindow->carPlay->releaseTouch();
#endif
                if (auto* view = findWindow(event.window.windowID)) {
                    view->pointerDown = false;
                    view->studio.cancel(app);
                }
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                settingsInput |= !event.key.repeat;
                const bool down = event.type == SDL_EVENT_KEY_DOWN;
                auto key = event.key.key;
                const bool physicalBack = nibosShortcuts && (key == SDLK_AC_BACK || key == SDLK_SLEEP);
                if (physicalBack)
                    lastControllerEvent = WebDebugState::ControllerEvent{"Back", SDL_GetTicks(), down};
#ifdef DECKDS_CARPLAY
                if (app.canOpenCarPlay() && (physicalBack || (carPlayPreview && key == SDLK_F3))) {
                    if (!event.key.repeat) {
                        if (down)
                            switchPressed = true;
                        else if (std::exchange(switchPressed, false)) {
                            if (app.carSettingsOpenedFromCarPlay()) {
                                app.cancelInput();
                                app.closeCarSettings();
                            } else {
                                carPlayWindow->toggleCarPlay(app);
                            }
                        }
                    }
                    break;
                }
#endif
                if (physicalBack)
                    break;
                const bool playPauseShortcut = nibosShortcuts && key == SDLK_MEDIA_PLAY_PAUSE;
#ifdef DECKDS_CARPLAY
                if (carPlayVisible() && key != SDLK_VOLUMEUP && key != SDLK_VOLUMEDOWN && key != SDLK_POWER) {
                    if (down && !app.displaysOff() &&
                        (!event.key.repeat || key == SDLK_UP || key == SDLK_DOWN || key == SDLK_LEFT || key == SDLK_RIGHT))
                        carPlayWindow->carPlayKey(playPauseShortcut ? SDLK_SPACE : key);
                    break;
                }
#endif
                if (playPauseShortcut) {
                    key = SDLK_SPACE;
                    lastControllerEvent = WebDebugState::ControllerEvent{"Play/Pause", SDL_GetTicks(), down};
                }
                for (const auto& view : windows)
                    if (view->kind == Window::Pane::Both)
                        view->studio.keyVisual(app, key, down);
                app.key(key, down, event.key.repeat, playPauseShortcut);
                break;
            }
            case SDL_EVENT_TEXT_INPUT:
#ifdef DECKDS_CARPLAY
                if (carPlayVisible())
                    break;
#endif
                app.text(event.text.text, true);
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                openPad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (const auto found = gamepads.find(event.gdevice.which); found != gamepads.end()) {
                    SDL_Log("Gamepad disconnected: %s", textOrEmpty(SDL_GetGamepadName(found->second)).c_str());
                    SDL_CloseGamepad(found->second);
                    gamepads.erase(found);
                }
                app.cancelInput();
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP: {
                settingsInput = true;
                const auto found = gamepads.find(event.gbutton.which);
                SDL_Gamepad* pad = found != gamepads.end() ? found->second : nullptr;
                const auto* button = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(event.gbutton.button));
                if (button)
                    lastControllerEvent = WebDebugState::ControllerEvent{button, SDL_GetTicks(),
                                                                         event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN};
#ifdef DECKDS_CARPLAY
                if (carPlayVisible()) {
                    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && !app.displaysOff()) {
                        const bool functionOne = event.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE &&
                            isRgDsPlusGamepad(pad);
                        carPlayWindow->carPlayKey(functionOne ? SDLK_HOME : controllerKey(pad, event.gbutton.button));
                    }
                    break;
                }
#endif
                if (const auto key = controllerKey(pad, event.gbutton.button); key != SDLK_UNKNOWN)
                    app.key(key, event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN, false, true);
                break;
            }
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
#ifdef DECKDS_CARPLAY
                if (carPlayVisible()) {
                    if (!app.displaysOff())
                        carPlayWindow->carPlayAxis(event.gaxis.axis, event.gaxis.value);
                    break;
                }
#endif
                if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
                    if (const auto found = gamepads.find(event.gaxis.which); found != gamepads.end()) {
                        app.analog(SDL_GetGamepadAxis(found->second, SDL_GAMEPAD_AXIS_LEFTX) / 32768.f,
                                   SDL_GetGamepadAxis(found->second, SDL_GAMEPAD_AXIS_LEFTY) / 32768.f);
                    }
                }
                if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
                    auto& sticky = event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? triggerLeft : triggerRight;
                    const bool down = sticky ? event.gaxis.value > 12000 : event.gaxis.value > 18000;
                    if (down != sticky)
                        app.key(event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? SDLK_LEFTBRACKET : SDLK_RIGHTBRACKET,
                                down, false, true);
                    sticky = down;
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
#ifdef DECKDS_CARPLAY
                if (carPlayVisible())
                    break;
#endif
                if (auto* view = findWindow(event.wheel.windowID); view && view->kind != Window::Pane::Upper) {
                    float dx = event.wheel.x, dy = event.wheel.y;
                    if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                        dx = -dx;
                        dy = -dy;
                    }
                    if (view->kind == Window::Pane::Both)
                        view->studio.wheel(app, event.wheel.mouse_x, event.wheel.mouse_y, dx, dy, SDL_GetModState());
                    else if (inside(view->lower, event.wheel.mouse_x, event.wheel.mouse_y))
                        app.wheel(dy);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                settingsInput = true;
                if (auto* view = findWindow(event.button.windowID); view && view->kind != Window::Pane::Upper) {
                    const float x = event.button.x, y = event.button.y;
                    const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
#ifdef DECKDS_CARPLAY
                    if (view->showingCarPlay) {
                        if (!app.displaysOff() && event.button.button == SDL_BUTTON_LEFT)
                            view->carPlay->touch(down ? carplayds::Panel::Touch::Down : carplayds::Panel::Touch::Up, x, y);
                        break;
                    }
#endif
                    if (view->kind == Window::Pane::Both) {
                        view->studio.mouseButton(app, event.button.button, down, x, y);
                    } else if (event.button.button == SDL_BUTTON_LEFT &&
                               view->lower.w > 0 && view->lower.h > 0 &&
                               (down ? inside(view->lower, x, y) : view->pointerDown)) {
                        app.pointer((x - view->lower.x) * 1024 / view->lower.w,
                                    (y - view->lower.y) * 768 / view->lower.h, down ? 0 : 2);
                        view->pointerDown = down;
                    }
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (auto* view = findWindow(event.motion.windowID); view) {
#ifdef DECKDS_CARPLAY
                    if (view->showingCarPlay) {
                        if (!app.displaysOff())
                            view->carPlay->touch(carplayds::Panel::Touch::Move, event.motion.x, event.motion.y);
                        break;
                    }
#endif
                    if (view->kind == Window::Pane::Both)
                        view->studio.mouseMotion(app, event.motion.x, event.motion.y);
                    else if (view->pointerDown && view->lower.w > 0 && view->lower.h > 0)
                        app.pointer((event.motion.x - view->lower.x) * 1024 / view->lower.w,
                                    (event.motion.y - view->lower.y) * 768 / view->lower.h, 1);
                }
                break;
            default:
                break;
            }
        }
        bool wantsText = app.textInput();
#ifdef DECKDS_CARPLAY
        if (carPlayWindow) {
            if (carPlayModeTask.valid() && carPlayModeTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                const auto result = carPlayModeTask.get();
                if (result.enabled)
                    setCarPlayEnabled(*result.enabled);
                app.carPlaySwitch = result.success ? DeckUi::CarPlaySwitch::Ready : DeckUi::CarPlaySwitch::Failed;
            }
            if (std::exchange(app.carPlayToggleRequested, false) && !carPlayModeTask.valid()) {
                app.carPlaySwitch = DeckUi::CarPlaySwitch::Busy;
                switchPressed = false;
                carPlayModeTask = std::async(std::launch::async, changeCarPlayMode, carPlayModeHelper,
                                            app.carPlayEnabled ? "off" : "on");
            }
            if (carPlayWindow->carPlay && carPlayWindow->carPlay->takeCarSettingsRequest() && carPlayVisible()) {
                carPlayWindow->toggleCarPlay(app);
                app.showCarSettings(true);
            }
            if (std::exchange(app.carPlayResumeRequested, false) && app.canOpenCarPlay() && !carPlayVisible())
                carPlayWindow->toggleCarPlay(app);
            if (carPlayWindow->carPlay && !carVolumesLoaded && app.carPlayVolume == std::get<2>(savedCarAudio)) {
                if (const auto reported = carPlayWindow->carPlay->reportedAudioVolumes()) {
                    app.carPlayVolume = *reported;
                    std::get<2>(savedCarAudio) = *reported;
                    carVolumesLoaded = true;
                }
            }
            const auto carAudio = carAudioSettings();
            if (carAudio != savedCarAudio) {
                carVolumesLoaded = true;
                configureCarAudio();
                savedCarAudio = carAudio;
                carAudioSaveDue = SDL_GetTicksNS() + 350'000'000ULL;
            }
            if (carAudioSaveDue && (settingsInput || SDL_GetTicksNS() >= carAudioSaveDue)) {
                carAudioSaveDue = saveCarAudio() ? 0 : SDL_GetTicksNS() + 350'000'000ULL;
            }
        }
        if (carPlayVisible()) {
            wantsText = false;
            if (app.displaysOff())
                carPlayWindow->carPlay->releaseTouch();
        }
#endif
        if (wantsText != enteringText) {
            enteringText = wantsText;
            if (enteringText) SDL_StartTextInput(textWindow);
            else SDL_StopTextInput(textWindow);
        }
        const Uint64 frameTargetNs = app.displaysOff() ? 50'000'000ULL : activeFrameNs;
        Uint64 now = SDL_GetTicksNS();
        if (now - tick < frameTargetNs) {
            SDL_DelayNS(frameTargetNs - (now - tick));
            now = SDL_GetTicksNS();
        }
        const double step = (now - tick) / 1.e9;
        const double dt = std::min(step, .1);
        frameMs = frameMs ? std::lerp(frameMs, step * 1000, .08) : step * 1000;
        tick = now;
        if (now >= nextBatteryPoll) {
            powerState = SDL_GetPowerInfo(nullptr, &batteryPercent);
            app.batteryPercent = powerState == SDL_POWERSTATE_NO_BATTERY ? 100 : batteryPercent;
            app.batteryCharging = powerState == SDL_POWERSTATE_CHARGING;
            nextBatteryPoll = now + 1'000'000'000ULL;
        }
        if (kiosk && now >= nextBrightnessPoll) {
            app.refreshHardwareBacklight();
            nextBrightnessPoll = now + 250'000'000ULL;
        }
        if (now >= nextWifiPoll) {
            app.wifiConnected = isWifiConnected();
            if (web.running())
                webWifi.refreshLink(app.wifiConnected);
            nextWifiPoll = now + 3'000'000'000ULL;
        }
#ifdef DECKDS_CARPLAY
        if (carPlayWindow && carPlayWindow->carPlay && now >= nextCarPlayPoll) {
            app.carPlayConnected = carPlayWindow->carPlay->connected();
            nextCarPlayPoll = now + 500'000'000ULL;
        }
#endif
        bool scanFromWeb = false;
        if (web.running()) {
            using Type = WebConfigCommand::Type;
            for (auto& command : web.takeCommands()) {
                switch (command.type) {
                case Type::QuickScan:
                case Type::FullScan:
                    if (!app.musicRescanRequested && !choosingMusicFolder && !libraryJob.valid() && app.canScanMusic()) {
                        scanFromWeb = true;
                        app.musicRescanRequested = command.type == Type::QuickScan ? MusicScanMode::Quick : MusicScanMode::Full;
                    }
                    break;
                case Type::KeepMissing:
                case Type::RemoveMissing:
                    if (app.missingMusicReview() == command.review)
                        app.answerMissingFiles(command.type == Type::RemoveMissing);
                    break;
                case Type::Setting:
                    app.setWebSetting(command.setting, command.value, command.theme);
                    settingsInput = true;
                    break;
                case Type::Playback:
                    if (!libraryJob.valid())
                        app.applyWebPlayback(command.playback);
                    settingsInput = true;
                    nextWebPublish = 0;
                    break;
                case Type::OtaUrl:
                    saveWebUrl(ota, otaFile, command.url, "DeckDS could not save the OTA URL.");
                    nextWebPublish = 0;
                    break;
                case Type::LibraryCachePath: {
                    auto& cache = libraryConfig.cache;
                    ++cache.revision;
                    cache.error.clear();
                    if (command.target != cache.path) {
                        if (!cacheFile.empty() && saveConfigFile(cacheFile, command.target)) {
                            cache.path = std::move(command.target);
                            applyMediaCachePath(cache);
                        } else {
                            cache.error = "DeckDS could not save the cache path.";
                        }
                    }
                    nextWebPublish = 0;
                    break;
                }
                case Type::WifiScan:
                case Type::WifiConnect:
                case Type::WifiConnectManual:
                    webWifi.start(std::move(command));
                    nextWebPublish = 0;
                    break;
                case Type::BluetoothRefreshPaired:
                case Type::BluetoothScan:
                case Type::BluetoothConnect:
                case Type::BluetoothForget:
                    app.applyWebBluetooth(command.type, command.target);
                    nextWebPublish = 0;
                    break;
                case Type::LibraryAdd:
                case Type::LibraryRename:
                case Type::LibrarySyncUrl:
                case Type::LibrarySetEnabled:
                case Type::LibraryDelete:
                case Type::LibraryRekey:
                case Type::LibraryPreviewRelocate:
                case Type::LibraryApply:
                    if (!choosingMusicFolder)
                        startLibraryCommand(command);
                    else {
                        libraryConfig.error = "Close the folder picker first.";
                        ++libraryConfig.revision;
                    }
                    nextWebPublish = 0;
                    break;
                }
            }
            webWifi.update();
        }
        if (std::exchange(app.musicFolderRequested, false) && !choosingMusicFolder && canManageLibrary()) {
            choosingMusicFolder = true;
            const auto location = availableMusicPath(musicPath);
            const auto initialFolder = location.string();
            SDL_ShowOpenFolderDialog(musicFolderChosen, new std::shared_ptr<FolderPicker>(picker), textWindow,
                                     initialFolder.empty() ? nullptr : initialFolder.c_str(), false);
        }
        if (choosingMusicFolder) {
            std::optional<FolderChoice> choice;
            {
                const std::lock_guard lock(picker->mutex);
                choice = std::exchange(picker->choice, std::nullopt);
            }
            if (choice) {
                choosingMusicFolder = false;
                if (!choice->path.empty()) {
                    auto selected = availableMusicPath(choice->path);
                    if (!selected.empty()) {
                        if (!settingsPath.empty())
                            saveChangedSettings();
                        WebConfigCommand command{WebConfigCommand::Type::LibraryAdd};
                        command.target = selected.string();
                        startLibraryCommand(command);
                    } else {
                        choice->error = "The selected folder is unavailable.";
                    }
                }
                if (!choice->error.empty())
                    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Music Folder", choice->error.c_str(), textWindow);
            }
        }
        if (const auto mode = std::exchange(app.musicRescanRequested, std::nullopt);
            mode && !choosingMusicFolder && app.canScanMusic()) {
            if (startMusicScan(*mode)) {
                libraryConfig.error.clear();
                libraryConfig.message.clear();
                libraryConfig.backup.clear();
            } else if (!scanFromWeb) {
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Music Library", "Another library operation is running.", textWindow);
            }
        }
        if (const auto decision = std::exchange(app.musicMissingDecision, std::nullopt); decision) {
            auto paths = std::exchange(pendingMissingPaths, {});
            if (*decision) {
                missingCleanup = startMusicJob([database, paths = std::move(paths)](std::stop_token stop) {
                    return removeMissingMusic(paths, stop, database);
                });
            } else {
                libraryMessage = "Missing entries kept.";
            }
        }
        if (missingCleanup.valid() && missingCleanup.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                const auto removed = missingCleanup.get();
                if (!removed.empty()) {
                    app.removeMediaTracks(removed);
                    if (!settingsPath.empty())
                        saveChangedSettings();
                }
                SDL_Log("Removed %zu missing files from the music index", removed.size());
                libraryMessage = removed.empty() ? "The missing entries are back in the library."
                    : "Removed " + std::to_string(removed.size()) + (removed.size() == 1 ? " entry." : " entries.");
            } catch (const std::exception& error) {
                SDL_Log("Unable to remove missing files: %s", error.what());
                libraryMessage = "Unable to remove missing entries.";
                libraryConfig.error = libraryMessage;
                if (!web.running())
                    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Music Library", error.what(), textWindow);
            }
            app.dismissMissingFiles();
        }
        if (libraryJob.valid() && libraryJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            rekeying = false;
            ++libraryConfig.revision;
            nextWebPublish = 0;
            try {
                auto result = libraryJob.get();
                const bool firstLibrary = !app.musicFolderSelected && !result.folders.empty();
                setFolders(std::move(result.folders));
                if (result.relocation) {
                    relocationPreview = std::move(result.relocation);
                    const auto& plan = *relocationPreview;
                    WebConfigState::LibraryConfig::Preview preview;
                    preview.destination = plan.destination;
                    preview.token = ++nextPreviewToken;
                    preview.matched = plan.matched;
                    preview.missing = plan.missing.size();
                    const auto listed = std::min<size_t>(plan.missing.size(), 100);
                    preview.unmatched.assign(plan.missing.begin(), plan.missing.begin() + listed);
                    std::string report;
                    for (const auto& path : plan.missing)
                        report += path + '\n';
                    web.publishLibraryReport(preview.token, std::move(report));
                    libraryConfig.preview = std::move(preview);
                }
                if (result.catalog) {
                    const auto before = settingsSnapshot();
                    aliases = std::move(result.aliases);
                    app.useMediaLibrary(std::move(*result.catalog));
                    std::istringstream snapshot(before);
                    app.loadSettings(snapshot, aliases);
                    settingsNeedWrite = true;
                    saveChangedSettings();
                    if (settingsNeedWrite)
                        libraryConfig.error = "Library updated. DeckDS could not save the playback settings.";
                } else if (firstLibrary) {
                    app.player.setMediaLibrary({});
                }
                libraryConfig.message = std::move(result.message);
                libraryConfig.backup = std::move(result.backup);
                if (result.rescan)
                    startMusicScan();
            } catch (const std::exception& error) {
                libraryConfig.error = error.what();
                libraryMessage = "Library operation failed.";
                SDL_Log("Library operation failed: %s", error.what());
            }
        }
        if (musicScan.valid()) {
            if (!choosingMusicFolder && musicScan.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                app.musicScan.reset();
                try {
                    auto library = musicScan.get();
                    SDL_Log("Music library indexed %zu tracks (%zu probed, %zu cached, %zu skipped, %zu missing)",
                            library.files.size(), library.probed, library.reused, library.skipped, library.missing);
                    auto missing = std::move(library.missingPaths);
                    if (library.unavailable)
                        libraryMessage = std::to_string(library.unavailable) +
                            (library.unavailable == 1 ? " music folder unavailable." : " music folders unavailable.");
                    else
                        libraryMessage = library.files.empty() ? DeckUi::noMediaFile : "";
                    app.mediaStatus = libraryMessage;
                    app.player.refreshMediaLibrary(std::move(library));
                    if (!missing.empty()) {
                        libraryMessage.clear();
                        pendingMissingPaths = std::move(missing);
                        app.reportMissingFiles(pendingMissingPaths.size());
                    }
                } catch (const std::exception& error) {
                    SDL_Log("Music library scan failed: %s", error.what());
                    libraryMessage = "Unable to scan the music folder.";
                    libraryConfig.error = libraryMessage;
                    app.mediaStatus = libraryMessage;
                }
            } else {
                app.musicScan->checked = scanProgress.checked.load(std::memory_order_acquire);
                app.musicScan->total = scanProgress.total.load(std::memory_order_relaxed);
            }
        }
        app.update(dt);
        if (manageWifiRadio) {
            using State = DeckUi::WifiRadioState;
            const auto enabled = app.desiredWifiEnabled();
            if (wifiRadioTask.valid() && wifiRadioTask.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                const auto powered = wifiRadioTask.get();
                if (requestedWifiRadio == enabled) {
                    app.wifiRadio = !powered ? State::Failed : *powered ? State::On : State::Off;
                    if (powered && !*powered)
                        app.wifiConnected = false;
                }
                nextWifiPoll = 0;
            }
            if (enabled && !wifiRadioTask.valid() && (requestedWifiRadio != enabled || app.wifiRadio == State::Updating)) {
                requestedWifiRadio = enabled;
                app.wifiRadio = State::Updating;
                wifiRadioTask = std::async(std::launch::async, setWifiRadioEnabled, *enabled);
            }
        }
        mpris.update(!libraryJob.valid());
        const bool settingsClosed = app.takeSettingsSyncRequest();
        if (!settingsPath.empty() && (settingsClosed || settingsInput || now >= nextSettingsSave)) {
            saveChangedSettings();
            if (settingsClosed)
                syncConfigFile(settingsPath);
            nextSettingsSave = now + saveInterval;
        }
#ifdef DECKDS_CARPLAY
        if (settingsClosed && carPlayWindow) {
            if (carAudioSaveDue && saveCarAudio())
                carAudioSaveDue = 0;
            syncConfigFile(carAudioFile);
        }
#endif
        if (web.running() && (settingsClosed || now >= nextWebPublish)) {
            web.publish(webState());
            nextWebPublish = now + 150'000'000ULL;
        }
        if (web.running() && now >= nextDebugPublish) {
            WebDebugState state;
            collectSystemDebug(state);
            state.version = textOrEmpty(SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_VERSION_STRING));
            const int sdlVersion = SDL_GetVersion();
            state.sdlVersion = std::to_string(SDL_VERSIONNUM_MAJOR(sdlVersion)) + '.' +
                               std::to_string(SDL_VERSIONNUM_MINOR(sdlVersion)) + '.' +
                               std::to_string(SDL_VERSIONNUM_MICRO(sdlVersion));
            state.mode = kiosk ? "kiosk" : separate ? "panels" : "studio";
            state.uptimeMs = SDL_GetTicks();
            state.frameMs = frameMs;
            state.powerState = debugPowerState(powerState);
            if (batteryPercent >= 0)
                state.batteryPercent = batteryPercent;
            state.wifiConnected = app.wifiConnected;
            state.bluetoothConnected = app.bluetoothConnected();
            state.lidClosed = app.lid;
            state.displaysOff = app.displaysOff();
            state.videoDriver = textOrEmpty(SDL_GetCurrentVideoDriver());
            int displayCount = 0;
            if (auto* ids = SDL_GetDisplays(&displayCount)) {
                for (int i = 0; i < displayCount; ++i)
                    if (const auto* mode = SDL_GetCurrentDisplayMode(ids[i]))
                        state.displays.push_back({textOrEmpty(SDL_GetDisplayName(ids[i])), mode->w, mode->h, mode->refresh_rate});
                SDL_free(ids);
            }
            for (const auto& window : windows)
                state.windows.push_back(window->debugState());
            state.audio.driver = textOrEmpty(SDL_GetCurrentAudioDriver());
            state.audio.playing = app.player.playing;
            if (const auto* track = app.player.track()) {
                state.audio.codec = track->format;
                state.audio.sourceRate = track->rate;
            }
            const auto format = app.player.audioFormat();
            state.audio.decoderHz = format.decoderHz;
            state.audio.deviceHz = format.deviceHz;
            state.audio.deviceChannels = format.deviceChannels;
            state.audio.deviceBufferFrames = format.deviceBufferFrames;
            SDL_free(SDL_GetTouchDevices(&state.touchDevices));
            for (const auto& [id, pad] : gamepads) {
                (void)id;
                state.gamepads.push_back(textOrEmpty(SDL_GetGamepadName(pad)));
            }
            state.lastControllerEvent = lastControllerEvent;
            state.tracks = app.player.hasMediaLibrary() ? app.player.activeLibrarySize() : 0;
            state.queue = app.player.queue.size();
            state.missing = app.missingMusicFiles();
            state.libraryStatus = libraryMessage;
            if (app.musicScan)
                state.scan = WebConfigState::Scan{app.musicScan->checked, app.musicScan->total,
                                                app.musicScan->mode == MusicScanMode::Full};
            state.logs = debugLog.recent();
            web.publishDebug(state);
            nextDebugPublish = now + 1'000'000'000ULL;
        }
        std::optional<DebugScreens> screens;
        if (web.running() && web.takeScreenshotRequest())
            screens.emplace();
        auto* screenshot = screens ? &*screens : nullptr;
        bool framePresented = true;
#ifdef DECKDS_CARPLAY
        const bool projectFirst = carPlayVisible() && !app.displaysOff();
        if (projectFirst)
            framePresented = carPlayWindow->render(app, screenshot);
#endif
        for (const auto& window : windows) {
#ifdef DECKDS_CARPLAY
            if (projectFirst && window.get() == carPlayWindow)
                continue;
#endif
            if (window->kind == Window::Pane::Both)
                window->studio.update(app, dt);
            framePresented = window->render(app, screenshot) && framePresented;
        }
        try {
            if (screens)
                screenshotEncoding = std::async(std::launch::async, encodeScreenshot, std::move(*screens));
            if (screenshotEncoding.valid() && screenshotEncoding.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                web.publishScreenshot(screenshotEncoding.get());
        } catch (const std::exception& error) {
            SDL_Log("Debug screenshot failed: %s", error.what());
            web.publishScreenshot({});
        }
        if (framePresented && restoreBacklight) {
            // The initial KMS modeset can overwrite the levels nibOS restored at boot.
            app.restoreHardwareBacklight();
            restoreBacklight = false;
        }
        if (startupFrames && framePresented) {
            SDL_Log("DeckDS startup handed off after %u presented frames at %llu ms", startupFrames,
                    static_cast<unsigned long long>(SDL_GetTicks()));
            startupFrames = 0;
        }
    }

#ifdef DECKDS_CARPLAY
    if (carAudioSaveDue)
        saveCarAudio();
#endif
    web.stop();
    if (!settingsPath.empty())
        saveChangedSettings();

    for (const auto& [id, gamepad] : gamepads) {
        (void)id;
        SDL_CloseGamepad(gamepad);
    }
    return 0;
}
int dumpViews(const std::filesystem::path& outDir, bool bluetoothDemo)
{
    const char* base = SDL_GetBasePath();
    if (!base)
        return 1;
    std::filesystem::create_directories(outDir);
    SDL_Window* win = SDL_CreateWindow("DeckDS Snapshot", 1024, 768, SDL_WINDOW_HIDDEN);
    if (!win)
        return 1;
    SDL_Renderer* ren = SDL_CreateRenderer(win, nullptr);
    if (!ren) {
        SDL_DestroyWindow(win);
        return 1;
    }
    SDL_Texture* topTex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, 1024, 768);
    SDL_Texture* botTex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, 1024, 768);
    SDL_Texture* fadeTex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, 1024, 768);
    if (fadeTex)
        SDL_SetTextureBlendMode(fadeTex, SDL_BLENDMODE_BLEND);

    {
        CoverLoader covers;
        Draw draw(ren, std::filesystem::path(base) / "fonts", covers);
        DeckUi ui;
        const char* names[] = {
            "00_deck", "01_albums", "02_albums_search", "03_songs", "04_songs_scroll",
            "05_order_songs", "06_artists", "07_playlists", "08_queue", "09_settings_accents_sfx",
            "10_vfd_amber_vu", "11_ceramic_cobalt", "12_settings_clock_12h",
            "13_settings_lid_close", "14_audio_output_10_devices"
        };
        constexpr int bluetoothView = 14;
        const int start = bluetoothDemo ? bluetoothView : 0;
        const int end = bluetoothDemo ? bluetoothView + 1 : bluetoothView;
        for (int i = start; i < end; ++i) {
            ui.configureSnapshot(i);
            draw.beginFrame();
            SDL_SetRenderTarget(ren, topTex);
            ui.upper(draw, fadeTex);
            if (SDL_Surface* sTop = SDL_RenderReadPixels(ren, nullptr)) {
                IMG_SavePNG(sTop, (outDir / (std::string(names[i]) + "_top.png")).string().c_str());
                SDL_DestroySurface(sTop);
            }
            SDL_SetRenderTarget(ren, botTex);
            ui.lower(draw);
            if (SDL_Surface* sBot = SDL_RenderReadPixels(ren, nullptr)) {
                IMG_SavePNG(sBot, (outDir / (std::string(names[i]) + "_bottom.png")).string().c_str());
                SDL_DestroySurface(sBot);
            }
        }
    }
    for (auto* t : {topTex, botTex, fadeTex})
        if (t) SDL_DestroyTexture(t);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    return 0;
}
}

int main(int argc, char** argv)
{
    bool separate = false, kiosk = false, swapDisplays = false, bluetoothDemo = false, showStartup = false;
    bool carPlayPreview = false;
    std::filesystem::path dumpDir, musicPath;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--panels") separate = true;
        else if (arg == "--kiosk") kiosk = separate = true;
        else if (arg == "--carplay") carPlayPreview = true;
        else if (arg == "--swap-displays") swapDisplays = true;
        else if (arg == "--startup-screen") showStartup = true;
        else if (arg == "--bluetooth-demo") bluetoothDemo = true;
        else if (arg == "--web-config") continue; // Earlier previews required this flag.
        else if (arg == "--music-path" && i + 1 < argc) {
            musicPath = argv[++i];
            if (musicPath.empty()) {
                std::cerr << "Music path must be a readable directory.\n";
                return 2;
            }
        }
        else if (arg == "--dump-views" && i + 1 < argc) dumpDir = argv[++i];
        else {
            std::cout << "Usage: DeckDS [--panels | --kiosk | --dump-views <dir>] [--swap-displays] [--startup-screen] "
                         "[--carplay] [--bluetooth-demo | --music-path <dir>]\n";
            return arg == "--help" ? 0 : 2;
        }
    }
    const auto startupCardStatus = showStartup ? textOrEmpty(std::getenv("DECKDS_STARTUP_SD_CARD")) : std::string{};
    if (!musicPath.empty() && startupCardStatus.empty()) {
        musicPath = availableMusicPath(musicPath);
        if (musicPath.empty()) {
            std::cerr << "Music path must be a readable directory.\n";
            return 2;
        }
    }
    if (carPlayPreview) {
#ifndef DECKDS_CARPLAY
        std::cerr << "--carplay requires a build with DECKDS_CARPLAY enabled.\n";
        return 2;
#else
        if (!dumpDir.empty()) {
            std::cerr << "--carplay requires a live preview.\n";
            return 2;
        }
        separate = true;
#endif
    }
    if (!musicPath.empty() && (bluetoothDemo || !dumpDir.empty())) {
        std::cerr << "--music-path opens the live preview and cannot be combined with demo or snapshot options.\n";
        return 2;
    }
    if (!musicPath.empty() && !mediaSupported()) {
        std::cerr << "--music-path requires a build with FFmpeg and SQLite development libraries.\n";
        return 2;
    }

    SDL_SetAppMetadata("DeckDS", "0.1", "org.deckds.native");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
    const SDL_InitFlags flags = dumpDir.empty() && !showStartup ? (SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)
                                                               : SDL_INIT_VIDEO;
    if (!SDL_Init(flags)) {
        SDL_Log("SDL initialization failed: %s", SDL_GetError());
        return 1;
    }
    if (!TTF_Init()) {
        SDL_Log("SDL_ttf initialization failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    const int result = dumpDir.empty() ? run(separate, kiosk, swapDisplays, bluetoothDemo, musicPath, showStartup,
                                            carPlayPreview, startupCardStatus)
                                       : dumpViews(dumpDir, bluetoothDemo);
    TTF_Quit();
    SDL_Quit();
    return result;
}

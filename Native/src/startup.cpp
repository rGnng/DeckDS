#include "startup.hpp"

#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <cstdint>
#include <ranges>
#include <string_view>
#include <utility>

#if defined(__linux__) || defined(__APPLE__)
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#endif

namespace {
struct Glyph { int advance, width, height, x, y; };
struct Kerning { uint16_t pair; int adjustment; };

#include "../assets/startup_font.inc"
#include "startup_build.inc"

// The reference layout is 1280 x 720, with the text anchored at the top left.
constexpr SDL_Color white{0xe8, 0xe8, 0xe8, 255};
constexpr SDL_Color green{0x54, 0xe0, 0x6b, 255};
constexpr SDL_Color yellow{0xf2, 0xd6, 0x4b, 255};
constexpr std::array<SDL_Color, 5> statusColors{{
    {0xff, 0xff, 0xff, 255}, {0xd6, 0xf4, 0xff, 255}, green,
    {0xf5, 0xc5, 0x42, 255}, {0xff, 0x4d, 0x4d, 255}
}};
constexpr std::string_view statusLabels[]{"---", "CHECKING", "OK", "WARN", "FAIL"};
constexpr std::string_view stepLabels[]{
    "DISPLAY", "AUDIO INIT", "MUSIC FOLDERS", "LIBRARY INDEX", "PLAYBACK STATE",
    "BLUETOOTH", "WEB CONFIG", "NETWORK", "GAMEPAD", "MEDIA CONTROLS", "SD CARD"
};
static_assert(std::size(stepLabels) == static_cast<size_t>(StartupScreen::Step::Count));
}

void StartupScreen::set(Step step, Status status, std::string text)
{
    rows[static_cast<size_t>(step)] = {status, std::move(text)};
}

bool StartupScreen::present(SDL_Renderer* renderer)
{
    if (!atlas) {
        auto* input = SDL_IOFromConstMem(startupAtlas, sizeof(startupAtlas));
        if (!input)
            return false;
        atlas.reset(IMG_LoadTexture_IO(renderer, input, true));
        if (!atlas)
            return false;
        SDL_SetTextureScaleMode(atlas.get(), SDL_SCALEMODE_LINEAR);
    }

    int width = 0, height = 0;
    if (!SDL_GetRenderOutputSize(renderer, &width, &height) || width <= 0 || height <= 0 ||
        !SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer))
        return false;
    const float scale = std::min(width / 1280.f, height / 720.f);
    bool drawn = true;
    const auto label = [&](int x, float y, std::string_view text, SDL_Color color) {
        SDL_SetTextureColorMod(atlas.get(), color.r, color.g, color.b);
        for (size_t i = 0; i < text.size(); ++i) {
            const unsigned char c = text[i];
            if (c < 32 || c > 90)
                continue;
            const int index = c - 32;
            const auto& glyph = startupGlyphs[index];
            if (glyph.width && glyph.height) {
                const SDL_FRect source{float(index % 8 * 32), float(index / 8 * 34),
                                       float(glyph.width), float(glyph.height)};
                const SDL_FRect target{(x + glyph.x) * scale, (y + glyph.y) * scale,
                                       glyph.width * scale, glyph.height * scale};
                drawn = SDL_RenderTexture(renderer, atlas.get(), &source, &target) && drawn;
            }
            int advance = glyph.advance;
            if (i + 1 < text.size()) {
                const auto pair = static_cast<uint16_t>((c << 8) | static_cast<unsigned char>(text[i + 1]));
                const auto kern = std::ranges::lower_bound(startupKerning, pair, {}, &Kerning::pair);
                if (kern != std::end(startupKerning) && kern->pair == pair)
                    advance += kern->adjustment;
            }
            x += (advance + 8) / 16;
        }
    };

    label(88, 62, startupTitle, white);
    label(114, 92, "DECKDS STARTUP", yellow);
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i == static_cast<size_t>(Step::SdCard) && rows[i].status == Status::Pending)
            continue;
        const int y = 130 + 32 * static_cast<int>(i);
        const auto status = static_cast<size_t>(rows[i].status);
        label(114, y, stepLabels[i], white);
        label(380, y, ":", white);
        label(390, y, rows[i].text.empty() ? statusLabels[status] : std::string_view(rows[i].text), statusColors[status]);
    }
    const float footer = height / scale - 150.f;
    label(88, footer, "ELAPSED TIME = " + std::to_string(presented), white);
    label(88, footer + 30, "PLEASE WAIT FOR BOOT", green);
    label(88, footer + 60, startupCompiledAt, white);

    if (!drawn || !SDL_RenderPresent(renderer))
        return false;
    ++presented;
    return true;
}

std::string startupNetworkAddress()
{
#if defined(__linux__) || defined(__APPLE__)
    ifaddrs* addresses = nullptr;
    if (getifaddrs(&addresses) == 0) {
        const std::unique_ptr<ifaddrs, decltype(&freeifaddrs)> links(addresses, freeifaddrs);
        for (auto* link = addresses; link; link = link->ifa_next) {
            if (!link->ifa_addr || link->ifa_addr->sa_family != AF_INET ||
                (link->ifa_flags & (IFF_UP | IFF_RUNNING | IFF_LOOPBACK)) != (IFF_UP | IFF_RUNNING))
                continue;
            const auto* address = reinterpret_cast<const sockaddr_in*>(link->ifa_addr);
            char ip[INET_ADDRSTRLEN]{};
            if (inet_ntop(AF_INET, &address->sin_addr, ip, sizeof(ip)))
                return ip;
        }
    }
#endif
    return {};
}

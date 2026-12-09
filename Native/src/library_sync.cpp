#include "library_sync.hpp"

#include <stdexcept>

namespace {
constexpr std::string_view syncApiPath = "/v1/library";
}

std::string syncServerUrl(std::string_view url)
{
    const auto scheme = url.find("://");
    if (scheme == std::string_view::npos || url.find_first_of("?#") != std::string_view::npos)
        return std::string(url);

    const auto authority = scheme + 3;
    const auto slash = url.find('/', authority);
    if (authority == url.size() || slash == authority)
        return std::string(url);
    auto path = slash == std::string_view::npos ? std::string_view{} : url.substr(slash);
    while (path.ends_with('/'))
        path.remove_suffix(1);
    if (path.empty() || path == syncApiPath)
        return std::string(url.substr(0, slash)) + '/';
    return std::string(url);
}

#if defined(DECKDS_WEB_CONFIG) && defined(DECKDS_FFMPEG)
#include <openssl/evp.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fstream>
#include <thread>
#include <unordered_set>

extern char** environ;

namespace {
std::string apiBaseUrl(const MusicFolder& folder)
{
    auto url = syncServerUrl(folder.syncUrl);
    if (const auto scheme = url.find("://"); scheme != std::string::npos)
        std::transform(url.begin(), url.begin() + static_cast<std::ptrdiff_t>(scheme), url.begin(),
                       [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; });
    if ((!url.starts_with("http://") && !url.starts_with("https://")) ||
        url.find_first_of("?#") != std::string::npos)
        throw std::runtime_error("Enter the sync server’s HTTP or HTTPS address.");
    while (url.ends_with('/'))
        url.pop_back();
    if (url.find('/', url.find("://") + 3) == std::string::npos)
        url += syncApiPath;
    return url;
}

void download(const std::string& url, const std::filesystem::path& path, const std::filesystem::path& headers,
              uintmax_t maxBytes, std::stop_token stop)
{
    std::vector<std::string> args{"curl", "--disable", "--silent", "--show-error", "--fail",
                                  "--globoff", "--proto", "=http,https", "--connect-timeout", "8",
                                  "--max-time", "240", "--max-filesize", std::to_string(maxBytes),
                                  "--output", path.string(), "--dump-header", headers.string(), "--", url};
    std::vector<char*> argv;
    for (auto& arg : args)
        argv.push_back(arg.data());
    argv.push_back(nullptr);
    pid_t child = 0;
    if (posix_spawnp(&child, "curl", nullptr, nullptr, argv.data(), environ) != 0)
        throw std::runtime_error("DeckDS needs curl to sync a library.");
    int status = 0;
    for (;;) {
        const auto waited = waitpid(child, &status, WNOHANG);
        if (waited == child)
            break;
        if (waited < 0 && errno != EINTR)
            throw std::runtime_error("Unable to wait for the download.");
        if (stop.stop_requested()) {
            kill(child, SIGKILL);
            while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
            throw std::runtime_error("Sync cancelled.");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        throw std::runtime_error(WIFEXITED(status) && WEXITSTATUS(status) == 63
            ? "There is not enough space for this download." : "The AudioTransfer server could not complete the request.");
}

int hexDigit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool digestText(std::string_view text)
{
    return text.size() == 64 && std::ranges::all_of(text, [](char c) { return hexDigit(c) >= 0; });
}

std::string decode(std::string_view text)
{
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        auto byte = static_cast<unsigned char>(text[i]);
        if (byte == '%') {
            if (i + 2 >= text.size() || hexDigit(text[i + 1]) < 0 || hexDigit(text[i + 2]) < 0)
                throw std::runtime_error("The sync manifest contains invalid text.");
            byte = static_cast<unsigned char>(hexDigit(text[i + 1]) * 16 + hexDigit(text[i + 2]));
            i += 2;
        }
        if (byte < 32 || byte == 127 || byte == '\\')
            throw std::runtime_error("The sync manifest contains an invalid path.");
        result.push_back(static_cast<char>(byte));
    }
    return result;
}

std::optional<std::string> responseHeader(const std::filesystem::path& path, std::string_view name)
{
    std::ifstream input(path);
    if (!input)
        throw std::runtime_error("Unable to read the sync response headers.");
    std::optional<std::string> result;
    const auto lowercase = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; };
    for (std::string line; std::getline(input, line);) {
        if (line.starts_with("HTTP/"))
            result.reset();
        const auto colon = line.find(':');
        if (colon == std::string::npos || !std::ranges::equal(std::string_view(line).substr(0, colon), name,
                [&](unsigned char left, unsigned char right) { return lowercase(left) == lowercase(right); }))
            continue;
        const auto first = line.find_first_not_of(" \t", colon + 1);
        const auto last = line.find_last_not_of(" \t\r");
        result = first == std::string::npos || last < first ? "" : line.substr(first, last - first + 1);
    }
    return result;
}

bool validRelative(const std::filesystem::path& path)
{
    return !path.empty() && !path.has_root_path() &&
        std::ranges::all_of(path, [](const auto& part) {
            const auto name = part.string();
            return !name.empty() && !name.starts_with('.') && name.find(':') == std::string::npos;
        });
}
}

bool librarySyncSupported() { return true; }

SyncManifest fetchSyncManifest(const MusicFolder& folder, const std::filesystem::path& scratch,
                               std::stop_token stop)
{
    const auto manifest = scratch / "manifest";
    const auto headers = scratch / "headers";
    download(apiBaseUrl(folder) + "/manifest", manifest, headers, 16 * 1024 * 1024, stop);
    std::ifstream input(manifest);
    std::string line;
    constexpr std::string_view prefix = "deckds-sync-v1\t";
    if (!std::getline(input, line) || !line.starts_with(prefix))
        throw std::runtime_error("The URL did not return an AudioTransfer library manifest.");
    if (decode(std::string_view(line).substr(prefix.size())) != folder.idNamespace)
        throw std::runtime_error("The server and DeckDS library namespaces do not match.");

    SyncManifest result;
    std::unordered_set<std::string> seen;
    while (std::getline(input, line)) {
        const auto split = line.find('\t');
        if (split == std::string::npos || !digestText(std::string_view(line).substr(0, split)))
            throw std::runtime_error("The sync manifest contains an invalid file revision.");
        auto relative = decode(std::string_view(line).substr(split + 1));
        if (!validRelative(relative) || std::filesystem::path(relative).generic_string() != relative ||
            !seen.insert(relative).second)
            throw std::runtime_error("The sync manifest contains an invalid or duplicate file path.");
        result.files.push_back({std::move(relative), line.substr(0, split)});
    }
    if (input.bad())
        throw std::runtime_error("Unable to read the sync manifest.");
    if (const auto count = responseHeader(headers, "X-DeckDS-Manifest-Count")) {
        if (*count != std::to_string(result.files.size()))
            throw std::runtime_error("The server sent an incomplete library manifest.");
        result.complete = true;
    }
    return result;
}

SyncDownload fetchSyncFile(const MusicFolder& folder, const SyncSourceFile& file,
                           const std::filesystem::path& scratch, std::stop_token stop)
{
    const auto path = scratch / "payload";
    const auto headers = scratch / "headers";
    const auto space = std::filesystem::space(scratch).available;
    if (space <= 1024 * 1024)
        throw std::runtime_error("There is not enough space to sync this library.");
    download(apiBaseUrl(folder) + "/files/" + file.revision + "?quality=" + std::to_string(folder.syncQuality),
             path, headers, space - 1024 * 1024, stop);
    SyncDownload result{responseHeader(headers, "X-DeckDS-Format").value_or(""),
                        responseHeader(headers, "X-DeckDS-SHA256").value_or("")};
    if ((result.format != "original" && (result.format != "m4a" || folder.syncQuality == 0)) ||
        !digestText(result.digest) || syncFileDigest(path, stop) != result.digest)
        throw std::runtime_error("The downloaded file failed verification.");
    return result;
}

std::string syncFileDigest(const std::filesystem::path& path, std::stop_token stop)
{
    std::ifstream input(path, std::ios::binary);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    const auto fail = [] { throw std::runtime_error("Unable to verify a library file."); };
    if (!input || !context || EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1)
        fail();
    std::array<char, 64 * 1024> buffer{};
    while (input.read(buffer.data(), buffer.size()) || input.gcount() > 0) {
        if (stop.stop_requested())
            throw std::runtime_error("Sync cancelled.");
        if (EVP_DigestUpdate(context.get(), buffer.data(), static_cast<size_t>(input.gcount())) != 1)
            fail();
    }
    std::array<unsigned char, 32> bytes{};
    unsigned int size = 0;
    if (!input.eof() || EVP_DigestFinal_ex(context.get(), bytes.data(), &size) != 1 || size != bytes.size())
        fail();
    constexpr std::string_view hex = "0123456789abcdef";
    std::string digest;
    for (const auto byte : bytes) {
        digest += hex[byte >> 4];
        digest += hex[byte & 15];
    }
    return digest;
}
#else
bool librarySyncSupported() { return false; }
SyncManifest fetchSyncManifest(const MusicFolder&, const std::filesystem::path&, std::stop_token)
{
    throw std::runtime_error("Library sync is unavailable in this build.");
}
SyncDownload fetchSyncFile(const MusicFolder&, const SyncSourceFile&, const std::filesystem::path&, std::stop_token)
{
    throw std::runtime_error("Library sync is unavailable in this build.");
}
std::string syncFileDigest(const std::filesystem::path&, std::stop_token)
{
    throw std::runtime_error("Library sync is unavailable in this build.");
}
#endif

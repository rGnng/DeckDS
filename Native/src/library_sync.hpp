#pragma once

#include "media.hpp"

struct SyncSourceFile {
    std::string relative, revision;
};

struct SyncManifest {
    std::vector<SyncSourceFile> files;
    bool complete = false;
};

struct SyncDownload {
    std::string format, digest;
};

std::string syncServerUrl(std::string_view url);
bool librarySyncSupported();
SyncManifest fetchSyncManifest(const MusicFolder& folder, const std::filesystem::path& scratch,
                               std::stop_token stop);
SyncDownload fetchSyncFile(const MusicFolder& folder, const SyncSourceFile& file,
                           const std::filesystem::path& scratch, std::stop_token stop);
std::string syncFileDigest(const std::filesystem::path& path, std::stop_token stop);

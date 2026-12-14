#pragma once
// Where the muxOS ISO is published. Change these constants, not the download logic.
namespace mux::release {
inline constexpr const char *kLatestReleaseApiUrl = "https://api.github.com/repos/mahfuz0712/muxOSForPC/releases/latest";
// Asset naming: muxos-<version>-amd64.iso and muxos-<version>-amd64.iso.sha256
inline constexpr const char *kIsoAssetPattern = "^muxos-.+-amd64\\.iso$";
inline constexpr const char *kChecksumSuffix = ".sha256";
inline constexpr const char *kAllowedScheme = "https";
} // namespace mux::release

#pragma once
// Where the muxOS ISO is published. Change these constants, not the download logic.
namespace mux::release {
// The list endpoint, not /releases/latest: "latest" never returns pre-releases and muxOS releases are
// published as pre-releases while alpha. The newest non-draft release with an ISO + .sha256 is used.
inline constexpr const char *kLatestReleaseApiUrl = "https://api.github.com/repos/mahfuz0712/muxOSForPC/releases?per_page=15";
// Asset naming: muxos-<version>-amd64.iso and muxos-<version>-amd64.iso.sha256
inline constexpr const char *kIsoAssetPattern = "^muxos-.+-amd64\\.iso$";
inline constexpr const char *kChecksumSuffix = ".sha256";
inline constexpr const char *kAllowedScheme = "https";
} // namespace mux::release

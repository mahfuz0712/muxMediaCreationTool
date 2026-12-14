#include "DeviceSafety.h"
#include "Sha256.h"
#include <algorithm>
#include <cctype>

namespace mux::write {
namespace {
bool allOf(const std::string &s, std::size_t from, std::size_t to, int (*pred)(int)) {
    return from < to && std::all_of(s.begin() + from, s.begin() + to, [&](unsigned char c) { return pred(c) != 0; });
}
int isLowerAlpha(int c) { return c >= 'a' && c <= 'z'; }
int isDigit(int c) { return c >= '0' && c <= '9'; }
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}
std::string trim(const std::string &s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}
} // namespace

bool isValidDevicePath(const std::string &path, const PathGrammar &grammar) {
    static const std::string winPrefix = "\\\\.\\PhysicalDrive";
    static const std::string devPrefix = "/dev/";
    if (path.rfind(winPrefix, 0) == 0)
        return path.size() - winPrefix.size() <= 3 && allOf(path, winPrefix.size(), path.size(), isDigit);
    if (path.rfind(devPrefix, 0) != 0) return false;
    const std::size_t n = devPrefix.size();
    if (path.compare(n, 2, "sd") == 0) {
        const std::size_t letters = path.size() - n - 2;
        return letters >= 1 && letters <= 3 && allOf(path, n + 2, path.size(), isLowerAlpha);
    }
    if (path.compare(n, 6, "mmcblk") == 0)
        return path.size() - n - 6 <= 3 && allOf(path, n + 6, path.size(), isDigit);
    if (grammar.allowLoopDevices && path.compare(n, 4, "loop") == 0)
        return path.size() - n - 4 <= 3 && allOf(path, n + 4, path.size(), isDigit);
    return false;
}

std::string deviceShortName(const std::string &path) {
    const auto pos = path.find_last_of("/\\");
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::optional<Refusal> evaluateDevice(const DeviceFacts &f, const SafetyPolicy &policy, std::uint64_t imageBytes) {
    auto refuse = [](const char *code, std::string msg) { return std::optional<Refusal>(Refusal{code, std::move(msg)}); };
    if (!f.identified)
        return refuse("not_identified", "The device could not be identified reliably, so it will not be touched.");
    if (!f.wholeDisk)
        return refuse("not_whole_disk", "Only whole disks can be written, not a partition or volume.");
    if (f.systemDisk)
        return refuse("system_disk", "This disk holds the running operating system (or is flagged as the system/boot disk).");
    if (f.hasSystemMount)
        return refuse("system_mount", "A system volume (for example /, /boot or swap) on this disk is in use.");
    if (f.holdsImageFile)
        return refuse("holds_image", "The selected image file is stored on this disk; writing would destroy the source.");
    if (!f.removable && !f.usbBus)
        return refuse("not_removable", "This is not a removable or USB-attached disk.");
    if (f.hasHolders)
        return refuse("in_use_by_stack", "Another device layer (LVM, RAID or encryption) is using this disk.");
    if (f.sizeBytes == 0)
        return refuse("no_size", "The device reports no capacity (no media?).");
    if (f.readOnly)
        return refuse("read_only", "The device is read-only (check the write-protect switch).");
    if (f.sizeBytes > policy.maxDiskBytes && !policy.allowLargeDisks)
        return refuse("too_large", "The disk is larger than the configured safety limit; enable 'show large disks' and confirm explicitly.");
    if (imageBytes != 0 && imageBytes > f.sizeBytes)
        return refuse("too_small", "The image is larger than the device.");
    if (policy.requireUnmounted && !f.mountedAt.empty())
        return refuse("still_mounted", "A partition of this device is still mounted at " + f.mountedAt.front() + ".");
    return std::nullopt;
}

std::string confirmationToken(const std::string &path, std::uint64_t sizeBytes, const std::string &model,
                              const std::string &typedName) {
    return Sha256::hashHex("MUXWRITE1\n" + path + "\n" + std::to_string(sizeBytes) + "\n" + model + "\n"
                           + lower(trim(typedName)));
}

bool confirmationTextMatches(const std::string &typed, const std::string &shortName) {
    const std::string t = lower(trim(typed));
    return !t.empty() && t == lower(shortName);
}

} // namespace mux::write

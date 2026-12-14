// Pure, platform-independent safety policy. Platform probes fill DeviceFacts;
// evaluateDevice() decides. Every refusal here has a unit test.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mux::write {

struct DeviceFacts {
    std::string path;            // /dev/sdb or \\.\PhysicalDrive2
    std::string shortName;       // sdb / PhysicalDrive2 (what the user must type)
    std::string model;           // vendor + model, may be empty
    std::uint64_t sizeBytes = 0;
    std::uint32_t sectorSize = 0;

    bool identified = false;     // probe could positively identify the device
    bool wholeDisk = false;      // not a partition / volume
    bool removable = false;      // kernel/OS removable flag
    bool usbBus = false;         // sits on a USB bus
    bool readOnly = false;
    bool systemDisk = false;     // OS-flagged system/boot disk, or backs the running OS (incl. dm/LVM)
    bool hasSystemMount = false; // a partition is mounted at /, /boot, /usr, ... or used as swap
    bool holdsImageFile = false; // the ISO being written lives on this disk
    bool hasHolders = false;     // dm/md/LVM stacked on top of it
    std::vector<std::string> mountedAt; // non-system mount points that must be unmounted first
};

struct SafetyPolicy {
    std::uint64_t maxDiskBytes = 256ull * 1024 * 1024 * 1024; // default 256 GiB
    bool allowLargeDisks = false;     // requires an explicit extra confirmation in the GUI
    bool requireUnmounted = false;    // true for the final check right before writing
};

struct Refusal {
    std::string code;    // stable machine-readable identifier
    std::string message; // for the user
};

// Returns nullopt when the device may be offered / written, otherwise the first refusal.
std::optional<Refusal> evaluateDevice(const DeviceFacts &facts, const SafetyPolicy &policy, std::uint64_t imageBytes = 0);

struct PathGrammar {
    bool allowLoopDevices = false; // test builds only
};
// Strict grammar. Linux: /dev/sd[a-z]{1,3} | /dev/mmcblk<N> ; Windows: \\.\PhysicalDrive<N>.
bool isValidDevicePath(const std::string &path, const PathGrammar &grammar = {});
std::string deviceShortName(const std::string &path);

// Binds the user's typed confirmation to one specific device identity.
std::string confirmationToken(const std::string &path, std::uint64_t sizeBytes, const std::string &model,
                              const std::string &typedName);
// True if `typed` equals the device short name (case-insensitive, trimmed).
bool confirmationTextMatches(const std::string &typed, const std::string &shortName);

} // namespace mux::write

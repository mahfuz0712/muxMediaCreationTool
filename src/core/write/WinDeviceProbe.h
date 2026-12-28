// Windows device facts and volume locking through Win32 IOCTLs (no PowerShell: the GUI and the
// elevated helper must see exactly the same model/size, because the confirmation token binds them).
#pragma once
#include "DeviceSafety.h"
#include <optional>
#include <string>
#include <vector>

namespace mux::write {

class WinDeviceProbe {
public:
    struct Config {
        // Test builds only: lets a file-backed VHD stand in for a USB stick.
        bool treatVirtualAsRemovable = false;
    };
    WinDeviceProbe() = default;
    explicit WinDeviceProbe(Config c) : cfg_(c) {}
    ~WinDeviceProbe();
    WinDeviceProbe(const WinDeviceProbe &) = delete;
    WinDeviceProbe &operator=(const WinDeviceProbe &) = delete;

    // `devicePath` is \\.\PhysicalDriveN. `imagePath` (optional, UTF-8) is checked for living on the same disk.
    std::optional<DeviceFacts> probe(const std::string &devicePath, const std::string &imagePath, std::string &error) const;
    // \\.\PhysicalDrive0..31 that can be opened for querying.
    std::vector<std::string> listDiskPaths() const;
    // Locks and dismounts every volume of the disk and keeps the locks until destruction / unlockAll().
    // Refuses (false) when any volume cannot be locked, e.g. a program has files open on it.
    bool lockAndDismountAll(const DeviceFacts &facts, std::string &error);
    void unlockAll();

private:
    Config cfg_;
    std::vector<void *> locked_; // HANDLEs of locked volumes
};

} // namespace mux::write

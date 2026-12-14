// Linux device facts from sysfs and /proc/self/mountinfo (no shelling out).
#pragma once
#include "DeviceSafety.h"
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace mux::write {

struct MountEntry {
    unsigned major = 0, minor = 0;
    std::string mountPoint; // octal escapes decoded
    std::string fsType;
    std::string source;
};

std::vector<MountEntry> parseMountInfo(const std::string &text);
std::string decodeMountEscapes(const std::string &s);
// Mount points whose presence on a disk means "this disk runs the OS".
bool isSystemMountPoint(const std::string &mountPoint);

class LinuxDeviceProbe {
public:
    struct Config {
        std::string sysRoot = "/sys";
        std::string procRoot = "/proc";
        std::string devRoot = "/dev";
        bool allowLoop = false;         // test builds only (loop devices are never offered otherwise)
        bool requireBlockNode = true;   // lstat() must say block device, not symlink; tests with fixture trees disable it
        bool treatLoopAsRemovable = false; // test builds only: lets a loop device pass the removable/USB gate
    };
    LinuxDeviceProbe() = default;
    explicit LinuxDeviceProbe(Config c) : cfg_(std::move(c)) {}

    // Facts for one device. `imagePath` (optional) is checked for living on the same disk.
    std::optional<DeviceFacts> probe(const std::string &devicePath, const std::string &imagePath, std::string &error) const;
    // Candidate whole-disk nodes present in /sys/block that match the path grammar.
    std::vector<std::string> listDiskPaths() const;
    // Unmounts every non-system mount of the device's partitions (umount2, no force, no shell).
    bool unmountAll(const DeviceFacts &facts, std::string &error) const;

private:
    std::set<std::string> wholeDisksOf(unsigned major, unsigned minor, int depth = 0) const;
    std::vector<MountEntry> mounts() const;
    Config cfg_;
};

} // namespace mux::write

#include "LinuxDeviceProbe.h"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace mux::write {
namespace {
std::string readText(const fs::path &p) {
    std::ifstream f(p);
    std::string s((std::istreambuf_iterator<char>(f)), {});
    const auto e = s.find_last_not_of(" \t\r\n");
    return e == std::string::npos ? std::string() : s.substr(0, e + 1);
}
bool readU64(const fs::path &p, std::uint64_t &out) {
    const std::string t = readText(p);
    if (t.empty() || !std::all_of(t.begin(), t.end(), [](unsigned char c) { return std::isdigit(c); })) return false;
    try { out = std::stoull(t); } catch (...) { return false; }
    return true;
}
bool pathExists(const fs::path &p) { std::error_code ec; return fs::exists(p, ec); }
fs::path canon(const fs::path &p) { std::error_code ec; auto c = fs::canonical(p, ec); return ec ? fs::path() : c; }
bool nonEmptyDir(const fs::path &p) {
    std::error_code ec;
    return fs::is_directory(p, ec) && fs::directory_iterator(p, ec) != fs::directory_iterator();
}
std::string trimmed(std::string s) {
    s.erase(0, s.find_first_not_of(" \t\r\n"));
    const auto e = s.find_last_not_of(" \t\r\n");
    return e == std::string::npos ? std::string() : s.substr(0, e + 1);
}
} // namespace

std::string decodeMountEscapes(const std::string &s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 3 < s.size() + 0 && std::isdigit(static_cast<unsigned char>(s[i + 1]))
            && std::isdigit(static_cast<unsigned char>(s[i + 2])) && std::isdigit(static_cast<unsigned char>(s[i + 3]))) {
            out.push_back(static_cast<char>(((s[i + 1] - '0') << 6) | ((s[i + 2] - '0') << 3) | (s[i + 3] - '0')));
            i += 3;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::vector<MountEntry> parseMountInfo(const std::string &text) {
    std::vector<MountEntry> out;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream f(line);
        std::vector<std::string> pre;
        std::string tok;
        bool sep = false;
        while (f >> tok) {
            if (tok == "-") { sep = true; break; }
            pre.push_back(tok);
        }
        std::string fstype, source;
        if (!sep || pre.size() < 5 || !(f >> fstype >> source)) continue;
        MountEntry e;
        const auto colon = pre[2].find(':');
        if (colon == std::string::npos) continue;
        try {
            e.major = static_cast<unsigned>(std::stoul(pre[2].substr(0, colon)));
            e.minor = static_cast<unsigned>(std::stoul(pre[2].substr(colon + 1)));
        } catch (...) { continue; }
        e.mountPoint = decodeMountEscapes(pre[4]);
        e.fsType = fstype;
        e.source = decodeMountEscapes(source);
        out.push_back(std::move(e));
    }
    return out;
}

bool isSystemMountPoint(const std::string &mp) {
    static const char *exact[] = {"/", "/boot", "/boot/efi", "/boot/firmware", "/usr", "/usr/local", "/var", "/var/lib", "/var/log",
                                  "/var/tmp", "/etc", "/home", "/opt", "/srv", "/bin", "/sbin", "/lib", "/lib64",
                                  // live media the running system booted from
                                  "/cdrom", "/run/live/medium", "/lib/live/mount/medium", "/run/archiso/bootmnt"};
    for (const char *e : exact) if (mp == e) return true;
    return false;
}

std::vector<MountEntry> LinuxDeviceProbe::mounts() const {
    return parseMountInfo(readText(fs::path(cfg_.procRoot) / "self/mountinfo"));
}

std::set<std::string> LinuxDeviceProbe::wholeDisksOf(unsigned major, unsigned minor, int depth) const {
    std::set<std::string> disks;
    if (major == 0 || depth > 8) return disks; // anonymous devices (tmpfs, overlay, btrfs) have no disk
    const fs::path link = fs::path(cfg_.sysRoot) / "dev/block" / (std::to_string(major) + ":" + std::to_string(minor));
    fs::path node = canon(link);
    if (node.empty()) return disks;
    if (pathExists(node / "partition")) node = node.parent_path();
    const std::string name = node.filename().string();
    // dm / md / loop-on-partition stacks: follow slaves down to the real disks.
    const fs::path slaves = node / "slaves";
    if (nonEmptyDir(slaves)) {
        std::error_code ec;
        for (const auto &s : fs::directory_iterator(slaves, ec)) {
            const fs::path slaveNode = canon(fs::path(cfg_.sysRoot) / "class/block" / s.path().filename());
            if (slaveNode.empty()) continue;
            unsigned ma = 0, mi = 0;
            char c = 0;
            std::istringstream dev(readText(slaveNode / "dev"));
            if (!(dev >> ma >> c >> mi)) continue;
            const auto sub = wholeDisksOf(ma, mi, depth + 1);
            disks.insert(sub.begin(), sub.end());
        }
        if (!disks.empty()) return disks;
    }
    disks.insert(name);
    return disks;
}

std::vector<std::string> LinuxDeviceProbe::listDiskPaths() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto &e : fs::directory_iterator(fs::path(cfg_.sysRoot) / "block", ec)) {
        const std::string path = (fs::path(cfg_.devRoot) / e.path().filename()).string();
        if (isValidDevicePath(path, PathGrammar{cfg_.allowLoop})) out.push_back(path);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<DeviceFacts> LinuxDeviceProbe::probe(const std::string &devicePath, const std::string &imagePath,
                                                   std::string &error) const {
    // The grammar is checked against the /dev form even when devRoot is redirected for fixtures.
    const std::string name = fs::path(devicePath).filename().string();
    if (!isValidDevicePath("/dev/" + name, PathGrammar{cfg_.allowLoop}) || fs::path(devicePath).parent_path() != fs::path(cfg_.devRoot)) {
        error = "'" + devicePath + "' is not an accepted whole-disk device path.";
        return std::nullopt;
    }
    unsigned nodeMajor = 0, nodeMinor = 0;
    if (cfg_.requireBlockNode) {
        struct stat st {};
        if (::lstat(devicePath.c_str(), &st) != 0) { error = "Cannot stat " + devicePath + ": " + std::strerror(errno); return std::nullopt; }
        if (S_ISLNK(st.st_mode)) { error = devicePath + " is a symbolic link; refusing."; return std::nullopt; }
        if (!S_ISBLK(st.st_mode)) { error = devicePath + " is not a block device."; return std::nullopt; }
        nodeMajor = major(st.st_rdev);
        nodeMinor = minor(st.st_rdev);
    }

    const fs::path sysDisk = fs::path(cfg_.sysRoot) / "block" / name;
    if (!pathExists(sysDisk)) { error = devicePath + " is not a whole disk known to the kernel."; return std::nullopt; }
    const fs::path realDisk = canon(sysDisk);

    DeviceFacts f;
    f.path = devicePath;
    f.shortName = name;
    f.wholeDisk = !pathExists(sysDisk / "partition");

    unsigned ma = 0, mi = 0;
    char colon = 0;
    {
        std::istringstream dev(readText(sysDisk / "dev"));
        if (!(dev >> ma >> colon >> mi)) { error = "The kernel gave no device number for " + name + "."; return std::nullopt; }
    }
    if (cfg_.requireBlockNode && (ma != nodeMajor || mi != nodeMinor)) {
        error = devicePath + " does not match the kernel's device " + name + " (node replaced?).";
        return std::nullopt;
    }
    std::uint64_t sectors = 0, ro = 0, rem = 0, lbs = 512;
    const bool haveSize = readU64(sysDisk / "size", sectors);
    readU64(sysDisk / "ro", ro);
    readU64(sysDisk / "removable", rem);
    readU64(sysDisk / "queue/logical_block_size", lbs);
    f.sizeBytes = sectors * 512ull; // /sys/block/*/size is always in 512-byte units
    f.sectorSize = static_cast<std::uint32_t>(lbs ? lbs : 512);
    f.readOnly = ro != 0;
    f.removable = rem != 0 || (cfg_.treatLoopAsRemovable && name.rfind("loop", 0) == 0);
    f.usbBus = realDisk.string().find("/usb") != std::string::npos;
    f.model = trimmed(trimmed(readText(sysDisk / "device/vendor")) + " " + trimmed(readText(sysDisk / "device/model")));
    f.identified = haveSize;

    // Holders: dm/md/LVM layered on the disk or any of its partitions.
    f.hasHolders = nonEmptyDir(sysDisk / "holders");
    std::error_code ec;
    for (const auto &e : fs::directory_iterator(sysDisk, ec))
        if (e.is_directory(ec) && pathExists(e.path() / "partition") && nonEmptyDir(e.path() / "holders")) f.hasHolders = true;

    // Mounts.
    const auto all = mounts();
    for (const auto &m : all) {
        const auto disks = wholeDisksOf(m.major, m.minor);
        if (!disks.count(name)) continue;
        if (m.mountPoint == "/") f.systemDisk = true;
        if (isSystemMountPoint(m.mountPoint)) f.hasSystemMount = true;
        else f.mountedAt.push_back(m.mountPoint);
    }
    // Swap counts as "in use by the OS".
    {
        std::istringstream swaps(readText(fs::path(cfg_.procRoot) / "swaps"));
        std::string line;
        std::getline(swaps, line); // header
        while (std::getline(swaps, line)) {
            std::istringstream l(line);
            std::string file;
            l >> file;
            struct stat st {};
            if (!file.empty() && ::stat(file.c_str(), &st) == 0 && S_ISBLK(st.st_mode)
                && wholeDisksOf(major(st.st_rdev), minor(st.st_rdev)).count(name))
                f.hasSystemMount = true;
        }
    }
    // Does the image file live on this disk? Check st_dev and the covering mount's source device.
    if (!imagePath.empty()) {
        std::error_code rec;
        const fs::path realImage = fs::canonical(imagePath, rec);
        struct stat st {};
        if (!rec && ::stat(realImage.c_str(), &st) == 0) {
            if (wholeDisksOf(major(st.st_dev), minor(st.st_dev)).count(name)) f.holdsImageFile = true;
            const MountEntry *best = nullptr;
            for (const auto &m : all) {
                const std::string &mp = m.mountPoint;
                const std::string img = realImage.string();
                const bool covers = mp == "/" || img == mp || (img.size() > mp.size() && img.compare(0, mp.size(), mp) == 0 && img[mp.size()] == '/');
                if (covers && (!best || mp.size() > best->mountPoint.size())) best = &m;
            }
            if (best) {
                if (wholeDisksOf(best->major, best->minor).count(name)) f.holdsImageFile = true;
                struct stat sst {};
                if (best->source.rfind("/dev/", 0) == 0 && ::stat(best->source.c_str(), &sst) == 0 && S_ISBLK(sst.st_mode)
                    && wholeDisksOf(major(sst.st_rdev), minor(sst.st_rdev)).count(name))
                    f.holdsImageFile = true;
            }
        }
    }
    return f;
}

bool LinuxDeviceProbe::unmountAll(const DeviceFacts &facts, std::string &error) const {
    for (int round = 0; round < 16; ++round) {
        std::vector<std::string> todo;
        for (const auto &m : mounts()) {
            if (!wholeDisksOf(m.major, m.minor).count(facts.shortName)) continue;
            if (isSystemMountPoint(m.mountPoint)) { error = "Refusing to unmount system volume " + m.mountPoint + "."; return false; }
            todo.push_back(m.mountPoint);
        }
        if (todo.empty()) return true;
        std::reverse(todo.begin(), todo.end()); // later mounts first: nested mounts unwind correctly
        for (const auto &mp : todo)
            if (::umount2(mp.c_str(), 0) != 0 && errno != EINVAL && errno != ENOENT) {
                error = "Could not unmount " + mp + ": " + std::strerror(errno) + (errno == EBUSY ? " (a program is still using it)" : "");
                return false;
            }
    }
    error = "The device is still mounted after repeated unmount attempts.";
    return false;
}

} // namespace mux::write

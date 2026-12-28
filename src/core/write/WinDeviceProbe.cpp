#include "WinDeviceProbe.h"
#include <windows.h>
#include <winioctl.h>
#include <algorithm>
#include <cctype>
#include <set>

namespace mux::write {
namespace {

std::wstring widen(const std::string &s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
std::string narrow(const std::wstring &w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
std::string trim(std::string s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}
std::string lastError(const char *what) { return std::string(what) + " failed (Windows error " + std::to_string(GetLastError()) + ")."; }

HANDLE openQuery(const std::wstring &path, DWORD access = 0) {
    return CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
}

// Disk numbers a volume (\\?\Volume{...} without trailing backslash, or \\.\X:) lives on.
bool volumeDisks(const std::wstring &volumePath, std::set<DWORD> &disks) {
    HANDLE h = openQuery(volumePath);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::vector<unsigned char> buf(sizeof(VOLUME_DISK_EXTENTS) + 16 * sizeof(DISK_EXTENT));
    DWORD got = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr);
    if (!ok && GetLastError() == ERROR_MORE_DATA) {
        const auto *e = reinterpret_cast<const VOLUME_DISK_EXTENTS *>(buf.data());
        buf.resize(sizeof(VOLUME_DISK_EXTENTS) + e->NumberOfDiskExtents * sizeof(DISK_EXTENT));
        ok = DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr);
    }
    CloseHandle(h);
    if (!ok) return false;
    const auto *e = reinterpret_cast<const VOLUME_DISK_EXTENTS *>(buf.data());
    for (DWORD i = 0; i < e->NumberOfDiskExtents; ++i) disks.insert(e->Extents[i].DiskNumber);
    return true;
}

// Disk numbers behind the drive that holds `path` (a file or directory path, wide).
std::set<DWORD> disksOfPath(const std::wstring &path) {
    std::set<DWORD> disks;
    wchar_t root[MAX_PATH] = {};
    if (!GetVolumePathNameW(path.c_str(), root, MAX_PATH)) return disks;
    wchar_t guid[64] = {};
    if (!GetVolumeNameForVolumeMountPointW(root, guid, 64)) return disks;
    std::wstring v = guid;
    while (!v.empty() && v.back() == L'\\') v.pop_back();
    volumeDisks(v, disks);
    return disks;
}

struct VolumeInfo {
    std::wstring guidPath;              // \\?\Volume{...}\ (trailing backslash)
    std::vector<std::wstring> mounts;   // X:\ or folder paths
    std::set<DWORD> disks;
};

std::vector<VolumeInfo> enumerateVolumes() {
    std::vector<VolumeInfo> out;
    wchar_t name[MAX_PATH + 1] = {};
    HANDLE find = FindFirstVolumeW(name, MAX_PATH);
    if (find == INVALID_HANDLE_VALUE) return out;
    do {
        VolumeInfo v;
        v.guidPath = name;
        std::wstring noSlash = v.guidPath;
        while (!noSlash.empty() && noSlash.back() == L'\\') noSlash.pop_back();
        volumeDisks(noSlash, v.disks);
        DWORD len = 0;
        GetVolumePathNamesForVolumeNameW(name, nullptr, 0, &len);
        if (len > 1) {
            std::vector<wchar_t> names(len);
            if (GetVolumePathNamesForVolumeNameW(name, names.data(), len, &len))
                for (const wchar_t *p = names.data(); *p; p += wcslen(p) + 1) v.mounts.emplace_back(p);
        }
        out.push_back(std::move(v));
    } while (FindNextVolumeW(find, name, MAX_PATH));
    FindClose(find);
    return out;
}

} // namespace

WinDeviceProbe::~WinDeviceProbe() { unlockAll(); }

void WinDeviceProbe::unlockAll() {
    for (void *h : locked_) {
        DWORD got = 0;
        DeviceIoControl(static_cast<HANDLE>(h), FSCTL_UNLOCK_VOLUME, nullptr, 0, nullptr, 0, &got, nullptr);
        CloseHandle(static_cast<HANDLE>(h));
    }
    locked_.clear();
}

std::vector<std::string> WinDeviceProbe::listDiskPaths() const {
    std::vector<std::string> out;
    for (int i = 0; i < 32; ++i) {
        const std::wstring p = L"\\\\.\\PhysicalDrive" + std::to_wstring(i);
        HANDLE h = openQuery(p);
        if (h == INVALID_HANDLE_VALUE) continue;
        CloseHandle(h);
        out.push_back(narrow(p));
    }
    return out;
}

std::optional<DeviceFacts> WinDeviceProbe::probe(const std::string &devicePath, const std::string &imagePath, std::string &error) const {
    if (!isValidDevicePath(devicePath) || devicePath.rfind("\\\\.\\PhysicalDrive", 0) != 0) {
        error = "'" + devicePath + "' is not a PhysicalDrive path.";
        return std::nullopt;
    }
    const DWORD diskNumber = static_cast<DWORD>(std::stoul(devicePath.substr(std::string("\\\\.\\PhysicalDrive").size())));
    HANDLE h = openQuery(widen(devicePath));
    if (h == INVALID_HANDLE_VALUE) { error = lastError("Opening the disk for query"); return std::nullopt; }

    DeviceFacts f;
    f.path = devicePath;
    f.shortName = deviceShortName(devicePath);

    DISK_GEOMETRY_EX geo{};
    DWORD got = 0;
    if (!DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, &geo, sizeof geo, &got, nullptr)) {
        error = lastError("IOCTL_DISK_GET_DRIVE_GEOMETRY_EX");
        CloseHandle(h);
        return std::nullopt;
    }
    f.sizeBytes = static_cast<std::uint64_t>(geo.DiskSize.QuadPart);
    f.sectorSize = geo.Geometry.BytesPerSector;
    f.wholeDisk = true; // \\.\PhysicalDriveN is by definition a whole disk

    STORAGE_PROPERTY_QUERY q{};
    q.PropertyId = StorageDeviceProperty;
    q.QueryType = PropertyStandardQuery;
    std::vector<unsigned char> buf(2048);
    bool described = false;
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)
        && got >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        const auto *d = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR *>(buf.data());
        auto str = [&](DWORD off) -> std::string {
            if (!off || off >= buf.size()) return {};
            return trim(std::string(reinterpret_cast<const char *>(buf.data() + off)));
        };
        const std::string vendor = str(d->VendorIdOffset), product = str(d->ProductIdOffset);
        f.model = trim(vendor + (vendor.empty() || product.empty() ? "" : " ") + product);
        f.removable = d->RemovableMedia != FALSE;
        f.usbBus = d->BusType == BusTypeUsb;
        if (cfg_.treatVirtualAsRemovable && (d->BusType == BusTypeFileBackedVirtual || d->BusType == BusTypeVirtual))
            f.removable = f.usbBus = true;
        described = true;
    }
    CloseHandle(h);
    if (!described) { error = lastError("IOCTL_STORAGE_QUERY_PROPERTY"); return std::nullopt; }
    f.identified = f.sizeBytes > 0 && f.sectorSize > 0;

    // Writable? Needs read access to the disk (works when elevated; a standard user just skips this check).
    if (HANDLE r = openQuery(widen(devicePath), GENERIC_READ); r != INVALID_HANDLE_VALUE) {
        if (!DeviceIoControl(r, IOCTL_DISK_IS_WRITABLE, nullptr, 0, nullptr, 0, &got, nullptr) && GetLastError() == ERROR_WRITE_PROTECT)
            f.readOnly = true;
        CloseHandle(r);
    }

    // System disk: the disk(s) behind the Windows directory, and the one holding the image.
    wchar_t sysDir[MAX_PATH] = {};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    const bool isSystem = disksOfPath(sysDir).count(diskNumber) > 0;
    f.systemDisk = isSystem;
    f.hasSystemMount = isSystem;
    if (!imagePath.empty()) f.holdsImageFile = disksOfPath(widen(imagePath)).count(diskNumber) > 0;
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (disksOfPath(exe).count(diskNumber)) f.holdsImageFile = true; // running tool lives on the stick: refuse as well
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    if (disksOfPath(tmp).count(diskNumber)) f.holdsImageFile = true;

    for (const auto &v : enumerateVolumes()) {
        if (!v.disks.count(diskNumber)) continue;
        if (v.mounts.empty()) f.mountedAt.push_back(narrow(v.guidPath)); // mounted without a letter: still must be dismounted
        for (const auto &m : v.mounts) f.mountedAt.push_back(narrow(m));
    }
    return f;
}

bool WinDeviceProbe::lockAndDismountAll(const DeviceFacts &facts, std::string &error) {
    unlockAll();
    const DWORD diskNumber = static_cast<DWORD>(std::stoul(facts.path.substr(std::string("\\\\.\\PhysicalDrive").size())));
    for (const auto &v : enumerateVolumes()) {
        if (!v.disks.count(diskNumber)) continue;
        std::wstring p = v.guidPath;
        while (!p.empty() && p.back() == L'\\') p.pop_back();
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) { error = lastError("Opening a volume of the stick"); unlockAll(); return false; }
        DWORD got = 0;
        bool locked = false;
        for (int attempt = 0; attempt < 10 && !locked; ++attempt) {
            locked = DeviceIoControl(h, FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &got, nullptr) != FALSE;
            if (!locked) Sleep(500);
        }
        if (!locked) {
            error = "A volume of the stick is in use (close File Explorer windows and programs that use it) - " + lastError("FSCTL_LOCK_VOLUME");
            CloseHandle(h);
            unlockAll();
            return false;
        }
        if (!DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &got, nullptr)) {
            error = lastError("FSCTL_DISMOUNT_VOLUME");
            DeviceIoControl(h, FSCTL_UNLOCK_VOLUME, nullptr, 0, nullptr, 0, &got, nullptr);
            CloseHandle(h);
            unlockAll();
            return false;
        }
        locked_.push_back(h);
    }
    return true;
}

} // namespace mux::write

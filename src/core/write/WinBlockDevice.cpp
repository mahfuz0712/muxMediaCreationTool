#include "WinBlockDevice.h"
#include <windows.h>
#include <winioctl.h>

namespace mux::write {
namespace {
std::wstring widen(const std::string &s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
IoResult failure(DWORD err, const char *what) {
    IoResult r;
    r.error = static_cast<int>(err);
    r.message = std::string(what) + " failed (Windows error " + std::to_string(err) + ")";
    r.deviceRemoved = err == ERROR_DEVICE_NOT_CONNECTED || err == ERROR_NO_SUCH_DEVICE || err == ERROR_FILE_NOT_FOUND
        || err == ERROR_DEV_NOT_EXIST || err == ERROR_BAD_UNIT || err == ERROR_INVALID_HANDLE || err == ERROR_GEN_FAILURE;
    return r;
}
} // namespace

std::unique_ptr<WinBlockDevice> WinBlockDevice::open(const std::string &path, std::string &error) {
    if (path.rfind("\\\\.\\PhysicalDrive", 0) != 0) { error = "Not a PhysicalDrive path."; return nullptr; }
    HANDLE h = CreateFileW(widen(path).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (h == INVALID_HANDLE_VALUE) { error = "Cannot open the disk for writing (Windows error " + std::to_string(GetLastError()) + "). Administrator rights are required."; return nullptr; }
    DWORD got = 0;
    DeviceIoControl(h, FSCTL_ALLOW_EXTENDED_DASD_IO, nullptr, 0, nullptr, 0, &got, nullptr); // lets us touch the last sectors
    DISK_GEOMETRY_EX geo{};
    if (!DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, &geo, sizeof geo, &got, nullptr)) {
        error = "IOCTL_DISK_GET_DRIVE_GEOMETRY_EX failed (Windows error " + std::to_string(GetLastError()) + ").";
        CloseHandle(h);
        return nullptr;
    }
    std::unique_ptr<WinBlockDevice> d(new WinBlockDevice());
    d->handle_ = h;
    d->size_ = static_cast<std::uint64_t>(geo.DiskSize.QuadPart);
    d->sector_ = geo.Geometry.BytesPerSector;
    if (!DeviceIoControl(h, IOCTL_DISK_IS_WRITABLE, nullptr, 0, nullptr, 0, &got, nullptr) && GetLastError() == ERROR_WRITE_PROTECT)
        d->readOnly_ = true;
    return d;
}

WinBlockDevice::~WinBlockDevice() {
    if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
}

IoResult WinBlockDevice::writeAt(std::uint64_t offset, const void *data, std::size_t size) {
    LARGE_INTEGER pos;
    pos.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(static_cast<HANDLE>(handle_), pos, nullptr, FILE_BEGIN)) return failure(GetLastError(), "Seek");
    DWORD n = 0;
    if (!WriteFile(static_cast<HANDLE>(handle_), data, static_cast<DWORD>(size), &n, nullptr)) return failure(GetLastError(), "Write");
    IoResult r;
    r.ok = true;
    r.bytes = n;
    return r;
}

IoResult WinBlockDevice::readAt(std::uint64_t offset, void *data, std::size_t size) {
    LARGE_INTEGER pos;
    pos.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(static_cast<HANDLE>(handle_), pos, nullptr, FILE_BEGIN)) return failure(GetLastError(), "Seek");
    DWORD n = 0;
    if (!ReadFile(static_cast<HANDLE>(handle_), data, static_cast<DWORD>(size), &n, nullptr)) return failure(GetLastError(), "Read");
    IoResult r;
    r.ok = true;
    r.bytes = n;
    return r;
}

IoResult WinBlockDevice::flush() {
    if (!FlushFileBuffers(static_cast<HANDLE>(handle_))) return failure(GetLastError(), "FlushFileBuffers");
    IoResult r;
    r.ok = true;
    return r;
}

void WinBlockDevice::updateProperties() {
    DWORD got = 0;
    DeviceIoControl(static_cast<HANDLE>(handle_), IOCTL_DISK_UPDATE_PROPERTIES, nullptr, 0, nullptr, 0, &got, nullptr);
}

} // namespace mux::write

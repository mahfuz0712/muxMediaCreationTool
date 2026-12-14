#include "PosixBlockDevice.h"
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace mux::write {
namespace {
bool isRemovalErrno(int e) { return e == ENODEV || e == ENXIO || e == ESHUTDOWN || e == ENOMEDIUM; }

IoResult errorResult(int e, const char *what) {
    IoResult r;
    r.ok = false;
    r.error = e;
    r.deviceRemoved = isRemovalErrno(e);
    r.message = std::string(what) + ": " + std::strerror(e);
    if (e == EIO) r.message += " (the device reported an I/O error; it may have been unplugged)";
    if (r.deviceRemoved) r.message += " (the device appears to have been removed)";
    return r;
}
} // namespace

std::unique_ptr<PosixBlockDevice> PosixBlockDevice::open(const std::string &path, const Options &options, std::string &error) {
    // Pass 1: learn what the node is without any side effects.
    struct stat first {};
    {
        const int probe = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        if (probe < 0) { error = "Cannot open " + path + ": " + std::strerror(errno); return nullptr; }
        const int rc = ::fstat(probe, &first);
        ::close(probe);
        if (rc != 0) { error = "Cannot stat " + path + ": " + std::strerror(errno); return nullptr; }
    }
    const bool block = S_ISBLK(first.st_mode);
    if (!block && !(options.allowRegularFile && S_ISREG(first.st_mode))) {
        error = path + " is not a block device.";
        return nullptr;
    }
    // Pass 2: the real open, then prove it is the same object as in pass 1.
    int flags = O_RDWR | O_CLOEXEC | O_NOFOLLOW;
    if (block) flags |= O_EXCL | O_DIRECT;
    const int fd = ::open(path.c_str(), flags);
    if (fd < 0) {
        const int e = errno;
        error = "Cannot open " + path + " for writing: " + std::strerror(e);
        if (e == EBUSY) error += " (the device is in use or still mounted)";
        if (e == EACCES || e == EPERM) error += " (administrator/root permission is required)";
        if (e == EROFS) error += " (read-only device)";
        return nullptr;
    }
    struct stat second {};
    if (::fstat(fd, &second) != 0 || second.st_mode != first.st_mode || second.st_rdev != first.st_rdev
        || second.st_ino != first.st_ino || second.st_dev != first.st_dev) {
        ::close(fd);
        error = path + " changed while it was being opened; refusing to continue.";
        return nullptr;
    }

    std::unique_ptr<PosixBlockDevice> dev(new PosixBlockDevice());
    dev->fd_ = fd;
    dev->block_ = block;
    if (block) {
        unsigned long long bytes = 0;
        int ssz = 0, ro = 0;
        if (::ioctl(fd, BLKGETSIZE64, &bytes) != 0) { error = "BLKGETSIZE64 failed: " + std::string(std::strerror(errno)); return nullptr; }
        if (::ioctl(fd, BLKSSZGET, &ssz) != 0 || ssz <= 0) { error = "BLKSSZGET failed: " + std::string(std::strerror(errno)); return nullptr; }
        if (::ioctl(fd, BLKROGET, &ro) != 0) { error = "BLKROGET failed: " + std::string(std::strerror(errno)); return nullptr; }
        dev->size_ = bytes;
        dev->sector_ = static_cast<std::uint32_t>(ssz);
        dev->readOnly_ = ro != 0;
    } else {
        dev->size_ = static_cast<std::uint64_t>(second.st_size);
        dev->sector_ = 512;
    }
    return dev;
}

PosixBlockDevice::~PosixBlockDevice() {
    if (fd_ >= 0) ::close(fd_);
}

IoResult PosixBlockDevice::writeAt(std::uint64_t offset, const void *data, std::size_t size) {
    for (;;) {
        const ssize_t n = ::pwrite(fd_, data, size, static_cast<off_t>(offset));
        if (n >= 0) { IoResult r; r.ok = true; r.bytes = static_cast<std::size_t>(n); return r; }
        if (errno == EINTR) continue;
        return errorResult(errno, "write");
    }
}

IoResult PosixBlockDevice::readAt(std::uint64_t offset, void *data, std::size_t size) {
    for (;;) {
        const ssize_t n = ::pread(fd_, data, size, static_cast<off_t>(offset));
        if (n >= 0) { IoResult r; r.ok = true; r.bytes = static_cast<std::size_t>(n); return r; }
        if (errno == EINTR) continue;
        return errorResult(errno, "read");
    }
}

IoResult PosixBlockDevice::flush() {
    if (::fsync(fd_) != 0) return errorResult(errno, "fsync");
    if (block_) {
        ::ioctl(fd_, BLKFLSBUF, 0); // best effort: drop cached pages so read-back hits the device
    } else {
        ::posix_fadvise(fd_, 0, 0, POSIX_FADV_DONTNEED);
    }
    IoResult r;
    r.ok = true;
    return r;
}

void PosixBlockDevice::rereadPartitionTable() {
    if (block_) ::ioctl(fd_, BLKRRPART, 0);
}

} // namespace mux::write

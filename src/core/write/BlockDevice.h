// Abstract block target. Real devices, loop devices, plain files and test doubles implement it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>

namespace mux::write {

struct IoResult {
    bool ok = false;
    std::size_t bytes = 0;      // bytes transferred (may be short; callers loop)
    int error = 0;              // errno / GetLastError, 0 if none
    bool deviceRemoved = false; // the device disappeared (ENODEV, ERROR_DEVICE_NOT_CONNECTED, ...)
    std::string message;
};

class IBlockDevice {
public:
    virtual ~IBlockDevice() = default;
    virtual std::uint64_t sizeBytes() const = 0;
    virtual std::uint32_t sectorSize() const = 0;
    virtual bool readOnly() const = 0;
    // Offsets and sizes passed by the engine are multiples of sectorSize() and
    // buffers are aligned to kBufferAlignment, so O_DIRECT/unbuffered I/O is valid.
    virtual IoResult writeAt(std::uint64_t offset, const void *data, std::size_t size) = 0;
    virtual IoResult readAt(std::uint64_t offset, void *data, std::size_t size) = 0;
    // Must not return ok until pending writes reached the device.
    virtual IoResult flush() = 0;
};

constexpr std::size_t kBufferAlignment = 4096;

struct AlignedDeleter {
    void operator()(unsigned char *p) const noexcept { ::operator delete[](p, std::align_val_t(kBufferAlignment)); }
};
using AlignedBuffer = std::unique_ptr<unsigned char[], AlignedDeleter>;

inline AlignedBuffer makeAlignedBuffer(std::size_t size) {
    return AlignedBuffer(static_cast<unsigned char *>(::operator new[](size, std::align_val_t(kBufferAlignment))));
}

} // namespace mux::write

// Windows implementation of IBlockDevice for \\.\PhysicalDriveN (unbuffered, write-through).
#pragma once
#include "BlockDevice.h"

namespace mux::write {

class WinBlockDevice final : public IBlockDevice {
public:
    // Opens the physical drive read/write. The caller must have locked and dismounted every volume first
    // (WinDeviceProbe::lockAndDismountAll), otherwise Windows refuses writes into mounted regions.
    static std::unique_ptr<WinBlockDevice> open(const std::string &path, std::string &error);
    ~WinBlockDevice() override;
    std::uint64_t sizeBytes() const override { return size_; }
    std::uint32_t sectorSize() const override { return sector_; }
    bool readOnly() const override { return readOnly_; }
    IoResult writeAt(std::uint64_t offset, const void *data, std::size_t size) override;
    IoResult readAt(std::uint64_t offset, void *data, std::size_t size) override;
    IoResult flush() override;
    // Best effort: make Windows re-read the new partition table.
    void updateProperties();

private:
    WinBlockDevice() = default;
    void *handle_ = nullptr;
    std::uint64_t size_ = 0;
    std::uint32_t sector_ = 512;
    bool readOnly_ = false;
};

} // namespace mux::write

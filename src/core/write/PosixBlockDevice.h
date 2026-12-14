// POSIX (Linux) implementation of IBlockDevice for real block devices, with a
// regular-file mode used only by tests and the test-mode helper.
#pragma once
#include "BlockDevice.h"

namespace mux::write {

class PosixBlockDevice final : public IBlockDevice {
public:
    struct Options {
        bool allowRegularFile = false; // tests only: lets a plain file stand in for a disk
    };
    // Opens `path` read/write. Block devices are opened O_EXCL|O_DIRECT so the
    // kernel refuses when something else holds the device and the page cache
    // cannot hide write/read-back errors. Symlinks are refused (O_NOFOLLOW).
    static std::unique_ptr<PosixBlockDevice> open(const std::string &path, const Options &options, std::string &error);

    ~PosixBlockDevice() override;
    std::uint64_t sizeBytes() const override { return size_; }
    std::uint32_t sectorSize() const override { return sector_; }
    bool readOnly() const override { return readOnly_; }
    IoResult writeAt(std::uint64_t offset, const void *data, std::size_t size) override;
    IoResult readAt(std::uint64_t offset, void *data, std::size_t size) override;
    IoResult flush() override;
    bool isBlockDevice() const { return block_; }
    // Best effort: ask the kernel to re-read the partition table after writing.
    void rereadPartitionTable();

private:
    PosixBlockDevice() = default;
    int fd_ = -1;
    bool block_ = false;
    bool readOnly_ = false;
    std::uint64_t size_ = 0;
    std::uint32_t sector_ = 512;
};

} // namespace mux::write

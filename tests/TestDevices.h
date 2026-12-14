// Test doubles for IBlockDevice. Portable: plain std::fstream over a temp file,
// plus a scripted fault injector. Never touches a real device.
#pragma once
#include "BlockDevice.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>

namespace mux::test {
using namespace mux::write;

class FileDevice : public IBlockDevice {
public:
    FileDevice(const std::filesystem::path &path, std::uint64_t size, std::uint32_t sector = 512) : sector_(sector), size_(size) {
        { std::ofstream create(path, std::ios::binary); }
        std::filesystem::resize_file(path, size);
        f_.open(path, std::ios::binary | std::ios::in | std::ios::out);
    }
    std::uint64_t sizeBytes() const override { return size_; }
    std::uint32_t sectorSize() const override { return sector_; }
    bool readOnly() const override { return readOnly_; }
    IoResult writeAt(std::uint64_t off, const void *d, std::size_t n) override {
        maxIo = std::max(maxIo, n);
        IoResult r;
        if (off + n > size_) { r.message = "write past end"; r.error = 28; return r; }
        f_.clear();
        f_.seekp(static_cast<std::streamoff>(off));
        f_.write(static_cast<const char *>(d), static_cast<std::streamsize>(n));
        r.ok = f_.good();
        r.bytes = n;
        return r;
    }
    IoResult readAt(std::uint64_t off, void *d, std::size_t n) override {
        maxIo = std::max(maxIo, n);
        IoResult r;
        f_.clear();
        f_.seekg(static_cast<std::streamoff>(off));
        f_.read(static_cast<char *>(d), static_cast<std::streamsize>(n));
        r.bytes = static_cast<std::size_t>(f_.gcount());
        r.ok = r.bytes > 0;
        return r;
    }
    IoResult flush() override { f_.flush(); IoResult r; r.ok = true; return r; }
    bool readOnly_ = false;
    std::size_t maxIo = 0;
protected:
    std::uint32_t sector_;
    std::uint64_t size_;
    std::fstream f_;
};

// Scripted failures. Calls are counted separately for writes and reads (1-based).
class FaultDevice final : public FileDevice {
public:
    using FileDevice::FileDevice;
    int failWriteAt = 0;         // plain I/O error on this write call
    int removeOnWrite = 0;       // device disappears on this write call
    int removeOnRead = 0;        // device disappears on this read call
    int zeroProgressOnWrite = 0; // write returns ok with 0 bytes
    int corruptWriteAt = 0;      // silently flips one bit of this write's payload
    int hookAtWrite = 0;         // run `hook` just before this write call (e.g. cancel)
    int hookAtRead = 0;          // run `hook` just before this read call
    bool shortWrites = false;    // every write only accepts the first half (sector-aligned)
    bool failFlush = false;
    std::function<void()> hook;
    std::vector<std::pair<std::uint64_t, std::size_t>> writes;
    bool misaligned = false;
    int writeCalls = 0, readCalls = 0;

    IoResult writeAt(std::uint64_t off, const void *d, std::size_t n) override {
        ++writeCalls;
        if (off % sector_ || n % sector_ || reinterpret_cast<std::uintptr_t>(d) % sector_) misaligned = true;
        writes.emplace_back(off, n);
        if (hookAtWrite == writeCalls && hook) hook();
        IoResult r;
        if (removeOnWrite == writeCalls) { r.error = 19; r.deviceRemoved = true; r.message = "device gone"; return r; }
        if (failWriteAt == writeCalls) { r.error = 5; r.message = "injected I/O error"; return r; }
        if (zeroProgressOnWrite == writeCalls) { r.ok = true; r.bytes = 0; return r; }
        if (corruptWriteAt == writeCalls) {
            std::vector<unsigned char> copy(static_cast<const unsigned char *>(d), static_cast<const unsigned char *>(d) + n);
            copy[n / 2] ^= 0x01;
            return FileDevice::writeAt(off, copy.data(), n);
        }
        if (shortWrites && n > sector_) {
            const std::size_t half = std::max<std::size_t>(sector_, n / 2 / sector_ * sector_);
            return FileDevice::writeAt(off, d, half);
        }
        return FileDevice::writeAt(off, d, n);
    }
    IoResult readAt(std::uint64_t off, void *d, std::size_t n) override {
        ++readCalls;
        if (hookAtRead == readCalls && hook) hook();
        if (removeOnRead == readCalls) { IoResult r; r.error = 19; r.deviceRemoved = true; r.message = "device gone"; return r; }
        return FileDevice::readAt(off, d, n);
    }
    IoResult flush() override {
        if (failFlush) { IoResult r; r.error = 5; r.message = "injected flush failure"; return r; }
        return FileDevice::flush();
    }
};
} // namespace mux::test

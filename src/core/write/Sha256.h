// Self-contained SHA-256 (FIPS 180-4). Independent implementation, no third-party code.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace mux::write {

class Sha256 {
public:
    Sha256() { reset(); }
    void reset();
    void update(const void *data, std::size_t size);
    // Finalises the hash. The object must be reset() before reuse.
    std::array<std::uint8_t, 32> finish();
    std::string finishHex();

    static std::string hex(const std::array<std::uint8_t, 32> &digest);
    static std::string hashHex(const std::string &text);

private:
    void block(const std::uint8_t *p);
    std::uint32_t h_[8];
    std::uint8_t buf_[64];
    std::size_t bufLen_ = 0;
    std::uint64_t total_ = 0;
};

} // namespace mux::write

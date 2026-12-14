// Types shared by the write engine, the privileged helper and the GUI.
// std-only on purpose: the engine must stay unit-testable without Qt.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace mux::write {

constexpr std::size_t kDefaultChunkBytes = 4u * 1024u * 1024u;

enum class Phase { Validating, Preparing, Writing, Flushing, Verifying, Done };

enum class Status {
    Ok,
    Cancelled,
    ValidationFailed,
    IoError,
    VerifyFailed,
    DeviceRemoved,
};

const char *phaseName(Phase p);
const char *statusName(Status s);

struct Progress {
    Phase phase = Phase::Validating;
    std::uint64_t done = 0;
    std::uint64_t total = 0;
    double bytesPerSecond = 0;
    double etaSeconds = -1; // -1 = unknown
};

struct Result {
    Status status = Status::ValidationFailed;
    // True as soon as one byte may have reached the device. A cancelled/failed
    // run with deviceModified==true leaves the stick unusable until rewritten.
    bool deviceModified = false;
    std::uint64_t bytesWritten = 0;
    std::string imageSha256;      // hash of the bytes read from the image
    std::string message;          // human readable, always set when status != Ok
    bool ok() const { return status == Status::Ok; }
};

class CancelToken {
public:
    void cancel() noexcept { flag_.store(true, std::memory_order_relaxed); }
    bool cancelled() const noexcept { return flag_.load(std::memory_order_relaxed); }
private:
    std::atomic<bool> flag_{false};
};

using ProgressFn = std::function<void(const Progress &)>;
// Returns true if the image is acceptable; otherwise fills `error`.
using ImageValidator = std::function<bool(const std::string &path, std::string &error)>;

struct Options {
    std::size_t chunkBytes = kDefaultChunkBytes; // rounded down to a sector multiple
    bool verify = true;                          // read-back verification
    std::string expectedSha256;                  // optional lowercase hex; checked before writing
    ImageValidator imageValidator;               // optional (the helper installs ISO-9660 inspection)
};

} // namespace mux::write

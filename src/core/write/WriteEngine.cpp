#include "WriteEngine.h"
#include "Sha256.h"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <vector>
#include <fstream>
#include <new>
#include <system_error>

namespace mux::write {

const char *phaseName(Phase p) {
    switch (p) {
    case Phase::Validating: return "validate";
    case Phase::Preparing: return "prepare";
    case Phase::Writing: return "write";
    case Phase::Flushing: return "flush";
    case Phase::Verifying: return "verify";
    case Phase::Done: return "done";
    }
    return "unknown";
}

const char *statusName(Status s) {
    switch (s) {
    case Status::Ok: return "ok";
    case Status::Cancelled: return "cancelled";
    case Status::ValidationFailed: return "validation_failed";
    case Status::IoError: return "io_error";
    case Status::VerifyFailed: return "verify_failed";
    case Status::DeviceRemoved: return "device_removed";
    }
    return "unknown";
}

namespace {
using Clock = std::chrono::steady_clock;

constexpr std::uint64_t alignUp(std::uint64_t v, std::uint64_t a) { return (v + a - 1) / a * a; }

// Rate-limited progress reporting with speed / ETA taken from real byte counts.
class Meter {
public:
    Meter(const ProgressFn &fn, Phase phase, std::uint64_t total)
        : fn_(fn), phase_(phase), total_(total), start_(Clock::now()), last_(start_ - std::chrono::seconds(1)) {}
    void report(std::uint64_t done, bool force = false) {
        if (!fn_) return;
        const auto now = Clock::now();
        if (!force && now - last_ < std::chrono::milliseconds(100)) return;
        last_ = now;
        Progress p;
        p.phase = phase_;
        p.done = done;
        p.total = total_;
        const double secs = std::chrono::duration<double>(now - start_).count();
        if (secs > 0.2 && done > 0) {
            p.bytesPerSecond = static_cast<double>(done) / secs;
            p.etaSeconds = static_cast<double>(total_ - std::min(done, total_)) / p.bytesPerSecond;
        }
        fn_(p);
    }
private:
    const ProgressFn &fn_;
    Phase phase_;
    std::uint64_t total_;
    Clock::time_point start_, last_;
};

// Reads until `size` bytes or EOF. Returns false only on a stream error.
bool readFully(std::ifstream &in, unsigned char *buf, std::size_t size, std::size_t &got) {
    got = 0;
    while (got < size) {
        in.read(reinterpret_cast<char *>(buf + got), static_cast<std::streamsize>(size - got));
        const auto n = static_cast<std::size_t>(in.gcount());
        got += n;
        if (in.bad()) return false;
        if (n == 0) break; // EOF
    }
    return true;
}

IoResult writeFully(IBlockDevice &dev, std::uint64_t offset, const unsigned char *buf, std::size_t size,
                    std::uint32_t sector) {
    std::size_t done = 0;
    while (done < size) {
        IoResult r = dev.writeAt(offset + done, buf + done, size - done);
        if (!r.ok) return r;
        if (r.bytes == 0) {
            r.ok = false;
            r.message = "The device accepted zero bytes (write made no progress).";
            return r;
        }
        done += r.bytes;
        if (done < size && r.bytes % sector != 0) {
            // Continuing would issue an unaligned request, which unbuffered I/O must never do.
            r.ok = false;
            r.message = "The device accepted a partial sector; cannot continue with aligned I/O.";
            return r;
        }
    }
    IoResult ok;
    ok.ok = true;
    ok.bytes = done;
    return ok;
}

IoResult readFullyFromDevice(IBlockDevice &dev, std::uint64_t offset, unsigned char *buf, std::size_t size) {
    std::size_t done = 0;
    while (done < size) {
        IoResult r = dev.readAt(offset + done, buf + done, size - done);
        if (!r.ok) return r;
        if (r.bytes == 0) {
            r.ok = false;
            r.message = "Unexpected end of device while reading back.";
            return r;
        }
        done += r.bytes;
    }
    IoResult ok;
    ok.ok = true;
    ok.bytes = done;
    return ok;
}

Result failure(Status s, bool modified, std::uint64_t written, std::string msg) {
    Result r;
    r.status = s;
    r.deviceModified = modified;
    r.bytesWritten = written;
    r.message = std::move(msg);
    return r;
}

Result ioFailure(const IoResult &io, bool modified, std::uint64_t written, const char *what) {
    std::string msg = std::string(what) + ": " + (io.message.empty() ? "I/O error" : io.message);
    if (io.error) msg += " (error " + std::to_string(io.error) + ")";
    if (modified)
        msg += ". The device may be partially written and is not usable until it is written again.";
    return failure(io.deviceRemoved ? Status::DeviceRemoved : Status::IoError, modified, written, std::move(msg));
}

Result cancelled(bool modified, std::uint64_t written, const char *during) {
    if (!modified)
        return failure(Status::Cancelled, false, 0, "Cancelled before anything was written. The device was not changed.");
    return failure(Status::Cancelled, true, written,
                   std::string("Cancelled during ") + during + " after " + std::to_string(written)
                       + " bytes. The device is now partially written and will not boot; it is unusable until it is written again.");
}

bool isHex64(const std::string &s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c); });
}
} // namespace

bool WriteEngine::hashFile(const std::filesystem::path &file, std::string &hexOut, std::string &error,
                           const ProgressFn &progress, const CancelToken &cancel) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec) { error = "Cannot read image size: " + ec.message(); return false; }
    std::ifstream in(file, std::ios::binary);
    if (!in) { error = "Cannot open image for reading."; return false; }
    std::vector<unsigned char> buf(1u << 20);
    Sha256 sha;
    Meter meter(progress, Phase::Validating, size);
    std::uint64_t done = 0;
    for (;;) {
        if (cancel.cancelled()) { error = "Cancelled"; return false; }
        std::size_t got = 0;
        if (!readFully(in, buf.data(), buf.size(), got)) { error = "Read error while hashing the image."; return false; }
        if (got == 0) break;
        sha.update(buf.data(), got);
        done += got;
        meter.report(done);
    }
    meter.report(done, true);
    hexOut = sha.finishHex();
    return true;
}

Result WriteEngine::writeImage(IBlockDevice &device, const std::filesystem::path &image, const Options &options,
                               const ProgressFn &progress, const CancelToken &cancel) {
    // ---- validate -----------------------------------------------------------------------------
    std::error_code ec;
    if (!std::filesystem::is_regular_file(image, ec))
        return failure(Status::ValidationFailed, false, 0, "The image is not a readable regular file.");
    const std::uint64_t imageSize = std::filesystem::file_size(image, ec);
    if (ec) return failure(Status::ValidationFailed, false, 0, "Cannot determine the image size: " + ec.message());
    if (imageSize == 0) return failure(Status::ValidationFailed, false, 0, "The image is empty.");
    if (options.imageValidator) {
        std::string why;
        if (!options.imageValidator(image.string(), why))
            return failure(Status::ValidationFailed, false, 0, why.empty() ? "The image failed validation." : why);
    }
    if (device.readOnly())
        return failure(Status::ValidationFailed, false, 0, "The target device is read-only (hardware write-protect switch or read-only media).");

    const std::uint32_t sector = device.sectorSize();
    if (sector == 0 || sector > options.chunkBytes || (sector & (sector - 1)) != 0)
        return failure(Status::ValidationFailed, false, 0, "The device reports an unusable sector size.");
    const std::size_t chunk = std::max<std::size_t>(sector, options.chunkBytes / sector * sector);
    if (alignUp(imageSize, sector) > device.sizeBytes())
        return failure(Status::ValidationFailed, false, 0,
                       "The image (" + std::to_string(imageSize) + " bytes) is larger than the device ("
                           + std::to_string(device.sizeBytes()) + " bytes).");

    std::string expected;
    if (!options.expectedSha256.empty()) {
        if (!isHex64(options.expectedSha256))
            return failure(Status::ValidationFailed, false, 0, "The expected SHA-256 is not a 64-digit hex string.");
        expected = options.expectedSha256;
        std::transform(expected.begin(), expected.end(), expected.begin(), [](unsigned char c) { return std::tolower(c); });
        std::string actual, err;
        if (!hashFile(image, actual, err, progress, cancel)) {
            if (cancel.cancelled()) return cancelled(false, 0, "validation");
            return failure(Status::ValidationFailed, false, 0, err);
        }
        if (actual != expected)
            return failure(Status::ValidationFailed, false, 0,
                           "The image SHA-256 does not match the expected value (expected " + expected + ", got " + actual + ").");
    }
    if (cancel.cancelled()) return cancelled(false, 0, "validation");

    AlignedBuffer buf;
    try {
        buf = makeAlignedBuffer(chunk);
    } catch (const std::bad_alloc &) {
        return failure(Status::IoError, false, 0, "Could not allocate the write buffer.");
    }
    std::ifstream in(image, std::ios::binary);
    if (!in) return failure(Status::ValidationFailed, false, 0, "Cannot open the image for reading.");

    // ---- write --------------------------------------------------------------------------------
    bool modified = false;
    std::uint64_t written = 0;
    Sha256 sha;
    {
        Meter meter(progress, Phase::Writing, imageSize);
        meter.report(0, true);
        while (written < imageSize) {
            if (cancel.cancelled()) return cancelled(modified, written, "writing");
            const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(chunk, imageSize - written));
            std::size_t got = 0;
            if (!readFully(in, buf.get(), want, got))
                return failure(Status::IoError, modified, written, "Read error on the image file while writing.");
            if (got != want)
                return failure(Status::IoError, modified, written,
                               "The image file ended early (it changed or was truncated while writing). The device is partially written and unusable until rewritten.");
            sha.update(buf.get(), got);
            const std::size_t padded = static_cast<std::size_t>(alignUp(got, sector));
            if (padded > got) std::memset(buf.get() + got, 0, padded - got);
            modified = true; // from here on, bytes may have reached the device
            const IoResult w = writeFully(device, written, buf.get(), padded, sector);
            if (!w.ok) return ioFailure(w, true, written, "Write failed");
            written += got;
            meter.report(written);
        }
        meter.report(written, true);
    }
    const std::string imageHash = sha.finishHex();
    if (!expected.empty() && imageHash != expected) {
        Result r = failure(Status::ValidationFailed, true, written,
                           "The image changed while it was being written (hash differs from the pre-flight hash). The device is unusable until rewritten.");
        r.imageSha256 = imageHash;
        return r;
    }

    // ---- flush --------------------------------------------------------------------------------
    if (progress) { Progress p; p.phase = Phase::Flushing; p.done = written; p.total = imageSize; progress(p); }
    if (const IoResult f = device.flush(); !f.ok) return ioFailure(f, true, written, "Flushing the device failed");

    // ---- verify -------------------------------------------------------------------------------
    if (options.verify) {
        Sha256 back;
        Meter meter(progress, Phase::Verifying, imageSize);
        meter.report(0, true);
        std::uint64_t verified = 0;
        while (verified < imageSize) {
            if (cancel.cancelled()) {
                Result r = cancelled(true, written, "verification");
                r.message += " The written data was not fully verified.";
                return r;
            }
            const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(chunk, imageSize - verified));
            const std::size_t padded = static_cast<std::size_t>(alignUp(want, sector));
            const IoResult r = readFullyFromDevice(device, verified, buf.get(), padded);
            if (!r.ok) return ioFailure(r, true, written, "Read-back failed");
            back.update(buf.get(), want);
            verified += want;
            meter.report(verified);
        }
        meter.report(verified, true);
        const std::string backHash = back.finishHex();
        if (backHash != imageHash) {
            Result r = failure(Status::VerifyFailed, true, written,
                               "Verification failed: the data read back from the device does not match the image (image "
                                   + imageHash + ", device " + backHash + "). Do not boot from this device; try another USB port or stick.");
            r.imageSha256 = imageHash;
            return r;
        }
    }

    Result ok;
    ok.status = Status::Ok;
    ok.deviceModified = true;
    ok.bytesWritten = written;
    ok.imageSha256 = imageHash;
    ok.message = options.verify ? "Image written and verified." : "Image written (verification was disabled).";
    if (progress) { Progress p; p.phase = Phase::Done; p.done = written; p.total = imageSize; progress(p); }
    return ok;
}

} // namespace mux::write

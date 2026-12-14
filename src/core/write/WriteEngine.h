#pragma once
#include "BlockDevice.h"
#include "WriteTypes.h"
#include <filesystem>

namespace mux::write {

// Writes `image` byte-for-byte to `device` starting at offset 0, flushes, and
// (unless disabled) reads the device back and compares SHA-256 digests.
//
// The engine never decides *which* device is safe — that is the job of
// DeviceSafety + the platform probe. It only refuses what it can prove wrong
// from the image and the opened device (empty image, too small, read-only).
class WriteEngine {
public:
    static Result writeImage(IBlockDevice &device, const std::filesystem::path &image,
                             const Options &options, const ProgressFn &progress, const CancelToken &cancel);

    // Streams the file through SHA-256. Returns false on read error or cancel.
    static bool hashFile(const std::filesystem::path &file, std::string &hexOut, std::string &error,
                         const ProgressFn &progress, const CancelToken &cancel);
};

} // namespace mux::write

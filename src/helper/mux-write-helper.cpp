// mux-write-helper — the only component that runs with elevated privileges.
//
// Started by the GUI through pkexec. It trusts nothing it is told: it re-validates
// the ISO, re-probes the device, re-applies every safety gate and re-derives the
// confirmation token from the facts it measured itself before touching the disk.
//
// Control protocol: JSON lines on stdout; "CANCEL" line (or EOF) on stdin when
// started with --stdin-control.
//
// The production build has NO way to target a regular file. Test mode
// (-DMUX_HELPER_TEST_MODE, separate executable, never installed) adds --test-device.
#include "DeviceSafety.h"
#include "LinuxDeviceProbe.h"
#include "MediaEngine.h"
#include "PosixBlockDevice.h"
#include "WriteEngine.h"

#include <QString>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/fsuid.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace mux::write;

namespace {
CancelToken g_cancel;
void onSignal(int) { g_cancel.cancel(); }

std::string jsonEscape(const std::string &s) {
    std::string o;
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o.push_back(static_cast<char>(c));
        }
    }
    return o;
}
void emitLine(const std::string &line) { std::fputs((line + "\n").c_str(), stdout); std::fflush(stdout); }

int finish(Status status, bool modified, std::uint64_t written, const std::string &message, const std::string &code = {},
           const std::string &sha = {}) {
    emitLine(std::string("{\"event\":\"result\",\"status\":\"") + statusName(status) + "\",\"deviceModified\":" + (modified ? "true" : "false")
         + ",\"written\":" + std::to_string(written) + ",\"code\":\"" + jsonEscape(code) + "\",\"sha256\":\"" + sha
         + "\",\"message\":\"" + jsonEscape(message) + "\"}");
    switch (status) {
    case Status::Ok: return 0;
    case Status::Cancelled: return 3;
    default: return 1;
    }
}
int refuse(const std::string &code, const std::string &message) { return finish(Status::ValidationFailed, false, 0, message, code); }

struct Args {
    std::string iso, device, token, confirm, sha256;
    bool allowLarge = false, stdinControl = false;
    std::uint64_t maxDiskBytes = SafetyPolicy{}.maxDiskBytes;
#ifdef MUX_HELPER_TEST_MODE
    std::string testDevice;
    std::vector<std::string> testFacts;
#endif
};

bool parseArgs(int argc, char **argv, Args &a, std::string &err) {
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        auto val = [&](std::string &out) { if (i + 1 >= argc) { err = "Missing value for " + k; return false; } out = argv[++i]; return true; };
        if (k == "--iso") { if (!val(a.iso)) return false; }
        else if (k == "--device") { if (!val(a.device)) return false; }
        else if (k == "--token") { if (!val(a.token)) return false; }
        else if (k == "--confirm") { if (!val(a.confirm)) return false; }
        else if (k == "--sha256") { if (!val(a.sha256)) return false; }
        else if (k == "--allow-large") a.allowLarge = true;
        else if (k == "--stdin-control") a.stdinControl = true;
        else if (k == "--max-disk-bytes") {
            std::string v; if (!val(v)) return false;
            char *end = nullptr; errno = 0;
            const auto n = std::strtoull(v.c_str(), &end, 10);
            if (errno || !end || *end || v.empty() || n == 0) { err = "Invalid --max-disk-bytes"; return false; }
            a.maxDiskBytes = n;
        }
#ifdef MUX_HELPER_TEST_MODE
        else if (k == "--test-device") { if (!val(a.testDevice)) return false; }
        else if (k == "--test-fact") { std::string v; if (!val(v)) return false; a.testFacts.push_back(v); }
#endif
        else { err = "Unknown argument: " + k; return false; }
    }
    if (a.iso.empty()) { err = "--iso is required"; return false; }
    if (a.token.empty() || a.confirm.empty()) { err = "--token and --confirm are required"; return false; }
#ifdef MUX_HELPER_TEST_MODE
    if (a.device.empty() == a.testDevice.empty()) { err = "Exactly one of --device / --test-device is required"; return false; }
#else
    if (a.device.empty()) { err = "--device is required"; return false; }
#endif
    return true;
}

// Opens the ISO with the *invoking user's* file-system identity so root never reads a file the user cannot.
int openImageAsUser(const std::string &path, std::string &err) {
    uid_t uid = 0;
    bool dropped = false;
    if (const char *pk = std::getenv("PKEXEC_UID")) {
        char *end = nullptr;
        const unsigned long v = std::strtoul(pk, &end, 10);
        if (end && !*end && v != 0) { uid = static_cast<uid_t>(v); }
    }
    if (uid != 0) { ::setfsuid(uid); dropped = true; }
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    const int e = errno;
    if (dropped) ::setfsuid(0);
    if (fd < 0) { err = "Cannot open the image: " + std::string(std::strerror(e)); return -1; }
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) { ::close(fd); err = "The image is not a regular file."; return -1; }
    return fd;
}

void emitProgress(const Progress &p) {
    char buf[320];
    std::snprintf(buf, sizeof buf, "{\"event\":\"progress\",\"phase\":\"%s\",\"done\":%llu,\"total\":%llu,\"bps\":%.0f,\"eta\":%.1f}",
                  phaseName(p.phase), static_cast<unsigned long long>(p.done), static_cast<unsigned long long>(p.total),
                  p.bytesPerSecond, p.etaSeconds);
    emitLine(buf);
}
void emitPhase(const char *name) { emitLine(std::string("{\"event\":\"phase\",\"phase\":\"") + name + "\"}"); }
} // namespace

int main(int argc, char **argv) {
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGHUP, onSignal);
    std::signal(SIGPIPE, SIG_IGN);

    Args a;
    std::string err;
    if (!parseArgs(argc, argv, a, err)) { emitLine("{\"event\":\"hello\",\"version\":1}"); return finish(Status::ValidationFailed, false, 0, err, "usage") == 0 ? 0 : 2; }
    emitLine("{\"event\":\"hello\",\"version\":1}");

    if (a.stdinControl) {
        std::thread([] {
            std::string line;
            while (std::getline(std::cin, line)) if (line == "CANCEL") break;
            g_cancel.cancel(); // CANCEL line or EOF (GUI gone) both stop the write
        }).detach();
    }

    bool testFile = false;
    PathGrammar grammar;
    LinuxDeviceProbe::Config probeCfg;
    std::string devicePath = a.device;
#ifdef MUX_HELPER_TEST_MODE
    if (std::getenv("PKEXEC_UID")) return refuse("test_mode_under_pkexec", "The test-mode helper refuses to run under pkexec.");
    if (!a.testDevice.empty()) {
        devicePath = a.testDevice;
        struct stat st {};
        testFile = ::lstat(devicePath.c_str(), &st) == 0 && S_ISREG(st.st_mode);
        grammar.allowLoopDevices = true;
        probeCfg.allowLoop = true;
        probeCfg.treatLoopAsRemovable = true;
    }
#endif
    if (!testFile && !isValidDevicePath(devicePath, grammar))
        return refuse("bad_path", "'" + devicePath + "' is not an accepted whole-disk device path.");
    if (!testFile && ::geteuid() != 0)
        return refuse("not_root", "Administrator rights are required to write to a disk. Start the tool through its polkit helper (pkexec).");

    // ---- image --------------------------------------------------------------------------------
    const int imageFd = openImageAsUser(a.iso, err);
    if (imageFd < 0) return refuse("image_unreadable", err);
    const std::string imageProc = "/proc/self/fd/" + std::to_string(imageFd);
    MediaImage inspected;
    QString qerr;
    if (!MediaEngine::inspectImage(QString::fromStdString(imageProc), &inspected, &qerr))
        return refuse("image_invalid", qerr.toStdString());
    if (!MediaEngine::isMuxOsImage(inspected, &qerr)) return refuse("not_muxos", qerr.toStdString());
    const std::uint64_t imageSize = inspected.sizeBytes;

    // ---- device facts + gates -----------------------------------------------------------------
    SafetyPolicy policy;
    policy.maxDiskBytes = a.maxDiskBytes;
    policy.allowLargeDisks = a.allowLarge;
    LinuxDeviceProbe probe(probeCfg);
    DeviceFacts facts;
    if (testFile) {
#ifdef MUX_HELPER_TEST_MODE
        struct stat st {};
        ::stat(devicePath.c_str(), &st);
        facts.path = devicePath;
        facts.shortName = "testfile";
        facts.model = "TESTFILE";
        facts.sizeBytes = static_cast<std::uint64_t>(st.st_size);
        facts.sectorSize = 512;
        facts.identified = facts.wholeDisk = facts.removable = facts.usbBus = true;
        for (const auto &t : a.testFacts) {
            if (t == "system-disk") facts.systemDisk = true;
            else if (t == "read-only") facts.readOnly = true;
            else if (t == "holds-image") facts.holdsImageFile = true;
            else if (t == "system-mount") facts.hasSystemMount = true;
            else if (t == "not-removable") facts.removable = facts.usbBus = false;
            else if (t.rfind("mounted:", 0) == 0) facts.mountedAt.push_back(t.substr(8));
        }
#endif
    } else {
        emitPhase("validate");
        auto f = probe.probe(devicePath, a.iso, err);
        if (!f) return refuse("probe_failed", err);
        facts = *f;
    }
    if (const auto r = evaluateDevice(facts, policy, imageSize)) return refuse(r->code, r->message);
    if (!confirmationTextMatches(a.confirm, facts.shortName))
        return refuse("confirmation_mismatch", "The typed confirmation does not match this device.");
    if (a.token != confirmationToken(facts.path, facts.sizeBytes, facts.model, a.confirm))
        return refuse("token_mismatch", "The device changed since you confirmed it (different size, model or path). Nothing was written; rescan and confirm again.");

    // ---- unmount, exclusive open, final re-check ----------------------------------------------
    emitPhase("prepare");
    if (!facts.mountedAt.empty()) {
        if (testFile) return refuse("still_mounted", "A partition of this device is mounted at " + facts.mountedAt.front() + ".");
        if (!probe.unmountAll(facts, err)) return refuse("unmount_failed", err);
    }
    PosixBlockDevice::Options openOpts;
    openOpts.allowRegularFile = testFile;
    auto device = PosixBlockDevice::open(devicePath, openOpts, err);
    if (!device) return refuse("open_failed", err);
    if (!testFile) {
        auto again = probe.probe(devicePath, a.iso, err);
        if (!again) return refuse("probe_failed", err);
        SafetyPolicy finalPolicy = policy;
        finalPolicy.requireUnmounted = true;
        if (const auto r = evaluateDevice(*again, finalPolicy, imageSize)) return refuse(r->code, r->message);
        if (again->sizeBytes != facts.sizeBytes || again->model != facts.model || device->sizeBytes() != facts.sizeBytes)
            return refuse("device_changed", "The device changed during preparation. Nothing was written.");
    }

    // ---- write --------------------------------------------------------------------------------
    Options opts;
    opts.expectedSha256 = a.sha256;
    emitPhase("write");
    const Result res = WriteEngine::writeImage(*device, imageProc, opts, emitProgress, g_cancel);
    if (res.ok()) device->rereadPartitionTable();
    ::close(imageFd);
    return finish(res.status, res.deviceModified, res.bytesWritten, res.message, {}, res.imageSha256);
}

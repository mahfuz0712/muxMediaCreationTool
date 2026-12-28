// mux-write-helper (Windows) - the only component that runs elevated.
//
// Started by the GUI through ShellExecuteEx("runas"), so Windows shows its own UAC prompt. It trusts nothing it is told:
// it re-validates the ISO, re-probes the disk, re-applies every safety gate and re-derives the confirmation token from
// facts it measured itself. An elevated process cannot inherit pipes, so the GUI creates a named pipe and passes its
// name with --pipe; the helper connects, writes JSON lines (same protocol as the Linux helper) and reads "CANCEL".
// Without --pipe it talks over stdout / (with --stdin-control) stdin, which is what the CI test uses.
//
// Test mode (-DMUX_HELPER_TEST_MODE, separate executable, never installed) adds --allow-virtual so a file-backed VHD
// can stand in for a USB stick.
#include "DeviceSafety.h"
#include "MediaEngine.h"
#include "WinBlockDevice.h"
#include "WinDeviceProbe.h"
#include "WriteEngine.h"

#include <windows.h>
#include <shellapi.h>

#include <QString>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using namespace mux::write;

namespace {
CancelToken g_cancel;
HANDLE g_out = INVALID_HANDLE_VALUE;
HANDLE g_in = INVALID_HANDLE_VALUE;
// A synchronous handle serialises I/O: a pending ReadFile (the CANCEL listener) would block every WriteFile on the same
// pipe. The pipe is therefore opened overlapped and each call waits on its own event.
bool g_overlapped = false;

bool ioWrite(HANDLE h, const void *data, DWORD size) {
    DWORD n = 0;
    if (!g_overlapped) return WriteFile(h, data, size, &n, nullptr) != FALSE;
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool ok = WriteFile(h, data, size, &n, &ov) != FALSE;
    if (!ok && GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(h, &ov, &n, TRUE) != FALSE;
    CloseHandle(ov.hEvent);
    return ok;
}
bool ioReadByte(HANDLE h, char &c) {
    DWORD n = 0;
    if (!g_overlapped) return ReadFile(h, &c, 1, &n, nullptr) && n == 1;
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool ok = ReadFile(h, &c, 1, &n, &ov) != FALSE;
    if (!ok && GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(h, &ov, &n, TRUE) != FALSE;
    CloseHandle(ov.hEvent);
    return ok && n == 1;
}

std::string narrow(const std::wstring &w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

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
void emitLine(const std::string &line) {
    if (g_out == INVALID_HANDLE_VALUE) return;
    const std::string l = line + "\n";
    ioWrite(g_out, l.data(), static_cast<DWORD>(l.size()));
}
int finish(Status status, bool modified, std::uint64_t written, const std::string &message, const std::string &code = {}, const std::string &sha = {}) {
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

void emitProgress(const Progress &p) {
    char buf[320];
    std::snprintf(buf, sizeof buf, "{\"event\":\"progress\",\"phase\":\"%s\",\"done\":%llu,\"total\":%llu,\"bps\":%.0f,\"eta\":%.1f}",
                  phaseName(p.phase), static_cast<unsigned long long>(p.done), static_cast<unsigned long long>(p.total), p.bytesPerSecond, p.etaSeconds);
    emitLine(buf);
}
void emitPhase(const char *name) { emitLine(std::string("{\"event\":\"phase\",\"phase\":\"") + name + "\"}"); }

struct Args {
    std::wstring isoW;
    std::string device, token, confirm, sha256, pipe;
    bool allowLarge = false, stdinControl = false, allowVirtual = false, printToken = false;
    std::uint64_t maxDiskBytes = SafetyPolicy{}.maxDiskBytes;
};

bool parseArgs(int argc, wchar_t **argv, Args &a, std::string &err) {
    for (int i = 1; i < argc; ++i) {
        const std::wstring k = argv[i];
        auto val = [&](std::wstring &out) { if (i + 1 >= argc) { err = "Missing value for " + narrow(k); return false; } out = argv[++i]; return true; };
        std::wstring v;
        if (k == L"--iso") { if (!val(a.isoW)) return false; }
        else if (k == L"--device") { if (!val(v)) return false; a.device = narrow(v); }
        else if (k == L"--token") { if (!val(v)) return false; a.token = narrow(v); }
        else if (k == L"--confirm") { if (!val(v)) return false; a.confirm = narrow(v); }
        else if (k == L"--sha256") { if (!val(v)) return false; a.sha256 = narrow(v); }
        else if (k == L"--pipe") { if (!val(v)) return false; a.pipe = narrow(v); }
        else if (k == L"--allow-large") a.allowLarge = true;
        else if (k == L"--stdin-control") a.stdinControl = true;
        else if (k == L"--max-disk-bytes") {
            if (!val(v)) return false;
            wchar_t *end = nullptr;
            const auto n = std::wcstoull(v.c_str(), &end, 10);
            if (v.empty() || !end || *end || n == 0) { err = "Invalid --max-disk-bytes"; return false; }
            a.maxDiskBytes = n;
        }
#ifdef MUX_HELPER_TEST_MODE
        else if (k == L"--allow-virtual") a.allowVirtual = true;
        else if (k == L"--print-token") a.printToken = true;
#endif
        else { err = "Unknown argument: " + narrow(k); return false; }
    }
    if (a.isoW.empty()) { err = "--iso is required"; return false; }
    if (a.device.empty()) { err = "--device is required"; return false; }
    if (a.token.empty() || a.confirm.empty()) { err = "--token and --confirm are required"; return false; }
    return true;
}

bool isElevated() {
    HANDLE t = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    const bool ok = GetTokenInformation(t, TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated;
    CloseHandle(t);
    return ok;
}
} // namespace

int wmain(int argc, wchar_t **argv) {
    Args a;
    std::string err;
    // Output channel first, so even usage errors reach the GUI.
    for (int i = 1; i + 1 < argc; ++i)
        if (std::wstring(argv[i]) == L"--pipe") a.pipe = narrow(argv[i + 1]);
    if (!a.pipe.empty()) {
        const std::wstring name = L"\\\\.\\pipe\\" + std::wstring(a.pipe.begin(), a.pipe.end());
        g_out = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (g_out == INVALID_HANDLE_VALUE) return 4; // GUI is gone or the name is wrong: nothing to report to
        g_in = g_out;
        g_overlapped = true;
    } else {
        g_out = GetStdHandle(STD_OUTPUT_HANDLE);
        g_in = GetStdHandle(STD_INPUT_HANDLE);
    }
    emitLine("{\"event\":\"hello\",\"version\":1}");
    if (!parseArgs(argc, argv, a, err)) return finish(Status::ValidationFailed, false, 0, err, "usage") == 0 ? 0 : 2;

    if (!a.pipe.empty() || a.stdinControl) {
        std::thread([] {
            std::string line;
            char c = 0;
            while (ioReadByte(g_in, c)) {
                if (c == '\n') { if (line == "CANCEL") break; line.clear(); }
                else if (c != '\r') line.push_back(c);
            }
            g_cancel.cancel(); // CANCEL line, or the GUI vanished: both stop the write
        }).detach();
    }

    if (!isValidDevicePath(a.device) || a.device.rfind("\\\\.\\PhysicalDrive", 0) != 0)
        return refuse("bad_path", "'" + a.device + "' is not an accepted whole-disk device path.");
    if (!isElevated()) return refuse("not_admin", "Administrator rights are required to write to a disk.");

    // ---- image: hold it open (no writers) while we validate and write ------------------------------
    HANDLE imageHold = CreateFileW(a.isoW.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (imageHold == INVALID_HANDLE_VALUE)
        return refuse("image_unreadable", "Cannot open the image (Windows error " + std::to_string(GetLastError()) + ").");
    MediaImage inspected;
    QString qerr;
    if (!MediaEngine::inspectImage(QString::fromStdWString(a.isoW), &inspected, &qerr)) return refuse("image_invalid", qerr.toStdString());
    if (!MediaEngine::isMuxOsImage(inspected, &qerr)) return refuse("not_muxos", qerr.toStdString());
    const std::uint64_t imageSize = inspected.sizeBytes;
    const std::string isoUtf8 = narrow(a.isoW);

    // ---- device facts + gates -----------------------------------------------------------------------
    SafetyPolicy policy;
    policy.maxDiskBytes = a.maxDiskBytes;
    policy.allowLargeDisks = a.allowLarge;
    WinDeviceProbe::Config pc;
    pc.treatVirtualAsRemovable = a.allowVirtual;
    WinDeviceProbe probe(pc);
    emitPhase("validate");
    auto facts = probe.probe(a.device, isoUtf8, err);
    if (!facts) return refuse("probe_failed", err);
    if (const auto r = evaluateDevice(*facts, policy, imageSize)) return refuse(r->code, r->message);
#ifdef MUX_HELPER_TEST_MODE
    if (a.printToken) { // CI: the test cannot know the model string the probe measured, so ask for the expected token
        emitLine("{\"event\":\"token\",\"token\":\"" + confirmationToken(facts->path, facts->sizeBytes, facts->model, a.confirm) + "\"}");
        return 0;
    }
#endif
    if (!confirmationTextMatches(a.confirm, facts->shortName)) return refuse("confirmation_mismatch", "The typed confirmation does not match this device.");
    if (a.token != confirmationToken(facts->path, facts->sizeBytes, facts->model, a.confirm))
        return refuse("token_mismatch", "The device changed since you confirmed it (different size, model or path). Nothing was written; rescan and confirm again.");

    // ---- lock + dismount every volume, open exclusively, final re-check -----------------------------
    emitPhase("prepare");
    if (!probe.lockAndDismountAll(*facts, err)) return refuse("unmount_failed", err);
    auto device = WinBlockDevice::open(a.device, err);
    if (!device) return refuse("open_failed", err);
    {
        auto again = probe.probe(a.device, isoUtf8, err);
        if (!again) return refuse("probe_failed", err);
        if (again->sizeBytes != facts->sizeBytes || again->model != facts->model || device->sizeBytes() != facts->sizeBytes)
            return refuse("device_changed", "The device changed during preparation. Nothing was written.");
        if (device->readOnly()) return refuse("read_only", "The disk is write-protected.");
    }

    // ---- write ---------------------------------------------------------------------------------------
    Options opts;
    opts.expectedSha256 = a.sha256;
    emitPhase("write");
    const Result res = WriteEngine::writeImage(*device, std::filesystem::path(a.isoW), opts, emitProgress, g_cancel);
    if (res.ok()) device->updateProperties();
    CloseHandle(imageHold);
    return finish(res.status, res.deviceModified, res.bytesWritten, res.message, {}, res.imageSha256);
}

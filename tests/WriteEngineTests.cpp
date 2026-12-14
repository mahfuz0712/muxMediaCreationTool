#include "Sha256.h"
#include "TestDevices.h"
#include "WriteEngine.h"
#include <QTemporaryDir>
#include <QtTest>
#include <cctype>
#include <fstream>
#include <random>

using namespace mux::write;
using namespace mux::test;

namespace {
std::vector<unsigned char> pattern(std::size_t n, unsigned seed = 1) {
    std::vector<unsigned char> v(n);
    std::mt19937 rng(seed);
    for (auto &b : v) b = static_cast<unsigned char>(rng());
    return v;
}
void writeFile(const std::filesystem::path &p, const std::vector<unsigned char> &d) {
    std::ofstream o(p, std::ios::binary);
    o.write(reinterpret_cast<const char *>(d.data()), static_cast<std::streamsize>(d.size()));
}
std::vector<unsigned char> readFile(const std::filesystem::path &p) {
    std::ifstream i(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(i), {}};
}
std::string sha(const std::vector<unsigned char> &d) {
    Sha256 h;
    h.update(d.data(), d.size());
    return h.finishHex();
}
long peakRssKiB() {
    std::ifstream s("/proc/self/status");
    std::string line;
    while (std::getline(s, line))
        if (line.rfind("VmHWM:", 0) == 0) return std::stol(line.substr(6));
    return -1;
}
} // namespace

class WriteEngineTests final : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    std::filesystem::path p(const char *name) { return std::filesystem::path(dir_.path().toStdString()) / name; }
    std::filesystem::path makeImage(std::size_t n, unsigned seed = 1) {
        auto img = p("image.iso");
        writeFile(img, pattern(n, seed));
        return img;
    }
private slots:
    void initTestCase() { QVERIFY(dir_.isValid()); }

    void sha256KnownVectors() {
        auto h = [](const std::string &s) { return Sha256::hashHex(s); };
        QCOMPARE(QString::fromStdString(h("")), QString("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
        QCOMPARE(QString::fromStdString(h("abc")), QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QCOMPARE(QString::fromStdString(h("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
                 QString("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
        Sha256 m;
        const std::string chunk(1000, 'a');
        for (int i = 0; i < 1000; ++i) m.update(chunk.data(), chunk.size());
        QCOMPARE(QString::fromStdString(m.finishHex()), QString("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    }
    void sha256MatchesQtOnOddSplits() {
        const auto data = pattern(100003, 7);
        Sha256 h;
        std::size_t pos = 0, step = 1;
        while (pos < data.size()) { const auto n = std::min(step, data.size() - pos); h.update(data.data() + pos, n); pos += n; step = step * 3 + 1; }
        const auto qt = QCryptographicHash::hash(QByteArray(reinterpret_cast<const char *>(data.data()), static_cast<qsizetype>(data.size())), QCryptographicHash::Sha256).toHex();
        QCOMPARE(QString::fromStdString(h.finishHex()), QString::fromLatin1(qt));
    }

    // 1 + 2: success and exact byte equality (odd size => padded final sector)
    void rawWriteIsByteExact() {
        const auto img = makeImage(5 * 1024 * 1024 + 1234);
        FaultDevice dev(p("dev.bin"), 8 * 1024 * 1024);
        const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, CancelToken{});
        QVERIFY2(res.ok(), res.message.c_str());
        QVERIFY(res.deviceModified);
        QCOMPARE(res.bytesWritten, std::uint64_t(5 * 1024 * 1024 + 1234));
        const auto src = readFile(img), dst = readFile(p("dev.bin"));
        QVERIFY(std::equal(src.begin(), src.end(), dst.begin()));
        // only zero padding up to the next sector follows the image
        const std::size_t padEnd = (src.size() + 511) / 512 * 512;
        QVERIFY(std::all_of(dst.begin() + src.size(), dst.begin() + padEnd, [](unsigned char c) { return c == 0; }));
        QCOMPARE(QString::fromStdString(res.imageSha256), QString::fromStdString(sha(src)));
        QVERIFY(!dev.misaligned);
    }
    void sectorAlignmentIsRespectedOn4KDevices() {
        const auto img = makeImage(3 * 1024 * 1024 + 100);
        FaultDevice dev(p("dev4k.bin"), 8 * 1024 * 1024, 4096);
        Options o; o.chunkBytes = 1000 * 1024; // deliberately not a sector multiple
        const auto res = WriteEngine::writeImage(dev, img, o, nullptr, CancelToken{});
        QVERIFY2(res.ok(), res.message.c_str());
        QVERIFY(!dev.misaligned);
    }
    // 3
    void imageLargerThanDeviceIsRefusedWithoutWriting() {
        const auto img = makeImage(2 * 1024 * 1024);
        FaultDevice dev(p("small.bin"), 1024 * 1024);
        const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::ValidationFailed);
        QVERIFY(!res.deviceModified);
        QCOMPARE(dev.writeCalls, 0);
    }
    // 4
    void readOnlyTargetIsRefused() {
        const auto img = makeImage(100000);
        FaultDevice dev(p("ro.bin"), 1024 * 1024);
        dev.readOnly_ = true;
        const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::ValidationFailed);
        QVERIFY(res.message.find("read-only") != std::string::npos);
        QCOMPARE(dev.writeCalls, 0);
    }
    // 11
    void emptyMissingAndRejectedImages() {
        FaultDevice dev(p("d.bin"), 1024 * 1024);
        writeFile(p("empty.iso"), {});
        QCOMPARE(WriteEngine::writeImage(dev, p("empty.iso"), {}, nullptr, CancelToken{}).status, Status::ValidationFailed);
        QCOMPARE(WriteEngine::writeImage(dev, p("missing.iso"), {}, nullptr, CancelToken{}).status, Status::ValidationFailed);
        Options o;
        o.imageValidator = [](const std::string &, std::string &e) { e = "not an ISO"; return false; };
        const auto res = WriteEngine::writeImage(dev, makeImage(5000), o, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::ValidationFailed);
        QCOMPARE(QString::fromStdString(res.message), QString("not an ISO"));
        QCOMPARE(dev.writeCalls, 0);
    }
    // 7
    void cancelBeforeFirstWriteLeavesDeviceUntouched() {
        const auto img = makeImage(1024 * 1024);
        FaultDevice dev(p("c0.bin"), 2 * 1024 * 1024);
        CancelToken c; c.cancel();
        const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, c);
        QCOMPARE(res.status, Status::Cancelled);
        QVERIFY(!res.deviceModified);
        QCOMPARE(dev.writeCalls, 0);
    }
    void cancelMidWriteReportsUnusableDevice() {
        const auto img = makeImage(20 * 1024 * 1024);
        FaultDevice dev(p("c1.bin"), 32 * 1024 * 1024);
        CancelToken c;
        dev.hookAtWrite = 3; dev.hook = [&] { c.cancel(); };
        const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, c);
        QCOMPARE(res.status, Status::Cancelled);
        QVERIFY(res.deviceModified);
        QVERIFY(res.message.find("unusable") != std::string::npos);
        QVERIFY(dev.writeCalls <= 3); // stops at the next chunk boundary, not later
        QCOMPARE(res.bytesWritten, std::uint64_t(3 * kDefaultChunkBytes));
    }
    // 8
    void writeFailureIsReportedAsModifiedIoError() {
        const auto img = makeImage(10 * 1024 * 1024);
        FaultDevice dev(p("wf.bin"), 16 * 1024 * 1024);
        dev.failWriteAt = 2;
        const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::IoError);
        QVERIFY(res.deviceModified);
        QVERIFY(!res.ok());
        QVERIFY(res.message.find("injected I/O error") != std::string::npos);
    }
    void shortWritesAreCompleted() {
        const auto img = makeImage(3 * 1024 * 1024 + 17);
        FaultDevice dev(p("sw.bin"), 8 * 1024 * 1024);
        dev.shortWrites = true;
        const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, CancelToken{});
        QVERIFY2(res.ok(), res.message.c_str());
        const auto src = readFile(img), dst = readFile(p("sw.bin"));
        QVERIFY(std::equal(src.begin(), src.end(), dst.begin()));
        QVERIFY(!dev.misaligned);
    }
    void partialSectorWriteIsRefusedNotContinuedUnaligned() {
        struct OddDevice final : FileDevice {
            using FileDevice::FileDevice;
            IoResult writeAt(std::uint64_t o, const void *d, std::size_t n) override {
                return FileDevice::writeAt(o, d, n > 700 ? 700 : n); // not a sector multiple
            }
        } dev(p("odd.bin"), 4 * 1024 * 1024);
        const auto res = WriteEngine::writeImage(dev, makeImage(100000), {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::IoError);
        QVERIFY(res.message.find("partial sector") != std::string::npos);
    }
    void zeroProgressWriteIsAnError() {
        FaultDevice dev(p("zp.bin"), 4 * 1024 * 1024);
        dev.zeroProgressOnWrite = 1;
        const auto res = WriteEngine::writeImage(dev, makeImage(100000), {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::IoError);
    }
    void flushFailureIsNotSuccess() {
        FaultDevice dev(p("ff.bin"), 4 * 1024 * 1024);
        dev.failFlush = true;
        const auto res = WriteEngine::writeImage(dev, makeImage(100000), {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::IoError);
        QVERIFY(res.deviceModified);
    }
    // 9
    void verificationCatchesSilentCorruption() {
        const auto img = makeImage(9 * 1024 * 1024);
        FaultDevice dev(p("vf.bin"), 16 * 1024 * 1024);
        dev.corruptWriteAt = 2;
        const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::VerifyFailed);
        QVERIFY(res.deviceModified);
        QVERIFY(!res.ok());
    }
    void verifyCanBeDisabledButIsOnByDefault() {
        const auto img = makeImage(2 * 1024 * 1024);
        FaultDevice dev(p("nv.bin"), 4 * 1024 * 1024);
        dev.corruptWriteAt = 1;
        QCOMPARE(WriteEngine::writeImage(dev, img, {}, nullptr, CancelToken{}).status, Status::VerifyFailed);
        FaultDevice dev2(p("nv2.bin"), 4 * 1024 * 1024);
        dev2.corruptWriteAt = 1;
        Options o; o.verify = false;
        const auto res = WriteEngine::writeImage(dev2, img, o, nullptr, CancelToken{});
        QVERIFY(res.ok());
        QVERIFY(res.message.find("verification was disabled") != std::string::npos);
    }
    // 10
    void deviceRemovalDuringWrite() {
        FaultDevice dev(p("rm.bin"), 16 * 1024 * 1024);
        dev.removeOnWrite = 2;
        const auto res = WriteEngine::writeImage(dev, makeImage(10 * 1024 * 1024), {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::DeviceRemoved);
        QVERIFY(res.deviceModified);
    }
    void deviceRemovalDuringVerify() {
        FaultDevice dev(p("rm2.bin"), 16 * 1024 * 1024);
        dev.removeOnRead = 2;
        const auto res = WriteEngine::writeImage(dev, makeImage(10 * 1024 * 1024), {}, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::DeviceRemoved);
    }
    void cancelDuringVerifySaysUnverified() {
        FaultDevice dev(p("cv.bin"), 16 * 1024 * 1024);
        CancelToken c;
        dev.hookAtRead = 2; dev.hook = [&] { c.cancel(); };
        const auto res = WriteEngine::writeImage(dev, makeImage(10 * 1024 * 1024), {}, nullptr, c);
        QCOMPARE(res.status, Status::Cancelled);
        QVERIFY(res.deviceModified);
        QVERIFY(res.message.find("not fully verified") != std::string::npos);
    }
    // expected hash
    void expectedHashGate() {
        const auto img = makeImage(2 * 1024 * 1024, 5);
        const std::string good = sha(readFile(img));
        FaultDevice dev(p("eh.bin"), 4 * 1024 * 1024);
        Options o; o.expectedSha256 = std::string(64, '0');
        auto res = WriteEngine::writeImage(dev, img, o, nullptr, CancelToken{});
        QCOMPARE(res.status, Status::ValidationFailed);
        QVERIFY(!res.deviceModified);
        QCOMPARE(dev.writeCalls, 0);
        o.expectedSha256 = "not-hex";
        QCOMPARE(WriteEngine::writeImage(dev, img, o, nullptr, CancelToken{}).status, Status::ValidationFailed);
        o.expectedSha256 = good;
        std::transform(o.expectedSha256.begin(), o.expectedSha256.end(), o.expectedSha256.begin(), ::toupper);
        res = WriteEngine::writeImage(dev, img, o, nullptr, CancelToken{});
        QVERIFY2(res.ok(), res.message.c_str());
    }
    void progressIsMonotonicAndReachesTotal() {
        const auto img = makeImage(12 * 1024 * 1024);
        FaultDevice dev(p("pg.bin"), 16 * 1024 * 1024);
        std::vector<Progress> seen;
        const auto res = WriteEngine::writeImage(dev, img, {}, [&](const Progress &pr) { seen.push_back(pr); }, CancelToken{});
        QVERIFY(res.ok());
        std::uint64_t lastW = 0, lastV = 0;
        bool sawFlush = false, sawDone = false;
        for (const auto &pr : seen) {
            if (pr.phase == Phase::Writing) { QVERIFY(pr.done >= lastW); QVERIFY(pr.done <= pr.total); lastW = pr.done; }
            if (pr.phase == Phase::Verifying) { QVERIFY(pr.done >= lastV); lastV = pr.done; }
            sawFlush |= pr.phase == Phase::Flushing;
            sawDone |= pr.phase == Phase::Done;
        }
        QCOMPARE(lastW, std::uint64_t(12 * 1024 * 1024));
        QCOMPARE(lastV, std::uint64_t(12 * 1024 * 1024));
        QVERIFY(sawFlush && sawDone);
    }
    // 12
    void largeImageUsesBoundedMemory() {
        // 512 MiB sparse image + sparse device: proves chunked I/O, not whole-file buffering.
        constexpr std::uint64_t size = 512ull * 1024 * 1024;
        const auto img = p("big.iso");
        { std::ofstream o(img, std::ios::binary); }
        std::filesystem::resize_file(img, size);
        {
            FaultDevice dev(p("big.bin"), size + 1024 * 1024);
            const long before = peakRssKiB();
            const auto res = WriteEngine::writeImage(dev, img, {}, nullptr, CancelToken{});
            const long after = peakRssKiB();
            QVERIFY2(res.ok(), res.message.c_str());
            QVERIFY(dev.maxIo <= kDefaultChunkBytes);
            if (before > 0) QVERIFY2(after - before < 64 * 1024, qPrintable(QString("RSS grew by %1 KiB").arg(after - before)));
        } // device closed here: Windows cannot delete open files
        std::error_code ec;
        std::filesystem::remove(img, ec);
        std::filesystem::remove(p("big.bin"), ec);
    }
};

QTEST_GUILESS_MAIN(WriteEngineTests)
#include "WriteEngineTests.moc"

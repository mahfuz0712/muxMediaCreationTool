// Linux backend tests: mountinfo parsing, probe on fixture sysfs trees, the helper's gates
// end to end (test-mode binary, temp files), and real loop devices when running as root.
#include "DeviceSafety.h"
#include "LinuxDeviceProbe.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <filesystem>
#include <random>
#include <unistd.h>

using namespace mux::write;
namespace fs = std::filesystem;

namespace {
constexpr qsizetype kSector = 2048;

QByteArray makeIso(qint64 bytes, unsigned seed = 3, bool randomBody = true) {
    QByteArray b(static_cast<qsizetype>(bytes), '\0');
    if (randomBody) {
        std::mt19937 rng(seed);
        for (qsizetype i = 18 * kSector; i < b.size(); ++i) b[i] = static_cast<char>(rng());
    }
    const qsizetype o = 16 * kSector;
    b[o] = 1; b.replace(o + 1, 5, "CD001"); b[o + 6] = 1;
    b.replace(o + 8, 32, QByteArray("MUXOS").leftJustified(32, ' '));
    b.replace(o + 40, 32, QByteArray("MUXOS_TEST").leftJustified(32, ' '));
    const quint32 blocks = static_cast<quint32>(bytes / kSector);
    for (int i = 0; i < 4; ++i) { b[o + 80 + i] = char((blocks >> (i * 8)) & 0xff); b[o + 84 + i] = char((blocks >> ((3 - i) * 8)) & 0xff); }
    auto be16 = [&](int off, quint16 v) { b[o + off] = char(v & 0xff); b[o + off + 1] = char(v >> 8); b[o + off + 2] = char(v >> 8); b[o + off + 3] = char(v & 0xff); };
    be16(120, 1); be16(124, 1); be16(128, kSector);
    return b;
}
// Large ISO whose body is sparse zeros (fast to create, still exercised chunk by chunk).
QString makeSparseIso(const QString &path, qint64 bytes) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(makeIso(20 * kSector, 1, false).replace(16 * kSector + 80, 8, QByteArray())); // placeholder, rewritten below
    f.close();
    QByteArray head = makeIso(bytes, 1, false).left(20 * kSector);
    QFile g(path);
    if (!g.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    g.write(head);
    g.resize(bytes);
    return path;
}
void writeAll(const QString &path, const QByteArray &d) { QFile f(path); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(d); }
QByteArray readAll(const QString &path, qint64 max = -1) { QFile f(path); if (!f.open(QIODevice::ReadOnly)) return {}; return max < 0 ? f.readAll() : f.read(max); }
std::string s(const QString &q) { return q.toStdString(); }

struct HelperRun {
    QList<QJsonObject> events;
    QJsonObject result;
    int exitCode = -1;
};
QJsonObject parseLine(const QByteArray &l) { return QJsonDocument::fromJson(l).object(); }

HelperRun runHelper(const QString &bin, const QStringList &args, bool crashOnTimeout = true) {
    QProcess p;
    p.start(bin, args);
    p.closeWriteChannel();
    if (!p.waitForFinished(120000) && crashOnTimeout) p.kill();
    HelperRun r;
    for (const auto &l : p.readAllStandardOutput().split('\n')) {
        if (l.trimmed().isEmpty()) continue;
        const auto o = parseLine(l);
        r.events.append(o);
        if (o["event"].toString() == "result") r.result = o;
    }
    r.exitCode = p.exitCode();
    return r;
}

QStringList testArgs(const QString &iso, const QString &dev, const QString &typed, quint64 size, const QString &model = "TESTFILE",
                     const QString &tokenOverride = {}) {
    const auto token = tokenOverride.isEmpty() ? QString::fromStdString(confirmationToken(s(dev), size, s(model), s(typed))) : tokenOverride;
    return {"--iso", iso, "--test-device", dev, "--confirm", typed, "--token", token};
}

bool sh(const QString &prog, const QStringList &args, QString *out = nullptr) {
    QProcess p;
    p.start(prog, args);
    if (!p.waitForFinished(60000) || p.exitCode() != 0) return false;
    if (out) *out = QString::fromLocal8Bit(p.readAllStandardOutput()).trimmed();
    return true;
}
} // namespace

class LinuxBackendTests final : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    QString path(const QString &n) { return dir_.filePath(n); }

    // ---- fixture sysfs ------------------------------------------------------------------------
    struct Fixture {
        QTemporaryDir root;
        LinuxDeviceProbe::Config cfg;
        QString sys(const QString &p) { return root.filePath("sys/" + p); }
        void file(const QString &rel, const QString &content) {
            QDir().mkpath(QFileInfo(sys(rel)).absolutePath());
            QFile f(sys(rel)); f.open(QIODevice::WriteOnly); f.write(content.toUtf8());
        }
        // A disk under a fake device tree + the /sys/block and /sys/dev/block symlinks the probe follows.
        void disk(const QString &name, const QString &busPath, const QString &majmin, quint64 sectors, bool removable, const QString &model) {
            const QString real = "devices/" + busPath + "/block/" + name;
            file(real + "/dev", majmin + "\n"); file(real + "/size", QString::number(sectors) + "\n");
            file(real + "/removable", removable ? "1\n" : "0\n"); file(real + "/ro", "0\n");
            file(real + "/queue/logical_block_size", "512\n");
            file(real + "/device/model", model + "\n"); file(real + "/device/vendor", "ACME\n");
            QDir().mkpath(sys("block")); QDir().mkpath(sys("dev/block")); QDir().mkpath(sys("class/block"));
            QFile::link(sys(real), sys("block/" + name));
            QFile::link(sys(real), sys("dev/block/" + majmin));
            QFile::link(sys(real), sys("class/block/" + name));
        }
        void partition(const QString &disk, const QString &name, const QString &majmin) {
            const QString real = QFileInfo(sys("block/" + disk)).canonicalFilePath();
            QDir().mkpath(real + "/" + name);
            QFile f(real + "/" + name + "/partition"); f.open(QIODevice::WriteOnly); f.write("1\n");
            QFile d(real + "/" + name + "/dev"); d.open(QIODevice::WriteOnly); d.write((majmin + "\n").toUtf8());
            QFile::link(real + "/" + name, sys("dev/block/" + majmin));
            QFile::link(real + "/" + name, sys("class/block/" + name));
        }
        void mountinfo(const QString &text) {
            QDir().mkpath(root.filePath("proc/self"));
            QFile f(root.filePath("proc/self/mountinfo")); f.open(QIODevice::WriteOnly); f.write(text.toUtf8());
            QFile sw(root.filePath("proc/swaps")); sw.open(QIODevice::WriteOnly); sw.write("Filename\tType\tSize\tUsed\tPriority\n");
        }
        LinuxDeviceProbe probe() {
            cfg.sysRoot = s(root.filePath("sys")); cfg.procRoot = s(root.filePath("proc")); cfg.devRoot = "/dev";
            cfg.requireBlockNode = false;
            return LinuxDeviceProbe(cfg);
        }
    };
    static void standardMachine(Fixture &f, const QString &extraMounts = {}) {
        f.disk("sda", "pci0000:00/0000:00:1f.2/ata1/host0/target0:0:0/0:0:0:0", "8:0", 1000215216, false, "INTERNAL SSD");
        f.partition("sda", "sda1", "8:1");
        f.partition("sda", "sda2", "8:2");
        f.disk("sdb", "pci0000:00/0000:00:14.0/usb1/1-1/1-1:1.0/host6/target6:0:0/6:0:0:0", "8:16", 31266816, true, "Ultra Fit");
        f.partition("sdb", "sdb1", "8:17");
        f.mountinfo("26 1 8:2 / / rw,relatime - ext4 /dev/sda2 rw\n27 26 8:1 / /boot/efi rw - vfat /dev/sda1 rw\n" + extraMounts);
    }
private slots:
    void initTestCase() { QVERIFY(dir_.isValid()); }

    // ---- pure parsing -------------------------------------------------------------------------
    void mountInfoParserHandlesEscapesAndOptionalFields() {
        const auto m = parseMountInfo(
            "36 35 98:0 /mnt1 /mnt/with\\040space rw,noatime master:1 shared:2 - ext3 /dev/root rw,errors=continue\n"
            "garbage line\n"
            "40 36 8:17 / /media/user/STICK rw - vfat /dev/sdb1 rw\n");
        QCOMPARE(m.size(), std::size_t(2));
        QCOMPARE(QString::fromStdString(m[0].mountPoint), QString("/mnt/with space"));
        QCOMPARE(m[0].major, 98u);
        QCOMPARE(QString::fromStdString(m[1].source), QString("/dev/sdb1"));
        QCOMPARE(m[1].minor, 17u);
    }
    void systemMountPoints() {
        for (auto p : {"/", "/boot", "/boot/efi", "/usr", "/var", "/home", "/run/live/medium"}) QVERIFY2(isSystemMountPoint(p), p);
        for (auto p : {"/media/user/STICK", "/mnt/usb", "/home/user/usb", "/run/media/user/X"}) QVERIFY2(!isSystemMountPoint(p), p);
    }

    // ---- probe on fixture trees ---------------------------------------------------------------
    void probeDescribesAnUnmountedUsbStick() {
        Fixture f; standardMachine(f);
        std::string err;
        const auto facts = f.probe().probe("/dev/sdb", {}, err);
        QVERIFY2(facts.has_value(), err.c_str());
        QVERIFY(facts->wholeDisk && facts->removable && facts->usbBus && facts->identified);
        QVERIFY(!facts->systemDisk && !facts->hasSystemMount && !facts->hasHolders && facts->mountedAt.empty());
        QCOMPARE(facts->sizeBytes, std::uint64_t(31266816) * 512);
        QCOMPARE(QString::fromStdString(facts->model), QString("ACME Ultra Fit"));
        QVERIFY(!evaluateDevice(*facts, {}).has_value());
    }
    void probeFlagsTheDiskBackingRoot() {
        Fixture f; standardMachine(f);
        std::string err;
        const auto facts = f.probe().probe("/dev/sda", {}, err);
        QVERIFY2(facts.has_value(), err.c_str());
        QVERIFY(facts->systemDisk);   // partition sda2 is mounted at "/"
        QVERIFY(facts->hasSystemMount);
        QCOMPARE(std::string(evaluateDevice(*facts, {})->code), std::string("system_disk"));
    }
    void probeFollowsDeviceMapperToTheRealDisk() {
        Fixture f; standardMachine(f);
        f.disk("dm-0", "virtual", "253:0", 1000, false, "");
        QDir().mkpath(f.sys("devices/virtual/block/dm-0/slaves"));
        QFile::link(f.sys("devices/pci0000:00/0000:00:1f.2/ata1/host0/target0:0:0/0:0:0:0/block/sda/sda2"), f.sys("devices/virtual/block/dm-0/slaves/sda2"));
        // root now lives on LVM (253:0) whose slave is sda2
        f.mountinfo("26 1 253:0 / / rw - ext4 /dev/mapper/vg-root rw\n");
        std::string err;
        const auto facts = f.probe().probe("/dev/sda", {}, err);
        QVERIFY2(facts.has_value(), err.c_str());
        QVERIFY2(facts->systemDisk, "dm/LVM root must resolve to its backing disk");
        const auto usb = f.probe().probe("/dev/sdb", {}, err);
        QVERIFY(usb && !usb->systemDisk);
    }
    void probeSeparatesSystemMountsFromUserMounts() {
        Fixture f; standardMachine(f, "50 26 8:17 / /media/user/STICK rw - vfat /dev/sdb1 rw\n");
        std::string err;
        auto facts = f.probe().probe("/dev/sdb", {}, err);
        QVERIFY(facts.has_value());
        QCOMPARE(facts->mountedAt.size(), std::size_t(1));
        QVERIFY(!facts->hasSystemMount);
        QVERIFY(!evaluateDevice(*facts, {}).has_value());                       // listed: it can be unmounted
        SafetyPolicy fin; fin.requireUnmounted = true;
        QCOMPARE(std::string(evaluateDevice(*facts, fin)->code), std::string("still_mounted")); // but not written
    }
    void probeRefusesAStickWithASystemMount() {
        Fixture f; standardMachine(f, "51 26 8:17 / /boot rw - vfat /dev/sdb1 rw\n");
        std::string err;
        const auto facts = f.probe().probe("/dev/sdb", {}, err);
        QVERIFY(facts && facts->hasSystemMount);
        QCOMPARE(std::string(evaluateDevice(*facts, {})->code), std::string("system_mount"));
    }
    void probeDetectsTheIsoLivingOnTheTarget() {
        Fixture f;
        QTemporaryDir mnt;
        writeAll(mnt.filePath("muxos.iso"), makeIso(40 * kSector));
        standardMachine(f, QString("52 26 8:17 / %1 rw - vfat /dev/sdb1 rw\n").arg(mnt.path()));
        std::string err;
        const auto facts = f.probe().probe("/dev/sdb", s(mnt.filePath("muxos.iso")), err);
        QVERIFY2(facts.has_value(), err.c_str());
        QVERIFY(facts->holdsImageFile);
        QCOMPARE(std::string(evaluateDevice(*facts, {})->code), std::string("holds_image"));
        const auto other = f.probe().probe("/dev/sdb", s(path("elsewhere.iso")), err);
        QVERIFY(other && !other->holdsImageFile);
    }
    void probeFlagsHolders() {
        Fixture f; standardMachine(f);
        QDir().mkpath(f.sys("devices/pci0000:00/0000:00:14.0/usb1/1-1/1-1:1.0/host6/target6:0:0/6:0:0:0/block/sdb/sdb1/holders/dm-3"));
        std::string err;
        const auto facts = f.probe().probe("/dev/sdb", {}, err);
        QVERIFY(facts && facts->hasHolders);
        QCOMPARE(std::string(evaluateDevice(*facts, {})->code), std::string("in_use_by_stack"));
    }
    void probeRefusesPartitionsAndUnknownNodes() {
        Fixture f; standardMachine(f);
        std::string err;
        QVERIFY(!f.probe().probe("/dev/sdb1", {}, err).has_value());   // grammar
        QVERIFY(!f.probe().probe("/dev/sdz", {}, err).has_value());    // not in sysfs
        QVERIFY(!f.probe().probe("/dev/disk/by-id/usb-x", {}, err).has_value());
        QVERIFY(!f.probe().probe("/tmp/../dev/sdb", {}, err).has_value());
    }
    void probeListsOnlyWholeDiskCandidates() {
        Fixture f; standardMachine(f);
        const auto list = f.probe().listDiskPaths();
        QCOMPARE(list.size(), std::size_t(2));
        QCOMPARE(QString::fromStdString(list[0]), QString("/dev/sda"));
        QCOMPARE(QString::fromStdString(list[1]), QString("/dev/sdb"));
    }
    void probeRejectsSymlinkAndRegularFileNodes() {
        LinuxDeviceProbe::Config cfg;
        cfg.devRoot = s(dir_.path());
        writeAll(path("sdq"), "x");                                  // a regular file named like a disk
        QFile::link(path("sdq"), path("sdr"));                       // and a symlink
        LinuxDeviceProbe probe(cfg);
        std::string err;
        QVERIFY(!probe.probe(s(path("sdq")), {}, err).has_value());
        QVERIFY(err.find("not a block device") != std::string::npos);
        QVERIFY(!probe.probe(s(path("sdr")), {}, err).has_value());
        QVERIFY(err.find("symbolic link") != std::string::npos);
    }

    // ---- helper gates end to end (test-mode binary, regular files) ----------------------------
    void helperWritesAndVerifiesATestDevice() {
        const QString iso = path("ok.iso"), dev = path("ok.dev");
        const auto data = makeIso(6 * 1024 * 1024);
        writeAll(iso, data);
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(16 * 1024 * 1024); }
        const auto r = runHelper(MUX_TEST_HELPER, testArgs(iso, dev, "testfile", 16 * 1024 * 1024));
        QCOMPARE(r.result["status"].toString(), QString("ok"));
        QCOMPARE(r.exitCode, 0);
        QVERIFY(r.result["deviceModified"].toBool());
        QCOMPARE(readAll(dev, data.size()), data);
        bool sawWriteProgress = false, sawVerify = false;
        for (const auto &e : r.events) {
            if (e["event"] == "progress" && e["phase"] == "write") sawWriteProgress = true;
            if (e["event"] == "progress" && e["phase"] == "verify") sawVerify = true;
        }
        QVERIFY(sawWriteProgress && sawVerify);
        QCOMPARE(r.result["sha256"].toString(), QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex()));
    }
    void helperRefusesWrongToken_data() {
        QTest::addColumn<QString>("what");
        QTest::newRow("bogus token") << "token";
        QTest::newRow("typed other name") << "name";
        QTest::newRow("stick swapped (size differs)") << "size";
        QTest::newRow("model differs") << "model";
    }
    void helperRefusesWrongToken() {
        QFETCH(QString, what);
        const QString iso = path("t.iso"), dev = path("t.dev");
        writeAll(iso, makeIso(1024 * 1024));
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(4 * 1024 * 1024); }
        QStringList args;
        if (what == "token") args = testArgs(iso, dev, "testfile", 4 * 1024 * 1024, "TESTFILE", QString(64, 'a'));
        else if (what == "name") args = testArgs(iso, dev, "sdb", 4 * 1024 * 1024);
        else if (what == "size") args = testArgs(iso, dev, "testfile", 8 * 1024 * 1024);
        else args = testArgs(iso, dev, "testfile", 4 * 1024 * 1024, "OTHER MODEL");
        const auto r = runHelper(MUX_TEST_HELPER, args);
        QCOMPARE(r.result["status"].toString(), QString("validation_failed"));
        QVERIFY(!r.result["deviceModified"].toBool());
        QVERIFY(r.exitCode != 0);
        QVERIFY(readAll(dev).count('\0') == readAll(dev).size()); // untouched
    }
    void helperGatesRefuseWithoutTouchingTheDevice_data() {
        QTest::addColumn<QString>("fact");
        QTest::addColumn<QString>("code");
        QTest::newRow("system disk") << "system-disk" << "system_disk";
        QTest::newRow("read only") << "read-only" << "read_only";
        QTest::newRow("holds the ISO") << "holds-image" << "holds_image";
        QTest::newRow("system mount") << "system-mount" << "system_mount";
        QTest::newRow("not removable") << "not-removable" << "not_removable";
        QTest::newRow("still mounted") << "mounted:/media/x" << "still_mounted";
    }
    void helperGatesRefuseWithoutTouchingTheDevice() {
        QFETCH(QString, fact);
        QFETCH(QString, code);
        const QString iso = path("g.iso"), dev = path("g.dev");
        writeAll(iso, makeIso(1024 * 1024));
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(4 * 1024 * 1024); }
        auto args = testArgs(iso, dev, "testfile", 4 * 1024 * 1024);
        args << "--test-fact" << fact;
        const auto r = runHelper(MUX_TEST_HELPER, args);
        QCOMPARE(r.result["status"].toString(), QString("validation_failed"));
        QCOMPARE(r.result["code"].toString(), code);
        QVERIFY(!r.result["deviceModified"].toBool());
        QVERIFY(readAll(dev).count('\0') == readAll(dev).size());
    }
    void helperRefusesDeviceSmallerThanImage() {
        const QString iso = path("s.iso"), dev = path("s.dev");
        writeAll(iso, makeIso(4 * 1024 * 1024));
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(1024 * 1024); }
        const auto r = runHelper(MUX_TEST_HELPER, testArgs(iso, dev, "testfile", 1024 * 1024));
        QCOMPARE(r.result["code"].toString(), QString("too_small"));
    }
    void helperEnforcesTheConfigurableDiskSizeLimit() {
        const QString iso = path("l.iso"), dev = path("l.dev");
        writeAll(iso, makeIso(1024 * 1024));
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(8 * 1024 * 1024); }
        auto args = testArgs(iso, dev, "testfile", 8 * 1024 * 1024);
        auto limited = args; limited << "--max-disk-bytes" << "4194304";
        QCOMPARE(runHelper(MUX_TEST_HELPER, limited).result["code"].toString(), QString("too_large"));
        limited << "--allow-large";
        QCOMPARE(runHelper(MUX_TEST_HELPER, limited).result["status"].toString(), QString("ok"));
    }
    void helperRefusesValidIsosThatAreNotMuxOs() {
        const QString dev = path("o.dev");
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(4 * 1024 * 1024); }
        for (const char *label : {"Ubuntu 24.04", "d-live 13.0.0 st amd64", "Win11_24H2", ""}) {
            auto iso = makeIso(1024 * 1024);
            iso.replace(16 * kSector + 40, 32, QByteArray(label).leftJustified(32, ' '));
            writeAll(path("other.iso"), iso);
            const auto r = runHelper(MUX_TEST_HELPER, testArgs(path("other.iso"), dev, "testfile", 4 * 1024 * 1024));
            QCOMPARE(r.result["code"].toString(), QString("not_muxos"));
            QVERIFY(!r.result["deviceModified"].toBool());
            QVERIFY2(readAll(dev).count('\0') == readAll(dev).size(), label);
        }
    }
    void helperRejectsNonIsoAndMissingImages() {
        const QString dev = path("n.dev");
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(4 * 1024 * 1024); }
        writeAll(path("notiso.iso"), QByteArray(1024 * 1024, 'x'));
        QCOMPARE(runHelper(MUX_TEST_HELPER, testArgs(path("notiso.iso"), dev, "testfile", 4 * 1024 * 1024)).result["code"].toString(), QString("image_invalid"));
        QCOMPARE(runHelper(MUX_TEST_HELPER, testArgs(path("missing.iso"), dev, "testfile", 4 * 1024 * 1024)).result["code"].toString(), QString("image_unreadable"));
        writeAll(path("trunc.iso"), makeIso(40 * kSector).left(30 * kSector));
        QCOMPARE(runHelper(MUX_TEST_HELPER, testArgs(path("trunc.iso"), dev, "testfile", 4 * 1024 * 1024)).result["code"].toString(), QString("image_invalid"));
        QVERIFY(readAll(dev).count('\0') == readAll(dev).size());
    }
    void helperHonoursExpectedSha256() {
        const QString iso = path("h.iso"), dev = path("h.dev");
        const auto data = makeIso(2 * 1024 * 1024);
        writeAll(iso, data);
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(4 * 1024 * 1024); }
        auto args = testArgs(iso, dev, "testfile", 4 * 1024 * 1024);
        auto bad = args; bad << "--sha256" << QString(64, '0');
        const auto rb = runHelper(MUX_TEST_HELPER, bad);
        QCOMPARE(rb.result["status"].toString(), QString("validation_failed"));
        QVERIFY(!rb.result["deviceModified"].toBool());
        QVERIFY(readAll(dev).count('\0') == readAll(dev).size());
        auto good = args; good << "--sha256" << QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
        QCOMPARE(runHelper(MUX_TEST_HELPER, good).result["status"].toString(), QString("ok"));
    }
    void helperCancelViaStdinStopsPromptlyAndWarns() {
        const QString iso = path("c.iso"), dev = path("c.dev");
        QVERIFY(!makeSparseIso(iso, 640ll * 1024 * 1024).isEmpty());
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(700ll * 1024 * 1024); }
        auto args = testArgs(iso, dev, "testfile", 700ll * 1024 * 1024);
        args << "--stdin-control";
        QProcess p;
        p.start(MUX_TEST_HELPER, args);
        QVERIFY(p.waitForStarted());
        QByteArray buf;
        bool sent = false;
        QElapsedTimer t; t.start();
        while (p.state() != QProcess::NotRunning && t.elapsed() < 90000) {
            p.waitForReadyRead(200);
            buf += p.readAllStandardOutput();
            if (!sent && QString::fromLatin1(buf).contains(QRegularExpression("\"phase\":\"write\",\"done\":[1-9]"))) { p.write("CANCEL\n"); sent = true; }
            if (sent && p.state() == QProcess::NotRunning) break;
        }
        p.waitForFinished(20000);
        buf += p.readAllStandardOutput();
        QVERIFY(sent);
        QJsonObject result;
        for (const auto &l : buf.split('\n')) { const auto o = parseLine(l); if (o["event"] == "result") result = o; }
        QCOMPARE(result["status"].toString(), QString("cancelled"));
        QVERIFY(result["deviceModified"].toBool());
        QVERIFY(result["message"].toString().contains("unusable"));
        QCOMPARE(p.exitCode(), 3);
        QVERIFY(result["written"].toVariant().toLongLong() < 640ll * 1024 * 1024); // stopped early
    }
    void helperTreatsStdinEofAsCancel() {
        const QString iso = path("e.iso"), dev = path("e.dev");
        QVERIFY(!makeSparseIso(iso, 640ll * 1024 * 1024).isEmpty());
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(700ll * 1024 * 1024); }
        auto args = testArgs(iso, dev, "testfile", 700ll * 1024 * 1024);
        args << "--stdin-control";
        QProcess p;
        p.start(MUX_TEST_HELPER, args);
        QVERIFY(p.waitForStarted());
        p.closeWriteChannel(); // GUI "crashed"
        QVERIFY(p.waitForFinished(60000));
        QJsonObject result;
        for (const auto &l : p.readAllStandardOutput().split('\n')) { const auto o = parseLine(l); if (o["event"] == "result") result = o; }
        QCOMPARE(result["status"].toString(), QString("cancelled"));
    }
    void productionHelperHasNoTestSurface() {
        const QString iso = path("p.iso"), dev = path("p.dev");
        writeAll(iso, makeIso(1024 * 1024));
        { QFile d(dev); QVERIFY(d.open(QIODevice::WriteOnly)); d.resize(4 * 1024 * 1024); }
        // --test-device does not exist in the production binary
        auto r = runHelper(MUX_PROD_HELPER, testArgs(iso, dev, "testfile", 4 * 1024 * 1024));
        QCOMPARE(r.result["code"].toString(), QString("usage"));
        QVERIFY(r.exitCode != 0);
        // and path trickery is refused by the grammar before anything else happens
        for (const QString &bad : {dev, QString("/dev/sda1"), QString("/dev/zero"), QString("/dev/loop0"), QString("/dev/disk/by-id/x"), QString("../dev/sda")}) {
            const auto rr = runHelper(MUX_PROD_HELPER, {"--iso", iso, "--device", bad, "--confirm", "x", "--token", "y"});
            QCOMPARE(rr.result["code"].toString(), QString("bad_path"));
            QVERIFY2(rr.exitCode != 0, qPrintable(bad));
        }
        QVERIFY(readAll(dev).count('\0') == readAll(dev).size());
    }
    void productionHelperNeedsRoot() {
        if (::geteuid() == 0) QSKIP("running as root: the not-root gate cannot be exercised here");
        const auto rr = runHelper(MUX_PROD_HELPER, {"--iso", path("x.iso"), "--device", "/dev/sdb", "--confirm", "sdb", "--token", "y"});
        QCOMPARE(rr.result["code"].toString(), QString("not_root"));
    }

    // ---- real kernel objects: loop devices (root only) ----------------------------------------
    void realLoopDevicePipeline() {
        if (::geteuid() != 0) QSKIP("needs root for loop devices; skipped (not a pass)");
        const QString img = path("loop.img");
        { QFile f(img); QVERIFY(f.open(QIODevice::WriteOnly)); f.resize(96ll * 1024 * 1024); }
        QString loop;
        if (!sh("losetup", {"-f", "--show", img}, &loop) || loop.isEmpty()) QSKIP("losetup unavailable in this environment; skipped (not a pass)");
        auto detach = qScopeGuard([&] { sh("losetup", {"-d", loop}); });

        LinuxDeviceProbe::Config cfg; cfg.allowLoop = true; cfg.treatLoopAsRemovable = true;
        std::string err;
        const auto facts = LinuxDeviceProbe(cfg).probe(s(loop), {}, err);
        QVERIFY2(facts.has_value(), err.c_str());
        QVERIFY(facts->wholeDisk && facts->identified && !facts->systemDisk && !facts->hasSystemMount);
        QCOMPARE(facts->sizeBytes, std::uint64_t(96) * 1024 * 1024);
        // by default a loop device is not an acceptable target at all (production grammar)
        QVERIFY(!LinuxDeviceProbe().probe(s(loop), {}, err).has_value());

        // 1. plain write through the real block-device path (O_EXCL|O_DIRECT, BLK* ioctls)
        const QString iso = path("loop.iso");
        const auto data = makeIso(10 * 1024 * 1024 + 4096);
        writeAll(iso, data);
        auto r = runHelper(MUX_TEST_HELPER, {"--iso", iso, "--test-device", loop, "--confirm", QFileInfo(loop).fileName(),
                                            "--token", QString::fromStdString(confirmationToken(s(loop), facts->sizeBytes, facts->model, s(QFileInfo(loop).fileName())))});
        QCOMPARE(r.result["status"].toString(), QString("ok"));
        QCOMPARE(readAll(loop, data.size()), data);

        // 2. mounted filesystem on the device: the helper must unmount it, then write
        QVERIFY(sh("mkfs.ext4", {"-q", "-F", loop}));
        QTemporaryDir mnt;
        if (!sh("mount", {loop, mnt.path()})) QSKIP("cannot mount loop device here; skipped (not a pass)");
        auto unmountGuard = qScopeGuard([&] { sh("umount", {mnt.path()}); });
        auto mounted = LinuxDeviceProbe(cfg).probe(s(loop), {}, err);
        QVERIFY(mounted && mounted->mountedAt.size() == 1);
        QCOMPARE(QString::fromStdString(mounted->mountedAt[0]), mnt.path());
        // a mounted device can never reach the writer without being unmounted first: engine refuses on the final check
        SafetyPolicy fin; fin.requireUnmounted = true;
        QCOMPARE(std::string(evaluateDevice(*mounted, fin)->code), std::string("still_mounted"));
        r = runHelper(MUX_TEST_HELPER, {"--iso", iso, "--test-device", loop, "--confirm", QFileInfo(loop).fileName(),
                                       "--token", QString::fromStdString(confirmationToken(s(loop), mounted->sizeBytes, mounted->model, s(QFileInfo(loop).fileName())))});
        QCOMPARE(r.result["status"].toString(), QString("ok"));
        const auto after = LinuxDeviceProbe(cfg).probe(s(loop), {}, err);
        QVERIFY(after && after->mountedAt.empty());
        QCOMPARE(readAll(loop, data.size()), data);
    }
    void realSystemMountOnTheTargetIsRefusedAndNeverUnmounted() {
        if (::geteuid() != 0) QSKIP("needs root; skipped (not a pass)");
        const QString img = path("sys.img");
        { QFile f(img); QVERIFY(f.open(QIODevice::WriteOnly)); f.resize(64ll * 1024 * 1024); }
        QString loop;
        if (!sh("losetup", {"-f", "--show", img}, &loop)) QSKIP("losetup unavailable; skipped (not a pass)");
        auto detach = qScopeGuard([&] { sh("losetup", {"-d", loop}); });
        if (!sh("mkfs.ext4", {"-q", "-F", loop})) QSKIP("mkfs.ext4 unavailable; skipped (not a pass)");
        // /opt is on the system-mount list; mount the loop there only if nothing is mounted there already
        QString existing;
        sh("findmnt", {"-n", "-o", "TARGET", "/opt"}, &existing);
        if (!existing.isEmpty()) QSKIP("/opt is already a mount point; skipped (not a pass)");
        QDir().mkpath("/opt");
        if (!sh("mount", {loop, "/opt"})) QSKIP("cannot mount; skipped (not a pass)");
        auto um = qScopeGuard([&] { sh("umount", {"/opt"}); });
        LinuxDeviceProbe::Config cfg; cfg.allowLoop = true; cfg.treatLoopAsRemovable = true;
        std::string err;
        const auto facts = LinuxDeviceProbe(cfg).probe(s(loop), {}, err);
        QVERIFY2(facts.has_value(), err.c_str());
        QVERIFY(facts->hasSystemMount);
        const QString iso = path("sys.iso");
        writeAll(iso, makeIso(1024 * 1024));
        const auto r = runHelper(MUX_TEST_HELPER, {"--iso", iso, "--test-device", loop, "--confirm", QFileInfo(loop).fileName(),
                                                  "--token", QString::fromStdString(confirmationToken(s(loop), facts->sizeBytes, facts->model, s(QFileInfo(loop).fileName())))});
        QCOMPARE(r.result["code"].toString(), QString("system_mount"));
        QVERIFY(!r.result["deviceModified"].toBool());
        QString still;
        QVERIFY(sh("findmnt", {"-n", "-o", "TARGET", "/opt"}, &still));  // still mounted: never unmounted
        QCOMPARE(still, QString("/opt"));
    }
};

QTEST_GUILESS_MAIN(LinuxBackendTests)
#include "LinuxBackendTests.moc"

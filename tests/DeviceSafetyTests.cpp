#include "DeviceSafety.h"
#include <QtTest>

using namespace mux::write;

namespace {
DeviceFacts goodUsbStick() {
    DeviceFacts f;
    f.path = "/dev/sdb";
    f.shortName = "sdb";
    f.model = "SanDisk Ultra";
    f.sizeBytes = 16ull * 1000 * 1000 * 1000;
    f.sectorSize = 512;
    f.identified = f.wholeDisk = f.removable = f.usbBus = true;
    return f;
}
std::string code(const std::optional<Refusal> &r) { return r ? r->code : std::string("OK"); }
} // namespace

class DeviceSafetyTests final : public QObject {
    Q_OBJECT
private slots:
    void acceptsAnOrdinaryUsbStick() {
        QVERIFY(!evaluateDevice(goodUsbStick(), {}, 1200ull * 1000 * 1000).has_value());
    }
    // One test per mandatory gate: each must refuse.
    void refusesUnidentifiedDevice() { auto f = goodUsbStick(); f.identified = false; QCOMPARE(code(evaluateDevice(f, {})), std::string("not_identified")); }
    void refusesPartitions() { auto f = goodUsbStick(); f.wholeDisk = false; QCOMPARE(code(evaluateDevice(f, {})), std::string("not_whole_disk")); }
    void refusesSystemDisk() { auto f = goodUsbStick(); f.systemDisk = true; QCOMPARE(code(evaluateDevice(f, {})), std::string("system_disk")); }
    void refusesDiskWithSystemMount() { auto f = goodUsbStick(); f.hasSystemMount = true; QCOMPARE(code(evaluateDevice(f, {})), std::string("system_mount")); }
    void refusesDiskHoldingTheIso() { auto f = goodUsbStick(); f.holdsImageFile = true; QCOMPARE(code(evaluateDevice(f, {})), std::string("holds_image")); }
    void refusesFixedNonUsbDisk() { auto f = goodUsbStick(); f.removable = f.usbBus = false; QCOMPARE(code(evaluateDevice(f, {})), std::string("not_removable")); }
    void acceptsUsbBusEvenWhenKernelSaysNotRemovable() { auto f = goodUsbStick(); f.removable = false; QVERIFY(!evaluateDevice(f, {}).has_value()); }
    void refusesStackedDevices() { auto f = goodUsbStick(); f.hasHolders = true; QCOMPARE(code(evaluateDevice(f, {})), std::string("in_use_by_stack")); }
    void refusesZeroSize() { auto f = goodUsbStick(); f.sizeBytes = 0; QCOMPARE(code(evaluateDevice(f, {})), std::string("no_size")); }
    void refusesReadOnly() { auto f = goodUsbStick(); f.readOnly = true; QCOMPARE(code(evaluateDevice(f, {})), std::string("read_only")); }
    void refusesImageLargerThanDevice() { QCOMPARE(code(evaluateDevice(goodUsbStick(), {}, 17ull * 1000 * 1000 * 1000)), std::string("too_small")); }
    void refusesLargeDisksUnlessExplicitlyAllowed() {
        auto f = goodUsbStick();
        f.sizeBytes = 512ull * 1024 * 1024 * 1024;
        QCOMPARE(code(evaluateDevice(f, {})), std::string("too_large"));
        SafetyPolicy p; p.allowLargeDisks = true;
        QVERIFY(!evaluateDevice(f, p).has_value());
        SafetyPolicy q; q.maxDiskBytes = 1024ull * 1024 * 1024 * 1024;
        QVERIFY(!evaluateDevice(f, q).has_value()); // configurable limit
    }
    void finalCheckRefusesWhileStillMounted() {
        auto f = goodUsbStick();
        f.mountedAt = {"/media/user/STICK"};
        QVERIFY(!evaluateDevice(f, {}).has_value());  // listing: allowed, will be unmounted
        SafetyPolicy p; p.requireUnmounted = true;
        QCOMPARE(code(evaluateDevice(f, p)), std::string("still_mounted"));
    }
    void systemGatesWinOverEverythingElse() {
        auto f = goodUsbStick();
        f.systemDisk = true; f.removable = true; f.usbBus = true; // a USB-attached root disk is still refused
        SafetyPolicy p; p.allowLargeDisks = true;
        QCOMPARE(code(evaluateDevice(f, p)), std::string("system_disk"));
    }

    void pathGrammarAcceptsOnlyWholeDiskNodes_data() {
        QTest::addColumn<QString>("path");
        QTest::addColumn<bool>("ok");
        for (auto p : {"/dev/sda", "/dev/sdb", "/dev/sdaa", "/dev/mmcblk0", "/dev/mmcblk12"}) QTest::newRow(p) << QString(p) << true;
        QTest::newRow("win0") << QString("\\\\.\\PhysicalDrive0") << true;
        QTest::newRow("win12") << QString("\\\\.\\PhysicalDrive12") << true;
        for (auto p : {"/dev/sda1", "/dev/sdb2", "/dev/nvme0n1", "/dev/mmcblk0p1", "/dev/loop0", "/dev/sd", "/dev/SDA",
                       "/dev/disk/by-id/usb-X", "/dev/../dev/sda", "/dev/sda/", "/dev/sda ", " /dev/sda", "dev/sda", "/tmp/disk.img",
                       "/dev/sdabcd", "/dev/sda\n", "", "/dev/", "\\\\.\\PhysicalDrive", "\\\\.\\PhysicalDriveX", "\\\\.\\PhysicalDrive1234",
                       "\\\\.\\C:", "\\\\.\\PhysicalDrive0\\..", "/dev/sda;rm -rf /", "/dev/zero", "/dev/null"})
            QTest::newRow(p) << QString::fromUtf8(p) << false;
    }
    void pathGrammarAcceptsOnlyWholeDiskNodes() {
        QFETCH(QString, path);
        QFETCH(bool, ok);
        QCOMPARE(isValidDevicePath(path.toStdString()), ok);
    }
    void loopDevicesOnlyWhenTestGrammarEnabled() {
        QVERIFY(!isValidDevicePath("/dev/loop3"));
        PathGrammar g; g.allowLoopDevices = true;
        QVERIFY(isValidDevicePath("/dev/loop3", g));
        QVERIFY(!isValidDevicePath("/dev/loop3p1", g));
    }
    void shortNames() {
        QCOMPARE(QString::fromStdString(deviceShortName("/dev/sdb")), QString("sdb"));
        QCOMPARE(QString::fromStdString(deviceShortName("\\\\.\\PhysicalDrive2")), QString("PhysicalDrive2"));
    }
    void confirmationTextMustMatchDeviceName() {
        QVERIFY(confirmationTextMatches("sdb", "sdb"));
        QVERIFY(confirmationTextMatches("  SDB \n", "sdb"));
        QVERIFY(!confirmationTextMatches("sda", "sdb"));
        QVERIFY(!confirmationTextMatches("", "sdb"));
        QVERIFY(!confirmationTextMatches("sdb1", "sdb"));
        QVERIFY(!confirmationTextMatches("yes", "sdb"));
    }
    void tokenBindsDeviceIdentity() {
        const auto base = confirmationToken("/dev/sdb", 16000000000ull, "SanDisk", "sdb");
        QCOMPARE(base.size(), std::size_t(64));
        QCOMPARE(confirmationToken("/dev/sdb", 16000000000ull, "SanDisk", " SDB "), base);   // typing is normalised
        QVERIFY(confirmationToken("/dev/sdc", 16000000000ull, "SanDisk", "sdb") != base);     // other path
        QVERIFY(confirmationToken("/dev/sdb", 16000000001ull, "SanDisk", "sdb") != base);     // size changed (stick swapped)
        QVERIFY(confirmationToken("/dev/sdb", 16000000000ull, "Kingston", "sdb") != base);    // model changed
        QVERIFY(confirmationToken("/dev/sdb", 16000000000ull, "SanDisk", "sdc") != base);     // typed other name
    }
};

QTEST_GUILESS_MAIN(DeviceSafetyTests)
#include "DeviceSafetyTests.moc"

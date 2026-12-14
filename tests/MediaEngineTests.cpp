#include "MediaEngine.h"
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
namespace {
constexpr qsizetype kSectorSize = 2048;
constexpr qsizetype kPvdOffset = 16 * kSectorSize;
void writeBothEndian16(QByteArray &data, qsizetype offset, quint16 value) {
    data[offset] = static_cast<char>(value & 0xff);
    data[offset + 1] = static_cast<char>((value >> 8) & 0xff);
    data[offset + 2] = static_cast<char>((value >> 8) & 0xff);
    data[offset + 3] = static_cast<char>(value & 0xff);
}
void writeBothEndian32(QByteArray &data, qsizetype offset, quint32 value) {
    for (int i = 0; i < 4; ++i) {
        data[offset + i] = static_cast<char>((value >> (i * 8)) & 0xff);
        data[offset + 4 + i] = static_cast<char>((value >> ((3 - i) * 8)) & 0xff);
    }
}
QByteArray makeValidIso() {
    QByteArray bytes(18 * kSectorSize, '\0');
    bytes[kPvdOffset] = 1;
    bytes.replace(kPvdOffset + 1, 5, QByteArrayLiteral("CD001"));
    bytes[kPvdOffset + 6] = 1;
    bytes.replace(kPvdOffset + 8, 32, QByteArrayLiteral("MUXOS").leftJustified(32, ' '));
    bytes.replace(kPvdOffset + 40, 32, QByteArrayLiteral("MUXOS_TEST").leftJustified(32, ' '));
    writeBothEndian32(bytes, kPvdOffset + 80, 18);
    writeBothEndian16(bytes, kPvdOffset + 120, 1);
    writeBothEndian16(bytes, kPvdOffset + 124, 1);
    writeBothEndian16(bytes, kPvdOffset + 128, static_cast<quint16>(kSectorSize));
    return bytes;
}
QString writeFixture(QTemporaryDir &directory, const QByteArray &bytes) {
    const QString path = directory.filePath(QStringLiteral("fixture.iso"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return {};
    if (file.write(bytes) != bytes.size()) return {};
    file.close();
    return path;
}
}
class MediaEngineTests final : public QObject {
    Q_OBJECT
private slots:
    void validImageReturnsMetadata();
    void rejectsImageSmallerThanDescriptorOffset();
    void rejectsMissingPrimaryVolumeDescriptor();
    void rejectsMismatchedEndianVolumeSize();
    void rejectsUnsupportedLogicalBlockSize();
    void rejectsDeclaredVolumeLargerThanFile();
    void rejectsMissingFile();
    void acceptsOnlyMuxOsLabels();
};
void MediaEngineTests::validImageReturnsMetadata() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QByteArray bytes = makeValidIso();
    const QString path = writeFixture(directory, bytes);
    QVERIFY(!path.isEmpty());
    MediaImage image;
    QString error;
    QVERIFY2(MediaEngine::inspectImage(path, &image, &error), qPrintable(error));
    QCOMPARE(image.name, QStringLiteral("fixture.iso"));
    QCOMPARE(image.systemIdentifier, QStringLiteral("MUXOS"));
    QCOMPARE(image.volumeIdentifier, QStringLiteral("MUXOS_TEST"));
    QCOMPARE(image.sizeBytes, static_cast<quint64>(bytes.size()));
    QCOMPARE(image.volumeSpaceBytes, static_cast<quint64>(18 * kSectorSize));
    QCOMPARE(image.logicalBlockSize, static_cast<quint32>(kSectorSize));
    QVERIFY(error.isEmpty());
}
void MediaEngineTests::rejectsImageSmallerThanDescriptorOffset() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = writeFixture(directory, QByteArray(16 * kSectorSize, '\0'));
    QVERIFY(!path.isEmpty());
    QString error;
    QVERIFY(!MediaEngine::inspectImage(path, nullptr, &error));
    QVERIFY(error.contains(QStringLiteral("too small")));
}
void MediaEngineTests::rejectsMissingPrimaryVolumeDescriptor() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QByteArray bytes = makeValidIso();
    bytes[kPvdOffset] = 0;
    const QString path = writeFixture(directory, bytes);
    QVERIFY(!path.isEmpty());
    QString error;
    QVERIFY(!MediaEngine::inspectImage(path, nullptr, &error));
    QVERIFY(error.contains(QStringLiteral("primary volume descriptor")));
}
void MediaEngineTests::rejectsMismatchedEndianVolumeSize() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QByteArray bytes = makeValidIso();
    bytes[kPvdOffset + 87] = static_cast<char>(17);
    const QString path = writeFixture(directory, bytes);
    QVERIFY(!path.isEmpty());
    QString error;
    QVERIFY(!MediaEngine::inspectImage(path, nullptr, &error));
    QVERIFY(error.contains(QStringLiteral("inconsistent")));
}
void MediaEngineTests::rejectsUnsupportedLogicalBlockSize() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QByteArray bytes = makeValidIso();
    writeBothEndian16(bytes, kPvdOffset + 128, 1024);
    const QString path = writeFixture(directory, bytes);
    QVERIFY(!path.isEmpty());
    QString error;
    QVERIFY(!MediaEngine::inspectImage(path, nullptr, &error));
    QVERIFY(error.contains(QStringLiteral("logical block size")));
}
void MediaEngineTests::rejectsDeclaredVolumeLargerThanFile() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QByteArray bytes = makeValidIso();
    writeBothEndian32(bytes, kPvdOffset + 80, 19);
    const QString path = writeFixture(directory, bytes);
    QVERIFY(!path.isEmpty());
    QString error;
    QVERIFY(!MediaEngine::inspectImage(path, nullptr, &error));
    QVERIFY(error.contains(QStringLiteral("exceeds")));
}
void MediaEngineTests::rejectsMissingFile() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QString error;
    QVERIFY(!MediaEngine::inspectImage(directory.filePath(QStringLiteral("missing.iso")), nullptr, &error));
    QVERIFY(error.contains(QStringLiteral("cannot be opened")));
}
void MediaEngineTests::acceptsOnlyMuxOsLabels() {
    MediaImage image;
    for (const char *ok : {"MUXOS", "muxos-0.1.0", "MUXOS_TEST", "MuxOS 1"}) {
        image.volumeIdentifier = QString::fromLatin1(ok);
        QVERIFY2(MediaEngine::isMuxOsImage(image), ok);
    }
    for (const char *bad : {"", "d-live 13.0.0 st amd64", "Ubuntu 24.04", "Fedora-WS-Live", "ARCH_202612", "XMUXOS", "MUX OS", "Win11_24H2"}) {
        image.volumeIdentifier = QString::fromLatin1(bad);
        QString error;
        QVERIFY2(!MediaEngine::isMuxOsImage(image, &error), bad);
        QVERIFY(error.contains(QStringLiteral("muxOS")));
    }
}

QTEST_GUILESS_MAIN(MediaEngineTests)
#include "MediaEngineTests.moc"

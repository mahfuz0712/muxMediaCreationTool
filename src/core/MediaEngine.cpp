#include "MediaEngine.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#ifdef Q_OS_LINUX
#include "DeviceSafety.h"
#include "LinuxDeviceProbe.h"
#endif

namespace {
QJsonDocument commandJson(const QString &program, const QStringList &args, QString *error) {
    QProcess p;
    p.start(program, args);
    if (!p.waitForStarted(5000) || !p.waitForFinished(20000)) {
        if (error) *error = p.errorString();
        return {};
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        if (error) *error = QString::fromLocal8Bit(p.readAllStandardError()).trimmed();
        return {};
    }
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(p.readAllStandardOutput(), &parse);
    if (parse.error != QJsonParseError::NoError && error) *error = parse.errorString();
    return doc;
}

}

bool MediaEngine::isMuxOsImage(const MediaImage &image, QString *error) {
    if (image.volumeIdentifier.startsWith(QStringLiteral("MUXOS"), Qt::CaseInsensitive)) return true;
    if (error)
        *error = QStringLiteral("This tool only writes muxOS images. The image is labelled \"%1\", not \"MUXOS…\". "
                                "Other operating systems are not supported.")
                     .arg(image.volumeIdentifier.isEmpty() ? QStringLiteral("(no label)") : image.volumeIdentifier);
    return false;
}

bool MediaEngine::inspectImage(const QString &path, MediaImage *image, QString *error) {
    constexpr qint64 sectorSize = 2048;
    constexpr qint64 pvdOffset = 16 * sectorSize;
    const auto fail = [error](const QString &message) {
        if (error) *error = message;
        return false;
    };
    const auto readLe16 = [](const char *data) -> quint16 {
        const auto b0 = static_cast<quint8>(data[0]), b1 = static_cast<quint8>(data[1]);
        return static_cast<quint16>(b0 | (static_cast<quint16>(b1) << 8));
    };
    const auto readBe16 = [](const char *data) -> quint16 {
        const auto b0 = static_cast<quint8>(data[0]), b1 = static_cast<quint8>(data[1]);
        return static_cast<quint16>((static_cast<quint16>(b0) << 8) | b1);
    };
    const auto readLe32 = [](const char *data) -> quint32 {
        const auto b0 = static_cast<quint8>(data[0]), b1 = static_cast<quint8>(data[1]);
        const auto b2 = static_cast<quint8>(data[2]), b3 = static_cast<quint8>(data[3]);
        return static_cast<quint32>(b0) | (static_cast<quint32>(b1) << 8)
            | (static_cast<quint32>(b2) << 16) | (static_cast<quint32>(b3) << 24);
    };
    const auto readBe32 = [](const char *data) -> quint32 {
        const auto b0 = static_cast<quint8>(data[0]), b1 = static_cast<quint8>(data[1]);
        const auto b2 = static_cast<quint8>(data[2]), b3 = static_cast<quint8>(data[3]);
        return (static_cast<quint32>(b0) << 24) | (static_cast<quint32>(b1) << 16)
            | (static_cast<quint32>(b2) << 8) | static_cast<quint32>(b3);
    };
    if (error) error->clear();
    QFile file(path);
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile() || !file.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("The selected image cannot be opened."));
    const qint64 fileSize = file.size();
    if (fileSize < pvdOffset + sectorSize)
        return fail(QStringLiteral("The image is too small to contain an ISO-9660 primary volume descriptor."));
    if (!file.seek(pvdOffset))
        return fail(QStringLiteral("Could not seek to the ISO-9660 primary volume descriptor."));
    const QByteArray descriptor = file.read(sectorSize);
    if (descriptor.size() != sectorSize)
        return fail(QStringLiteral("Could not read the complete ISO-9660 primary volume descriptor."));
    if (static_cast<quint8>(descriptor.at(0)) != 1
        || descriptor.mid(1, 5) != QByteArrayLiteral("CD001")
        || static_cast<quint8>(descriptor.at(6)) != 1)
        return fail(QStringLiteral("ISO-9660 primary volume descriptor not found at sector 16."));
    const char *raw = descriptor.constData();
    const quint32 blocksLe = readLe32(raw + 80), blocksBe = readBe32(raw + 84);
    if (blocksLe == 0 || blocksLe != blocksBe)
        return fail(QStringLiteral("The ISO volume-space size fields are invalid or inconsistent."));
    const quint16 setLe = readLe16(raw + 120), setBe = readBe16(raw + 122);
    const quint16 sequenceLe = readLe16(raw + 124), sequenceBe = readBe16(raw + 126);
    const quint16 blockSizeLe = readLe16(raw + 128), blockSizeBe = readBe16(raw + 130);
    if (setLe == 0 || setLe != setBe || sequenceLe == 0 || sequenceLe != sequenceBe || sequenceLe > setLe)
        return fail(QStringLiteral("The ISO volume-set metadata is invalid or inconsistent."));
    if (blockSizeLe != sectorSize || blockSizeLe != blockSizeBe)
        return fail(QStringLiteral("Unsupported ISO logical block size. Expected 2048 bytes."));
    const quint64 volumeBytes = static_cast<quint64>(blocksLe) * blockSizeLe;
    if (blocksLe <= 16 || volumeBytes > static_cast<quint64>(fileSize))
        return fail(QStringLiteral("The ISO volume-space size exceeds the available image data."));
    MediaImage inspected;
    inspected.path = info.absoluteFilePath();
    inspected.name = info.fileName();
    inspected.systemIdentifier = QString::fromLatin1(descriptor.mid(8, 32)).trimmed();
    inspected.volumeIdentifier = QString::fromLatin1(descriptor.mid(40, 32)).trimmed();
    inspected.sizeBytes = static_cast<quint64>(fileSize);
    inspected.volumeSpaceBytes = volumeBytes;
    inspected.logicalBlockSize = blockSizeLe;
    if (image) *image = inspected;
    return true;
}

QList<MediaDevice> MediaEngine::scanDevices(QString *error, const ScanOptions &options) {
    QList<MediaDevice> result;
#ifdef Q_OS_WIN
    const QString script = "$ErrorActionPreference='Stop'; Get-Disk | ForEach-Object { $d=$_; $mounted=$false; try { $mounted=@(Get-Partition -DiskNumber $d.Number | Get-Volume -ErrorAction SilentlyContinue | Where-Object { $_.DriveLetter -or $_.Path }).Count -gt 0 } catch {}; [pscustomobject]@{Number=$d.Number;Name=$d.FriendlyName;Size=$d.Size;BusType=[string]$d.BusType;IsBoot=$d.IsBoot;IsSystem=$d.IsSystem;Mounted=$mounted} } | ConvertTo-Json -Compress";
    const auto doc = commandJson("powershell.exe", {"-NoProfile","-NonInteractive","-Command",script}, error);
    const QJsonArray rows = doc.isArray() ? doc.array() : (doc.isObject() ? QJsonArray{doc.object()} : QJsonArray{});
    for (const auto v : rows) {
        const auto o=v.toObject(); MediaDevice d;
        d.id=QString::number(o.value("Number").toInt());
        d.path=QStringLiteral("\\\\.\\PhysicalDrive%1").arg(d.id);
        d.model=o.value("Name").toString(); d.transport=o.value("BusType").toString();
        d.sizeBytes=static_cast<quint64>(o.value("Size").toDouble());
        d.systemDisk=o.value("IsBoot").toBool() || o.value("IsSystem").toBool();
        d.removable=d.transport.compare("USB",Qt::CaseInsensitive)==0;
        d.mounted=o.value("Mounted").toBool();
        // Mounted USBs must remain visible so users can identify their device.
        // The writer is not implemented; visibility does not imply write eligibility.
        if (d.removable && !d.systemDisk && d.sizeBytes) result.append(d);
    }
#elif defined(Q_OS_LINUX)
    // Discovery uses the same probe and the same gate function as the privileged writer, so the
    // list can never offer a disk that the writer would refuse for a listing-time reason.
    Q_UNUSED(commandJson)
    const mux::write::LinuxDeviceProbe probe;
    mux::write::SafetyPolicy policy;
    policy.allowLargeDisks = true; // large disks are flagged below instead of silently hidden
    for (const auto &path : probe.listDiskPaths()) {
        std::string probeError;
        const auto facts = probe.probe(path, options.imagePath.toStdString(), probeError);
        if (!facts || mux::write::evaluateDevice(*facts, policy)) continue;
        MediaDevice d;
        d.id = QString::fromStdString(facts->shortName);
        d.path = QString::fromStdString(facts->path);
        d.model = QString::fromStdString(facts->model);
        d.transport = facts->usbBus ? QStringLiteral("usb") : QStringLiteral("removable");
        d.sizeBytes = facts->sizeBytes;
        d.removable = true;
        d.large = facts->sizeBytes > mux::write::SafetyPolicy{}.maxDiskBytes;
        for (const auto &m : facts->mountedAt) d.mountPoints.append(QString::fromStdString(m));
        d.mounted = !d.mountPoints.isEmpty();
        if (d.large && !options.includeLargeDisks) continue;
        result.append(d);
    }
#else
    if (error) *error=QStringLiteral("Unsupported platform.");
#endif
    return result;
}

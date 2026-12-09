#include "MediaEngine.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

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

#ifdef Q_OS_MACOS
QJsonDocument diskutilJson(const QStringList &args, QString *error) {
    QProcess diskutil;
    diskutil.start("/usr/sbin/diskutil", args);
    if (!diskutil.waitForStarted(5000) || !diskutil.waitForFinished(20000)) {
        if (error) *error = diskutil.errorString();
        return {};
    }
    if (diskutil.exitStatus() != QProcess::NormalExit || diskutil.exitCode() != 0) {
        if (error) *error = QString::fromLocal8Bit(diskutil.readAllStandardError()).trimmed();
        return {};
    }

    QProcess plutil;
    plutil.start("/usr/bin/plutil", {"-convert", "json", "-o", "-", "-"});
    if (!plutil.waitForStarted(5000)) {
        if (error) *error = plutil.errorString();
        return {};
    }
    plutil.write(diskutil.readAllStandardOutput());
    plutil.closeWriteChannel();
    if (!plutil.waitForFinished(10000) || plutil.exitCode() != 0) {
        if (error) *error = QString::fromLocal8Bit(plutil.readAllStandardError()).trimmed();
        return {};
    }
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(plutil.readAllStandardOutput(), &parse);
    if (parse.error != QJsonParseError::NoError && error) *error = parse.errorString();
    return doc;
}
#endif
}

bool MediaEngine::inspectImage(const QString &path, MediaImage *image, QString *error) {
    constexpr qint64 sectorSize = 2048;
    constexpr qint64 pvdOffset = 16 * sectorSize;
    constexpr qint64 hashChunkSize = 4 * 1024 * 1024;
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
    if (!file.seek(0))
        return fail(QStringLiteral("Could not rewind the image before calculating SHA-256."));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 bytesHashed = 0;
    while (true) {
        const QByteArray chunk = file.read(hashChunkSize);
        if (chunk.isEmpty()) break;
        hash.addData(chunk);
        bytesHashed += chunk.size();
    }
    if (file.error() != QFileDevice::NoError)
        return fail(QStringLiteral("Failed while reading the image: %1").arg(file.errorString()));
    if (bytesHashed != fileSize || file.size() != fileSize)
        return fail(QStringLiteral("The image changed or could not be read completely during inspection."));
    MediaImage inspected;
    inspected.path = info.absoluteFilePath();
    inspected.name = info.fileName();
    inspected.systemIdentifier = QString::fromLatin1(descriptor.mid(8, 32)).trimmed();
    inspected.volumeIdentifier = QString::fromLatin1(descriptor.mid(40, 32)).trimmed();
    inspected.sizeBytes = static_cast<quint64>(fileSize);
    inspected.volumeSpaceBytes = volumeBytes;
    inspected.logicalBlockSize = blockSizeLe;
    inspected.sha256 = hash.result().toHex();
    if (image) *image = inspected;
    return true;
}

QList<MediaDevice> MediaEngine::scanDevices(QString *error) {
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
    const auto doc=commandJson("lsblk",{"--json","--bytes","--output","NAME,PATH,SIZE,MODEL,TRAN,RM,TYPE,MOUNTPOINTS"},error);
    QString rootSource;
    QProcess root;
    root.start("findmnt",{"-n","-o","SOURCE","/"});
    if (root.waitForFinished(3000)) rootSource=QString::fromLocal8Bit(root.readAllStandardOutput()).trimmed();
    QStringList rootBackingDevices;
    if (!rootSource.isEmpty()) {
        QProcess backing;
        backing.start("lsblk",{"--inverse","--noheadings","--paths","--output","PATH",rootSource});
        if (backing.waitForFinished(5000))
            rootBackingDevices=QString::fromLocal8Bit(backing.readAllStandardOutput()).split('\n',Qt::SkipEmptyParts);
        for (auto &devicePath : rootBackingDevices) devicePath=devicePath.trimmed();
    }
    const auto blockDevices=doc.object().value("blockdevices").toArray();
    for (const auto v : blockDevices) {
        const auto o=v.toObject();
        if (o.value("type").toString()!="disk") continue;
        MediaDevice d;
        d.id=o.value("name").toString();
        d.path=o.value("path").toString();
        d.model=o.value("model").toString().trimmed();
        d.transport=o.value("tran").toString();
        d.sizeBytes=static_cast<quint64>(o.value("size").toDouble());
        d.removable=o.value("rm").toInt()==1 || d.transport.compare("usb",Qt::CaseInsensitive)==0;
        d.systemDisk=rootBackingDevices.contains(d.path);
        QJsonArray stack{o};
        while (!stack.isEmpty()) {
            const auto current=stack.takeAt(0).toObject();
            const auto mounts=current.value("mountpoints");
            if (mounts.isArray()) {
                for (const auto m : mounts.toArray())
                    if (m.isString() && !m.toString().isEmpty()) d.mountPoints.append(m.toString());
            } else if (current.value("mountpoint").isString() && !current.value("mountpoint").toString().isEmpty()) {
                d.mountPoints.append(current.value("mountpoint").toString());
            }
            for (const auto child : current.value("children").toArray()) stack.append(child.toObject());
        }
        d.mounted=!d.mountPoints.isEmpty();
        if (d.removable && !d.systemDisk && d.sizeBytes) result.append(d);
    }
#elif defined(Q_OS_MACOS)
    const auto doc=diskutilJson({"list","-plist","external","physical"},error);
    for (const auto v : doc.object().value("AllDisksAndPartitions").toArray()) {
        const auto o=v.toObject();
        MediaDevice d;
        d.id=o.value("DeviceIdentifier").toString();
        d.path=QStringLiteral("/dev/r%1").arg(d.id);
        d.model=d.id;
        d.transport=QStringLiteral("external");
        d.sizeBytes=static_cast<quint64>(o.value("Size").toDouble());
        d.removable=true;
        if (!d.id.isEmpty() && d.sizeBytes) result.append(d);
    }
#else
    if (error) *error=QStringLiteral("Unsupported platform.");
#endif
    return result;
}

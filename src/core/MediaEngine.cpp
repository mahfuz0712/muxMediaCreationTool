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
}

bool MediaEngine::inspectImage(const QString &path, MediaImage *image, QString *error) {
    QFile file(path);
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile() || !file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("The selected image cannot be opened.");
        return false;
    }
    if (info.size() < 17 * 2048) {
        if (error) *error = QStringLiteral("The image is too small to be a valid ISO-9660 image.");
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray chunk;
    while (!(chunk = file.read(4 * 1024 * 1024)).isEmpty()) hash.addData(chunk);
    if (file.error() != QFileDevice::NoError) {
        if (error) *error = file.errorString();
        return false;
    }
    if (!file.seek(16 * 2048)) {
        if (error) *error = QStringLiteral("Could not read ISO volume descriptor.");
        return false;
    }
    const QByteArray pvd = file.read(7);
    if (pvd.size() != 7 || pvd.at(0) != char(1) || pvd.mid(1, 5) != "CD001" || pvd.at(6) != char(1)) {
        if (error) *error = QStringLiteral("ISO-9660 primary volume descriptor not found.");
        return false;
    }
    if (image) {
        image->path = info.absoluteFilePath();
        image->name = info.fileName();
        image->sizeBytes = static_cast<quint64>(info.size());
        image->sha256 = hash.result().toHex();
    }
    return true;
}

QList<MediaDevice> MediaEngine::scanDevices(QString *error) {
    QList<MediaDevice> result;
#ifdef Q_OS_WIN
    const QString script = "$ErrorActionPreference='Stop'; Get-Disk | ForEach-Object { $d=$_; $mounted=$false; try { $mounted=@(Get-Partition -DiskNumber $d.Number | Get-Volume -ErrorAction SilentlyContinue | Where-Object { $_.DriveLetter }).Count -gt 0 } catch {}; [pscustomobject]@{Number=$d.Number;Name=$d.FriendlyName;Size=$d.Size;BusType=[string]$d.BusType;IsBoot=$d.IsBoot;IsSystem=$d.IsSystem;Mounted=$mounted} } | ConvertTo-Json -Compress";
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
        if (d.removable && !d.systemDisk && !d.mounted && d.sizeBytes) result.append(d);
    }
#elif defined(Q_OS_LINUX)
    const auto doc=commandJson("lsblk",{"--json","--bytes","--output","NAME,PATH,SIZE,MODEL,TRAN,RM,TYPE,MOUNTPOINTS"},error);
    QString rootSource; QProcess root; root.start("findmnt",{"-n","-o","SOURCE","/"});
    if (root.waitForFinished(3000)) rootSource=QString::fromLocal8Bit(root.readAllStandardOutput()).trimmed();
    for (const auto v : doc.object().value("blockdevices").toArray()) {
        const auto o=v.toObject(); if (o.value("type").toString()!="disk") continue;
        MediaDevice d; d.id=o.value("name").toString(); d.path=o.value("path").toString();
        d.model=o.value("model").toString().trimmed(); d.transport=o.value("tran").toString();
        d.sizeBytes=static_cast<quint64>(o.value("size").toDouble());
        d.removable=o.value("rm").toInt()==1 || d.transport=="usb";
        d.systemDisk=!rootSource.isEmpty() && rootSource.startsWith(d.path);
        for (const auto m : o.value("mountpoints").toArray()) if (m.isString() && !m.toString().isEmpty()) d.mountPoints.append(m.toString());
        d.mounted=!d.mountPoints.isEmpty();
        if (d.removable && !d.systemDisk && !d.mounted && d.sizeBytes) result.append(d);
    }
#elif defined(Q_OS_MACOS)
    const auto doc=commandJson("/usr/sbin/diskutil",{"list","-json","external","physical"},error);
    for (const auto v : doc.object().value("AllDisksAndPartitions").toArray()) {
        const auto o=v.toObject(); MediaDevice d;
        d.id=o.value("DeviceIdentifier").toString();
        d.path=QStringLiteral("/dev/r%1").arg(d.id);
        d.model=d.id; d.transport=QStringLiteral("external");
        d.sizeBytes=static_cast<quint64>(o.value("Size").toDouble());
        d.removable=true;
        if (!d.id.isEmpty() && d.sizeBytes) result.append(d);
    }
#else
    if (error) *error=QStringLiteral("Unsupported platform.");
#endif
    return result;
}

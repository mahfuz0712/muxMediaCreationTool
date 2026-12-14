#pragma once
#include "MediaDevice.h"
#include <QList>
#include <QString>
struct MediaImage {
    QString path;
    QString name;
    QString systemIdentifier;
    QString volumeIdentifier;
    quint64 sizeBytes = 0;
    quint64 volumeSpaceBytes = 0;
    quint32 logicalBlockSize = 0;
};
struct ScanOptions {
    bool includeLargeDisks = false; // default limit is 256 GiB
    QString imagePath;              // disks holding this file are never listed (Linux)
};

class MediaEngine final {
public:
    // This tool writes muxOS images only. The ISO-9660 volume label must start with "MUXOS"
    // (case-insensitive). A guard against writing the wrong ISO, not a security boundary.
    static bool isMuxOsImage(const MediaImage &image, QString *error = nullptr);
    static bool inspectImage(const QString &path, MediaImage *image, QString *error = nullptr);
    static QList<MediaDevice> scanDevices(QString *error = nullptr, const ScanOptions &options = {});
};

#pragma once
#include "MediaDevice.h"
#include <QByteArray>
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
    QByteArray sha256;
};
class MediaEngine final {
public:
    static bool inspectImage(const QString &path, MediaImage *image, QString *error = nullptr);
    static QList<MediaDevice> scanDevices(QString *error = nullptr);
};

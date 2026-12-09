#pragma once
#include "MediaDevice.h"
#include <QList>
#include <QString>
#include <QByteArray>

struct MediaImage {
    QString path;
    QString name;
    quint64 sizeBytes = 0;
    QByteArray sha256;
};

class MediaEngine final {
public:
    static bool inspectImage(const QString &path, MediaImage *image, QString *error = nullptr);
    static QList<MediaDevice> scanDevices(QString *error = nullptr);
};

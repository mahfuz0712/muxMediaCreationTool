#pragma once
#include <QString>
#include <QStringList>
#include <QtGlobal>

struct MediaDevice {
    QString id;
    QString path;
    QString model;
    QString transport;
    quint64 sizeBytes = 0;
    bool removable = false;
    bool systemDisk = false;
    bool mounted = false;
    QStringList mountPoints;
    QString displayName() const;
};

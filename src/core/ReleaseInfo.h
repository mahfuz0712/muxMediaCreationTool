#pragma once
#include <QByteArray>
#include <QString>
#include <QUrl>

struct ReleaseAssets {
    QString isoName;
    QUrl isoUrl;
    QUrl checksumUrl;
    quint64 isoSize = 0;
};

// Picks the ISO and its .sha256 asset out of a GitHub "latest release" JSON document.
bool parseLatestRelease(const QByteArray &json, ReleaseAssets *out, QString *error);
// Accepts "<64 hex>", "<64 hex>  name" or "<64 hex> *name". If `isoName` is non-empty and the
// file lists names, the line for that name is used. Returns lowercase hex or an empty string.
QString parseSha256File(const QByteArray &text, const QString &isoName);

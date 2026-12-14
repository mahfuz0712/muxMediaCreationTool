#include "ReleaseInfo.h"
#include "ReleaseConfig.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

bool parseLatestRelease(const QByteArray &json, ReleaseAssets *out, QString *error) {
    const auto fail = [error](const QString &m) { if (error) *error = m; return false; };
    QJsonParseError pe;
    const auto doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) return fail(QStringLiteral("The release information could not be read."));
    const auto assets = doc.object().value("assets").toArray();
    const QRegularExpression isoRx(QString::fromLatin1(mux::release::kIsoAssetPattern));
    const QString suffix = QString::fromLatin1(mux::release::kChecksumSuffix);
    const auto httpsOnly = [](const QUrl &u) { return u.isValid() && u.scheme() == QLatin1String(mux::release::kAllowedScheme); };
    ReleaseAssets found;
    for (const auto &v : assets) {
        const auto o = v.toObject();
        const QString name = o.value("name").toString();
        if (isoRx.match(name).hasMatch()) {
            found.isoName = name;
            found.isoUrl = QUrl(o.value("browser_download_url").toString());
            found.isoSize = static_cast<quint64>(o.value("size").toDouble());
        }
    }
    if (found.isoName.isEmpty()) return fail(QStringLiteral("The latest release has no muxOS ISO file."));
    for (const auto &v : assets) {
        const auto o = v.toObject();
        if (o.value("name").toString() == found.isoName + suffix)
            found.checksumUrl = QUrl(o.value("browser_download_url").toString());
    }
    if (found.checksumUrl.isEmpty()) return fail(QStringLiteral("The latest release has no .sha256 file for the ISO; refusing to download an unverifiable image."));
    if (!httpsOnly(found.isoUrl) || !httpsOnly(found.checksumUrl)) return fail(QStringLiteral("The release links are not HTTPS."));
    if (out) *out = found;
    return true;
}

QString parseSha256File(const QByteArray &text, const QString &isoName) {
    const QRegularExpression rx(QStringLiteral("^([0-9a-fA-F]{64})(?:\\s+\\*?(.+?))?\\s*$"));
    QString first;
    for (const auto &raw : text.split('\n')) {
        const auto m = rx.match(QString::fromUtf8(raw).trimmed());
        if (!m.hasMatch()) continue;
        const QString hex = m.captured(1).toLower();
        const QString file = m.captured(2);
        if (!isoName.isEmpty() && !file.isEmpty()) {
            if (file == isoName) return hex;
            continue;
        }
        if (first.isEmpty()) first = hex;
    }
    return first;
}

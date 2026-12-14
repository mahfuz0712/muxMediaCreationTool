#pragma once
#include "core/ReleaseInfo.h"
#include <QFile>
#include <QObject>

class QNetworkAccessManager;
class QNetworkReply;

// Fetches the latest release, downloads the ISO to <dir>/<name>, and only reports success when the
// SHA-256 of the downloaded bytes equals the value in the published .sha256 file.
class ImageDownloader final : public QObject {
    Q_OBJECT
public:
    explicit ImageDownloader(QObject *parent = nullptr);
    void start(const QString &directory);
    void cancel();
    bool running() const { return stage_ != Stage::Idle; }
signals:
    void status(const QString &text);
    void progress(qint64 done, qint64 total);
    void finished(bool ok, const QString &isoPath, const QString &sha256, const QString &error);
private:
    enum class Stage { Idle, Release, Checksum, Image };
    void fail(const QString &message);
    void onReleaseDone();
    void onChecksumDone();
    void onImageReadyRead();
    void onImageDone();
    QNetworkAccessManager *nam_;
    QNetworkReply *reply_ = nullptr;
    Stage stage_ = Stage::Idle;
    ReleaseAssets assets_;
    QString dir_, expected_, partPath_;
    QFile part_;
    struct Hasher;
    Hasher *hasher_ = nullptr;
};

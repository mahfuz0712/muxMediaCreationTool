#include "ImageDownloader.h"
#include "Sha256.h"
#include "core/ReleaseConfig.h"
#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

struct ImageDownloader::Hasher { mux::write::Sha256 sha; };

ImageDownloader::ImageDownloader(QObject *parent) : QObject(parent), nam_(new QNetworkAccessManager(this)) {}

void ImageDownloader::start(const QString &directory) {
    if (running()) return;
    dir_ = directory;
    stage_ = Stage::Release;
    emit status(QStringLiteral("CHECKING LATEST RELEASE"));
    QNetworkRequest req{QUrl(QString::fromLatin1(mux::release::kLatestReleaseApiUrl))};
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    reply_ = nam_->get(req);
    connect(reply_, &QNetworkReply::finished, this, &ImageDownloader::onReleaseDone);
}

void ImageDownloader::cancel() {
    if (!running()) return;
    if (reply_) { reply_->disconnect(this); reply_->abort(); reply_->deleteLater(); reply_ = nullptr; }
    fail(QStringLiteral("Download cancelled."));
}

void ImageDownloader::fail(const QString &message) {
    if (part_.isOpen()) part_.close();
    if (!partPath_.isEmpty()) QFile::remove(partPath_);
    delete hasher_; hasher_ = nullptr;
    stage_ = Stage::Idle;
    emit finished(false, {}, {}, message);
}

void ImageDownloader::onReleaseDone() {
    auto *r = reply_; reply_ = nullptr; r->deleteLater();
    if (r->error() != QNetworkReply::NoError) return fail(QStringLiteral("Could not reach the release server: ") + r->errorString());
    QString err;
    if (!parseLatestRelease(r->readAll(), &assets_, &err)) return fail(err);
    stage_ = Stage::Checksum;
    emit status(QStringLiteral("DOWNLOADING CHECKSUM"));
    QNetworkRequest req(assets_.checksumUrl);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    reply_ = nam_->get(req);
    connect(reply_, &QNetworkReply::finished, this, &ImageDownloader::onChecksumDone);
}

void ImageDownloader::onChecksumDone() {
    auto *r = reply_; reply_ = nullptr; r->deleteLater();
    if (r->error() != QNetworkReply::NoError) return fail(QStringLiteral("Could not download the checksum file: ") + r->errorString());
    expected_ = parseSha256File(r->read(64 * 1024), assets_.isoName);
    if (expected_.isEmpty()) return fail(QStringLiteral("The checksum file is not valid; refusing to download an unverifiable image."));
    QDir().mkpath(dir_);
    partPath_ = QDir(dir_).filePath(assets_.isoName + QStringLiteral(".part"));
    part_.setFileName(partPath_);
    if (!part_.open(QIODevice::WriteOnly | QIODevice::Truncate)) return fail(QStringLiteral("Cannot create ") + partPath_);
    hasher_ = new Hasher;
    stage_ = Stage::Image;
    emit status(QStringLiteral("DOWNLOADING ") + assets_.isoName.toUpper());
    QNetworkRequest req(assets_.isoUrl);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    reply_ = nam_->get(req);
    connect(reply_, &QNetworkReply::readyRead, this, &ImageDownloader::onImageReadyRead);
    connect(reply_, &QNetworkReply::downloadProgress, this, &ImageDownloader::progress);
    connect(reply_, &QNetworkReply::finished, this, &ImageDownloader::onImageDone);
}

void ImageDownloader::onImageReadyRead() {
    if (!reply_ || !part_.isOpen()) return;
    const QByteArray chunk = reply_->readAll();
    hasher_->sha.update(chunk.constData(), static_cast<std::size_t>(chunk.size()));
    if (part_.write(chunk) != chunk.size()) {
        auto *r = reply_; reply_ = nullptr; r->disconnect(this); r->abort(); r->deleteLater();
        fail(QStringLiteral("Writing the download to disk failed (disk full?)."));
    }
}

void ImageDownloader::onImageDone() {
    auto *r = reply_; if (!r) return;
    reply_ = nullptr; r->deleteLater();
    if (r->error() != QNetworkReply::NoError) return fail(QStringLiteral("Download failed: ") + r->errorString());
    const QByteArray rest = r->readAll();
    if (!rest.isEmpty()) { hasher_->sha.update(rest.constData(), static_cast<std::size_t>(rest.size())); part_.write(rest); }
    part_.close();
    const QString actual = QString::fromStdString(hasher_->sha.finishHex());
    delete hasher_; hasher_ = nullptr;
    if (actual != expected_) return fail(QStringLiteral("Checksum mismatch: the download is corrupt or has been tampered with (expected %1, got %2). It was deleted.").arg(expected_, actual));
    const QString finalPath = QDir(dir_).filePath(assets_.isoName);
    QFile::remove(finalPath);
    if (!QFile::rename(partPath_, finalPath)) return fail(QStringLiteral("Could not move the verified download into place."));
    partPath_.clear();
    stage_ = Stage::Idle;
    emit finished(true, finalPath, actual, {});
}

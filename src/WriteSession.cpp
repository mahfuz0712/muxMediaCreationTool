#include "WriteSession.h"
#include "DeviceSafety.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#ifdef Q_OS_LINUX
#include <unistd.h>
#endif

WriteSession::WriteSession(QObject *parent) : QObject(parent) {}

QString WriteSession::helperPath() {
#ifdef Q_OS_LINUX
    // Installed location first (matches the polkit action), then next to the executable (developer build).
    const QString installed = QStringLiteral("/usr/libexec/mux-media-creation-tool/mux-write-helper");
    if (QFileInfo(installed).isExecutable()) return installed;
    const QString local = QCoreApplication::applicationDirPath() + QStringLiteral("/mux-write-helper");
    if (QFileInfo(local).isExecutable()) return local;
#endif
    return {};
}

bool WriteSession::available(QString *whyNot) {
#ifdef Q_OS_LINUX
    if (helperPath().isEmpty()) { if (whyNot) *whyNot = QStringLiteral("The privileged write helper (mux-write-helper) was not found."); return false; }
    if (::geteuid() != 0 && QStandardPaths::findExecutable(QStringLiteral("pkexec")).isEmpty()) {
        if (whyNot) *whyNot = QStringLiteral("pkexec (polkit) is not installed; it is needed to ask for administrator rights.");
        return false;
    }
    return true;
#else
    if (whyNot) *whyNot = QStringLiteral("Writing is implemented for Linux only in this version. The Windows backend is not available yet.");
    return false;
#endif
}

bool WriteSession::running() const { return proc_ && proc_->state() != QProcess::NotRunning; }

void WriteSession::start(const Request &rq) {
    if (running()) return;
    QString why;
    if (!available(&why)) { emit finished(QStringLiteral("validation_failed"), false, why); return; }
#ifdef Q_OS_LINUX
    const std::string token = mux::write::confirmationToken(rq.devicePath.toStdString(), rq.deviceSizeBytes, rq.model.toStdString(), rq.typedName.toStdString());
    QStringList helperArgs{"--iso", rq.isoPath, "--device", rq.devicePath, "--confirm", rq.typedName,
                           "--token", QString::fromStdString(token), "--stdin-control"};
    if (!rq.sha256.isEmpty()) helperArgs << "--sha256" << rq.sha256;
    if (rq.allowLarge) helperArgs << "--allow-large";
    buffer_.clear(); gotResult_ = false; cancelRequested_ = false;
    delete proc_;
    proc_ = new QProcess(this);
    proc_->setProcessChannelMode(QProcess::SeparateChannels);
    connect(proc_, &QProcess::readyReadStandardOutput, this, &WriteSession::onReadyRead);
    connect(proc_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) { onFinished(code); });
    connect(proc_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart && !gotResult_) {
            gotResult_ = true;
            emit finished(QStringLiteral("validation_failed"), false, QStringLiteral("The write helper could not be started."));
        }
    });
    if (::geteuid() == 0) proc_->start(helperPath(), helperArgs);
    else proc_->start(QStandardPaths::findExecutable(QStringLiteral("pkexec")), QStringList{helperPath()} + helperArgs);
#endif
}

void WriteSession::cancel() {
    if (!running()) return;
    cancelRequested_ = true;
    proc_->write("CANCEL\n"); // the helper stops at the next chunk boundary
}

void WriteSession::onReadyRead() {
    buffer_ += proc_->readAllStandardOutput();
    int nl;
    while ((nl = buffer_.indexOf('\n')) >= 0) {
        const QByteArray line = buffer_.left(nl);
        buffer_.remove(0, nl + 1);
        const QJsonObject o = QJsonDocument::fromJson(line).object();
        const QString ev = o.value("event").toString();
        if (ev == "phase") emit phaseChanged(o.value("phase").toString());
        else if (ev == "progress")
            emit progress(o.value("phase").toString(), static_cast<quint64>(o.value("done").toDouble()), static_cast<quint64>(o.value("total").toDouble()),
                          o.value("bps").toDouble(), o.value("eta").toDouble(-1));
        else if (ev == "result") {
            gotResult_ = true;
            emit finished(o.value("status").toString(), o.value("deviceModified").toBool(), o.value("message").toString());
        }
    }
}

void WriteSession::onFinished(int exitCode) {
    onReadyRead();
    if (gotResult_) return;
    gotResult_ = true;
    QString msg;
    if (exitCode == 126 || exitCode == 127)
        msg = QStringLiteral("Administrator authentication was cancelled or failed. Nothing was written.");
    else
        msg = QStringLiteral("The write helper ended unexpectedly (exit code %1). If writing had started, the device may be partially written and is unusable until it is written again.").arg(exitCode);
    emit finished(cancelRequested_ ? QStringLiteral("cancelled") : QStringLiteral("io_error"), exitCode != 126 && exitCode != 127, msg);
}

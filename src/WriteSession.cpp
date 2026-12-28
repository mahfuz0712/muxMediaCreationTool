#include "WriteSession.h"
#include "DeviceSafety.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#ifdef Q_OS_LINUX
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>
#include <QUuid>
#include <windows.h>
#include <shellapi.h>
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
#ifdef Q_OS_WIN
#ifdef MUX_WRITE_SESSION_TEST
    if (const QByteArray o = qgetenv("MUX_HELPER_OVERRIDE"); !o.isEmpty()) return QString::fromLocal8Bit(o); // CI test only
#endif
    const QString local = QCoreApplication::applicationDirPath() + QStringLiteral("/mux-write-helper.exe");
    if (QFileInfo(local).isFile()) return QDir::toNativeSeparators(local);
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
#elif defined(Q_OS_WIN)
    if (helperPath().isEmpty()) { if (whyNot) *whyNot = QStringLiteral("The write helper (mux-write-helper.exe) was not found next to this program."); return false; }
    return true;
#else
    if (whyNot) *whyNot = QStringLiteral("Writing is not supported on this platform.");
    return false;
#endif
}

bool WriteSession::running() const {
#ifdef Q_OS_WIN
    return procHandle_ != nullptr;
#else
    return proc_ && proc_->state() != QProcess::NotRunning;
#endif
}

void WriteSession::start(const Request &rq) {
    if (running()) return;
    QString why;
    if (!available(&why)) { emit finished(QStringLiteral("validation_failed"), false, why); return; }
#ifdef Q_OS_WIN
    startWindows(rq);
#endif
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
#ifdef Q_OS_WIN
    if (sock_) sock_->write("CANCEL\n");
#else
    proc_->write("CANCEL\n"); // the helper stops at the next chunk boundary
#endif
}

void WriteSession::onReadyRead() {
#ifdef Q_OS_WIN
    if (sock_) buffer_ += sock_->readAll();
#else
    buffer_ += proc_->readAllStandardOutput();
#endif
    consumeLines();
}

void WriteSession::consumeLines() {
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

#ifdef Q_OS_WIN
namespace {
QString quoteArg(const QString &a) {
    if (!a.isEmpty() && !a.contains(QLatin1Char(' ')) && !a.contains(QLatin1Char('"')) && !a.contains(QLatin1Char('\t'))) return a;
    QString out = QStringLiteral("\"");
    int backslashes = 0;
    for (const QChar ch : a) {
        if (ch == QLatin1Char('\\')) { ++backslashes; continue; }
        if (ch == QLatin1Char('"')) { out += QString(backslashes * 2 + 1, QLatin1Char('\\')) + QLatin1Char('"'); backslashes = 0; continue; }
        out += QString(backslashes, QLatin1Char('\\')) + ch;
        backslashes = 0;
    }
    out += QString(backslashes * 2, QLatin1Char('\\')) + QLatin1Char('"');
    return out;
}
}

void WriteSession::startWindows(const Request &rq) {
    const std::string token = mux::write::confirmationToken(rq.devicePath.toStdString(), rq.deviceSizeBytes, rq.model.toStdString(), rq.typedName.toStdString());
    buffer_.clear(); gotResult_ = false; cancelRequested_ = false;
    delete server_; server_ = new QLocalServer(this);
    sock_ = nullptr;
    const QString pipeName = QStringLiteral("mux-write-") + QUuid::createUuid().toString(QUuid::Id128);
    QLocalServer::removeServer(pipeName);
    if (!server_->listen(pipeName)) {
        emit finished(QStringLiteral("validation_failed"), false, QStringLiteral("Could not create the progress pipe: %1").arg(server_->errorString()));
        return;
    }
    connect(server_, &QLocalServer::newConnection, this, [this] {
        if (sock_) return;
        sock_ = server_->nextPendingConnection();
        connect(sock_, &QLocalSocket::readyRead, this, &WriteSession::onReadyRead);
    });
    QStringList args{"--iso", QDir::toNativeSeparators(rq.isoPath), "--device", rq.devicePath, "--confirm", rq.typedName,
                     "--token", QString::fromStdString(token), "--pipe", pipeName};
    if (!rq.sha256.isEmpty()) args << "--sha256" << rq.sha256;
    if (rq.allowLarge) args << "--allow-large";
#ifdef MUX_WRITE_SESSION_TEST
    if (qEnvironmentVariableIsSet("MUX_HELPER_ALLOW_VIRTUAL")) args << "--allow-virtual";
#endif
    QStringList quoted;
    for (const QString &a : args) quoted << quoteArg(a);
    const std::wstring params = quoted.join(QLatin1Char(' ')).toStdWString();
    const std::wstring file = helperPath().toStdWString();
    const std::wstring dir = QCoreApplication::applicationDirPath().toStdWString();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas"; // Windows shows its own UAC prompt
    sei.lpFile = file.c_str();
    sei.lpParameters = params.c_str();
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        const DWORD e = GetLastError();
        server_->close();
        emit finished(QStringLiteral("validation_failed"), false,
                      e == ERROR_CANCELLED ? QStringLiteral("Administrator authentication was cancelled. Nothing was written.")
                                           : QStringLiteral("The write helper could not be started (Windows error %1). Nothing was written.").arg(e));
        return;
    }
    procHandle_ = sei.hProcess;
    if (!watch_) {
        watch_ = new QTimer(this);
        watch_->setInterval(400);
        connect(watch_, &QTimer::timeout, this, [this] {
            if (!procHandle_) return;
            if (sock_) onReadyRead();
            if (WaitForSingleObject(static_cast<HANDLE>(procHandle_), 0) == WAIT_OBJECT_0) finishWindows();
        });
    }
    watch_->start();
}

void WriteSession::finishWindows() {
    watch_->stop();
    DWORD code = 0;
    GetExitCodeProcess(static_cast<HANDLE>(procHandle_), &code);
    CloseHandle(static_cast<HANDLE>(procHandle_));
    procHandle_ = nullptr;
    if (sock_) { sock_->waitForReadyRead(50); onReadyRead(); }
    if (server_) server_->close();
    sock_ = nullptr;
    if (gotResult_) return;
    gotResult_ = true;
    emit finished(cancelRequested_ ? QStringLiteral("cancelled") : QStringLiteral("io_error"), true,
                  QStringLiteral("The write helper ended unexpectedly (exit code %1). If writing had started, the device may be partially written and is unusable until it is written again.").arg(code));
}
#endif

#pragma once
#include <QByteArray>
#include <QObject>
#include <QString>

class QProcess;

// GUI-side driver for the privileged helper (pkexec on Linux). The GUI never runs as root.
class WriteSession final : public QObject {
    Q_OBJECT
public:
    struct Request {
        QString isoPath, devicePath, typedName, model, sha256;
        quint64 deviceSizeBytes = 0;
        bool allowLarge = false;
    };
    explicit WriteSession(QObject *parent = nullptr);
    static bool available(QString *whyNot = nullptr);
    static QString helperPath();
    void start(const Request &request);
    void cancel();
    bool running() const;
signals:
    void phaseChanged(const QString &phase);
    void progress(const QString &phase, quint64 done, quint64 total, double bytesPerSecond, double etaSeconds);
    void finished(const QString &status, bool deviceModified, const QString &message);
private:
    void onReadyRead();
    void onFinished(int exitCode);
    QProcess *proc_ = nullptr;
    QByteArray buffer_;
    bool gotResult_ = false;
    bool cancelRequested_ = false;
};

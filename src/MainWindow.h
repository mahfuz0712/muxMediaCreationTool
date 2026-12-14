#pragma once

#include <QMainWindow>
#include <QList>
#include "core/MediaDevice.h"
#include "core/MediaEngine.h"

template <typename T> class QFutureWatcher;
class QLabel;
class QLineEdit;
class QPushButton;
class QComboBox;
class QProgressBar;
class QCheckBox;
class WriteSession;
class ImageDownloader;
class QTimer;

struct ImageInspectionResult {
    bool valid = false;
    MediaImage image;
    QString error;
};

struct DeviceScanResult {
    QList<MediaDevice> devices;
    QString error;
};

class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

private slots:
    void chooseIso();
    void refreshDevices();
    void onImageInspectionFinished();
    void onDeviceScanFinished();
    void showAbout();
    void downloadLatest();
    void startWriting();
    void cancelOperation();
    void onWriteProgress(const QString &phase, quint64 done, quint64 total, double bps, double eta);
    void onWriteFinished(const QString &status, bool deviceModified, const QString &message);
    void onDownloadFinished(bool ok, const QString &isoPath, const QString &sha, const QString &error);

private:
    void buildInterface();
    void setBusy(bool busy);
    void updateStartEnabled();
    void adoptImage(const QString &path);
    bool confirmErase(const MediaDevice &device, QString *typedName);
    QWidget *makeSectionHeader(const QString &number, const QString &title);

    QLineEdit *isoPath_ = nullptr;
    QComboBox *deviceBox_ = nullptr;
    QLabel *deviceStatus_ = nullptr;
    QLabel *imageDetails_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QPushButton *startButton_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QFutureWatcher<ImageInspectionResult> *imageWatcher_ = nullptr;
    QFutureWatcher<DeviceScanResult> *deviceWatcher_ = nullptr;
    QTimer *devicePollTimer_ = nullptr;
    QCheckBox *largeBox_ = nullptr;
    QPushButton *downloadButton_ = nullptr;
    QPushButton *browseButton_ = nullptr;
    QPushButton *rescanButton_ = nullptr;
    QPushButton *cancelButton_ = nullptr;
    QLabel *speedLabel_ = nullptr;
    WriteSession *session_ = nullptr;
    ImageDownloader *downloader_ = nullptr;
    QString expectedSha_;
    bool busy_ = false;
    bool writing_ = false;
    QList<MediaDevice> devices_;
    MediaImage image_;
    bool imageValid_ = false;
};

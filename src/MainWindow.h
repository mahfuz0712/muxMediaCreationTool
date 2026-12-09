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

private:
    void buildInterface();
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
    QList<MediaDevice> devices_;
    MediaImage image_;
    bool imageValid_ = false;
};

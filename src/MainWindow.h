#pragma once
#include <QMainWindow>
#include "core/MediaDevice.h"
#include "core/MediaEngine.h"
class QLabel;
class QLineEdit;
class QPushButton;
class QComboBox;
class QProgressBar;
class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
private slots:
    void chooseIso();
    void refreshDevices();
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
    QList<MediaDevice> devices_;
    MediaImage image_;
};

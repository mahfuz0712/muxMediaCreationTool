#pragma once

#include <QMainWindow>

class QLabel;
class QLineEdit;
class QPushButton;
class QComboBox;
class QProgressBar;

class MainWindow final : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

private slots:
    void chooseIso();
    void showAbout();

private:
    void buildInterface();
    QWidget *makeSectionHeader(const QString &number, const QString &title);

    QLineEdit *isoPath_ = nullptr;
    QComboBox *deviceBox_ = nullptr;
    QLabel *deviceStatus_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QPushButton *startButton_ = nullptr;
    QProgressBar *progress_ = nullptr;
};

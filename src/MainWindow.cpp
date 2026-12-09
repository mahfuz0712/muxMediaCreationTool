#include "MainWindow.h"

#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace {
QLabel *label(const QString &text, const QString &name = {}) {
    auto *widget = new QLabel(text);
    if (!name.isEmpty()) widget->setObjectName(name);
    return widget;
}
QFrame *rule() {
    auto *widget = new QFrame;
    widget->setFrameShape(QFrame::HLine);
    widget->setObjectName("rule");
    return widget;
}
QString formatBytes(quint64 bytes) {
    constexpr double kib = 1024.0, mib = kib * 1024.0, gib = mib * 1024.0;
    if (bytes >= static_cast<quint64>(gib))
        return QStringLiteral("%1 GiB").arg(static_cast<double>(bytes) / gib, 0, 'f', 2);
    if (bytes >= static_cast<quint64>(mib))
        return QStringLiteral("%1 MiB").arg(static_cast<double>(bytes) / mib, 0, 'f', 2);
    return QStringLiteral("%1 KiB").arg(static_cast<double>(bytes) / kib, 0, 'f', 2);
}
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("MUX Media Creation Tool");
    resize(1020, 720);
    setMinimumSize(820, 620);

    imageWatcher_ = new QFutureWatcher<ImageInspectionResult>(this);
    deviceWatcher_ = new QFutureWatcher<DeviceScanResult>(this);
    devicePollTimer_ = new QTimer(this);
    devicePollTimer_->setInterval(3000);

    connect(imageWatcher_, &QFutureWatcher<ImageInspectionResult>::finished,
            this, &MainWindow::onImageInspectionFinished);
    connect(deviceWatcher_, &QFutureWatcher<DeviceScanResult>::finished,
            this, &MainWindow::onDeviceScanFinished);
    connect(devicePollTimer_, &QTimer::timeout,
            this, &MainWindow::refreshDevices);

    buildInterface();
    refreshDevices();
    devicePollTimer_->start();
}

QWidget *MainWindow::makeSectionHeader(const QString &number, const QString &title) {
    auto *box = new QWidget;
    auto *layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 8);
    auto *index = label(number, "stepNumber");
    index->setFixedSize(34, 34);
    index->setAlignment(Qt::AlignCenter);
    layout->addWidget(index);
    layout->addWidget(label(title, "sectionTitle"));
    layout->addStretch();
    return box;
}

void MainWindow::buildInterface() {
    auto *central = new QWidget;
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(30, 24, 30, 22);
    root->setSpacing(18);

    auto *top = new QHBoxLayout;
    auto *appMark = label({});
    appMark->setPixmap(QIcon(":/icons/mux-media-tool.svg").pixmap(48, 48));
    appMark->setFixedSize(48, 48);
    appMark->setToolTip("MUX Media Creation Tool");
    top->addWidget(appMark, 0, Qt::AlignVCenter);

    auto *stack = new QVBoxLayout;
    stack->setSpacing(3);
    stack->addWidget(label("MUX MEDIA CREATION TOOL", "appTitle"));
    stack->addWidget(label("BOOTABLE MEDIA WORKSTATION  /  PHASE 03", "eyebrow"));
    top->addLayout(stack);
    top->addStretch();
    top->addWidget(label("CROSS-PLATFORM  /  x64", "versionTag"), 0, Qt::AlignTop);
    root->addLayout(top);
    root->addWidget(rule());

    auto *intro = new QVBoxLayout;
    intro->setSpacing(5);
    intro->addWidget(label("Prepare your bootable drive.", "heroTitle"));
    intro->addWidget(label("Inspect an ISO image and identify connected external USB devices.", "mutedText"));
    root->addLayout(intro);

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(14);
    grid->addWidget(makeSectionHeader("01", "SELECT IMAGE"), 0, 0, 1, 2);

    isoPath_ = new QLineEdit;
    isoPath_->setReadOnly(true);
    isoPath_->setPlaceholderText("Choose a MUXOS or compatible ISO image...");
    isoPath_->setMinimumHeight(46);
    grid->addWidget(isoPath_, 1, 0);

    auto *browse = new QPushButton("BROWSE  ↗");
    browse->setMinimumHeight(46);
    connect(browse, &QPushButton::clicked, this, &MainWindow::chooseIso);
    grid->addWidget(browse, 1, 1);

    grid->addWidget(makeSectionHeader("02", "TARGET DEVICE"), 2, 0, 1, 2);
    deviceBox_ = new QComboBox;
    deviceBox_->setMinimumHeight(46);
    grid->addWidget(deviceBox_, 3, 0);

    auto *refresh = new QPushButton("RESCAN");
    refresh->setMinimumHeight(46);
    connect(refresh, &QPushButton::clicked, this, &MainWindow::refreshDevices);
    grid->addWidget(refresh, 3, 1);

    deviceStatus_ = label("SCANNING FOR EXTERNAL DEVICES", "warningText");
    grid->addWidget(deviceStatus_, 4, 0, 1, 2);

    grid->addWidget(makeSectionHeader("03", "IMAGE VALIDATION"), 5, 0, 1, 2);
    auto *card = new QFrame;
    card->setObjectName("modeCard");
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(16, 14, 16, 14);
    cardLayout->setSpacing(8);
    cardLayout->addWidget(label("ISO METADATA", "cardTitle"));
    cardLayout->addWidget(label("Basic ISO-9660 metadata is read without calculating a file checksum.", "mutedText"));
    imageDetails_ = label("NO IMAGE INSPECTED", "mutedText");
    imageDetails_->setWordWrap(true);
    imageDetails_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cardLayout->addWidget(imageDetails_);
    grid->addWidget(card, 6, 0, 1, 2);

    root->addLayout(grid);
    root->addStretch();

    auto *status = new QHBoxLayout;
    status->addWidget(label("OPERATION STATUS", "eyebrow"));
    status->addStretch();
    statusLabel_ = label("IDLE", "statusPill");
    status->addWidget(statusLabel_);
    root->addLayout(status);

    progress_ = new QProgressBar;
    progress_->setRange(0, 100);
    progress_->setValue(0);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(5);
    root->addWidget(progress_);

    auto *bottom = new QHBoxLayout;
    auto *about = new QPushButton("ABOUT");
    about->setObjectName("textButton");
    connect(about, &QPushButton::clicked, this, &MainWindow::showAbout);
    bottom->addWidget(about);
    bottom->addStretch();

    startButton_ = new QPushButton("START WRITING  →");
    startButton_->setObjectName("primaryButton");
    startButton_->setMinimumSize(210, 48);
    startButton_->setEnabled(false);
    startButton_->setToolTip("Raw writing remains disabled until platform-specific disk locking, system-disk protection and read-back verification are implemented.");
    bottom->addWidget(startButton_);
    root->addLayout(bottom);
    setCentralWidget(central);
}

void MainWindow::chooseIso() {
    if (imageWatcher_->isRunning()) {
        QMessageBox::information(this, "Image inspection", "Please wait for the current ISO inspection to finish.");
        return;
    }

    const QString path = QFileDialog::getOpenFileName(
        this, "Select MUXOS ISO", {}, "ISO images (*.iso);;All files (*.*)");
    if (path.isEmpty()) return;

    imageValid_ = false;
    image_ = {};
    isoPath_->setText(path);
    statusLabel_->setText("INSPECTING");
    imageDetails_->setText("READING ISO-9660 METADATA...");
    progress_->setRange(0, 0);

    imageWatcher_->setFuture(QtConcurrent::run([path]() {
        ImageInspectionResult result;
        result.valid = MediaEngine::inspectImage(path, &result.image, &result.error);
        return result;
    }));
}

void MainWindow::onImageInspectionFinished() {
    progress_->setRange(0, 100);
    progress_->setValue(0);

    const ImageInspectionResult result = imageWatcher_->result();
    imageValid_ = result.valid;

    if (!result.valid) {
        image_ = {};
        imageDetails_->setText("IMAGE REJECTED");
        statusLabel_->setText("INVALID IMAGE");
        QMessageBox::warning(this, "ISO validation failed",
            result.error.isEmpty() ? "The selected image is not a valid supported ISO." : result.error);
        return;
    }

    image_ = result.image;
    imageDetails_->setText(QStringLiteral(
        "Volume: %1\nSystem: %2\nImage size: %3\nDeclared volume: %4\nLogical block: %5 bytes")
        .arg(image_.volumeIdentifier.isEmpty() ? QStringLiteral("(not named)") : image_.volumeIdentifier,
             image_.systemIdentifier.isEmpty() ? QStringLiteral("(not specified)") : image_.systemIdentifier,
             formatBytes(image_.sizeBytes), formatBytes(image_.volumeSpaceBytes),
             QString::number(image_.logicalBlockSize)));
    statusLabel_->setText("IMAGE READY — WRITING DISABLED");
}

void MainWindow::refreshDevices() {
    if (deviceWatcher_->isRunning()) return;

    deviceStatus_->setText("CHECKING CONNECTED EXTERNAL DEVICES...");
    deviceWatcher_->setFuture(QtConcurrent::run([]() {
        DeviceScanResult result;
        result.devices = MediaEngine::scanDevices(&result.error);
        return result;
    }));
}

void MainWindow::onDeviceScanFinished() {
    const DeviceScanResult scan = deviceWatcher_->result();
    const QString previousId = deviceBox_->currentData().toString();

    devices_ = scan.devices;
    deviceBox_->clear();
    int selectedIndex = -1;
    for (const auto &device : devices_) {
        deviceBox_->addItem(device.displayName(), device.id);
        if (device.id == previousId) selectedIndex = deviceBox_->count() - 1;
    }
    if (selectedIndex >= 0) deviceBox_->setCurrentIndex(selectedIndex);

    if (devices_.isEmpty()) {
        deviceStatus_->setText(scan.error.isEmpty()
            ? "NO EXTERNAL USB DEVICES FOUND — AUTOMATIC DETECTION ACTIVE"
            : "DEVICE SCAN ERROR  /  " + scan.error);
        if (!devicePollTimer_->isActive()) devicePollTimer_->start();
    } else {
        devicePollTimer_->stop();
        deviceStatus_->setText(
            QString("%1 EXTERNAL DEVICE(S) DETECTED  /  AUTO SCAN PAUSED — USE RESCAN WHEN NEEDED")
                .arg(devices_.size()));
    }
}

void MainWindow::showAbout() {
    QMessageBox::about(this, "About MUX Media Creation Tool",
        "MUX Media Creation Tool 0.3.0\n\nC++20 / Qt 6 cross-platform application.\n"
        "Basic ISO-9660 metadata is read in a background worker; no file checksum is calculated.\n"
        "Automatic device discovery pauses after an external device is found.\n"
        "Raw disk writing remains disabled pending platform safety validation.");
}

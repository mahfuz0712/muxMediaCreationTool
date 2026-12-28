#include "MainWindow.h"
#include "DeviceSafety.h"
#include "ImageDownloader.h"
#include "WriteSession.h"
#include "core/ReleaseInfo.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QStandardPaths>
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

    session_ = new WriteSession(this);
    downloader_ = new ImageDownloader(this);
    connect(session_, &WriteSession::phaseChanged, this, [this](const QString &ph) { statusLabel_->setText(ph.toUpper()); });
    connect(session_, &WriteSession::progress, this, &MainWindow::onWriteProgress);
    connect(session_, &WriteSession::finished, this, &MainWindow::onWriteFinished);
    connect(downloader_, &ImageDownloader::status, this, [this](const QString &t) { statusLabel_->setText(t); });
    connect(downloader_, &ImageDownloader::progress, this, [this](qint64 d, qint64 t) {
        if (t > 0) { progress_->setRange(0, 1000); progress_->setValue(static_cast<int>(d * 1000 / t)); speedLabel_->setText(formatBytes(static_cast<quint64>(d)) + " / " + formatBytes(static_cast<quint64>(t))); }
    });
    connect(downloader_, &ImageDownloader::finished, this, &MainWindow::onDownloadFinished);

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
    stack->addWidget(label("BOOTABLE MEDIA WORKSTATION  /  PHASE 03 — DD WRITE", "eyebrow"));
    top->addLayout(stack);
    top->addStretch();
    top->addWidget(label("CROSS-PLATFORM  /  x64", "versionTag"), 0, Qt::AlignTop);
    root->addLayout(top);
    root->addWidget(rule());

    auto *intro = new QVBoxLayout;
    intro->setSpacing(5);
    intro->addWidget(label("Prepare your bootable drive.", "heroTitle"));
    intro->addWidget(label("Pick or download the muxOS image, choose a USB stick, and write it. Only muxOS images are accepted. Everything on the stick is erased.", "mutedText"));
    root->addLayout(intro);

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(14);
    grid->addWidget(makeSectionHeader("01", "SELECT IMAGE"), 0, 0, 1, 2);

    isoPath_ = new QLineEdit;
    isoPath_->setReadOnly(true);
    isoPath_->setPlaceholderText("Choose a muxOS ISO image...");
    isoPath_->setMinimumHeight(46);
    grid->addWidget(isoPath_, 1, 0);

    browseButton_ = new QPushButton("BROWSE  ↗");
    browseButton_->setMinimumHeight(46);
    connect(browseButton_, &QPushButton::clicked, this, &MainWindow::chooseIso);
    downloadButton_ = new QPushButton("DOWNLOAD LATEST");
    downloadButton_->setMinimumHeight(46);
    downloadButton_->setToolTip("Downloads the latest muxOS ISO and verifies it against the published .sha256 file.");
    connect(downloadButton_, &QPushButton::clicked, this, &MainWindow::downloadLatest);
    auto *imageButtons = new QHBoxLayout;
    imageButtons->addWidget(browseButton_);
    imageButtons->addWidget(downloadButton_);
    grid->addLayout(imageButtons, 1, 1);

    grid->addWidget(makeSectionHeader("02", "TARGET DEVICE"), 2, 0, 1, 2);
    deviceBox_ = new QComboBox;
    deviceBox_->setMinimumHeight(46);
    grid->addWidget(deviceBox_, 3, 0);

    rescanButton_ = new QPushButton("RESCAN");
    rescanButton_->setMinimumHeight(46);
    connect(rescanButton_, &QPushButton::clicked, this, &MainWindow::refreshDevices);
    grid->addWidget(rescanButton_, 3, 1);
    connect(deviceBox_, &QComboBox::currentIndexChanged, this, [this] { updateStartEnabled(); });

    deviceStatus_ = label("SCANNING FOR EXTERNAL DEVICES", "warningText");
    grid->addWidget(deviceStatus_, 4, 0);
    largeBox_ = new QCheckBox("Show large disks (over 256 GiB)");
    largeBox_->setToolTip("Large disks are usually backup or data drives. They need an extra confirmation.");
    connect(largeBox_, &QCheckBox::toggled, this, [this] { refreshDevices(); });
    grid->addWidget(largeBox_, 4, 1);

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
    speedLabel_ = label({}, "mutedText");
    root->addWidget(speedLabel_);

    auto *bottom = new QHBoxLayout;
    auto *about = new QPushButton("ABOUT");
    about->setObjectName("textButton");
    connect(about, &QPushButton::clicked, this, &MainWindow::showAbout);
    bottom->addWidget(about);
    bottom->addStretch();

    cancelButton_ = new QPushButton("CANCEL");
    cancelButton_->setMinimumSize(120, 48);
    cancelButton_->setVisible(false);
    connect(cancelButton_, &QPushButton::clicked, this, &MainWindow::cancelOperation);
    bottom->addWidget(cancelButton_);

    startButton_ = new QPushButton("START WRITING  →");
    startButton_->setObjectName("primaryButton");
    startButton_->setMinimumSize(210, 48);
    startButton_->setEnabled(false);
    connect(startButton_, &QPushButton::clicked, this, &MainWindow::startWriting);
    bottom->addWidget(startButton_);
    root->addLayout(bottom);
    setCentralWidget(central);
}

void MainWindow::chooseIso() {
    if (busy_) return;
    if (imageWatcher_->isRunning()) {
        QMessageBox::information(this, "Image inspection", "Please wait for the current ISO inspection to finish.");
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, "Select muxOS ISO", {}, "ISO images (*.iso);;All files (*.*)");
    if (path.isEmpty()) return;
    adoptImage(path);
}

void MainWindow::adoptImage(const QString &path) {
    imageValid_ = false;
    image_ = {};
    expectedSha_.clear();
    isoPath_->setText(path);
    statusLabel_->setText("INSPECTING");
    imageDetails_->setText("READING ISO-9660 METADATA...");
    progress_->setRange(0, 0);
    updateStartEnabled();

    // A sibling "<name>.sha256" is used automatically: the image is verified against it before writing.
    QFile sidecar(path + QStringLiteral(".sha256"));
    if (sidecar.open(QIODevice::ReadOnly))
        expectedSha_ = parseSha256File(sidecar.read(64 * 1024), QFileInfo(path).fileName());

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
    QString muxError;
    const bool muxos = result.valid && MediaEngine::isMuxOsImage(result.image, &muxError);
    imageValid_ = muxos;

    if (result.valid && !muxos) {
        image_ = {};
        expectedSha_.clear();
        imageDetails_->setText("NOT A MUXOS IMAGE");
        statusLabel_->setText("IMAGE REJECTED");
        updateStartEnabled();
        QMessageBox::warning(this, "Not a muxOS image", muxError);
        return;
    }
    if (!result.valid) {
        image_ = {};
        expectedSha_.clear();
        imageDetails_->setText("IMAGE REJECTED");
        statusLabel_->setText("INVALID IMAGE");
        updateStartEnabled();
        QMessageBox::warning(this, "ISO validation failed",
            result.error.isEmpty() ? "The selected image is not a valid supported ISO." : result.error);
        return;
    }

    image_ = result.image;
    imageDetails_->setText(QStringLiteral(
        "Volume: %1\nSystem: %2\nImage size: %3\nDeclared volume: %4\nLogical block: %5 bytes\nChecksum: %6")
        .arg(image_.volumeIdentifier.isEmpty() ? QStringLiteral("(not named)") : image_.volumeIdentifier,
             image_.systemIdentifier.isEmpty() ? QStringLiteral("(not specified)") : image_.systemIdentifier,
             formatBytes(image_.sizeBytes), formatBytes(image_.volumeSpaceBytes),
             QString::number(image_.logicalBlockSize),
             expectedSha_.isEmpty() ? QStringLiteral("no .sha256 file next to the image (not verified before writing)")
                                    : QStringLiteral("will be verified against %1…").arg(expectedSha_.left(16))));
    statusLabel_->setText("IMAGE READY");
    updateStartEnabled();
}

void MainWindow::refreshDevices() {
    if (deviceWatcher_->isRunning() || writing_) return;

    deviceStatus_->setText("CHECKING CONNECTED EXTERNAL DEVICES...");
    ScanOptions options;
    options.includeLargeDisks = largeBox_ && largeBox_->isChecked();
    options.imagePath = isoPath_ ? isoPath_->text() : QString();
    deviceWatcher_->setFuture(QtConcurrent::run([options]() {
        DeviceScanResult result;
        result.devices = MediaEngine::scanDevices(&result.error, options);
        return result;
    }));
}

void MainWindow::onDeviceScanFinished() {
    const DeviceScanResult scan = deviceWatcher_->result();
    const QString previousId = deviceBox_->currentData().toString();

    devices_ = scan.devices;
    deviceBox_->blockSignals(true);
    deviceBox_->clear();
    int selectedIndex = -1;
    for (const auto &device : devices_) {
        deviceBox_->addItem(device.displayName(), device.id);
        if (device.id == previousId) selectedIndex = deviceBox_->count() - 1;
    }
    if (selectedIndex >= 0) deviceBox_->setCurrentIndex(selectedIndex);
    deviceBox_->blockSignals(false);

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
    updateStartEnabled();
}

void MainWindow::updateStartEnabled() {
    QString why;
    const bool canWrite = WriteSession::available(&why);
    const bool ready = !busy_ && canWrite && imageValid_ && deviceBox_->currentIndex() >= 0 && !devices_.isEmpty();
    startButton_->setEnabled(ready);
    if (!canWrite) startButton_->setToolTip(why);
    else if (!imageValid_) startButton_->setToolTip("Select a valid ISO image first.");
    else if (devices_.isEmpty()) startButton_->setToolTip("Insert a USB stick and press RESCAN.");
    else startButton_->setToolTip("Erase the selected USB stick and write the image to it.");
}

void MainWindow::setBusy(bool busy) {
    busy_ = busy;
    for (QWidget *w : {static_cast<QWidget *>(browseButton_), static_cast<QWidget *>(downloadButton_), static_cast<QWidget *>(rescanButton_),
                       static_cast<QWidget *>(deviceBox_), static_cast<QWidget *>(largeBox_)})
        w->setEnabled(!busy);
    cancelButton_->setVisible(busy);
    cancelButton_->setEnabled(busy);
    if (busy) devicePollTimer_->stop();
    updateStartEnabled();
}

void MainWindow::downloadLatest() {
    if (busy_) return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    setBusy(true);
    speedLabel_->clear();
    progress_->setRange(0, 1000);
    progress_->setValue(0);
    downloader_->start(dir);
}

void MainWindow::onDownloadFinished(bool ok, const QString &isoPath, const QString &sha, const QString &error) {
    setBusy(false);
    speedLabel_->clear();
    progress_->setRange(0, 100);
    progress_->setValue(0);
    if (!ok) {
        statusLabel_->setText("DOWNLOAD FAILED");
        QMessageBox::warning(this, "Download", error);
        return;
    }
    adoptImage(isoPath);
    expectedSha_ = sha;
    statusLabel_->setText("DOWNLOADED AND VERIFIED");
}

bool MainWindow::confirmErase(const MediaDevice &device, QString *typedName) {
    QDialog dialog(this);
    dialog.setWindowTitle("Erase USB drive?");
    auto *layout = new QVBoxLayout(&dialog);
    auto *warning = new QLabel(QStringLiteral(
        "<h2 style='color:#ff3b30'>ALL DATA ON THIS DRIVE WILL BE DESTROYED</h2>"
        "<p><b>Device:</b> %1 (%2)<br><b>Model:</b> %3<br><b>Capacity:</b> %4<br><b>Image:</b> %5</p>"
        "<p>The drive will be unmounted, overwritten completely and cannot be recovered. "
        "Check that this is the right stick.</p>")
        .arg(device.path, device.id, device.model.isEmpty() ? QStringLiteral("(unknown)") : device.model,
             formatBytes(device.sizeBytes), image_.name));
    warning->setWordWrap(true);
    layout->addWidget(warning);
    if (device.large) {
        auto *large = new QLabel("<b style='color:#ff3b30'>WARNING: this is a LARGE disk. Backup and data drives are usually this big.</b>");
        large->setWordWrap(true);
        layout->addWidget(large);
    }
    layout->addWidget(new QLabel(QStringLiteral("Type <b>%1</b> to confirm:").arg(device.id)));
    auto *edit = new QLineEdit;
    edit->setPlaceholderText(device.id);
    layout->addWidget(edit);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *erase = buttons->addButton("ERASE AND WRITE", QDialogButtonBox::AcceptRole);
    erase->setEnabled(false);
    layout->addWidget(buttons);
    connect(edit, &QLineEdit::textChanged, &dialog, [&](const QString &t) {
        erase->setEnabled(mux::write::confirmationTextMatches(t.toStdString(), device.id.toStdString()));
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return false;
    *typedName = edit->text();
    return true;
}

void MainWindow::startWriting() {
    if (busy_ || !imageValid_ || deviceBox_->currentIndex() < 0) return;
    const auto index = deviceBox_->currentIndex();
    if (index >= devices_.size()) return;
    const MediaDevice device = devices_.at(index);
    QString typed;
    if (!confirmErase(device, &typed)) return;

    WriteSession::Request rq;
    rq.isoPath = image_.path;
    rq.devicePath = device.path;
    rq.typedName = typed;
    rq.model = device.model;
    rq.deviceSizeBytes = device.sizeBytes;
    rq.sha256 = expectedSha_;
    rq.allowLarge = device.large;
    writing_ = true;
    setBusy(true);
    progress_->setRange(0, 1000);
    progress_->setValue(0);
    speedLabel_->clear();
    statusLabel_->setText("WAITING FOR ADMINISTRATOR AUTHENTICATION");
    session_->start(rq);
}

void MainWindow::cancelOperation() {
    if (downloader_->running()) { downloader_->cancel(); return; }
    if (session_->running()) {
        cancelButton_->setEnabled(false);
        statusLabel_->setText("CANCELLING — STOPPING AT THE NEXT SAFE POINT");
        session_->cancel();
    }
}

void MainWindow::onWriteProgress(const QString &phase, quint64 done, quint64 total, double bps, double eta) {
    if (total == 0) return;
    const QString label = phase == "write" ? "WRITING" : phase == "verify" ? "VERIFYING" : phase == "validate" ? "CHECKING IMAGE" : phase.toUpper();
    statusLabel_->setText(label);
    progress_->setRange(0, 1000);
    progress_->setValue(static_cast<int>(done * 1000 / total));
    QString text = QStringLiteral("%1 / %2").arg(formatBytes(done), formatBytes(total));
    if (bps > 0) text += QStringLiteral("  /  %1/s").arg(formatBytes(static_cast<quint64>(bps)));
    if (eta >= 0) text += QStringLiteral("  /  ETA %1:%2").arg(static_cast<int>(eta) / 60).arg(static_cast<int>(eta) % 60, 2, 10, QLatin1Char('0'));
    speedLabel_->setText(text);
}

void MainWindow::onWriteFinished(const QString &status, bool deviceModified, const QString &message) {
    writing_ = false;
    setBusy(false);
    progress_->setRange(0, 100);
    if (status == "ok") {
        progress_->setValue(100);
        statusLabel_->setText("DONE — WRITTEN AND VERIFIED");
        QMessageBox::information(this, "Done",
            "The USB stick was written and verified.\n\n"
            "Restart the computer, open the firmware boot menu (often F12, F10, Esc or F2) and choose the USB stick.\n\n"
            "Secure Boot is not supported yet: turn it off in the firmware settings, or the stick will not start.\n\n"
            "Live login for testing: user muxos / password live.");
    } else {
        progress_->setValue(0);
        statusLabel_->setText(status == "cancelled" ? "CANCELLED" : "FAILED");
        QString text = message;
        if (deviceModified)
            text += "\n\nTHE USB STICK IS NOW UNUSABLE until the image is written to it again. Do not boot from it.";
        else
            text += "\n\nThe USB stick was not changed.";
        QMessageBox::warning(this, status == "cancelled" ? "Cancelled" : "Writing failed", text);
    }
    speedLabel_->clear();
    refreshDevices();
}

void MainWindow::showAbout() {
    QMessageBox::about(this, "About MUX Media Creation Tool",
        "MUX Media Creation Tool 0.4.0\n\nC++20 / Qt 6 cross-platform application.\n"
        "Linux: raw (dd-style) image writing through a privileged helper started with pkexec, with read-back SHA-256 verification.\n"
        "Windows: raw image writing through an elevated helper (UAC prompt), volumes are locked and dismounted first, with the same read-back verification.");
}

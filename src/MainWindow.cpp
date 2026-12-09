#include "MainWindow.h"
#include "core/MediaEngine.h"
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
QLabel *label(const QString &text, const QString &name = {}) {
  auto *w = new QLabel(text);
  if (!name.isEmpty()) w->setObjectName(name);
  return w;
}
QFrame *rule() {
  auto *w = new QFrame;
  w->setFrameShape(QFrame::HLine);
  w->setObjectName("rule");
  return w;
}
}
MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
  setWindowTitle("MUX Media Creation Tool");
  resize(1020, 720);
  setMinimumSize(820, 620);
  buildInterface();
  refreshDevices();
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
  auto *stack = new QVBoxLayout;
  stack->setSpacing(3);
  stack->addWidget(label("MUX MEDIA CREATION TOOL", "appTitle"));
  stack->addWidget(label("BOOTABLE MEDIA WORKSTATION  /  PHASE 02", "eyebrow"));
  top->addLayout(stack);
  top->addStretch();
  top->addWidget(label("CROSS-PLATFORM  /  x64", "versionTag"), 0, Qt::AlignTop);
  root->addLayout(top);
  root->addWidget(rule());
  auto *intro = new QVBoxLayout;
  intro->setSpacing(5);
  intro->addWidget(label("Prepare your bootable drive.", "heroTitle"));
  intro->addWidget(label("Inspect an ISO image and discover eligible external devices.", "mutedText"));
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
  cardLayout->addWidget(label("ISO-9660 + SHA-256", "cardTitle"));
  cardLayout->addWidget(label("Image verification is available. USB writing remains disabled until platform-specific disk locking and verification are complete.", "mutedText"));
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
  startButton_->setToolTip("Raw writing is disabled until platform-specific volume locking and read-back verification are implemented.");
  bottom->addWidget(startButton_);
  root->addLayout(bottom);
  setCentralWidget(central);
}
void MainWindow::chooseIso() {
  const QString path = QFileDialog::getOpenFileName(this, "Select MUXOS ISO", {}, "ISO images (*.iso);;All files (*.*)");
  if (path.isEmpty()) return;
  statusLabel_->setText("VERIFYING");
  QString error;
  if (!MediaEngine::inspectImage(path, &image_, &error)) {
    imageValid_ = false;
    startButton_->setEnabled(false);
    statusLabel_->setText("INVALID IMAGE");
    QMessageBox::warning(this, "ISO validation failed", error);
    return;
  }
  imageValid_ = true;
  isoPath_->setText(image_.path);
  deviceStatus_->setText(QString("SHA-256  %1").arg(QString::fromLatin1(image_.sha256)));
  statusLabel_->setText("IMAGE VERIFIED");
}
void MainWindow::refreshDevices() {
  deviceBox_->clear();
  devices_.clear();
  QString error;
  devices_ = MediaEngine::scanDevices(&error);
  for (const auto &device : devices_) deviceBox_->addItem(device.displayName(), device.id);
  if (devices_.isEmpty())
    deviceStatus_->setText(error.isEmpty() ? "NO ELIGIBLE UNMOUNTED EXTERNAL DEVICES FOUND" : "DEVICE SCAN ERROR  /  " + error);
  else
    deviceStatus_->setText(QString("%1 ELIGIBLE DEVICE(S) FOUND").arg(devices_.size()));
}
void MainWindow::showAbout() {
  QMessageBox::about(this, "About MUX Media Creation Tool",
    "MUX Media Creation Tool 0.2.0\n\nC++20 / Qt 6 cross-platform application.\nISO-9660 validation, SHA-256 and removable-device discovery.\nRaw disk writing remains disabled pending platform safety validation.");
}

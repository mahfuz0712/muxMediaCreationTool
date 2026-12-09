#include "MainWindow.h"

#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSpacerItem>
#include <QVBoxLayout>
#include <QWidget>

namespace {
QLabel *makeLabel(const QString &text, const QString &objectName = {})
{
    auto *label = new QLabel(text);
    if (!objectName.isEmpty()) label->setObjectName(objectName);
    return label;
}

QFrame *makeRule()
{
    auto *rule = new QFrame;
    rule->setFrameShape(QFrame::HLine);
    rule->setObjectName("rule");
    return rule;
}
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle("MUX Media Creation Tool");
    resize(1020, 720);
    setMinimumSize(820, 620);
    buildInterface();
}

QWidget *MainWindow::makeSectionHeader(const QString &number, const QString &title)
{
    auto *container = new QWidget;
    auto *layout = new QHBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 8);
    auto *index = makeLabel(number, "stepNumber");
    index->setFixedSize(34, 34);
    index->setAlignment(Qt::AlignCenter);
    layout->addWidget(index);
    auto *heading = makeLabel(title, "sectionTitle");
    layout->addWidget(heading);
    layout->addStretch();
    return container;
}

void MainWindow::buildInterface()
{
    auto *central = new QWidget;
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(30, 24, 30, 22);
    root->setSpacing(18);

    auto *top = new QHBoxLayout;
    auto *titleStack = new QVBoxLayout;
    titleStack->setSpacing(3);
    titleStack->addWidget(makeLabel("MUX MEDIA CREATION TOOL", "appTitle"));
    titleStack->addWidget(makeLabel("BOOTABLE MEDIA WORKSTATION  /  PHASE 01", "eyebrow"));
    top->addLayout(titleStack);
    top->addStretch();
    auto *version = makeLabel("DEV BUILD  0.1.0", "versionTag");
    top->addWidget(version, 0, Qt::AlignTop);
    root->addLayout(top);
    root->addWidget(makeRule());

    auto *intro = new QVBoxLayout;
    intro->setSpacing(5);
    intro->addWidget(makeLabel("Prepare your bootable drive.", "heroTitle"));
    intro->addWidget(makeLabel("Select an image and a removable drive. USB writing will be enabled in Phase 2.", "mutedText"));
    root->addLayout(intro);

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(14);

    grid->addWidget(makeSectionHeader("01", "SELECT IMAGE"), 0, 0, 1, 2);
    isoPath_ = new QLineEdit;
    isoPath_->setPlaceholderText("Choose a MUXOS or compatible ISO image...");
    isoPath_->setReadOnly(true);
    isoPath_->setMinimumHeight(46);
    grid->addWidget(isoPath_, 1, 0);
    auto *browse = new QPushButton("BROWSE  ↗");
    browse->setObjectName("secondaryButton");
    browse->setMinimumHeight(46);
    connect(browse, &QPushButton::clicked, this, &MainWindow::chooseIso);
    grid->addWidget(browse, 1, 1);

    grid->addWidget(makeSectionHeader("02", "TARGET DEVICE"), 2, 0, 1, 2);
    deviceBox_ = new QComboBox;
    deviceBox_->addItem("Removable drive detection will be available in Phase 2");
    deviceBox_->setEnabled(false);
    deviceBox_->setMinimumHeight(46);
    grid->addWidget(deviceBox_, 3, 0, 1, 2);
    deviceStatus_ = makeLabel("DEVICE SCANNING  /  NOT IMPLEMENTED IN PHASE 1", "warningText");
    grid->addWidget(deviceStatus_, 4, 0, 1, 2);

    auto *modeHeader = makeSectionHeader("03", "WRITE CONFIGURATION");
    grid->addWidget(modeHeader, 5, 0, 1, 2);
    auto *modeCard = new QFrame;
    modeCard->setObjectName("modeCard");
    auto *modeLayout = new QVBoxLayout(modeCard);
    modeLayout->setContentsMargins(16, 14, 16, 14);
    modeLayout->addWidget(makeLabel("MUXOS HYBRID IMAGE", "cardTitle"));
    modeLayout->addWidget(makeLabel("UEFI boot  •  Persistent Live USB by default  •  Read-only base system", "mutedText"));
    grid->addWidget(modeCard, 6, 0, 1, 2);

    root->addLayout(grid);
    root->addStretch();

    auto *progressHeader = new QHBoxLayout;
    progressHeader->addWidget(makeLabel("OPERATION STATUS", "eyebrow"));
    progressHeader->addStretch();
    statusLabel_ = makeLabel("IDLE", "statusPill");
    progressHeader->addWidget(statusLabel_);
    root->addLayout(progressHeader);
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
    startButton_->setToolTip("USB writing engine will be implemented in Phase 2.");
    bottom->addWidget(startButton_);
    root->addLayout(bottom);

    setCentralWidget(central);
}

void MainWindow::chooseIso()
{
    const QString file = QFileDialog::getOpenFileName(
        this,
        "Select disk image",
        QString(),
        "Disk images (*.iso *.img *.iso.gz *.img.gz);;All files (*.*)");
    if (file.isEmpty()) return;

    isoPath_->setText(file);
    const QFileInfo info(file);
    statusLabel_->setText("IMAGE SELECTED  /  " + info.fileName());
}

void MainWindow::showAbout()
{
    QMessageBox::about(this, "About MUX Media Creation Tool",
        "MUX Media Creation Tool 0.1.0\n\n"
        "Phase 1 foundation and UI prototype.\n"
        "Cross-platform C++20 / Qt 6 application.\n\n"
        "USB device access and image writing are intentionally not enabled yet.");
}

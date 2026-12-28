#include "MainWindow.h"

#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName("MUX Media Creation Tool");
    QCoreApplication::setApplicationVersion(QStringLiteral(MUX_TOOL_VERSION));
    QCoreApplication::setOrganizationName("MUXOS Project");

    const QIcon appIcon(":/icons/mux-media-tool.svg");
    app.setWindowIcon(appIcon);

    QFile styleFile(":/styles/mux.qss");
    if (styleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
    } else {
        app.setStyleSheet(R"(
            QWidget { background: #000000; color: #00D9F5; font-family: "Segoe UI", sans-serif; }
            QPushButton { border: 1px solid #00D9F5; padding: 10px 16px; background: #02090B; }
            QPushButton:hover { background: #06313A; }
        )");
    }

    MainWindow window;
    window.setWindowIcon(appIcon);
    window.show();
    return app.exec();
}

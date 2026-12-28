// CI-only: runs WriteSession (the real GUI-side driver) against the test-mode helper and a VHD.
// usage: MuxWinSessionTest <iso> <PhysicalDriveN-number> <sha256>
#include "WinDeviceProbe.h"
#include "WriteSession.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <cstdio>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc < 4) { std::fprintf(stderr, "usage: iso diskNumber sha256\n"); return 2; }
    const std::string path = std::string("\\\\.\\PhysicalDrive") + argv[2];
    mux::write::WinDeviceProbe::Config pc;
    pc.treatVirtualAsRemovable = true;
    mux::write::WinDeviceProbe probe(pc);
    std::string err;
    const auto facts = probe.probe(path, argv[1], err);
    if (!facts) { std::fprintf(stderr, "probe failed: %s\n", err.c_str()); return 2; }

    WriteSession session;
    WriteSession::Request rq;
    rq.isoPath = QString::fromLocal8Bit(argv[1]);
    rq.devicePath = QString::fromStdString(facts->path);
    rq.typedName = QString::fromStdString(facts->shortName);
    rq.model = QString::fromStdString(facts->model);
    rq.deviceSizeBytes = facts->sizeBytes;
    rq.sha256 = QString::fromLocal8Bit(argv[3]);
    QString status, message;
    bool modified = false;
    int progressEvents = 0;
    QEventLoop loop;
    QObject::connect(&session, &WriteSession::progress, [&](const QString &, quint64, quint64, double, double) { ++progressEvents; });
    QObject::connect(&session, &WriteSession::finished, [&](const QString &st, bool mod, const QString &msg) { status = st; modified = mod; message = msg; loop.quit(); });
    QTimer::singleShot(240000, &loop, &QEventLoop::quit);
    session.start(rq);
    loop.exec();
    std::printf("status=%s modified=%d progressEvents=%d message=%s\n", qPrintable(status), modified ? 1 : 0, progressEvents, qPrintable(message));
    return status == "ok" && modified && progressEvents > 0 ? 0 : 1;
}

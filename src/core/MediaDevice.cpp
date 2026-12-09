#include "MediaDevice.h"
#include <QLocale>

QString MediaDevice::displayName() const {
    const double gib = static_cast<double>(sizeBytes) / (1024.0 * 1024.0 * 1024.0);
    const QString state = mounted ? QStringLiteral("MOUNTED — writing unavailable")
                                  : QStringLiteral("UNMOUNTED");
    return QStringLiteral("%1 | %2 GiB | %3 | %4")
        .arg(model.isEmpty() ? QStringLiteral("External drive") : model,
             QLocale().toString(gib, 'f', 1), path, state);
}

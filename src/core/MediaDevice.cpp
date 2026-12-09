#include "MediaDevice.h"
#include <QLocale>
QString MediaDevice::displayName() const {
    const double gib = static_cast<double>(sizeBytes) / (1024.0 * 1024.0 * 1024.0);
    return QStringLiteral("%1 | %2 GiB | %3").arg(model.isEmpty() ? QStringLiteral("External drive") : model,
        QLocale().toString(gib, 'f', 1), path);
}

#include "device/DeviceInfoCache.h"

#include "device/SysInfoReader.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>

namespace mampod {
namespace {

// Serial numbers are letters and digits; anything else is dropped so the
// name is always a safe file name.
QString fileFor(const QString& serial) {
    QString name;
    for (const QChar c : serial) {
        if (c.isLetterOrNumber() && c.unicode() < 128) name += c.toUpper();
    }
    return name.isEmpty() ? QString() : QDir(DeviceInfoCache::directory()).filePath(name + QStringLiteral(".xml"));
}

bool sameSerial(const QByteArray& xml, const QString& serial) {
    const QString inXml = SysInfoReader::topLevelValues(xml).value(QStringLiteral("SerialNumber"));
    return !inXml.isEmpty() && inXml.compare(serial.trimmed(), Qt::CaseInsensitive) == 0;
}

}  // namespace

QString DeviceInfoCache::directory() {
    const QString overridden = qEnvironmentVariable("MAMPOD_DATA_DIR");
    const QString base = !overridden.isEmpty()
                             ? overridden
                             : QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                                   .filePath(QStringLiteral("mamPod"));
    return QDir(base).filePath(QStringLiteral("devices"));
}

void DeviceInfoCache::save(const QString& serial, const QByteArray& xml) {
    const QString path = fileFor(serial);
    // Only information that names this serial number is kept, so a mix-up
    // can never make one iPod look like another.
    if (path.isEmpty() || !sameSerial(xml, serial)) return;
    {
        QFile existing(path);
        if (existing.open(QIODevice::ReadOnly) && existing.readAll() == xml) return;
    }
    QDir().mkpath(directory());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.write(xml) == xml.size()) file.commit();
}

QByteArray DeviceInfoCache::load(const QString& serial) {
    const QString path = fileFor(serial);
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QByteArray xml = file.readAll();
    return sameSerial(xml, serial) ? xml : QByteArray();
}

}  // namespace mampod

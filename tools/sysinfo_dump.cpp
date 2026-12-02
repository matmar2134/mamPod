// Prints the SysInfoExtended XML read directly from an iPod, and what libgpod
// identifies the device as. Read-only.
//
// Usage: sysinfo_dump G:\

#include "device/SysInfoReader.h"

#include <itdb.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    if (argc < 2) {
        out << "usage: sysinfo_dump <drive>\n";
        return 2;
    }
    const QString mountPoint = QString::fromLocal8Bit(argv[1]);

    out << "Drive serial number: " << mampod::SysInfoReader::storageSerial(mountPoint) << "\n";

    QString error;
    bool accessDenied = false;
    const QByteArray xml = mampod::SysInfoReader::readFromDevice(mountPoint, &error, &accessDenied);
    if (xml.isEmpty()) {
        out << "Could not read device information: " << error << "\n";
        if (accessDenied) out << "Windows refused access (Remote Desktop, or not an administrator).\n";
        return 1;
    }
    out << "Read " << xml.size() << " bytes of SysInfoExtended\n";
    // Optional: save the XML (e.g. into a copied iPod_Control/Device folder).
    if (argc > 2) {
        QFile file(QString::fromLocal8Bit(argv[2]));
        if (file.open(QIODevice::WriteOnly)) file.write(xml);
        out << "Saved to " << file.fileName() << "\n";
    }
    const auto values = mampod::SysInfoReader::topLevelValues(xml);
    for (const char* key : {"SerialNumber", "FireWireGUID", "VisibleBuildID", "FamilyID", "UpdaterFamilyID"}) {
        out << "  " << key << ": " << values.value(QString::fromLatin1(key)) << "\n";
    }

    Itdb_Device* device = itdb_device_new();
    itdb_device_set_mountpoint(device, QDir::toNativeSeparators(mountPoint).toUtf8().constData());
    GError* gerror = nullptr;
    if (!itdb_device_set_sysinfo_extended_xml(device, xml.constData(), &gerror)) {
        out << "libgpod could not parse it: " << (gerror ? gerror->message : "unknown") << "\n";
        return 1;
    }
    const Itdb_IpodInfo* info = itdb_device_get_ipod_info(device);
    out << "libgpod model: " << itdb_info_get_ipod_generation_string(info->ipod_generation) << " / "
        << (info->model_number ? info->model_number : "?") << " / " << info->capacity << " GB\n";
    gchar* guid = itdb_device_get_sysinfo(device, "FirewireGuid");
    out << "libgpod FirewireGuid: " << (guid ? guid : "(none)") << "\n";
    g_free(guid);
    itdb_device_free(device);
    return 0;
}

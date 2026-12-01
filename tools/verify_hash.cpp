// Verifies that libgpod computes the same hash58 checksum as the one already
// stored in an iTunesDB written by iTunes (or another tool). If they match,
// databases written by mamPod will be accepted by that iPod. Read-only.
//
// Usage: verify_hash <iTunesDB file> <drive of the iPod it belongs to>

#include "device/SysInfoReader.h"

#include <itdb.h>

#include <QCoreApplication>
#include <QFile>
#include <QTextStream>

// Internal libgpod function (exported from the DLL on Windows).
extern "C" gboolean itdb_hash58_write_hash(Itdb_Device* device, unsigned char* itdb_data, gsize itdb_len,
                                           GError** error);

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    if (argc < 3) {
        out << "usage: verify_hash <iTunesDB> <ipod-drive>\n";
        return 2;
    }
    QFile file(QString::fromLocal8Bit(argv[1]));
    if (!file.open(QIODevice::ReadOnly)) {
        out << "cannot read " << file.fileName() << '\n';
        return 1;
    }
    const QByteArray original = file.readAll();
    QString error;
    const QByteArray xml = mampod::SysInfoReader::readFromDevice(QString::fromLocal8Bit(argv[2]), &error);
    if (xml.isEmpty()) {
        out << "cannot read device info: " << error << '\n';
        return 1;
    }

    Itdb_Device* device = itdb_device_new();
    itdb_device_set_sysinfo_extended_xml(device, xml.constData(), nullptr);

    const quint16 scheme = quint16(uchar(original[0x30])) | quint16(uchar(original[0x31])) << 8;
    out << "iTunesDB size: " << original.size() << " bytes, hashing scheme in file: " << scheme << '\n';

    QByteArray copy = original;
    GError* gerror = nullptr;
    if (!itdb_hash58_write_hash(device, reinterpret_cast<unsigned char*>(copy.data()), copy.size(), &gerror)) {
        out << "hash computation failed: " << (gerror ? gerror->message : "?") << '\n';
        return 1;
    }
    const QByteArray stored = original.mid(0x58, 20);
    const QByteArray computed = copy.mid(0x58, 20);
    out << "stored hash58:   " << stored.toHex() << '\n';
    out << "computed hash58: " << computed.toHex() << '\n';
    out << (stored == computed ? "MATCH: mamPod will sign databases correctly for this iPod\n"
                               : "MISMATCH: do not write to this iPod\n");
    itdb_device_free(device);
    return stored == computed ? 0 : 3;
}

// Windows implementation: SCSI pass-through INQUIRY on the iPod's volume.
// Works without administrator rights for removable drives.

#include "device/SysInfoReader.h"

#include <QDir>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#include <ntddscsi.h>

#include <array>
#include <cstring>

namespace mampod {
namespace {

constexpr UCHAR kVpdIndexPage = 0xC0;  // lists the pages that hold the XML
constexpr UCHAR kAllocLength = 255;

struct HandleCloser {
    HANDLE h;
    ~HandleCloser() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};

// Sends INQUIRY with EVPD=1 for `page`. Returns the page payload (after the
// 4-byte header), or false on failure.
bool inquiryPage(HANDLE device, UCHAR page, QByteArray* payload) {
    struct {
        SCSI_PASS_THROUGH_DIRECT sptd;
        std::array<UCHAR, 32> sense;
    } request{};
    std::array<UCHAR, kAllocLength> data{};

    request.sptd.Length = sizeof(SCSI_PASS_THROUGH_DIRECT);
    request.sptd.CdbLength = 6;
    request.sptd.SenseInfoLength = static_cast<UCHAR>(request.sense.size());
    request.sptd.SenseInfoOffset = offsetof(decltype(request), sense);
    request.sptd.DataIn = SCSI_IOCTL_DATA_IN;
    request.sptd.DataTransferLength = static_cast<ULONG>(data.size());
    request.sptd.TimeOutValue = 5;
    request.sptd.DataBuffer = data.data();
    request.sptd.Cdb[0] = 0x12;  // INQUIRY
    request.sptd.Cdb[1] = 0x01;  // EVPD
    request.sptd.Cdb[2] = page;
    request.sptd.Cdb[4] = kAllocLength;

    DWORD returned = 0;
    if (!DeviceIoControl(device, IOCTL_SCSI_PASS_THROUGH_DIRECT, &request, sizeof(request), &request,
                         sizeof(request), &returned, nullptr)) {
        return false;
    }
    if (request.sptd.ScsiStatus != 0 || data[1] != page) return false;
    const int length = std::min<int>(data[3], kAllocLength - 4);
    *payload = QByteArray(reinterpret_cast<const char*>(data.data()) + 4, length);
    return true;
}

// "\\.\G:" for a drive root ("G:/"), or empty: a copied folder can't be queried.
QString volumePath(const QString& mountPoint) {
    const QString native = QDir::toNativeSeparators(mountPoint);
    if (native.size() < 2 || native.size() > 3 || native[1] != u':' || !native[0].isLetter()) return {};
    if (native.size() == 3 && native[2] != u'\\') return {};
    return QStringLiteral("\\\\.\\%1:").arg(native[0]);
}

}  // namespace

QString SysInfoReader::storageSerial(const QString& mountPoint) {
    const QString path = volumePath(mountPoint);
    if (path.isEmpty()) return {};
    // No read or write access is requested: querying the device's
    // description is allowed for anyone, including Remote Desktop sessions.
    HandleCloser device{CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, 0, nullptr)};
    if (device.h == INVALID_HANDLE_VALUE) return {};

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    std::array<char, 1024> buffer{};
    DWORD returned = 0;
    if (!DeviceIoControl(device.h, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), buffer.data(),
                         static_cast<DWORD>(buffer.size()), &returned, nullptr) ||
        returned < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        return {};
    }
    const auto* descriptor = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buffer.data());
    const DWORD offset = descriptor->SerialNumberOffset;
    if (offset == 0 || offset >= returned) return {};
    const char* serial = buffer.data() + offset;
    const auto length = static_cast<qsizetype>(strnlen(serial, returned - offset));
    return QString::fromLatin1(serial, length).trimmed();
}

QByteArray SysInfoReader::readFromDevice(const QString& mountPoint, QString* error, bool* accessDenied) {
    if (accessDenied) *accessDenied = false;
    auto fail = [error](const QString& message) {
        if (error) *error = message;
        return QByteArray();
    };

    const QString path = volumePath(mountPoint);
    if (path.isEmpty()) return fail(QStringLiteral("not a drive root"));

    HandleCloser device{CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ | GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr)};
    if (device.h == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (accessDenied) *accessDenied = code == ERROR_ACCESS_DENIED;
        return fail(QStringLiteral("could not open %1 (error %2)").arg(path).arg(code));
    }

    QByteArray index;
    if (!inquiryPage(device.h, kVpdIndexPage, &index) || index.isEmpty()) {
        return fail(QStringLiteral("device did not return iPod device information"));
    }

    QByteArray xml;
    for (const char page : std::as_const(index)) {
        QByteArray chunk;
        if (!inquiryPage(device.h, static_cast<UCHAR>(page), &chunk)) {
            return fail(QStringLiteral("failed to read information page 0x%1").arg(uchar(page), 2, 16));
        }
        xml += chunk;
    }

    // The data is NUL-padded; keep only the plist.
    const qsizetype end = xml.lastIndexOf("</plist>");
    if (!xml.contains("<plist") || end < 0) return fail(QStringLiteral("device information is not a plist"));
    xml.truncate(end + 8);
    return xml;
}

}  // namespace mampod

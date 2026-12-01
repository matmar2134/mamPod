// Windows implementation: finds the disk behind the drive letter and asks the
// Plug and Play manager to eject its USB parent device (what "Safely Remove
// Hardware" does).

#include "device/Ejector.h"

#include <QDir>
#include <QThread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <initguid.h>
#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>
#include <cfgmgr32.h>

#include <vector>

namespace mampod {
namespace {

bool deviceNumber(const wchar_t* path, STORAGE_DEVICE_NUMBER* out) {
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD bytes = 0;
    const bool ok = DeviceIoControl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, out, sizeof(*out), &bytes, nullptr);
    CloseHandle(h);
    return ok;
}

DEVINST findDiskDevInst(const STORAGE_DEVICE_NUMBER& target) {
    HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVINTERFACE_DISK, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return 0;
    DEVINST result = 0;
    SP_DEVICE_INTERFACE_DATA iface{};
    iface.cbSize = sizeof(iface);
    for (DWORD i = 0; result == 0 && SetupDiEnumDeviceInterfaces(set, nullptr, &GUID_DEVINTERFACE_DISK, i, &iface); ++i) {
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, &needed, nullptr);
        if (needed == 0) continue;
        std::vector<char> buffer(needed);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &iface, detail, needed, nullptr, &info)) continue;
        STORAGE_DEVICE_NUMBER number{};
        if (deviceNumber(detail->DevicePath, &number) && number.DeviceType == target.DeviceType &&
            number.DeviceNumber == target.DeviceNumber) {
            result = info.DevInst;
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    return result;
}

}  // namespace

bool Ejector::isSupported() {
    return true;
}

bool Ejector::eject(const QString& mountPoint, QString* error) {
    const QString native = QDir::toNativeSeparators(mountPoint);
    if (native.size() < 2 || native[1] != u':') {
        if (error) *error = QStringLiteral("Only drives can be ejected.");
        return false;
    }
    const std::wstring volume = QStringLiteral("\\\\.\\%1:").arg(native[0]).toStdWString();

    STORAGE_DEVICE_NUMBER number{};
    if (!deviceNumber(volume.c_str(), &number)) {
        if (error) *error = QStringLiteral("Could not find the disk for %1.").arg(native.left(2));
        return false;
    }
    const DEVINST disk = findDiskDevInst(number);
    DEVINST parent = 0;
    if (disk == 0 || CM_Get_Parent(&parent, disk, 0) != CR_SUCCESS) {
        if (error) *error = QStringLiteral("Could not find the USB device for %1.").arg(native.left(2));
        return false;
    }

    // Windows sometimes vetoes the first attempt while it finishes writing.
    PNP_VETO_TYPE veto = PNP_VetoTypeUnknown;
    wchar_t vetoName[MAX_PATH] = {};
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (CM_Request_Device_EjectW(parent, &veto, vetoName, MAX_PATH, 0) == CR_SUCCESS &&
            veto == PNP_VetoTypeUnknown) {
            return true;
        }
        QThread::msleep(500);
    }
    if (error) {
        *error = QStringLiteral("Windows would not eject the iPod (it may still be in use by another program: %1).")
                     .arg(QString::fromWCharArray(vetoName));
    }
    return false;
}

}  // namespace mampod

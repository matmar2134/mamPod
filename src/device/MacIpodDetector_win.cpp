#include "device/MacIpodDetector.h"

#include <QByteArray>
#include <QSet>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <initguid.h>
#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>

#include <array>
#include <vector>

namespace mampod {
namespace {

struct ReadOnlyHandle {
    explicit ReadOnlyHandle(const wchar_t* path)
        : value(CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr)) {}
    ~ReadOnlyHandle() {
        if (value != INVALID_HANDLE_VALUE) CloseHandle(value);
    }

    HANDLE value;
};

bool diskNumber(HANDLE handle, DWORD* number) {
    STORAGE_DEVICE_NUMBER device{};
    DWORD bytes = 0;
    if (handle == INVALID_HANDLE_VALUE ||
        !DeviceIoControl(handle, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &device, sizeof(device), &bytes, nullptr) ||
        device.DeviceType != FILE_DEVICE_DISK || device.DeviceNumber == DWORD(-1)) {
        return false;
    }
    *number = device.DeviceNumber;
    return true;
}

bool isIpodDisk(HANDLE handle) {
    // The storage descriptor exposes the SCSI inquiry strings without needing
    // a pass-through command or a drive letter.
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    alignas(STORAGE_DEVICE_DESCRIPTOR) std::array<char, 1024> buffer{};
    DWORD bytes = 0;
    if (!DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), buffer.data(),
                         static_cast<DWORD>(buffer.size()), &bytes, nullptr) ||
        bytes < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        return false;
    }
    const auto* descriptor = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buffer.data());
    const auto field = [&](DWORD offset) {
        if (offset == 0 || offset >= bytes) return QByteArray();
        const auto value = QByteArrayView(buffer.data() + offset, bytes - offset);
        const qsizetype end = value.indexOf('\0');
        return end < 0 ? QByteArray() : value.first(end).toByteArray().trimmed().toLower();
    };
    return field(descriptor->VendorIdOffset) == "apple" && field(descriptor->ProductIdOffset).contains("ipod");
}

QSet<DWORD> ipodDisks() {
    QSet<DWORD> disks;
    const HDEVINFO devices =
        SetupDiGetClassDevsW(&GUID_DEVINTERFACE_DISK, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devices == INVALID_HANDLE_VALUE) return disks;

    SP_DEVICE_INTERFACE_DATA iface{};
    iface.cbSize = sizeof(iface);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(devices, nullptr, &GUID_DEVINTERFACE_DISK, i, &iface); ++i) {
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(devices, &iface, nullptr, 0, &size, nullptr);
        if (size == 0) continue;
        std::vector<char> buffer(size);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(devices, &iface, detail, size, nullptr, nullptr)) continue;

        const ReadOnlyHandle disk(detail->DevicePath);
        DWORD number = 0;
        if (diskNumber(disk.value, &number) && isIpodDisk(disk.value)) disks.insert(number);
    }
    SetupDiDestroyDeviceInfoList(devices);
    return disks;
}

}  // namespace

bool hasMacFormattedIpod() {
    QSet<DWORD> disks = ipodDisks();
    if (disks.isEmpty()) return false;

    // Volume GUID paths also enumerate volumes that have no drive letter. Match the
    // volume to its physical disk before asking Windows for its file system.
    wchar_t volume[MAX_PATH]{};
    const HANDLE volumes = FindFirstVolumeW(volume, MAX_PATH);
    if (volumes == INVALID_HANDLE_VALUE) return false;
    do {
        const size_t length = wcslen(volume);
        if (length == 0 || volume[length - 1] != L'\\') continue;
        volume[length - 1] = L'\0';
        const ReadOnlyHandle handle(volume);
        volume[length - 1] = L'\\';

        DWORD number = 0;
        if (!diskNumber(handle.value, &number) || !disks.contains(number)) continue;
        wchar_t fs[16]{};
        if (GetVolumeInformationW(volume, nullptr, 0, nullptr, nullptr, nullptr, fs, std::size(fs)) &&
            (_wcsicmp(fs, L"FAT32") == 0 || _wcsicmp(fs, L"FAT") == 0)) {
            disks.remove(number);
        }
    } while (!disks.isEmpty() && FindNextVolumeW(volumes, volume, MAX_PATH));
    const bool detected = !disks.isEmpty() && GetLastError() == ERROR_NO_MORE_FILES;
    FindVolumeClose(volumes);
    return detected;
}

}  // namespace mampod

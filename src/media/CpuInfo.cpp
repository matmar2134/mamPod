#include "media/CpuInfo.h"

#include <QThread>

#include <algorithm>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace mampod {

CpuInfo CpuInfo::detect() {
    static const CpuInfo info = [] {
        CpuInfo c;
        c.threads = std::max(1, QThread::idealThreadCount());
        c.cores = c.threads;
#ifdef _WIN32
        DWORD length = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &length);
        if (length > 0) {
            std::vector<char> buffer(length);
            auto* first = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data());
            if (GetLogicalProcessorInformationEx(RelationProcessorCore, first, &length)) {
                int cores = 0;
                for (DWORD offset = 0; offset < length;) {
                    auto* entry = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + offset);
                    if (entry->Relationship == RelationProcessorCore) ++cores;
                    if (entry->Size == 0) break;
                    offset += entry->Size;
                }
                if (cores > 0) c.cores = std::min(cores, c.threads);
            }
        }
#endif
        return c;
    }();
    return info;
}

int CpuInfo::effectiveProcessingThreads(int configuredThreads) {
    return std::max(1, configuredThreads > 0 ? configuredThreads : detect().cores);
}

}  // namespace mampod

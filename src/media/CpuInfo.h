#pragma once

namespace mampod {

// The computer's processors, for choosing how many songs to process at once.
struct CpuInfo {
    int cores = 1;    // physical cores
    int threads = 1;  // logical processors (hardware threads)

    static CpuInfo detect();

    // A nonpositive setting uses the automatic count, one per physical core
    // where available.
    static int effectiveProcessingThreads(int configuredThreads);
};

}  // namespace mampod

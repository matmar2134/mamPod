#pragma once

namespace mampod {

// The computer's processors, for choosing how many songs to convert at once.
struct CpuInfo {
    int cores = 1;    // physical cores
    int threads = 1;  // logical processors (hardware threads)

    static CpuInfo detect();

    // Songs converted at once when the user hasn't chosen: one per physical
    // core. Encoding gains little from a core's second hardware thread, and
    // this leaves the computer responsive.
    static int defaultConversionThreads();
};

}  // namespace mampod

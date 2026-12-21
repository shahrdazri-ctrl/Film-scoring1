#pragma once

#include <fstream>
#include <unistd.h>

namespace harness {

// Resident set size of this process in MiB (Linux /proc). Returns 0 when the
// platform does not expose it.
inline double currentRssMb() {
    std::ifstream in("/proc/self/statm");
    long long totalPages = 0;
    long long residentPages = 0;
    if (!(in >> totalPages >> residentPages)) {
        return 0.0;
    }
    const long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize <= 0) {
        return 0.0;
    }
    return static_cast<double>(residentPages) * static_cast<double>(pageSize) / (1024.0 * 1024.0);
}

} // namespace harness

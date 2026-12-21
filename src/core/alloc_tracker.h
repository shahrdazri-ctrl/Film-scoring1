#pragma once

#include <cstdint>

namespace proto {

// Enables counting of global operator-new calls in this process. Used by the
// gate harness to prove the render path allocates nothing. Disabled in
// sanitizer builds, where the sanitizer owns the global allocator.
void setAllocationTracking(bool enabled);
void resetTrackedAllocations();
uint64_t trackedAllocations();

} // namespace proto

#pragma once

#include "ids.h"
#include "base/source/fstreamer.h"
#include <atomic>

namespace strata::vst {

// Audio and GUI threads each own one slot. Publishing swaps the producer's
// slot with a mailbox. Dropping a stale message is intentional, since each
// message describes the complete state. Neither side has to wait or retry.
template<class Snapshot>
class Mailbox {
    static constexpr int ready = 4;
    static_assert(std::atomic<int>::is_always_lock_free);
    std::array<Snapshot, 3> data{};
    int producer = 0;
    std::atomic<int> middle{1};
    int consumer = 2;
public:
    void post(const Snapshot& value) {
        data[producer] = value;
        producer = middle.exchange(producer | ready, std::memory_order_acq_rel) & ~ready;
    }

    bool take(Snapshot& value) {
        if (!(middle.load(std::memory_order_acquire) & ready)) return false;
        consumer = middle.exchange(consumer, std::memory_order_acq_rel) & ~ready;
        value = data[consumer];
        return true;
    }
};

struct Session {
    // Host save/restore is on the main thread. A generation prevents a queued
    // update from an older project overwriting the most recent restore.
    std::uint64_t generation = 0;
    int program = 0;
    bool bypass = false;
    Patch patch = factory().front().patch;

    static constexpr Steinberg::int32 magic = 0x41525453; // STRA little-endian
    bool save(Steinberg::IBStream* stream) const {
        using namespace Steinberg;
        if (!stream) return false;
        IBStreamer writer(stream,kLittleEndian);
        if (!writer.writeInt32(magic) || !writer.writeInt32(2) ||
            !writer.writeInt32(program) || !writer.writeInt32(bypass) ||
            !writer.writeInt32(parameterCount)) return false;
        for (float v : patch.values) if (!writer.writeFloat(v)) return false;
        return true;
    }

    bool load(Steinberg::IBStream* stream) {
        using namespace Steinberg;
        if (!stream) return false;
        IBStreamer reader(stream,kLittleEndian);
        int32 tag, version, index, off, n;
        if (!reader.readInt32(tag) || tag != magic ||
            !reader.readInt32(version) || (version != 1 && version != 2) ||
            !reader.readInt32(index) || index < 0 || index > lastProgram() ||
            !reader.readInt32(off) || (off != 0 && off != 1) ||
            !reader.readInt32(n) || n != (version == 1 ? legacyCount : parameterCount)) return false;
        Patch next;
        for (int i = 0; i < n; ++i) {
            auto& v = next.values[i];
            if (!reader.readFloat(v) || !(v >= 0 && v <= 1)) return false;
        }
        next.normalize();
        program = index;
        bypass = off != 0;
        patch = next;
        ++generation;
        return true;
    }
};

} // namespace strata::vst

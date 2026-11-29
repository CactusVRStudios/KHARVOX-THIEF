#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace thief {
// Prefix of the 128-byte records passed to ProcessDeferredAnimCmds.
struct DeferredPoseRecord {
    uintptr_t owner, commands, scratch, rig;
    uint32_t requested, completed;
    uintptr_t working, source, upload, previousUpload, nativeLock;

    bool sameBuffers(const DeferredPoseRecord& rhs) const {
        return owner == rhs.owner && commands == rhs.commands && scratch == rhs.scratch &&
               rig == rhs.rig && working == rhs.working && source == rhs.source &&
               upload == rhs.upload && previousUpload == rhs.previousUpload && nativeLock == rhs.nativeLock;
    }
};
static_assert(offsetof(DeferredPoseRecord, completed) == 0x24);
static_assert(offsetof(DeferredPoseRecord, nativeLock) == 0x48);

class DeferredPoseReplay {
    struct Entry {
        uint64_t pair{};
        DeferredPoseRecord first{};
        bool retained{};
    };
    std::array<Entry, 1536> entries{};
    std::mutex mutex;
    uint64_t generation{};
    uintptr_t table{};
    bool second{};
    std::atomic<bool> active{};

public:
    // Both native invocations join their CPU animation workers before returning.
    // A distinct generation also handles retries of the same simulation frame.
    void begin(uintptr_t records) {
        std::lock_guard lock(mutex);
        ++generation;
        table = records;
        second = false;
        active = records != 0;
    }
    void endEye() {
        std::lock_guard lock(mutex);
        active = false;
    }
    void replay(uintptr_t records) {
        std::lock_guard lock(mutex);
        second = true;
        active = records && table == records;
    }
    bool keepPose(uintptr_t address, const DeferredPoseRecord& record) {
        if (!active.load(std::memory_order_acquire)) return false;
        std::lock_guard lock(mutex);
        if (!active || address < table || !record.commands || !record.rig ||
            !record.working || !record.source || !record.upload || !record.nativeLock)
            return false;
        const auto offset = address - table;
        if (offset % 128 || offset / 128 >= entries.size()) return false;
        auto& entry = entries[offset / 128];
        if (!second) {
            entry = {generation, record};
            return false;
        }
        const auto newlyCompleted = record.completed & ~entry.first.completed;
        const bool keep = entry.pair == generation && record.sameBuffers(entry.first) &&
                          (newlyCompleted & entry.first.requested & record.requested) != 0;
        entry.retained |= keep;
        return keep;
    }
    bool retained(size_t slot) {
        std::lock_guard lock(mutex);
        return slot < entries.size() && entries[slot].pair == generation && entries[slot].retained;
    }
};
}

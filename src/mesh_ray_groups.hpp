#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace thief {
enum class MeshRayAction { Cast, NoHit, EndGroup };
// A single job owns one initialized output. A null tree in the grouped
// worker can instead be the first record past the end of initialized data.
inline MeshRayAction meshRayAction(bool grouped, uintptr_t tree, uintptr_t table) {
    if (!tree) return grouped ? MeshRayAction::EndGroup : MeshRayAction::NoHit;
    return table ? MeshRayAction::Cast : MeshRayAction::NoHit;
}
struct MeshRayGroup {
    uint32_t count;
    uint32_t padding;
    uintptr_t first;
};
static_assert(sizeof(MeshRayGroup) == 16 && offsetof(MeshRayGroup, first) == 8);

struct MeshRayJob {
    uintptr_t worker;
    uintptr_t argument;
    std::array<std::byte, 0x70> rest;
};
static_assert(sizeof(MeshRayJob) == 0x80);

// CastCoarseRays emits consecutive 0x50-byte records. A grouped job starts
// at its first record and cannot own any record at or after the next start.
// Inspect all descriptors before changing any count. The game's ungrouped
// mode uses different worker arguments in the same submission path.
inline unsigned boundMeshRayGroups(MeshRayGroup* groups, const MeshRayJob* jobs,
                                   size_t jobCount, uintptr_t records, size_t recordCount,
                                   uintptr_t groupWorker) {
    constexpr size_t stride = 0x50;
    constexpr size_t maxGroups = 16;
    if (!groups || !jobs || !records || !jobCount || jobCount > maxGroups ||
        !recordCount || recordCount > 4096 || jobs[0].worker != groupWorker ||
        groups[0].first != records)
        return 0;

    std::array<size_t, maxGroups + 1> starts{};
    for (size_t i = 0; i < jobCount; ++i) {
        if (jobs[i].worker != groupWorker ||
            jobs[i].argument != reinterpret_cast<uintptr_t>(&groups[i]) ||
            groups[i].first < records)
            return 0;
        const auto offset = groups[i].first - records;
        starts[i] = offset / stride;
        if (offset % stride || starts[i] >= recordCount || (i && starts[i] <= starts[i - 1]))
            return 0;
    }
    starts[jobCount] = recordCount;
    unsigned repaired = 0;
    for (size_t i = 0; i < jobCount; ++i) {
        const auto capacity = starts[i + 1] - starts[i];
        if (groups[i].count > capacity) {
            groups[i].count = static_cast<uint32_t>(capacity);
            ++repaired;
        }
    }
    return repaired;
}
}

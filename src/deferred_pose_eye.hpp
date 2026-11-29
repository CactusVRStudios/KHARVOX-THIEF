#pragma once
#include "deferred_pose_replay.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>

namespace thief::DeferredPoseEye {
inline DeferredPoseReplay poses;
inline bool installed{};
inline uintptr_t releaseNativeLock{};

inline uintptr_t recordsFor(uintptr_t params) {
    uintptr_t manager{}, records{};
    if (readField(params + gameRva(0x107c8,0x10828), manager) && manager)
        readField(manager, records);
    return records;
}

inline void initializePose(safetyhook::Context& ctx) {
    // The native worker holds the record's lock here and is about to copy the
    // initial matrices over both destinations. Its segment loop skips bits
    // already completed, even on the second invocation of the same frame.
    DeferredPoseRecord record;
    std::memcpy(&record, reinterpret_cast<const void*>(ctx.r14), sizeof(record));
    if (!poses.keepPose(ctx.r14, record)) return;
    ctx.rip = releaseNativeLock;
    static std::atomic<unsigned> hits{};
    const auto count = hits.fetch_add(1, std::memory_order_relaxed) + 1;
    if (count <= 4 || count % 65536 == 0)
        logf("stereo deferred pose retained count=%u record=%p requested=%08x completed=%08x",
             count, (void*)ctx.r14, record.requested, record.completed);
}

inline bool install(uintptr_t base) {
    const auto matches = [base]<size_t N>(uintptr_t offset, const std::array<unsigned char, N>& expected) {
        std::array<unsigned char, N> actual{};
        return readField(base + offset, actual) && actual == expected;
    };
    // Check the copy inputs, both memcpy calls, the common lock release, and
    // the completed-segment branch whose behavior the replay depends on.
    constexpr std::array<unsigned char, 53> copy{
        0x49,0x8b,0x46,0x18, 0x49,0x8b,0x56,0x30, 0x48,0x63,0x48,0x34,
        0x48,0x8d,0x1c,0x49, 0x49,0x8b,0x4e,0x28, 0x48,0xc1,0xe3,0x04,
        0x4c,0x8b,0xc3, 0xe8,0x8e,0x5e,0xa1,0, 0x49,0x8b,0x56,0x30,
        0x4c,0x8b,0xc3, 0x49,0x8b,0x4e,0x38, 0xe8,0x7e,0x5e,0xa1,0,
        0x33,0xc0,0x48,0x87,0x07};
    constexpr std::array<unsigned char, 10> skipCompleted{
        0x45,0x85,0x7e,0x24,0x0f,0x85,0x31,0x04,0,0};
    // Both builds copy the same record under its native lock. Their two
    // calls to memcpy have different relative displacements.
    auto expectedCopy = copy;
    if (lostLegacy()) {
        constexpr int32_t first = 0xa5986e, second = 0xa5985e;
        std::memcpy(expectedCopy.data()+28,&first,sizeof(first));
        std::memcpy(expectedCopy.data()+44,&second,sizeof(second));
    }
    if (!matches(gameRva(0x1996ffe,0x1a936fe), expectedCopy) || !matches(gameRva(0x1997100,0x1a93800), skipCompleted)) return false;
    releaseNativeLock = base + gameRva(0x199702e,0x1a9372e);
    static auto* hook = new safetyhook::MidHook(
        safetyhook::create_mid(reinterpret_cast<void*>(base + gameRva(0x1996ffe,0x1a936fe)), initializePose));
    installed = bool(*hook);
    return installed;
}
}

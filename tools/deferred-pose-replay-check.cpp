#include "deferred_pose_replay.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
void require(bool result, const char* message) {
    if (!result) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

// Reproduce the native initializer (1996ffe), completed test (1997100)
// and completion store (199723f) with two independently requested segments.
struct Worker {
    thief::DeferredPoseRecord record{1, 2, 3, 4, 1, 0, 5, 6, 7, 8, 9};
    std::array<int, 2> working{}, upload{};
    void run(bool keep) {
        if (!keep) working = upload = {};
        for (unsigned i = 0; i < upload.size(); ++i) {
            const auto bit = 1u << i;
            if ((record.requested & bit) && !(record.completed & bit)) {
                working[i] = upload[i] = 10 + i;
                record.completed |= bit;
            }
        }
    }
};
}

int main() {
    constexpr uintptr_t table = 0x10020, wall = table + 141 * 128;
    thief::DeferredPoseReplay poses;
    Worker native;
    native.run(false);
    native.record.requested = 3;
    native.run(false);
    require(native.upload[0] == 0 && native.upload[1] == 11, "original loses first pose");

    Worker mesh;
    poses.begin(table);
    const bool first = poses.keepPose(wall, mesh.record);
    require(!first, "first eye must initialize normally");
    mesh.run(first);
    poses.endEye();
    require(!poses.keepPose(wall, mesh.record), "outside stereo pass");
    poses.replay(table);
    mesh.record.requested = 3;
    auto changed = mesh.record;
    changed.upload++;
    require(!poses.keepPose(wall, changed), "new upload requires native initialization");
    require(!poses.keepPose(wall + 128, mesh.record), "right-only instance");
    require(!poses.keepPose(wall + 1, mesh.record), "misaligned record");
    mesh.run(poses.keepPose(wall, mesh.record));
    require(mesh.upload == std::array<int, 2>{10, 11}, "second eye must retain the wall and animate the new segment");
    poses.endEye();
    poses.replay(table + 128);
    require(!poses.keepPose(wall, mesh.record), "replaced animation table");
    poses.endEye();
    poses.begin(table);
    poses.endEye();
    poses.replay(table);
    require(!poses.keepPose(wall, mesh.record), "abandoned/retried pair cannot use stale pose");
    poses.endEye();
    poses.begin(table);
    poses.keepPose(wall, mesh.record);
    poses.endEye();
    poses.replay(table);
    require(!poses.keepPose(wall, mesh.record), "no newly completed segments");
    std::puts("Deferred pose: reproduced lost geometry transform, preserved both segments on replay; ownership and retry checks passed.");
}

#pragma once
#include "gameplay_observer.hpp"
#include "input/controller_tracking.hpp"
#include <array>

namespace thief {
struct FingerGestureSample {
 NativeObjectIdentity owner;uint64_t tick{},session{},bindingsEpoch{};
 std::array<float,2> curl{},extension{};std::array<bool,2> active{};
};
// Returns the trigger reservations, including Circle's release tail. Called
// on the virtual input path; poses are consumed by the owned animation job.
std::array<bool,2> updateFingerGesture(const NativePlayerSample&,const circle::motor::hands::Snapshot&,
 const std::array<bool,2>& ready,bool eligible,uint64_t now);
FingerGestureSample fingerGesture(const NativePlayerSample&);
bool unarmedFingerGesture(const NativePlayerSample&);
}

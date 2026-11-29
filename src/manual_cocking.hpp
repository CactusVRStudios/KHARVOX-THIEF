#pragma once
#include "manual_reload.hpp"
#include "manual_cocking_policy.hpp"
namespace thief {
void installManualCocking();
void manualCockingRendererReady(bool);
CockingButtons::Result manualCockingControls(const NativePlayerSample&,const hands::Snapshot&,bool valid,bool rightGrip,bool shoulder,uint64_t now,bool support);
void manualCockingYieldToSupport(const NativePlayerSample&);
void manualCockingNativeShot(uintptr_t weapon);
// Native animation sound resolution: only the currently owned manual rifle.
bool manualCockingOwnsActor(uintptr_t actor);
void manualCockingReach(const NativePlayerSample&,const hands::Snapshot&,const circlevr::Pose (&grips)[2],const circlevr::Pose& right,const circlevr::Pose& rightToWeapon,const circlevr::Pose& freeLeft,bool valid);
bool manualCockingReserved(const NativePlayerSample&);
bool manualCockingHeld(const NativePlayerSample&);
// Called between the right and left IK solves. Replaces the left wrist target
// with a rigid grip on the original moving part, then validates the solved hand.
bool manualCockingTarget(const NativePlayerSample&,const circlevr::Pose& right,const circlevr::Pose& rightToWeapon,circlevr::Pose& left,bool valid);
void manualCockingPose(const NativePlayerSample&,const circlevr::Pose& solvedLeft,bool valid);
void processManualCocking(const NativePlayerSample&);
void cancelManualCocking();
void manualCockingReloaded(const NativePlayerSample&,bool wasEmpty);
bool manualCockingNeedsChamber(const NativePlayerSample&);
}

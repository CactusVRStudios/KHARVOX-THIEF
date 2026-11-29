#pragma once
#include "gameplay_observer.hpp"
#include "controller_tracking.hpp"
namespace thief {
void installAlphaArmIK();
bool twoHandAim(const NativePlayerSample&,const hands::Snapshot&);
// Actual solved support attachment, rather than the provisional aim request.
bool twoHandSupportHeld(const NativePlayerSample&,const hands::Snapshot&);
bool twoHandSolvedMuzzle(const NativePlayerSample&,const hands::Snapshot&,circlevr::Pose&);
void transferTwoHandWeaponSupport(const NativePlayerSample&,NativeObjectIdentity from,NativeObjectIdentity to,const hands::Snapshot&);
}

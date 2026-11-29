#pragma once
#include "gameplay_observer.hpp"
namespace thief {
void installFastWeaponSwitch();
bool fastWeaponSwitchEligible(const NativePlayerSample&);
// Called only by the owned weapon-controller update. Uses native permission
// checks before taking the immediate attachment path; false means refused.
bool dispatchFastWeaponSwitch(const NativePlayerSample&,int slot);
}

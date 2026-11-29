#pragma once
#include "common/pose.hpp"
#include <cstdint>
#include "weapon_startup.hpp"
namespace thief {
struct NativePlayerSample;
uintptr_t activeControllerWeapon(const NativePlayerSample&);
WeaponStartupSample controllerWeaponStartup(const NativePlayerSample&);
// Native handle node remains stable when the engine relocates the object.
// Callers retain its generation too; a different weapon is never conflated.
uintptr_t controllerWeaponIdentity(const NativePlayerSample&,uintptr_t weapon);
int controllerWeaponSlot(const NativePlayerSample&,uintptr_t weapon);
bool controllerWeaponPrimaryAttached(const NativePlayerSample&,uintptr_t weapon);
bool controllerWeaponHandAttached(const NativePlayerSample&,uintptr_t weapon);
// Bounded by the arm updater's existing two-second diagnostic cadence.
void auditControllerWeaponHand(const NativePlayerSample&);
bool nativeControllerMuzzle(circlevr::Pose&,uintptr_t expectedWeapon=0);
uint64_t lastLegacyShotTick();
void installCombatControl();
}

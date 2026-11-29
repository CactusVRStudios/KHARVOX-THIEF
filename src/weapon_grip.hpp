#pragma once
#include "gameplay_observer.hpp"
#include "common/pose.hpp"
#include <array>

namespace thief {
// The cover animation can carry a left-handed grip even when the weapon
// controller/attachment says right. Keep a qualified native grip per weapon.
// Changes occur in the owned animation job, before tracked wrist alignment.
struct LegacyGripFit;
class WeaponGripScope {
 uintptr_t anim_{},locals_{};unsigned prop_{},primarySide_{1};bool edited_{},finished_{};
 alignas(16) std::array<unsigned char,48> original_{};
 uintptr_t weapon_{};bool primaryEdited_{},supportEdited_{};unsigned palms_[2]{},weaponMode_{};
 const LegacyGripFit* modelGrip_{};
 alignas(16) std::array<std::array<unsigned char,48>,2> originalPalms_{};
 void refresh();
 bool holdPrimary();
public:
 WeaponGripScope(const NativePlayerSample&,uintptr_t anim,uintptr_t skeleton,std::array<bool,2> armsReady,bool continuingSupport=false,unsigned primarySide=1);
 ~WeaponGripScope();
 WeaponGripScope(const WeaponGripScope&)=delete;
 WeaponGripScope& operator=(const WeaponGripScope&)=delete;
 // Same native weapon origin expressed in each wrist, sampled before IK.
 // No weapon-name table: every qualified native firearm learns its own grip.
 bool supportBinding(circlevr::Pose& primaryToSupport,circlevr::Pose& primaryToWeapon,bool* nativeAim=nullptr)const;
 // The firing hand owns its attachment even without a latched support hand.
 bool primaryBinding(circlevr::Pose& primaryToWeapon)const;
 bool holdSupport();
 void finish(std::array<bool,2> armsApplied);
};
// Called for each owned animation update, including contact states and failed
// target acquisition. Previous-frame tracked fingers must never reach a hold.
void clearWeaponGripFrame(const NativePlayerSample&);
void installWeaponGrip();
}

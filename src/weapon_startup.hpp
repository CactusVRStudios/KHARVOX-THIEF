#pragma once
#include "native_identity.hpp"
#include <cmath>
#include <cstdint>
namespace thief {
// The RPG in the long-gun slot is a ProcessRpgLauncher derived from
// ProcessWeapon. Both use the same inventory handles and attachment layout.
constexpr uintptr_t rpgWeaponVtableRva=0x2946aa8;
constexpr bool inventoryWeaponClass(uintptr_t imageBase,uintptr_t vtable,bool legacy=false){
 return vtable==imageBase+(legacy?0x2a9bf48:0x294a9e8)||vtable==imageBase+(legacy?0x2a97eb0:rpgWeaponVtableRva);
}
// Native WeaponControl states, verified in 101fe40's debug names. A valid
// animation handle alone is NOT evidence that draw/holster has completed.
constexpr bool weaponOutMode(unsigned mode){return mode==2||mode==3||mode==4;}
constexpr bool weaponTransitionMode(unsigned mode){return mode==1||mode==5||mode==6||mode==7;}
constexpr uint32_t handLocator(unsigned side){return side?0x61a48e01u:0xe446a2ceu;}
struct WeaponStartupSample {
 bool known{};unsigned mode{},side{};NativeObjectIdentity weapon;bool attached{};unsigned desiredSide{1};
 bool equipped()const{return known&&weaponOutMode(mode)&&weapon.valid()&&attached;}
 bool settled()const{return known&&(mode==0||
  ((mode==2||mode==4)&&equipped()&&side==desiredSide));}
};
inline bool repairWeaponHand(const WeaponStartupSample& sample,uint32_t attachment){
 // Only an equipped hand attachment is repairable. The animation controller
 // may still reference a holstered weapon during pickup/equip transitions.
 const bool hand=attachment==0x61a48e01||attachment==0xe446a2ce;
 return sample.equipped()&&(sample.mode==2||sample.mode==4)&&hand&&
  (sample.side!=sample.desiredSide||attachment!=handLocator(sample.desiredSide));
}
// Used only while adopting the initial checkpoint, never as a timer on
// ordinary weapon switches. Inactive/unarmed is a legitimate settled state.
struct LoadedLoadout {
 NativeObjectIdentity owner,weapon;uint64_t since{},last{};
 bool update(NativeObjectIdentity actor,const WeaponStartupSample& sample,uint64_t now){
  if(owner!=actor){*this={};owner=actor;}
  if(!actor.valid()||!sample.settled()){since=last=0;weapon={};return false;}
  if(!since||weapon!=sample.weapon||now<last||now-last>150){since=now;weapon=sample.weapon;}
  last=now;return now-since>=250;
 }
};
// Reject a settled-looking idle/draw wrist pair before it becomes a permanent
// grip. Native inventory slot0 contains sidearms; slot1 contains long guns.
// These are rejection bounds, not replacement poses or weapon allowlists.
inline bool qualifiedSupportSpan(int slot,float separation){
 return std::isfinite(separation)&&
  ((slot==0&&separation>=.025f&&separation<=.30f)||
   (slot==1&&separation>=.14f&&separation<=1.0f));
}
}

#pragma once
#include "weapon_startup.hpp"
namespace thief {
enum class WeaponChoiceStep {Wait,Dispatch,Complete,Expired};
enum class ShoulderWeaponAction {None,Draw,Holster};
inline ShoulderWeaponAction shoulderWeaponAction(const WeaponStartupSample& loadout){
 if(!loadout.known||weaponTransitionMode(loadout.mode))return ShoulderWeaponAction::None;
 if(loadout.equipped())return ShoulderWeaponAction::Holster;
 return loadout.mode==0?ShoulderWeaponAction::Draw:ShoulderWeaponAction::None;
}
struct WeaponChoiceDelivery {
 uint64_t lastAttempt{};bool accepted{};
 // Bind a holster request to the actual weapon lifetime, not its inventory
 // slot. A delayed request must never put away a newly picked/switched gun.
 NativeObjectIdentity holsterWeapon;
 bool holstering()const{return holsterWeapon.valid();}
 WeaponChoiceStep step(uint64_t queued,uint64_t now,int target,int current,const WeaponStartupSample& loadout)const{
  if(now<queued||(holstering()?target!=-1:target<0||target>1))return WeaponChoiceStep::Expired;
  if(holstering()){
   if(loadout.known&&loadout.mode==0)return WeaponChoiceStep::Complete;
   if(loadout.equipped()&&loadout.weapon!=holsterWeapon)return WeaponChoiceStep::Expired;
  }else if(current==target&&loadout.equipped())return WeaponChoiceStep::Complete;
  // Native acceptance can precede the published Draw state. Do not submit
  // again in that gap, including if standing input and crouch update overlap.
  if(now-queued>(accepted?5000u:1500u))return WeaponChoiceStep::Expired;
  if(accepted||!loadout.known||weaponTransitionMode(loadout.mode)||
     (lastAttempt&&now-lastAttempt<100))return WeaponChoiceStep::Wait;
  if(holstering())return loadout.equipped()?WeaponChoiceStep::Dispatch:WeaponChoiceStep::Wait;
  if(loadout.mode!=0&&!weaponOutMode(loadout.mode))return WeaponChoiceStep::Wait;
  return WeaponChoiceStep::Dispatch;
 }
};
}

#pragma once
#include "native_identity.hpp"
#include "weapon_startup.hpp"
#include <cstdint>
#include <cmath>
namespace thief {
inline bool magazineInsertionContact(float metres,bool pistol){return std::isfinite(metres)&&metres>=0&&metres<(pistol?.11f:.10f);}
// Distance from the tracked hand to the equipped object's VR interaction volume.
inline bool rocketInventoryContact(float metres){return std::isfinite(metres)&&metres>=0&&metres<.16f;}
struct ManualAmmoAvailability {bool eligible{},empty{};};
inline ManualAmmoAvailability manualAmmoAvailability(const WeaponStartupSample& weapon,int capacity,int clip,int reserve,bool infinite){
 if(!weapon.equipped()||capacity<=0||capacity>=32768||clip<0)return {};
 // Mode3 can retain a drawn firearm after the final shot. Its empty visual
 // is independent of whether the native controller currently accepts reload.
 return {(weapon.mode==2||weapon.mode==4)&&clip<capacity&&(reserve>0||infinite),clip==0};
}
// Input, animation and native weapon update run at different boundaries.
// An insertion is a bounded ticket, never an ammo write or a held reload key.
struct ManualReloadKey {
 NativeInputIdentity player;NativeObjectIdentity weapon;uint64_t session{},epoch{};
 bool operator==(const ManualReloadKey&)const=default;
};
struct ManualReloadPolicy {
 enum class Phase {Idle,Carrying,Pending,Spent};
 ManualReloadKey key;Phase phase{Phase::Idle};uint64_t serial{},inserted{},attempt{};
 bool released{},outside{};
 bool reserved()const{return visible();}
 // The magazine press is consumed by insertion. Only a fresh grip may
 // become support; it must not snap the hand away from the charging handle.
 bool blocksSupport()const{return phase!=Phase::Idle;}
 bool visible()const{return phase==Phase::Carrying||phase==Phase::Pending;}
 void cancel(){phase=Phase::Idle;released=outside=false;inserted=attempt=0;++serial;}
 bool controls(ManualReloadKey next,bool valid,bool down,bool shoulder,bool canReload,uint64_t now){
  if(key!=next){key=next;phase=Phase::Idle;released=false;outside=false;}
  if(!valid){phase=Phase::Idle;released=false;return false;}
  if(!down){phase=Phase::Idle;released=true;outside=false;return false;}
  if(phase==Phase::Idle&&released&&shoulder&&canReload){
   phase=Phase::Carrying;released=false;outside=false;inserted=attempt=0;++serial;return true;
  }
  // A rejected press requires another release, including a full/empty gun.
  if(phase==Phase::Idle)released=false;
  if(phase==Phase::Pending&&now>=inserted&&now-inserted>1500)phase=Phase::Carrying;
  return false;
 }
 void contact(bool inside,uint64_t now){
  // Renew an existing insertion only while the tracked connector still touches.
  if(phase==Phase::Pending&&inside&&now>=inserted&&now-inserted<=1500){inserted=now;return;}
  if(phase!=Phase::Carrying)return;
  if(!inside)outside=true;
  else if(outside){phase=Phase::Pending;inserted=now;attempt=0;outside=false;}
 }
 bool dispatch(uint64_t now,bool firing,bool canReload){
  if(phase!=Phase::Pending||now<inserted||now-inserted>1500||firing||!canReload||
     (attempt&&now-attempt<150))return false;
  attempt=now;return true;
 }
 void accepted(bool yes){if(yes&&phase==Phase::Pending)phase=Phase::Spent;}
};
}

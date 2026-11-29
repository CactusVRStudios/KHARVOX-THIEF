#pragma once
#include "weapon_startup.hpp"
namespace thief {
inline bool fastSwitchLoadout(const WeaponStartupSample& s,int current){
 return s.known&&(current==-1||current==0||current==1)&&
  (s.mode==0||((s.mode==2||s.mode==4)&&s.equipped()));
}
// A request must still refer to exactly the inventory object validated by the
// native dispatcher. No stale address, NPC, special slot or native animation.
inline bool fastSwitchCommit(NativeObjectIdentity owner,NativeObjectIdentity liveOwner,
 NativeObjectIdentity target,NativeObjectIdentity liveTarget,int requested,int nativeSlot,
 const WeaponStartupSample& loadout,int current){
 return owner.valid()&&owner==liveOwner&&target.valid()&&target==liveTarget&&
  requested>=0&&requested<=1&&requested==nativeSlot&&requested!=current&&
  fastSwitchLoadout(loadout,current);
}
}

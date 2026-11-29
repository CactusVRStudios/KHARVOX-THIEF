#pragma once
#include "native_identity.hpp"
namespace thief {
// The game's normal shell request selects a weapon-defined batch size. A
// manual stroke owns just the next request on this exact native lifetime.
// Other actors, weapons, normal firing and expired requests stay untouched.
struct CockingShellTicket {
 NativeObjectIdentity weapon;uint64_t tick{};bool pending{};
 void request(NativeObjectIdentity id,uint64_t now){weapon=id;tick=now;pending=id.valid();}
 bool take(NativeObjectIdentity id,uint64_t now){
  if(!pending)return false;
  if(now<tick||now-tick>250){pending=false;return false;}
  if(id!=weapon)return false;
  pending=false;return true;
 }
};
}

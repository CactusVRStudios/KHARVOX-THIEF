#pragma once
#include "native_identity.hpp"
#include <cstdint>
#include <algorithm>
#include <vector>
namespace thief {
inline constexpr uint32_t hideMagazineEvent=0xca94f99b,showMagazineEvent=0xea149113;
// Only the weapon simulation thread owns this state. A pre-existing native
// hide belongs to the game; release only visibility changed by this owner.
struct ManualMagazineVisibility {
 struct Entry {NativeObjectIdentity weapon,owner;};
 std::vector<Entry> pending;
 template<class Inspect,class Send,class Retired> void update(NativeObjectIdentity next,NativeObjectIdentity actor,bool hide,Inspect inspect,Send send,Retired retired){
  bool tracked=false;
  std::erase_if(pending,[&](const Entry& e){
   if(hide&&e.weapon==next&&e.owner==actor){tracked=true;return false;}
   unsigned char flags{};
   if(!inspect(e.weapon,e.owner,flags))return retired(e.weapon)||retired(e.owner);
   return !(flags&2)||send(e.weapon,showMagazineEvent);
  });
  if(!hide||!next.valid()||!actor.valid())return;
  unsigned char flags{};if(!inspect(next,actor,flags))return;
  if(!(flags&2)&&send(next,hideMagazineEvent)&&!tracked)pending.push_back({next,actor});
 }
};
}

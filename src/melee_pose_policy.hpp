#pragma once
#include "native_identity.hpp"
#include "gameplay_context.hpp"

namespace thief {
constexpr bool physicalMeleeStartState(std::string_view state){
 return freeGroundPlayerState(state)||state==".?AVCrouch@Player@@"||state==".?AVCover@Player@@";
}
// Presentation intent only. The native melee action still owns selection,
// animation events, hit timing, enemy response and actor displacement.
class PhysicalMeleePose {
 NativeInputIdentity owner;uint64_t session{},epoch{},updated{},requested{},entered{};
 bool pending{},active{};
public:
 void update(NativeInputIdentity who,uint64_t xrSession,uint64_t bindings,std::string_view state,
             bool eligible,bool fired,uint64_t now){
  if(owner!=who||session!=xrSession||epoch!=bindings||now<updated){
   *this={};owner=who;session=xrSession;epoch=bindings;
  }
  const bool melee=state==".?AVMelee@Player@@",ground=physicalMeleeStartState(state);
  if(!eligible||!who.actor.valid()||(!melee&&!ground)){
   pending=active=false;requested=entered=0;updated=now;return;
  }
  // A native return to locomotion ends this attack. A new swing may start
  // another, but holding grips never extends the visual override by itself.
  if(active&&!melee){active=pending=false;requested=entered=0;}
  if(pending&&(now<requested||now-requested>350))pending=false;
  if(active&&(now<entered||now-entered>1500))active=false;
  if(fired&&(ground||active)){requested=now;pending=!active;if(active)entered=now;}
  if(melee&&pending){pending=false;active=true;entered=now;}
  updated=now;
 }
 bool allows(NativeInputIdentity who,uint64_t xrSession,uint64_t bindings,std::string_view state,uint64_t now)const{
  if(!who.actor.valid()||owner!=who||session!=xrSession||epoch!=bindings||!updated||now<updated||now-updated>150||state!=".?AVMelee@Player@@")return false;
  // Animation can observe the state transition before the next input poll.
  return (active&&now>=entered&&now-entered<=1500)||(pending&&now>=requested&&now-requested<=350);
 }
};
}

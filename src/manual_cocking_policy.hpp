#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "native_identity.hpp"
#include "two_hand.hpp"
namespace thief {
inline constexpr float cockingCaptureMetres=twohand::gripReachMetres;
inline bool sideTabOwnsStroke(bool owned,bool available,bool needsChamber,bool armed,float trigger,float fire,float distance){
 if(!available||!std::isfinite(trigger)||trigger<.1f)return false;
 return owned||(needsChamber&&armed&&fire<=.1f&&distance>=0&&distance<=.065f);
}
struct CockingShoulderTransfer {
 NativeInputIdentity owner;uint64_t session{},epoch{};bool active{};
 bool update(NativeInputIdentity next,uint64_t nextSession,uint64_t nextEpoch,bool valid,bool grip,bool drawPressed){
  if(owner!=next||session!=nextSession||epoch!=nextEpoch){active=false;owner=next;session=nextSession;epoch=nextEpoch;}
  if(!valid||!grip)active=false;
  else if(drawPressed)active=true;
  return active;
 }
};
// Pose samples propose travel; only a successful, exact hand contact commits
// it. Native effects are delivered separately on the weapon simulation thread.
struct CockingStroke {
 float travel{};bool back{},full{};
 enum Event : unsigned {Back=1,Eject=2,Close=4};
 unsigned commit(float next){
  if(!std::isfinite(next))return 0;
  travel=std::clamp(next,0.f,1.f);unsigned events{};
  if(travel>=.15f&&!back){back=true;events|=Back;}
  if(travel>=.92f&&!full){full=true;events|=Eject;}
  if(travel<=.02f){if(back)events|=Close;back=full=false;}
  return events;
 }
};
struct CockingClosure {
 bool pending{},closed{},equipPending{true};
 void adoptEquipped(int clip,bool nativeReady,bool needsChamber){
  if(!equipPending)return;equipPending=false;
  // Cosmetic rest adoption only; never marks a round ready or bypasses the
  // required manual chambering after an empty reload.
  if(!pending&&clip>0&&nativeReady&&!needsChamber)closed=true;
 }
 void rear(){pending=true;}
 void finish(bool loaded){pending=false;closed=loaded;}
 void nativeShot(){pending=closed=equipPending=false;}
};
struct CockingButtons {
 enum class TriggerRoute {None,Bolt,Rope,Blocked,Approach};
 TriggerRoute route{TriggerRoute::None};bool attempted{};
 bool rightWas{},leftWas{},rightArmed{},leftArmed{},pending{},used{},capture{},held{},returning{},leftTail{},fireTail{};
 uint64_t captureAt{};
 struct Result {
  bool suppressGrip{},interact{},suppressLeft{},suppressFire{};
  // LT also carries GENERATED support aim. The physical cocking/rope veto
  // cannot erase that independent left-grip intent after the XInput merge.
  uint8_t leftTrigger(uint8_t merged,uint8_t supportAim)const{return suppressLeft?supportAim:merged;}
 };
 void cancel(){
  // An IK failure can happen while input remains fresh. Keep release tails
  // so cancelling the visual grip cannot turn preheld triggers into actions.
  const bool left=leftTail||reserved(),fire=fireTail||reserved();
  *this={};leftTail=left;fireTail=fire;
 }
 void suspendAttachment(bool keepRequest=false){
  const bool request=capture;
  leftTail=leftTail||reserved();fireTail=fireTail||reserved();
  capture=held=returning=false;
  capture=keepRequest&&request;
 }
 void yieldToSupport(){
  // The spring may finish visually, but never keeps ownership of the hand.
  if(capture||held){used=true;leftTail=true;attempted=true;}
  if(held)returning=true;
  capture=held=false;
 }
 Result update(bool valid,bool nearby,bool right,float trigger,bool fire,uint64_t now,bool shoulderConsumed=false,bool support=false,bool canApproach=false){
  Result out;
  if(!valid){cancel();return out;}
  const bool left=std::isfinite(trigger)&&trigger>=(leftWas?.35f:.55f);
  if(!right)rightArmed=true;
  if(trigger<.1f){leftArmed=true;leftTail=false;route=TriggerRoute::None;attempted=false;}
  if(!fire)fireTail=false;
  if(right&&!rightWas&&rightArmed){pending=true;used=false;rightArmed=false;}
  // A shoulder draw must not also become a reload on right-grip release.
  if(shoulderConsumed&&right){pending=true;used=true;rightArmed=false;}
  // Select before the native rope threshold and keep that choice until full
  // release. Passing the weapon while already throwing a rope cannot grab
  // the bolt; pulling an acquired bolt away cannot start throwing a rope.
  if(std::isfinite(trigger)&&trigger>=.1f&&route==TriggerRoute::None){
   route=!leftArmed||returning?TriggerRoute::Blocked:
    nearby?(support||fire?TriggerRoute::Blocked:TriggerRoute::Bolt):(canApproach&&!fire&&!support?TriggerRoute::Approach:TriggerRoute::Rope);
   leftArmed=false;
  }
  if(route==TriggerRoute::Approach){
   if(support||fire)route=TriggerRoute::Blocked;
   else if(nearby)route=TriggerRoute::Bolt;
  }
  if(route==TriggerRoute::Bolt){leftTail=true;if(right)used=true;}
  if(!support&&route==TriggerRoute::Bolt&&left&&!attempted&&!returning){capture=true;captureAt=now;attempted=true;used=true;}
  if(support&&route==TriggerRoute::Bolt)attempted=true;
  if(support)yieldToSupport();
  // Acquisition stays requested while LT is held. Geometry/IK readiness and
  // actual surface contact gate attachment, not a single 150ms button window.
  if(capture&&(!left||now<captureAt))capture=false;
  if(held&&!left){held=false;returning=true;}
  if(!right&&rightWas){out.interact=pending&&!used;pending=false;}
  out.suppressGrip=pending||rightWas||used||held||returning;
  out.suppressLeft=route==TriggerRoute::Approach||route==TriggerRoute::Bolt||route==TriggerRoute::Blocked||leftTail||capture||held||returning;
  if(capture||held||returning)fireTail=fireTail||fire;
  out.suppressFire=capture||held||returning||fireTail;
  rightWas=right;leftWas=left;
  if(!right&&!left&&!held&&!returning)used=false;
  return out;
 }
 bool animating()const{return capture||held||returning;}
 bool reserved()const{return capture||held;}
};
}

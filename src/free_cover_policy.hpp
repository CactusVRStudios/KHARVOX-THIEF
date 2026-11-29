#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include "native_identity.hpp"
namespace thief {
// Deliberate allowlist: never reinterpret a ledge drop, rope action, swim
// descent, vault, QTE or an already attached cover action as free crouching.
constexpr bool freeCoverGroundState(std::string_view s){
 return s==".?AVMove@Player@@"||s==".?AVGunMove@Player@@"||s==".?AVCrouch@Player@@";
}
constexpr bool crouchCinemaHandoff(std::string_view s){
 return s==".?AVScript@Player@@"||s==".?AVEntry@Player@@";
}
// One native accepted trigger ticket can enqueue at most one shot. An
// already queued native shot spends the ticket too, avoiding duplication
// if the dispatcher is called again after draining that queue.
// owner/weapon are native handle nodes, never the movable object addresses.
struct FreeCrouchShot {
 uint64_t owner{},weapon{},stamp{};uint32_t generation{},weaponGeneration{};
 bool take(uint64_t who,uint32_t gen,uint64_t gun,uint32_t gunGen,uint64_t ticket,bool accepted,int queued){
  if(owner!=who||generation!=gen||weapon!=gun||weaponGeneration!=gunGen){
   owner=who;generation=gen;weapon=gun;weaponGeneration=gunGen;stamp=0;
  }
  if(!who||!gun||!ticket||!accepted||stamp==ticket||queued<0||queued>1)return false;
  stamp=ticket;return queued==0;
 }
};
enum class FreeCrouchAimCommand {None,Start,Stop};
// Only the extra aim request created in our own crouch is ours to release.
// Never start over reload/equip or borrow an NPC/previous avatar's request.
struct FreeCrouchAim {
 uint64_t owner{};uint32_t generation{};bool initiated{};
 FreeCrouchAimCommand update(uint64_t who,uint32_t gen,uint64_t weaponController,
   bool owned,bool ready,bool want,unsigned mode,bool nativeAim){
  if(owner!=who||generation!=gen){
   *this={who,gen,false};
  }
  // This controller is a currently validated component of the actor, not
  // an independently stable process handle. Relocation cannot cancel aim.
  if(!owned||!who||!weaponController){initiated=false;return FreeCrouchAimCommand::None;}
  if(ready&&want&&(mode==2||mode==4)&&!nativeAim){initiated=true;return FreeCrouchAimCommand::Start;}
  if(initiated&&!want&&nativeAim&&(mode==2||mode==3||mode==4)){
   initiated=false;return FreeCrouchAimCommand::Stop;
  }
  if(!nativeAim&&!want)initiated=false;
  return FreeCrouchAimCommand::None;
 }
 bool exit(uint64_t who,uint32_t gen,uint64_t weaponController,bool nativeAim,unsigned mode){
  if(owner!=who||generation!=gen||!weaponController)return false;
  const bool stop=initiated&&nativeAim&&(mode==2||mode==3||mode==4);
  initiated=false;return stop;
 }
};
struct FreeCrouchClearance {
 bool forced{},probeComplete{},probeBlocked{},collisionProbe{};
 uint32_t collisionFlags{};
 bool profileCrouchEnabled{};
 constexpr bool collisionLow()const{return collisionProbe&&(collisionFlags&(1u<<15));}
 constexpr bool low()const{
  // The native enter/leave predicates consult the collision flag only in
  // crouch-enabled profiles. It can remain set on open ground after a crawl.
  // Forced passages still use it for the native handoff while sweeps run.
  return (probeComplete&&probeBlocked)||((profileCrouchEnabled||forced)&&collisionLow());
 }
 // A successful overhead probe permits standing, but never requests it.
 // Only the local manual crouch uses this rule; scripted requests stay native.
 constexpr bool leave(bool want)const{return !forced&&!low()&&!want;}
};
struct CrouchHeadroom {
 NativeObjectIdentity owner;bool blocked{},nativePassage{};
 bool update(NativeObjectIdentity who,std::string_view state,bool valid,const FreeCrouchClearance& probe){
  const bool ground=freeCoverGroundState(state);
  if(owner!=who||!ground||!who.valid())nativePassage=false;
  if(owner!=who||(!ground&&!crouchCinemaHandoff(state))){owner=who;blocked=false;}
  // Script/Entry clear the native probe while a cinematic runs. Retain only
  // the environmental constraint, not input, and never apply it to the film.
  if(!ground||!who.valid())return false;
  if(valid){
   // At the crawl entrance the game lowers the actor in Move and disables
   // ordinary Crouch. Give that profile its original action and movement
   // selection once both native ceiling tests agree. Keep it across an
   // outstanding sweep, but never carry input ownership across a traversal.
   if(!probe.forced||probe.profileCrouchEnabled)nativePassage=false;
   else if(probe.probeComplete&&probe.probeBlocked&&probe.collisionLow())nativePassage=true;
   else if(probe.probeComplete&&!probe.low())nativePassage=false;
   if(probe.forced||probe.low())blocked=true;
   else if(probe.probeComplete)blocked=false;
  }
  // An outstanding probe is not evidence that a previously blocked ceiling
  // disappeared. A completed clear probe, another traversal or a new actor
  // releases it. Move immediately after a film is NOT proof of clear space.
  return blocked;
 }
};
// Crouch::Update dispatches its ordinary strafe locomotion only for request1
// (ceec30 -> cef360). Blocking Crouch::Exit while returning request0 leaves
// the actor low but skips movement. Environmental crouch must own BOTH gates.
constexpr int crouchLocomotionRequest(int native,bool manual,bool blocked){
 return native<0||native>1?native:(manual||blocked?1:0);
}
struct CrouchCeilingEye {
 float depth{};
 float update(bool blocked,bool crouch,float measured){
  if(!blocked){depth=0;return measured;}
  if(crouch&&std::isfinite(measured)&&measured>0)depth=std::max(depth,measured);
  // Keep the last fitted eye through the short native Move handoff. Do not
  // invent a fixed adult height, or carry it into an unrelated avatar.
  return std::max(measured,depth);
 }
};
struct CrouchViewHeight {float height{},base{},physical{};};
// Extra camera travel relative to the current body posture, in physical metres.
// Raw HMD height still feeds crouch intent; never clamp the tracking sample.
inline float boundedHeadHeightOffset(float offset,float scale=1.f){
 return std::clamp(offset,-.05f*scale,.15f*scale);
}
inline CrouchViewHeight crouchViewHeight(float reference,float physical,float depth,bool button,bool blocked,float minimum,float scale=1.f){
 const float nativeDepth=button||blocked?depth:0.f;
 // Even physical crouching has a lowered body. Bound the remaining head
 // displacement around THAT posture, not around the standing calibration.
 const float base=std::max(minimum,reference-depth);
 float height=std::max(minimum,reference+std::max(0.f,physical)-std::max(-std::min(0.f,physical),nativeDepth));
 height=std::max(minimum,base+boundedHeadHeightOffset(height-base,scale));
 if(blocked)height=std::min(height,base);
 return {height,base,height-base};
}
// The object at handle+8 can relocate while the native actor stays alive.
// Persist the handle node + generation, never that moving object address.
using FreeCrouchActor=NativeObjectIdentity;
struct FreeCrouchSource {
 FreeCrouchActor actor;uint64_t session{},epoch{},recenter{};
 bool operator==(const FreeCrouchSource&)const=default;
};
// A checkpoint can restore an attached Cover/Crouch without passing through
// either entry predicate. Observe a new actor/life before consuming ordinary
// ground, then let the native cover Exit finish before requesting Crouch.
struct LoadedCoverRecovery {
 enum class Phase {Watching,Cover,Ground,Complete};
 NativeObjectIdentity owner;Phase phase{};uint64_t firstGroundAt{},at{};bool exitReady{};
 void observe(NativeObjectIdentity who,std::string_view state,bool newLife,bool gameplay,
   bool ready,bool freeMode,bool ground,bool settled,uint64_t now){
  if(owner!=who||newLife||!who.valid()){*this={};owner=who;}
  exitReady=false;
  if(!who.valid()||!gameplay||!ready)return;
  at=now;
  if(phase==Phase::Complete)return;
  if(state==".?AVEntry@Player@@"||state==".?AVScript@Player@@"){
   // Entry/script may precede the first restored state, but cannot carry an
   // already requested exit into another authored action.
   if(phase!=Phase::Watching)phase=Phase::Complete;
   return;
  }
  if(!freeMode){phase=Phase::Complete;return;}
  if(state==".?AVCover@Player@@"&&phase!=Phase::Ground){
   phase=Phase::Cover;exitReady=settled;return;
  }
  if(ground){
   if(phase==Phase::Cover||state==".?AVCrouch@Player@@")phase=Phase::Ground;
   if(!firstGroundAt)firstGroundAt=now;
   // Restores may briefly expose Move before installing their Cover state.
   if(phase==Phase::Watching&&now>=firstGroundAt&&now-firstGroundAt>=1000)phase=Phase::Complete;
  }else phase=Phase::Complete; // climbing, ropes, swimming, combat scripts
 }
 bool exit(NativeObjectIdentity who,uint64_t now)const{
  return owner==who&&who.valid()&&phase==Phase::Cover&&exitReady&&at&&now>=at&&now-at<=150;
 }
 bool adopt(NativeObjectIdentity who,bool ready){
  if(owner!=who||!who.valid()||phase!=Phase::Ground||!ready)return false;
  phase=Phase::Complete;return true;
 }
};
struct FreeCrouchIntent {
 FreeCrouchSource source;
 bool physical{},button{},releaseRequired{},buttonWasDown{},jumpWasDown{},jumpReleaseRequired{};
 bool restored{},restoredHeld{},evade{};
 uint64_t jumpUntil{},queuedJumpUntil{},jumpPulseUntil{};
 uint64_t physicalAt{},buttonAt{};
 static constexpr uint64_t sampleGrace=250;
 void reset(bool held=false){const auto identity=source;*this={};source=identity;releaseRequired=buttonWasDown=held;}
 bool bind(const FreeCrouchSource& next,bool held){
  if(source==next)return false;
  // Restored posture belongs to this native life, not an XR action binding.
  // Reconnecting controllers in pause must not silently stand the player.
  // Input edges/toggles still reset, and a held old button cannot spend a
  // release in the new binding. A different actor/generation clears both.
  const bool keep=restored&&source.actor.valid()&&source.actor==next.actor;
  reset(held);source=next;if(keep)restore(false);return true;
 }
 void restore(bool held){restored=true;restoredHeld=held;}
 // Use the mapped movement axes before roomscale and head-relative rotation.
 // Radial magnitude also accepts a full diagonal on a circular thumbstick.
 static constexpr bool fullEvadeStick(int16_t x,int16_t y){
  constexpr int64_t threshold=26214; // 80% of the usable stick travel
  return int64_t(x)*x+int64_t(y)*y>=threshold*threshold;
 }
 bool update(bool eligible,bool held,bool jump,float drop,uint64_t now,bool toggle=false,bool buttonValid=true,bool blocked=false,bool retainRestore=false,bool fullStick=false){
  if(!eligible){
   const bool keep=retainRestore&&restored,wasHeld=restoredHeld;
   reset(held||(!buttonValid&&buttonWasDown));
   if(keep)restore(wasHeld);
   return false;
  }
  if(blocked){
   // The ceiling owns posture here. Neither Hold nor Toggle may turn it off
   // or queue a hidden toggle for the tunnel exit. A held exit needs release
   // before it can become a new manual crouch; physical crouching stays real.
   restored=restoredHeld=evade=false;button=false;releaseRequired=held||(!buttonValid&&buttonWasDown);
   buttonWasDown=releaseRequired;
   if(buttonValid)buttonAt=now;
  }else if(buttonValid){
   buttonAt=now;
   if(!held){releaseRequired=false;evade=false;}
   const bool pressed=held&&!buttonWasDown;buttonWasDown=held;
   if(pressed&&!releaseRequired&&fullStick&&!jump)evade=true;
   if(evade){
    // Keep this physical press assigned through stick drift and release
    // a toggled stance so the native ground action can run.
    button=restored=restoredHeld=false;
   }else{
    const bool standRestored=restored&&toggle&&pressed&&!releaseRequired;
    if(restored){
     if(held&&!releaseRequired)restoredHeld=true;
     if(standRestored||(!toggle&&restoredHeld&&!held))restored=restoredHeld=false;
    }
    if(toggle){if(standRestored)button=false;else if(pressed&&!releaseRequired)button=!button;}
    else button=held&&!releaseRequired;
   }
  }else if(!buttonAt||now<buttonAt||now-buttonAt>sampleGrace){
   // An inactive action is unknown, not a release/rising edge. Brief gaps
   // retain the last state; a prolonged gap requires a real release again.
   button=evade=false;releaseRequired=true;buttonWasDown=true;
  }
  // Metres, independent of world scale; hysteresis prevents stance chatter.
  // Missing head height must not cancel a separately valid digital hold.
  if(std::isfinite(drop)){physicalAt=now;physical=drop>=(physical?.12f:.22f);}
  else if(!physicalAt||now<physicalAt||now-physicalAt>sampleGrace)physical=false;
  if(jump){jumpUntil=now+250;restored=restoredHeld=evade=false;button=false;releaseRequired=held||(!buttonValid&&buttonWasDown);}
  return now>=jumpUntil&&now>=queuedJumpUntil&&(physical||button||restored);
 }
 bool routeJump(bool eligible,bool ownedCrouch,bool jump,uint64_t now,bool blocked=false){
  const bool pressed=jump&&!jumpWasDown;jumpWasDown=jump;
  if(!eligible){queuedJumpUntil=jumpPulseUntil=0;jumpReleaseRequired=false;return jump;}
  if(blocked){
   // No stand/jump ticket can escape the ceiling constraint and fire later
   // at the tunnel mouth. Attached climbing/rope actions bypass this branch.
   queuedJumpUntil=jumpPulseUntil=0;jumpReleaseRequired=jump;return false;
  }
  if(jumpReleaseRequired){if(jump)return false;jumpReleaseRequired=false;}
  if(ownedCrouch&&pressed)queuedJumpUntil=now+750;
  if(ownedCrouch&&now<queuedJumpUntil)return false;
  if(!ownedCrouch&&now<queuedJumpUntil){
   queuedJumpUntil=0;jumpPulseUntil=now+80;jumpUntil=now+250;
  }
  // Keep a fresh jump edge for the native Move update after standing. No
  // repeated jump, no state teleport, no modification while on a ledge/rope.
  return jump||now<jumpPulseUntil;
 }
};
}

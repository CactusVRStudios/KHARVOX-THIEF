#pragma once
#include "locomotion/locomotion_policy.hpp"
#include "common/vector.hpp"
#include "common/quat.hpp"
#include <string_view>

namespace thief {
constexpr bool airborneCameraState(std::string_view state){
 return state==".?AVJump@Player@@"||state==".?AVFall@Player@@"||state==".?AVFallingGrab@Player@@";
}
// Blend only the difference between camera anchor policies on takeoff/catch/
// landing. The current frame's root/head trajectory is never low-pass filtered.
// In particular a centered ledge view and a translated airborne head must not
// snap between two different XZ/height offsets when the state changes.
struct ActionViewTransition {
 circlevr::Vec3 previous{},root{},correction{};uint64_t last{};bool initialized{},action{};
 circlevr::Quat carrier{0,0,0,1};bool carried{};
 circlevr::Vec3 update(circlevr::Vec3 target,circlevr::Vec3 currentRoot,bool active,uint64_t now,
                      circlevr::Quat currentCarrier={0,0,0,1},bool carry=false){
  const bool continuous=initialized&&now>=last&&now-last<=150&&circlevr::length(currentRoot-root)<3.f;
  const float dt=continuous?std::min(float(now-last)*.001f,.05f):0;
  // A traversal's pose-policy offset belongs to the body, not the room. A
  // pole reversal can turn the body while the short Edge/Swing blend is still
  // active; leaving that offset in world space moves the eye behind the neck.
  const auto turn=carry&&carried?currentCarrier*circlevr::conjugate(carrier):circlevr::Quat{0,0,0,1};
  if(!continuous)correction={};
  else if(active!=action)correction=currentRoot+circlevr::rotate(turn,previous-root)-target;
  else correction=circlevr::rotate(turn,correction)*std::exp(-dt/.09f);
  carrier=currentCarrier;carried=carry;
  action=active;root=currentRoot;last=now;initialized=true;
  previous=target+correction;return previous;
 }
};
// Following a native body reversal must not feed its automatic camera yaw
// back into the same held, gaze-directed stick command. New gestures start
// from the updated view; physical/right-stick look remains immediate.
struct TraversalInputYaw {
 float applied{},baseline{};bool moving{};
 void reset(){*this={};}
 void advance(float delta){applied=circle::motor::locomotion::wrap(applied+delta);}
 float correction(float magnitude){
  const bool active=std::isfinite(magnitude)&&magnitude>(moving?.08f:.12f);
  if(!moving||!active)baseline=applied;
  moving=active;
  return active?circle::motor::locomotion::wrap(applied-baseline):0;
 }
};
// EdgeClimbUp hands back to Move before its landing/root animation finishes.
// Preserve that short native continuation: immediate-stop/body-heading/IK
// overrides would otherwise cancel the last step onto the platform. This is
// a bounded transition allowance, not a relaxation of ordinary walking stop.
struct MantleHandoff {
 bool pulling{};float remaining{};uint64_t last{};
 bool active()const{return remaining>0;}
 void pause(){last=0;}
 void update(std::string_view state,uint64_t now){
  const float dt=last&&now>=last?std::min(float(now-last)*.001f,.05f):0;last=now;
  const bool climb=state==".?AVEdgeClimbUp@Player@@";
  const bool walk=state==".?AVMove@Player@@"||state==".?AVGunMove@Player@@";
  if(climb)remaining=0;
  else if(walk&&pulling)remaining=.65f;
  else if(walk)remaining=std::max(0.f,remaining-dt);
  else remaining=0;
  pulling=climb;
 }
};
constexpr bool hangingCameraState(std::string_view state){
 return state==".?AVEdge@Player@@"||state==".?AVOverHeadSwing@Player@@"||
  state==".?AVWallRope@Player@@"||state==".?AVFreeRope@Player@@"||
  state==".?AVWallShimmy@Player@@"||state==".?AVStiffVine@Player@@"||state==".?AVPerch@Player@@"||state==".?AVEdgeAimNew@Player@@";
}
// Like the settled driver anchor, stabilize only a body-relative head offset.
// The caller applies current actor translation every frame, including jumps
// and swinging. Let the initial catch finish, then average a short window.
// Flight/pull-up explicitly releases the lock, without a world-space freeze.
// Head animation alone must never unlock it: live Edge animations moved the
// offset by 20-40cm and repeatedly defeated the previous magnitude threshold.
struct TraversalEyeAnchor {
 circlevr::Vec3 position{},sum{};float weight{};
 uint64_t attachment{},skeleton{},lastAt{},settleAt{};
 bool initialized{},locked{},hanging{};
 void update(circlevr::Vec3 target,bool valid,bool hold,uint64_t parent,uint64_t sk,uint64_t now,bool immediate=false,uint64_t settleDelay=500){
  if(attachment!=parent||skeleton!=sk){*this={};attachment=parent;skeleton=sk;}
  const bool continuous=lastAt&&now>=lastAt&&now-lastAt<=150;
  const float dt=continuous?std::min(float(now-lastAt)*.001f,.05f):0;
  lastAt=now;
  if(hold!=hanging){locked=false;settleAt=0;sum={};weight=0;hanging=hold;}
  valid=valid&&std::isfinite(target.x)&&std::isfinite(target.y)&&std::isfinite(target.z)&&circlevr::length(target)<3.5f;
  if(!valid){if(!locked){settleAt=0;sum={};weight=0;}return;}
  if(locked)return;
  position=!initialized||immediate?target:position+(target-position)*(1.f-std::exp(-dt/(hold?.08f:.035f)));
  initialized=true;
  if(!hold)return;
  if(!settleAt||!continuous){settleAt=now;sum={};weight=0;}
  const auto elapsed=now-settleAt;
  // Ledge catches compress and extend the torso after wrists attach. Their
  // caller uses a longer recovery window; swim/cover keep the original timing.
  if(elapsed>=settleDelay&&dt>0){sum=sum+target*dt;weight+=dt;}
  if(elapsed>=settleDelay+350&&weight>.15f){position=sum*(1.f/weight);locked=true;}
 }
};
// Idle Edge animation moves the actor's origin as well as its head (measured
// 12-14cm, with stationary contacts). Hold only the camera origin relative to
// the physical contact. Input/flight releases it; native translation always
// applies immediately, with only the old visual correction easing away.
struct TraversalGripGate {
 uint64_t since{},last{};
 bool update(bool attached,bool neutral,uint64_t now){
  if(!attached||!neutral||now<last||now-last>150)since=0;
  last=now;if(!attached||!neutral)return false;
  if(!since)since=now;
  return now-since>=200;
 }
};
struct TraversalContactAnchor {
 circlevr::Vec3 offset{},correction{};
 circlevr::Vec3 previousRelative{};
 uint64_t attachment{},lastAt{},relockAfter{};bool locked{},relativeKnown{};
 circlevr::Vec3 update(circlevr::Vec3 root,circlevr::Vec3 contact,circlevr::Quat rotation,
                      bool hold,uint64_t key,uint64_t now){
  const float dt=lastAt&&now>=lastAt?std::min(float(now-lastAt)*.001f,.05f):0;
  lastAt=now;
  // A native contact cache can jump to the NEXT ledge in the same Edge
  // state. Never add that destination jump to the view. Root-relative
  // comparison allows a genuine moving platform to carry both together.
  if(hold){
   const auto relative=circlevr::rotate(circlevr::conjugate(rotation),contact-root);
   if(relativeKnown&&attachment==key&&circlevr::length(relative-previousRelative)>.35f){locked=false;relockAfter=now+200;}
   previousRelative=relative;relativeKnown=true;
   if(now<relockAfter)hold=false;
  }else relativeKnown=false;
  if(hold){
   if(!locked||attachment!=key){
    offset=circlevr::rotate(circlevr::conjugate(rotation),root+correction-contact);
    attachment=key;locked=true;
   }
   correction=contact+circlevr::rotate(rotation,offset)-root;
  }else{
   locked=false;correction=correction*std::exp(-dt/.08f);
  }
  return root+correction;
 }
};
// Native traversal owns the body heading; only its yaw is admitted to the
// view. Return incremental yaw so later mouse/HMD/stick look stays additive.
// Shared by the verified ledge, rope and slide Player states.
struct TraversalViewYaw {
 bool active{},bodyKnown{};
 float previousBody{},remaining{},bodyStep{},lookCredit{};
 uint64_t last{};
 void pause(){last=0;bodyKnown=false;}
 void reset(){*this={};}
 // A ledge launch starts from the player's chosen view, not the OLD wall
 // facing. Keep previousBody so even a turn on the first flight frame is seen.
 void beginFlight(){remaining=0;}
 float update(bool enabled,bool valid,float bodyYaw,float viewYaw,uint64_t now,bool followBody=true,float seconds=.16f,float rate=360.f,bool anticipateLook=false){
  namespace p=circle::motor::locomotion;
  bodyStep=lookCredit=0;
  if(!enabled){reset();return 0;}
  if(!valid||!std::isfinite(bodyYaw)||!std::isfinite(viewYaw)){pause();return 0;}
  if(!active){active=true;remaining=anticipateLook?0:p::wrap(bodyYaw-viewYaw);}
  else if(bodyKnown&&followBody){
   bodyStep=p::wrap(bodyYaw-previousBody);
   if(anticipateLook){
    float looked=p::wrap(viewYaw+remaining-previousBody);
    // Facing the opposite ledge can straddle +/-180. The native animation
    // may turn either way around: use its arc, rather than reapplying a half
    // turn because the user's look chose the other side of the angle wrap.
    if(std::abs(looked)>90.f&&looked*bodyStep<0)
     looked-=std::copysign(360.f,looked);
    if(looked*bodyStep>0)lookCredit=std::copysign(std::min(std::abs(looked),std::abs(bodyStep)),bodyStep);
   }
   remaining=p::wrap(remaining+bodyStep-lookCredit);
  }
  previousBody=bodyYaw;bodyKnown=true;
  const float dt=last&&now>=last?std::min(float(now-last)*.001f,.05f):0;
  last=now;
  // Frame-rate-independent easing, with a bounded speed for a 180-degree
  // ledge catch. This never copies authored pitch, roll or camera orbit.
  const float delta=std::clamp(remaining*(1.f-std::exp(-dt/std::max(seconds,.01f))),-rate*dt,rate*dt);
  remaining=p::wrap(remaining-delta);return delta;
 }
};
// Swim steering is view-relative, unlike the constrained rope motor. Follow
// body turns with the same easing without steering again from that correction.
struct SwimViewYaw {
 TraversalViewYaw follow;
 bool bodyKnown{},moving{};float previousBody{},carrierYaw{},automaticYaw{},inputBaseline{};
 void reset(){*this={};}
 void pause(){follow.pause();bodyKnown=false;moving=false;inputBaseline=automaticYaw;}
 float update(bool enabled,bool valid,float bodyYaw,float viewYaw,uint64_t now,float seconds=.16f,float rate=360.f){
  namespace p=circle::motor::locomotion;
  if(!enabled){reset();return 0;}
  if(!valid||!std::isfinite(bodyYaw)||!std::isfinite(viewYaw)){pause();return 0;}
  if(!bodyKnown){
   previousBody=bodyYaw;carrierYaw=follow.active?carrierYaw:bodyYaw;bodyKnown=true;
   return follow.update(true,true,carrierYaw,viewYaw,now,true,seconds,rate);
  }
  float delta=p::wrap(bodyYaw-previousBody);
  // If the player already looked/turned there, allow the body to catch up
  // without applying the same rotation a second time to the view.
  const float alreadyLooked=p::wrap(viewYaw+follow.remaining-previousBody);
  if(delta*alreadyLooked>0)delta-=std::copysign(std::min(std::abs(delta),std::abs(alreadyLooked)),delta);
  previousBody=bodyYaw;carrierYaw=p::wrap(carrierYaw+delta);
  const float applied=follow.update(true,true,carrierYaw,viewYaw,now,true,seconds,rate);
  automaticYaw=p::wrap(automaticYaw+applied);return applied;
 }
 float inputCorrection(float magnitude){
  const bool active=std::isfinite(magnitude)&&magnitude>(moving?.08f:.12f);
  if(!moving||!active)inputBaseline=automaticYaw;
  moving=active;
  return active?circle::motor::locomotion::wrap(automaticYaw-inputBaseline):0;
 }
};
}

#pragma once
#include "climb_input.hpp"
#include "motion_mapping.hpp"

namespace thief {
// Reserve rope deployment while the right hand retains an equipped firearm.
// A missed left-trigger rack must not become LB, including on grip release.
// This is only a button filter; tracking/trigger input still reaches cocking.
struct WeaponRopeInput {
 NativeObjectIdentity owner;uint64_t session{},epoch{};bool releaseLeft{};
 bool update(bool enabled,bool weaponHeld,NativeObjectIdentity actor,
             const hands::Snapshot& sample,const MotionMappingOptions& options,uint64_t now){
  if(owner!=actor||session!=sample.session||epoch!=sample.bindingsEpoch){
   *this={};owner=actor;session=sample.session;epoch=sample.bindingsEpoch;
  }
  if(!enabled||!actor.valid()||!sample.focused||!sample.tick||now<sample.tick||now-sample.tick>100){*this={};return false;}
  const auto& right=sample.hands[1];const auto& left=sample.hands[0];
  const float pressure=right.profile==hands::Profile::Index?right.squeezeForce:right.squeeze;
  const float threshold=(right.profile==hands::Profile::Index?options.indexForce:options.gripPress)*.65f;
  const bool held=weaponHeld&&right.tracked&&std::isfinite(pressure)&&pressure>=threshold;
  // Tracking loss is not a physical release. Keep the consumed trigger tail
  // until a fresh tracked neutral sample, including a weapon swap/holster.
  if(left.tracked&&std::isfinite(left.trigger)&&left.trigger<.1f)releaseLeft=false;
  else if(held)releaseLeft=true;
  return held||releaseLeft;
 }
 static void filter(XINPUT_GAMEPAD& pad,bool blocked){if(blocked)pad.wButtons&=~XINPUT_GAMEPAD_LEFT_SHOULDER;}
};
// FastGrappleController::IsAttached (d6c850) admits phases4/5/11, a live
// generation-qualified target and no detach flag. Only ground states use the
// pull modifier; hanging ropes retain the separate climb/swing policy.
inline bool groundRopePullContext(std::string_view state,unsigned phase,bool detached,bool targetValid){
 const bool ground=state==".?AVMove@Player@@"||state==".?AVGunMove@Player@@"||
  state==".?AVGunMoveGrapple@Player@@"||state==".?AVCrouch@Player@@"||state==".?AVDragRope@Player@@";
 return ground&&!detached&&targetValid&&(phase==4||phase==5||phase==11);
}
// The rope motor consumes the joypad's native WORLD direction, not the XR
// stick. Project view-relative swing into the authored camera frame once at
// the fresh input boundary, then let native code populate all direction caches.
inline bool ropeSwingAxes(float x,float y,circlevr::Quat view,circlevr::Quat nativeCamera,
                          float (&axes)[2],circlevr::Vec3& requested){
 auto valid=[](circlevr::Quat q){const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;return std::isfinite(n)&&std::abs(n-1.f)<.02f;};
 if(!std::isfinite(x)||!std::isfinite(y)||std::abs(x)>1.01f||std::abs(y)>1.01f||!valid(view)||!valid(nativeCamera))return false;
 const float magnitude=std::hypot(x,y);
 if(magnitude<.0001f){axes[0]=axes[1]=0;requested={};return true;}
 const auto f=circlevr::rotate(view,{0,0,1});const float planar=std::hypot(f.x,f.z);
 if(!std::isfinite(planar)||planar<.01f)return false;
 // Forward=-Y and right=-X in the game's stick convention. Head pitch/roll
 // cannot turn a swing into climbing or reduce its analog strength.
 requested={(-f.z*x-f.x*y)/(planar*magnitude),0,(f.x*x-f.z*y)/(planar*magnitude)};
 ClimbInputProjection projection;
 return projection.map(requested,nativeCamera,std::min(magnitude,1.f),axes);
}
// Reuse the mapper's Quest/Index thresholds, hysteresis and release gates.
// Publish only the owned attachment's held swing modifier; no virtual key
// remains latched after focus, tracking, actor or routing changes.
struct RopeSwingInput {
 uintptr_t owner{};uint32_t generation{};uint64_t tick{},session{},epoch{};
 bool grips[2]{};
 void update(bool enabled,std::string_view state,uintptr_t actor,uint32_t gen,
             const hands::Snapshot& sample,const MappedMotion& mapped,
             const MotionMappingOptions& options,XINPUT_GAMEPAD& pad,uint64_t now){
  *this={};
  if(!enabled||!attachedRope(state)||!actor||!mapped.valid||mapped.dpadLayer||
     !sample.focused||!sample.tick||now<sample.tick||now-sample.tick>100)return;
  for(unsigned h=0;h<2;++h){
   grips[h]=sample.hands[h].tracked&&mapped.handsReady[h]&&mapped.grips[h];
   if(grips[h])pad.wButtons&=~(h?options.rightGrip:options.leftGrip);
  }
  if(!grips[0]&&!grips[1])return;
  owner=actor;generation=gen;tick=sample.tick;session=sample.session;epoch=sample.bindingsEpoch;
 }
 bool active(uintptr_t actor,uint32_t gen,const hands::Snapshot& sample,uint64_t now)const{
  return owner==actor&&generation==gen&&tick&&now>=tick&&now-tick<=100&&
   sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&
   sample.session==session&&sample.bindingsEpoch==epoch&&
   ((grips[0]&&sample.hands[0].tracked)||(grips[1]&&sample.hands[1].tracked));
 }
};
// Ground pull uses the same freshness/owner guards, but has a separately
// validated tether and never enables the suspended-rope swing action.
struct GroundRopePullInput {
 RopeSwingInput held;
 void update(bool enabled,uintptr_t actor,uint32_t generation,const hands::Snapshot& sample,const MappedMotion& mapped){
  held={};
  if(enabled&&mapped.valid&&mapped.ropePull)
   held={actor,generation,sample.tick,sample.session,sample.bindingsEpoch,{mapped.grips[0],mapped.grips[1]}};
 }
 bool active(uintptr_t actor,uint32_t generation,const hands::Snapshot& sample,uint64_t now)const{
  return held.active(actor,generation,sample,now);
 }
};
// An explicit swing request must also suppress native LT/LB's rope-climb
// result, otherwise OR-ing the shortcut still prevents fore/aft swinging.
inline bool ropeClimbAction(bool native,std::string_view state,float x,float y,bool swing){
 return attachedRope(state)?(!swing&&(native||ropeClimbInput(state,x,y))):native;
}
}

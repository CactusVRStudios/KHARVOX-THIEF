#pragma once
#include "common/quat.hpp"
#include "native_identity.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace thief {
constexpr bool attachedRope(std::string_view state){return state==".?AVWallRope@Player@@"||state==".?AVFreeRope@Player@@";}
inline bool ropeClimbInput(std::string_view state,float x,float y){
 // Only attached rope states. A pole, rope throw, rope dragging and ordinary
 // movement must never acquire the rope modifier. Side-dominant input keeps
 // the native swing path, including a little analog-stick Y noise.
 if(!attachedRope(state))return false;
 return std::isfinite(x)&&std::isfinite(y)&&std::abs(x)<=1.01f&&std::abs(y)<=1.01f&&
  std::abs(y)>.20f&&std::abs(y)>=std::abs(x);
}
// Looking up is an action request, not another along-pole direction. Emit one
// native jump-button press per deliberate forward hold, after observing neutral
// input at the attachment. Never repeatedly jump while holding the stick, or
// carry a press across pause, a new owner, or a completed traversal.
struct ClimbPullUpIntent {
 bool armed{},upward{},consumeForward{};
 uint64_t until{};
 bool update(float forward,float gazeY,uint64_t now){
  if(!std::isfinite(forward)||!std::isfinite(gazeY)){*this={};return false;}
  if(until&&now>=until)consumeForward=false;
  if(gazeY>.72f)upward=true;
  else if(gazeY<.55f)upward=false;
  if(forward<=.12f){armed=true;consumeForward=false;until=0;return false;}
  if(forward>.35f&&upward&&armed){armed=false;consumeForward=true;until=now+100;return true;}
  return false;
 }
 bool pressed(uint64_t now)const{return until&&now<until;}
};
// Sideways climbing follows the CURRENT body frame, including a corner's
// rotation, not the authored orbit or a lagging HMD view. Only a deliberate
// rearward look can reverse it: enter beyond 150 degrees, leave below 120.
// Choose that sign when lateral input starts; never reverse a held command
// halfway around a corner. Forward/backward input is handled independently.
struct ClimbLateralIntent {
 bool active{},reversed{};
 void release(){active=false;}
 bool map(circlevr::Quat body,circlevr::Vec3 gaze,float x,circlevr::Vec3& direction){
  const float norm=body.x*body.x+body.y*body.y+body.z*body.z+body.w*body.w;
  if(!std::isfinite(norm)||std::abs(norm-1.f)>.01f||!std::isfinite(x)||std::abs(x)>1.01f||x==0){*this={};return false;}
  const auto forward=circlevr::rotate(body,{0,0,1});
  const float n=std::hypot(forward.x,forward.z),g=std::hypot(gaze.x,gaze.z);
  if(!std::isfinite(n)||n<.01f){*this={};return false;}
  if(!active){
   if(std::isfinite(g)&&g>.1f){
    const float facing=(forward.x*gaze.x+forward.z*gaze.z)/(n*g);
    if(facing<-.8660254f)reversed=true;
    else if(facing>-.5f)reversed=false;
   }else reversed=false; // No horizontal gaze while looking straight up/down.
   active=true;
  }
  const float sign=(x<0?-1.f:1.f)*(reversed?-1.f:1.f);
  direction={-forward.z/n*sign,0,forward.x/n*sign};
  return true;
 }
};
// The downstream Edge selector also examines the old orbit's raw stick Y.
// Keep a short-lived, owned lateral command so that this camera heuristic
// cannot discard an already validated body-relative direction. Match the
// native input vector AND magnitude before replacing only its selected ray.
struct ClimbLateralSelection {
 NativeInputIdentity source;circlevr::Vec3 direction{};float magnitude{};uint64_t tick{};
 void record(NativeInputIdentity who,bool lateral,circlevr::Vec3 ray,float amount,uint64_t now){
  *this={};const float length=circlevr::length(ray);
  if(!lateral||!who.actor.valid()||!now||!std::isfinite(length)||std::abs(length-1.f)>.01f||
     !std::isfinite(amount)||amount<=.12f||amount>1.f||std::abs(ray.y)>.001f)return;
  source=who;direction=ray;magnitude=amount;tick=now;
 }
 bool select(NativeInputIdentity who,circlevr::Vec3 nativeInput,float amount,uint64_t now,circlevr::Vec3& out)const{
  if(!tick||who!=source||now<tick||now-tick>100||!std::isfinite(amount)||std::abs(amount-magnitude)>.002f)return false;
  // CalculateStickDirections stores a magnitude-scaled world vector. Reject
  // neutral, another direction/poll, a stale actor, recenter and bad data.
  const float error=circlevr::length(nativeInput-direction*magnitude);
  if(!std::isfinite(error)||error>.002f)return false;
  out=direction;return true;
 }
};
// Translate the user's requested direction into the authored input frame.
// Native input builds its caches from this float2; the later camera heuristic
// needs ClimbLateralSelection for sideways VR intent. Never replace the
// attachment/contact transform or the authored camera itself.
struct ClimbInputProjection {
 bool vertical{};
 bool map(circlevr::Vec3 direction,circlevr::Quat nativeCamera,float magnitude,float (&axes)[2]){
  if(!std::isfinite(magnitude)||magnitude<0||magnitude>1)return false;
  // A released stick ends the previous upward/downward gesture, including
  // at a new attachment. Looking up while idle must not re-arm that latch.
  if(magnitude==0){vertical=false;axes[0]=axes[1]=0;return true;}
  const auto f=circlevr::rotate(nativeCamera,{0,0,1});
  const float n=std::hypot(f.x,f.z),d=std::hypot(direction.x,direction.z);
  if(!std::isfinite(n)||n<.01f||!std::isfinite(d)||!std::isfinite(direction.y)||!std::isfinite(magnitude)||magnitude<0||magnitude>1)return false;
  // Explicit up/down intent has hysteresis; slight head movement must not
  // alternate the native climb/swing action every frame near a threshold.
  if(std::abs(direction.y)>.72f)vertical=true;
  else if(std::abs(direction.y)<.55f)vertical=false;
  if(vertical){axes[0]=0;axes[1]=-std::copysign(magnitude,direction.y);return true;}
  if(d<.01f)return false;
  // Native right=-X, forward=+Z, native stick forward=-Y.
  axes[0]=(-direction.x*f.z+direction.z*f.x)/(n*d)*magnitude;
  axes[1]=-(direction.x*f.x+direction.z*f.z)/(n*d)*magnitude;
  return true;
 }
};
}

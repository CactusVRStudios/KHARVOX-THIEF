#pragma once
// Native adaptation of Shaak4's community-vr-1.3 hand controls (1eedf37, MIT).
#include "common/quat.hpp"
#include "controller_tracking.hpp"
#include "native_identity.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>

namespace thief {
inline std::atomic<bool> deliberateArmJump{false};

struct HandRopeClimb {
 std::array<bool,2> held{};
 int hand{-1},direction{},stroke{};
 float start{};
 uint64_t until{};
 int update(uint64_t tick,const std::array<float,2>& height,const std::array<bool,2>& down,bool stick){
  if(stick||!std::isfinite(height[0])||!std::isfinite(height[1])){
   *this={};held=down;return 0;
  }
  for(int h=0;h<2;++h)if(down[h]&&!held[h]){
   const float d=height[h]-height[1-h];
   if(std::abs(d)>=.055f){hand=h;start=height[h];direction=d>0?1:-1;}
  }
  held=down;
  if(hand>=0){
   if(!down[hand])hand=-1;
   else if((start-height[hand])*direction>=.12f){
    until=tick+220;stroke=direction;hand=-1;
   }
  }
  if(!down[0]&&!down[1])until=0;
  return tick<until?stroke:0;
 }
};

struct MotionWheel {
 struct Grip {bool captured{};circlevr::Quat neutral{};float start{};};
 std::array<Grip,2> grips{};
 uint64_t tick{},stickUntil{};
 bool pair{},stick{};
 float turn{},neutralAngle{},startTurn{},axis{},tilt{};
 float update(const hands::Snapshot& input,const std::array<bool,2>& held,float stickAxis){
  const auto t=input.tick;
  if(!tick||t<tick||t-tick>100)*this={};
  if(std::abs(stickAxis)>.107f)stickUntil=t+260;
  stick=t<stickUntil;
  const float dt=tick?std::min(.05f,float(t-tick)*.001f):0.f;
  tick=t;
  if(stick){grips={};turn=axis=tilt=0;pair=false;return stickAxis;}
  float sum{};unsigned count{};
  for(unsigned h=0;h<2;++h){
   auto& g=grips[h];const auto& hand=input.hands[h];const auto& q=hand.grip.orientation;
   const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
   if(!hand.tracked||!held[h]||!std::isfinite(n)||std::abs(n-1)>.04f){g={};continue;}
   const circlevr::Quat orientation{q.x,q.y,q.z,q.w};
   if(!g.captured)g={true,orientation,turn};
   const auto delta=circlevr::conjugate(g.neutral)*orientation;
   if(std::hypot(delta.z,delta.w)<.25f){g={};continue;}
   sum+=g.start-std::remainder(2.f*std::atan2(delta.z,delta.w),6.2831853f);
   ++count;
  }
  if(!count){turn=axis=tilt=0;pair=false;return stickAxis;}
  float desired=sum/count;
  const auto& left=input.hands[0].grip.position;const auto& right=input.hands[1].grip.position;
  const float dx=right.x-left.x,dy=right.y-left.y;
  if(count==2&&std::isfinite(dx)&&std::isfinite(dy)&&std::hypot(dx,dy)>.14f){
   const float angle=std::atan2(dy,dx);
   if(!pair){pair=true;neutralAngle=angle;startTurn=turn;}
   const float both=startTurn-std::remainder(angle-neutralAngle,6.2831853f);
   desired=.25f*desired+.75f*both;
   tilt=std::clamp(-both,-1.30f,1.30f);
  }else{pair=false;tilt=-turn;}
  turn=std::lerp(turn,std::clamp(desired,-.78f,.78f),1.f-std::exp(-dt/.065f));
  const float x=std::clamp((std::abs(turn)-.045f)/.735f,0.f,1.f);
  return axis=std::copysign(x*(.55f+.45f*x),turn);
 }
};

// Publish only a short-lived result. The input thread owns the recognizers.
// Render and animation readers never acquire the input or camera locks here.
struct MotionFrame {
 NativeInputIdentity owner{};
 uint64_t session{},bindings{},tick{};
 bool driving{},stick{},climbingRope{};
 std::array<bool,2> onWheel{};
 float tilt{};
 bool current(const hands::Snapshot& s,uint64_t now) const{
  return owner.actor.valid()&&session&&session==s.session&&bindings==s.bindingsEpoch&&
   tick&&now>=tick&&now-tick<=100&&s.focused&&s.headTracked&&s.tick&&now>=s.tick&&now-s.tick<=100;
 }
 bool indicator()const{return driving&&!stick&&onWheel[0]&&onWheel[1];}
};
inline std::mutex motionFrameMutex;
inline MotionFrame lastMotion;
inline void publishMotion(MotionFrame frame){
 std::lock_guard lock(motionFrameMutex);lastMotion=frame;
}
inline MotionFrame motionFrame(const hands::Snapshot& sample,uint64_t now){
 std::lock_guard lock(motionFrameMutex);
 return lastMotion.current(sample,now)?lastMotion:MotionFrame{};
}
}

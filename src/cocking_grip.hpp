#pragma once
#include "native_reload_part.hpp"
namespace thief {
inline circlevr::Pose cockingHandAtSurface(float handLength,circlevr::Vec3 surface,circlevr::Quat rotation){
 using namespace circlevr;
 // Preserve the actual approach orientation in part space. A fixed 90-degree
 // wrist twist cannot fit both a pistol overhand grasp and an AK side handle.
 const Vec3 palm{0,-handLength*.32f,handLength};
 return {rotation,surface-rotate(rotation,palm)};
}
struct CockingContact {float distance{1000};circlevr::Vec3 surface{};};
inline CockingContact cockingContact(const ReloadPartProfile& part,const circlevr::Pose& partWorld,const circlevr::Pose& freeWrist,float handLength){
 using namespace circlevr;
 // Palm/finger reach in the native left-hand basis. The wrist itself is not
 // the contact point; its orientation changes while reaching around a slide.
 const auto localHand=compose(inverse(partWorld),freeWrist);
 const auto a=transformPoint(localHand,{0,-handLength*.32f,.02f});
 const auto b=transformPoint(localHand,{0,-handLength*.32f,handLength+.04f});
 const auto axis=b-a;const float n=dot(axis,axis);CockingContact result;
 if(!std::isfinite(n)||n<.00001f)return result;
 for(const auto v:part.contactPoints){const float t=std::clamp(dot(v-a,axis)/n,0.f,1.f);const float d=length(v-(a+axis*t));
  if(std::isfinite(d)&&d<result.distance)result={d,v};}
 return result;
}
// Cache rig-to-controller bindings, NOT a stale near/far boolean. Input can
// test the latest tracking poses before its rope button reaches the game.
// Both hands share the same world carrier; their relative contact needs no
// camera/head/locomotion transform and is invariant under turns/recentering.
struct CockingReach {
 circlevr::Pose partFromRightGrip,leftWristFromGrip;uint64_t tick{};
 void record(const circlevr::Pose& leftGrip,const circlevr::Pose& rightGrip,
             const circlevr::Pose& partWorld,const circlevr::Pose& freeLeft,uint64_t now){
  partFromRightGrip=circlevr::compose(circlevr::inverse(rightGrip),partWorld);
  leftWristFromGrip=circlevr::compose(circlevr::inverse(leftGrip),freeLeft);tick=now;
 }
 bool fresh(uint64_t now)const{return tick&&now>=tick&&now-tick<=100;}
 static circlevr::Pose nativeTracking(circlevr::Pose xr,float scale){
  const auto q=xr.orientation;const auto p=xr.position;
  return {{-q.x,q.y,-q.z,q.w},{-p.x*scale,p.y*scale,-p.z*scale}};
 }
 CockingContact contact(const ReloadPartProfile& part,circlevr::Pose left,circlevr::Pose right,float scale,float handLength)const{
  return cockingContact(part,circlevr::compose(nativeTracking(right,scale),partFromRightGrip),
   circlevr::compose(nativeTracking(left,scale),leftWristFromGrip),handLength);
 }
};
}

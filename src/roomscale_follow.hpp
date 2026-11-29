#pragma once
#include "locomotion/locomotion_policy.hpp"

namespace thief {
// Keep the unacknowledged head lead close to the collision-resolved ground
// pivot. The avatar collider lives in game units even at a custom XR scale.
inline circle::motor::locomotion::Vec groundEyeLead(circle::motor::locomotion::Vec residual,float unitsPerMeter){
 using namespace circle::motor::locomotion;
 residual.y=0;
 constexpr float maximumGameUnits=.08f;
 const float distance=length(residual)*unitsPerMeter;
 return distance>maximumGameUnits?residual*(maximumGameUnits/distance):residual;
}
// The renderer applies latestEye - preparedHead. Shift its translation
// reference by the rejected part of late head motion, equally for both eyes.
inline circle::motor::locomotion::Vec lateGroundEyeReference(circle::motor::locomotion::Vec prepared,
 circle::motor::locomotion::Vec latest,circle::motor::locomotion::Vec origin,float units){
 const auto allowed=groundEyeLead(latest-origin,units)-groundEyeLead(prepared-origin,units);
 return {latest.x-allowed.x,prepared.y,latest.z-allowed.z};
}
// Circle/Argent's tracking-space reference, with THIEF's asynchronous native
// input -> collision -> animation -> camera ordering. MIT attribution:
// licenses/CIRCLE-MIT.txt and licenses/ARGENT-MIT.txt.
struct GroundRoomscaleFollow {
 using Vec=circle::motor::locomotion::Vec;
 using Frame=circle::motor::locomotion::GroundFrame;
 Vec origin{},accepted{},previousPhysics{},worldDirection{},trackingDirection{},acceptedStep{};
 Vec pollTravel{},blockedNormal{},discardedStep{};
 float blockedSeconds{},submittedMeters{};
 uintptr_t owner{};bool valid{},commanded{},following{};float requestedMeters{},referenceYaw{};
 void reset(uintptr_t who,Vec physics,Vec head){*this={};owner=who;origin=head;previousPhysics=physics;valid=true;}
 void useViewReference(const circle::motor::locomotion::RoomscaleView& view,uintptr_t who,uint64_t generation){
  if(view.tick&&view.owner==who&&view.epoch==generation&&circle::motor::locomotion::finite(view.trackingOrigin)){
   origin=view.trackingOrigin;accepted={};
  }
 }
 bool acknowledge(Vec physics,Vec head,const Frame& frame,bool submitted){
  using namespace circle::motor::locomotion;
  acceptedStep={};
  if(!valid||!commanded||!submitted||!finite(physics)||!finite(head)||!frame.valid())return false;
  const auto delta=horizontal(physics-previousPhysics,frame.up);
  const float distance=length(delta)/frame.unitsPerMeter;
  // A camera commit can precede integration. Zero travel is NOT evidence
  // that the outstanding command completed; keep it until motion or next poll.
  if(distance<.000001f)return false;
  previousPhysics=physics;
  // Teleports/large forced displacement are not ordinary body follow.
  if(distance>.25f){commanded=false;return false;}
  // Cancel the FULL resolved horizontal step, including collision sliding,
  // animation overshoot and a head reversal since submission. Clipping it to
  // remaining demand lets root motion move the eye and renews the same demand.
  const auto x=frame.trackingToWorld({1,0,0},referenceYaw)*(1/frame.unitsPerMeter);
  const auto z=frame.trackingToWorld({0,0,1},referenceYaw)*(1/frame.unitsPerMeter);
  acceptedStep={dot(delta,x)/frame.unitsPerMeter,0,dot(delta,z)/frame.unitsPerMeter};
  // Keep this poll's lease through any later integration/animation phase.
  // previousPhysics makes each incremental displacement consumable once.
  accepted=accepted+acceptedStep;pollTravel=pollTravel+acceptedStep;return true;
 }
 // Only a fresh simulation poll can retire motion rejected by the body.
 // An IK or camera call can legitimately arrive before physics integration.
 Vec rejectedLead(Vec residual,float units,float dt,bool manual){
  using namespace circle::motor::locomotion;
  const Vec excess=residual-groundEyeLead(residual,units);
  if(manual)return excess;
  Vec normal{};
  if(submittedMeters>0&&length(excess)>.0001f){
   const float distance=length(pollTravel);
   if(distance<submittedMeters*.15f)normal=trackingDirection;
   else{
    const auto tangent=pollTravel*(1.f/distance);
    const float along=dot(trackingDirection,tangent);
    if(along<=0)normal=trackingDirection;
    else if(along<.85f){
     const auto across=trackingDirection-tangent*along;
     normal=across*(1.f/length(across));
    }
   }
  }
  if(dot(normal,blockedNormal)<.8f)blockedSeconds=0;
  blockedNormal=normal;
  if(length(normal)==0)return {};
  blockedSeconds+=dt;
  if(blockedSeconds<.06f)return {};
  return normal*std::max(0.f,dot(excess,normal));
 }
 kharvox::MovementStick2D update(uintptr_t who,Vec physics,Vec head,const Frame& frame,
  float yaw,Vec bodyForward,Vec bodyRight,bool manual,bool enabled,
  float start=.015f,float stop=.006f,bool submitted=true,float dt=0){
  using namespace circle::motor::locomotion;
  acceptedStep={};discardedStep={};
  if(!enabled||!who||!finite(head)||!finite(physics)||!frame.valid()||!std::isfinite(yaw)){
   *this={};return {};
  }
  if(!valid||owner!=who||length(physics-previousPhysics)>.5f*frame.unitsPerMeter){reset(who,physics,head);return {};}
  acknowledge(physics,head,frame,submitted);
  const auto feedback=acceptedStep;
  // Retire/replace exactly one request at this fresh native input boundary.
  // Manual input owns its subsequent motion, not the previous follow lease.
  commanded=false;previousPhysics=physics;
  Vec residual=head-origin-accepted;residual.y=0;
  const auto rejected=rejectedLead(residual,frame.unitsPerMeter,dt,manual);
  pollTravel={};submittedMeters=0;
  if(manual){reset(who,physics,head);acceptedStep=feedback;discardedStep=rejected;return {};}
  discardedStep=rejected;origin=origin+rejected;residual=residual-rejected;
  const float distance=length(residual);
  if(distance>1.f){reset(who,physics,head);acceptedStep=feedback;return {};}
  if(!std::isfinite(start)||!std::isfinite(stop)||stop<0||start<=stop){following=false;return {};}
  if(following){if(distance<=stop)following=false;}
  else if(distance>=start)following=true;
  if(!following)return {};
  referenceYaw=yaw;trackingDirection=residual*(1/distance);
  worldDirection=frame.trackingToWorld(trackingDirection,yaw)*(1/frame.unitsPerMeter);
  requestedMeters=std::max(0.f,distance-stop);commanded=true;
  // The adapter supplies speed after native deadzones; only direction is used.
  return {dot(worldDirection,bodyRight),dot(worldDirection,bodyForward)};
 }
};
}

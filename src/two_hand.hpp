#pragma once
// Adapted from KHARVOX CIRCLE src/motor/firearm_policy.hpp:
// SupportGrab, supportedWrist and gunstockWrist (MIT, licenses/CIRCLE-MIT.txt).
// THIEF supplies native weapon bindings and Y-up world poses. No Motor API,
// weapon-class allowlist, second animation update or temporal pose filter.
#include "common/pose.hpp"
#include <algorithm>
#include <cmath>

namespace thief::twohand {
inline constexpr float gripReachMetres=.24f;
inline constexpr float gripReleaseMetres=gripReachMetres*1.30f;
using circlevr::Pose;using circlevr::Vec3;using circlevr::Quat;
inline float segmentDistance(Vec3 p,Vec3 a,Vec3 b){
 const auto ab=b-a;const float squared=circlevr::dot(ab,ab);
 const float t=squared>.000001f?std::clamp(circlevr::dot(p-a,ab)/squared,0.f,1.f):0;
 return circlevr::length(p-(a+ab*t));
}
inline float grabDistance(Vec3 hand,Vec3 primary,Vec3 support,Vec3 muzzle){
 // Broad capsule over the actual weapon, including its authored support.
 return std::min(segmentDistance(hand,primary,muzzle),segmentDistance(hand,primary,support));
}
inline Quat between(Vec3 from,Vec3 to){
 const float a=circlevr::length(from),b=circlevr::length(to);
 if(!std::isfinite(a)||!std::isfinite(b)||a<.0001f||b<.0001f)return {};
 from=from*(1/a);to=to*(1/b);const float d=std::clamp(circlevr::dot(from,to),-1.f,1.f);
 if(d<-.9999f){auto axis=circlevr::cross(from,{1,0,0});if(circlevr::length(axis)<.01f)axis=circlevr::cross(from,{0,1,0});return Quat::fromAxisAngle(axis,3.14159265359f);}
 const auto v=circlevr::cross(from,to);return circlevr::normalize(Quat{v.x,v.y,v.z,1+d});
}
inline Pose supportedWrist(Pose primary,Vec3 supportLocal,Vec3 offhand){
 const auto actual=offhand-primary.position;const auto distance=circlevr::length(actual);
 // Short pistol support poses are legitimate too. Coincident controllers
 // cannot determine an axis: retain primary orientation in that case.
 if(!std::isfinite(distance)||distance<.035f||circlevr::length(supportLocal)<.035f)return primary;
 primary.orientation=circlevr::normalize(between(circlevr::rotate(primary.orientation,supportLocal),actual)*primary.orientation);
 return primary;
}
inline Pose gunstockWrist(Pose primary,Vec3 supportLocal,Vec3 offhand,Pose head,float metres,unsigned weaponSide=1){
 // Circle's shoulder blend, converted from Z-up to native Uncharted Y-up,
 // +Z forward / -X right. Keep weapon position and roll; only steer its axis.
 auto forward=circlevr::rotate(head.orientation,{0,0,1});forward.y=0;
 if(circlevr::length(forward)<.05f)return supportedWrist(primary,supportLocal,offhand);
 forward=circlevr::normalize(forward);const auto right=circlevr::cross(forward,{0,1,0});
 const auto shoulder=head.position+(right*(weaponSide?.18f:-.18f)-forward*.10f-Vec3{0,.22f,0})*metres;
 const auto direct=offhand-primary.position,stock=offhand-shoulder;
 if(circlevr::length(stock)<.08f*metres)return supportedWrist(primary,supportLocal,offhand);
 // A close pistol cup has little leverage; it must not inherit a rifle stock.
 const float lever=std::clamp((circlevr::length(supportLocal)-.08f)/.12f,0.f,1.f);
 const float weight=std::clamp((.55f*metres-circlevr::length(primary.position-shoulder))/(.30f*metres),0.f,1.f)*.75f*lever;
 const auto direction=circlevr::normalize(circlevr::normalize(direct)*(1-weight)+circlevr::normalize(stock)*weight);
 return supportedWrist(primary,supportLocal,primary.position+direction*circlevr::length(direct));
}
inline Pose heldWrist(Pose primary,Vec3 supportLocal,Vec3 offhand,Pose head,float metres,bool longGun,bool stock,unsigned weaponSide=1){
 if(!longGun)return primary;
 return stock?gunstockWrist(primary,supportLocal,offhand,head,metres,weaponSide):supportedWrist(primary,supportLocal,offhand);
}
struct Grab {
 bool armed{},latched{},down{};
 bool update(bool valid,float value,float threshold,bool close,bool manipulating=false,bool outsideReach=false){
  if(!std::isfinite(value)||!valid){armed=latched=down=false;return false;}
  const bool pressed=value>=(down?threshold*.65f:threshold);down=pressed;
  if(!pressed){latched=false;armed=true;return false;}
  // A held, deliberate grip may approach the weapon or wait for its binding.
  // The caller keeps a consumed magazine press blocked until its release.
  if(manipulating||outsideReach){latched=false;armed=true;return false;}
  if(armed&&close){armed=false;latched=true;}
  return latched;
 }
};
}

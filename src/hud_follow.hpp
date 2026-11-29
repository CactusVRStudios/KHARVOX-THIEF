#pragma once
#include "common/pose.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace thief {
// XR-thread owned. Smooth the placement, not the HUD texture; updates are
// independent of new game frames and generated frames. No roll from the HMD.
class HudFollow {
 bool valid{};
 uint64_t recenter{};
 double time{};
 float yaw{},pitch{};
 circlevr::Vec3 position{};
 static constexpr float pi=3.14159265358979323846f;
public:
 void reset(){valid=false;}
 circlevr::Pose update(const circlevr::Pose& head,double now,uint64_t serial){
  const auto forward=circlevr::rotate(circlevr::normalize(head.orientation),{0,0,-1});
  const float horizontal=std::hypot(forward.x,forward.z);
  const float targetYaw=horizontal>1e-3f?std::atan2(-forward.x,-forward.z):(valid?yaw:0.f);
  const float targetPitch=std::clamp(std::atan2(forward.y,horizontal),-pi*.472222f,pi*.472222f);
  const double dt=now-time;
  if(!valid||serial!=recenter||dt>.25||dt<0||circlevr::length(head.position-position)>1.f){
   yaw=targetYaw;pitch=targetPitch;position=head.position;valid=true;
  }else if(dt>0){
   // Continuous exponential Lerp, no angular dead zone. A repeated timestamp
   // must hold the previous pose instead of snapping to the current head pose.
   const float angleAlpha=float(-std::expm1(-dt/.16));
   const float positionAlpha=float(-std::expm1(-dt/.075));
   yaw=std::remainder(yaw+std::remainder(targetYaw-yaw,2*pi)*angleAlpha,2*pi);
   pitch+=(targetPitch-pitch)*angleAlpha;
   position=position+(head.position-position)*positionAlpha;
  }
  time=now;recenter=serial;
  const auto rotation=circlevr::Quat::fromAxisAngle({0,1,0},yaw)*circlevr::Quat::fromAxisAngle({1,0,0},pitch);
  return {rotation,position+circlevr::rotate(rotation,{0,0,-2.f})};
 }
};
}

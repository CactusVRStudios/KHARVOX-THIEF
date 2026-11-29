#pragma once
#include <string_view>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "common/vector.hpp"

namespace thief {
constexpr bool boatDriver(std::string_view state){return state==".?AVBoatDriving@Player@@";}
// BoatDriving starts before the entry animation and camera transition finish.
// Follow translation while acquiring; freeze only a settled driver pose. The
// frame key prevents carrying a head offset to a different attachment/skeleton.
struct BoatEyeAnchor {
 circlevr::Vec3 position{0,1.6f,0},candidate{};
 uint64_t attachment{},skeleton{},lastAt{},stableAt{};
 bool initialized{},locked{},stable{};
 void update(circlevr::Vec3 target,bool valid,bool vehicleCamera,bool neutralSteer,
             uint64_t parentKey,uint64_t skeletonKey,uint64_t now){
  if(attachment!=parentKey||skeleton!=skeletonKey){
   *this={};attachment=parentKey;skeleton=skeletonKey;
  }
  if(locked)return;
  valid=valid&&std::isfinite(target.x)&&std::isfinite(target.y)&&std::isfinite(target.z)&&
        target.y>.5f&&target.y<2.3f&&std::hypot(target.x,target.z)<1.f;
  const bool continuous=lastAt&&now>=lastAt&&now-lastAt<=150;
  const float dt=continuous?std::min(float(now-lastAt)*.001f,.05f):0.f;
  lastAt=now;
  if(!valid){stable=false;return;}
  // Local offset only: actor/boat translation is applied without filtering.
  position=!initialized||!continuous?target:position+(target-position)*(1.f-std::exp(-dt/.035f));
  initialized=true;
  if(!vehicleCamera||!neutralSteer){stable=false;return;}
  // Compare against the start of the window, not the previous sample: slowly
  // blending into the helm must not be mistaken for an already stationary head.
  if(!continuous||!stable||circlevr::length(target-candidate)>.025f){
   candidate=target;stableAt=now;stable=true;return;
  }
  if(now>=stableAt&&now-stableAt>=350)locked=true;
 }
};
// Toggle on release, so the existing both-stick recenter chord wins even
// when its two clicks arrive on different polls. Held input on entry is inert.
struct BoatViewClick {
 bool armed{},down{},pending{},cancelled{};
 bool update(bool eligible,bool right,bool left){
  if(!eligible){*this={};return false;}
  if(right){if(armed&&!down)pending=true;if(left)cancelled=true;down=true;return false;}
  const bool fire=down&&pending&&!cancelled&&!left;
  down=pending=cancelled=false;armed=true;return fire;
 }
};
}

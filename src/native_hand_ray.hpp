#pragma once
#include "common/pose.hpp"
#include <cmath>

namespace thief {
inline bool nativeHandRayDirection(float (&data)[4],const circlevr::Pose& pose){
 // Native game cameras face +Z; an XR camera's -Z axis would reverse reach.
 const auto direction=circlevr::normalize(circlevr::rotate(pose.orientation,{0,0,1}));
 if(!std::isfinite(direction.x)||!std::isfinite(direction.y)||!std::isfinite(direction.z)||circlevr::length(direction)<.99f)return false;
 data[0]=direction.x;data[1]=direction.y;data[2]=direction.z;
 return true; // Preserve the caller's native fourth lane.
}
}

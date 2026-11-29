#pragma once
#include "common/pose.hpp"
namespace thief {
// Store the requested visual world transform in the REAL animation carrier's
// local pose. Rebuilding a cache later with that same native carrier must keep
// the correction; passing a different carrier only to Refresh is temporary.
inline circlevr::Pose encodeVisualRoot(const circlevr::Pose& nativeCarrier,const circlevr::Pose& wantedWorld){
 return circlevr::compose(circlevr::inverse(nativeCarrier),wantedWorld);
}
// A raised/swinging foot can limit the pelvis drop without changing the
// chosen crouch posture. Counter that difference only in the upper branch,
// just as standing counters animated root bob. Legs keep their solved pose.
inline circlevr::Pose crouchUpperPose(const circlevr::Pose& solvedRoot,const circlevr::Pose& upperLocal,
 float solvedDepth,float viewDepth){
 auto pose=circlevr::compose(solvedRoot,upperLocal);
 pose.position.y+=solvedDepth-viewDepth;
 return pose;
}
}

#pragma once
#include "gameplay_observer.hpp"
#include "common/pose.hpp"
#include <vector>

namespace thief {
// Scoped edit of the owned animation result, before the existing tracked-arm
// solve. Failed arm solves restore the entire edited branch. No shared asset,
// collision/root motion or animation graph is changed. Stealth uses an upright
// upper branch over its low pelvis, compensating the lower carrier orientation
// while preserving individual leg and foot animations.
// Standing stair correction is stored in the real local root too, so later
// native cache rebuilds cannot move torso/hands off the camera's floor height.
class StandingUpperBodyScope {
 struct alignas(16) LocalPose {
  float scale[4];circlevr::Quat rotation;circlevr::Vec3 position;float padding;
 };
 struct Saved {unsigned index;LocalPose pose;};
 uintptr_t base_{},anim_{},locals_{};unsigned upper_{};
 std::vector<Saved> saved_;
 bool active_{},stableRoot_{},crouch_{};float crouchDepth_{};
 circlevr::Pose rootCarrier_{},originalRootCarrier_{};
 void refresh();
public:
 StandingUpperBodyScope(const NativePlayerSample&,uintptr_t anim,uintptr_t skeleton,uintptr_t names,unsigned count,bool bothArmsReady);
 ~StandingUpperBodyScope();
 StandingUpperBodyScope(const StandingUpperBodyScope&)=delete;
 StandingUpperBodyScope& operator=(const StandingUpperBodyScope&)=delete;
 bool active()const{return active_;}
 bool crouchDepth(float& value)const{if(!active_||!crouch_)return false;value=crouchDepth_;return true;}
 void commit(){active_=false;}
 void rollback();
};
}

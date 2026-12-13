#pragma once
#include "alpha_settings.hpp"
#include "gameplay_context.hpp"
#include "motion_mapping.hpp"

namespace thief {
inline bool leftHandInputRoute(InputRoute route, BodyContext body){
 return body!=BodyContext::Vehicle && body!=BodyContext::MountedWeapon &&
        (route==InputRoute::Gameplay || route==InputRoute::Combat || route==InputRoute::CinematicActions);
}
// Role order for the existing gamepad mapper: support/movement, then weapon/turn.
// Pose consumers that animate the body retain physical left/right indexing.
inline void mapLeftHandInput(hands::Snapshot& sample, AlphaSettings::LeftLayout layout){
 if(layout==AlphaSettings::LeftLayout::Off)return;
 auto& support=sample.hands[0];auto& weapon=sample.hands[1];
 std::swap(support,weapon);
 if(layout==AlphaSettings::LeftLayout::StandardSticks){
  std::swap(support.stick,weapon.stick);
  std::swap(support.click,weapon.click);
 }
 if(layout!=AlphaSettings::LeftLayout::Full){
  std::swap(support.lower,weapon.lower);
  std::swap(support.upper,weapon.upper);
  std::swap(support.lowerActive,weapon.lowerActive);
  std::swap(support.lowerTouch,weapon.lowerTouch);
  std::swap(support.upperTouch,weapon.upperTouch);
 }
}
}

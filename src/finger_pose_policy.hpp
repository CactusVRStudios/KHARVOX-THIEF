#pragma once
#include "gameplay_context.hpp"
#include "document_view.hpp"
#include "input/thumb_rest_gesture.hpp"
#include "common/quat.hpp"
#include <algorithm>
#include <cmath>

namespace thief {
constexpr bool proceduralFingerContext(BodyContext body,std::string_view state){
 // Match tracked-arm ownership, with native vehicle/prop/script handling
 // excluded. The final native output command rechecks current ownership.
 return nativePlayerState(state)&&!nonGameplayPlayerState(state)&&trackedFirstPersonArms(body,state)&&
  body!=BodyContext::Vehicle&&body!=BodyContext::MountedWeapon&&body!=BodyContext::ScriptedAction&&!documentPlayerState(state);
}
struct ProceduralFingerOutput {float curl{},extension{};bool active{},reserved{};};
class ProceduralFingerPose {
 circle::motor::input::ThumbRestGesture middle;
public:
 ProceduralFingerOutput update(bool freeHand,bool available,bool ready,bool tracked,bool otherButtons,
                              bool thumbRest,float squeeze,float trigger){
  if(!freeHand||!tracked||!std::isfinite(squeeze)||!std::isfinite(trigger)){middle={};return {};}
  const bool eligible=available&&ready&&!otherButtons;
  const auto gesture=middle.update(eligible,thumbRest,squeeze,trigger);
  const bool chord=eligible&&thumbRest&&squeeze>=.9f;
  // Weapon pickup/support attachment ends the visual override immediately;
  // retain the held cosmetic-trigger release tail, not a new game action.
  if(!available)return {0,0,false,gesture.reserved};
  // Fists are analog visual closure, independent of the melee button chord
  // and whole-hand button arming. Each tracked free hand remains independent.
  return {std::clamp(squeeze,0.f,1.f),chord?gesture.extension:0.f,true,gesture.reserved||chord};
 }
};
inline circlevr::Quat proceduralFingerRotation(circlevr::Quat reference,float closedAngle,float curl,float extension,bool middle){
 if(closedAngle<0)return reference; // metacarpal / thumb-base orientation
 const float n=std::hypot(reference.x,reference.w);
 if(!std::isfinite(n)||n<.001f||!std::isfinite(curl)||!std::isfinite(extension))return reference;
 // Preserve this skeleton's lateral finger/thumb orientation, and replace
 // only its local-X curl. Do not snap all axes to a universal fist rotation.
 auto twist=circlevr::Quat{reference.x/n,0,0,reference.w/n};
 if(twist.w<0){twist.x=-twist.x;twist.w=-twist.w;}
 const auto lateral=reference*circlevr::Quat{-twist.x,0,0,twist.w};
 const float resting=2*std::atan2(twist.x,twist.w);
 float angle=resting+(closedAngle-resting)*std::clamp(curl,0.f,1.f);
 if(middle)angle*=1-std::clamp(extension,0.f,1.f);
 return circlevr::normalize(lateral*circlevr::Quat::fromAxisAngle({1,0,0},angle));
}
}

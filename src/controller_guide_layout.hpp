#pragma once
#include "common/pose.hpp"
#include <cmath>

namespace thief {
enum class ControllerGuide { Left, Right, Notes };
struct ControllerGuidePlacement {circlevr::Pose pose;float width{},height{};};
// Side hinges follow Circle's controllerGuidePose (MIT, licenses/CIRCLE-MIT.txt).
// Keep all inner edges outside the screen in its LOCAL basis, including after
// recentering. The lower panel also tilts toward the reader around its top edge.
inline ControllerGuidePlacement controllerGuidePlacement(const circlevr::Pose& screen,
 float screenWidth,float screenHeight,float imageAspect,ControllerGuide which){
 if(!std::isfinite(screenWidth)||!std::isfinite(screenHeight)||!std::isfinite(imageAspect)||
    screenWidth<=0||screenHeight<=0||imageAspect<=0)return {};
 ControllerGuidePlacement out;out.pose=screen;
 constexpr float gap=.06f,rad=3.14159265359f/180.f;
 circlevr::Vec3 offset{};
 if(which==ControllerGuide::Notes){
  constexpr float angle=20.f*rad;
  out.width=screenWidth;out.height=out.width/imageAspect;
  offset={0,-(screenHeight*.5f+gap+out.height*.5f*std::cos(angle)),out.height*.5f*std::sin(angle)};
  out.pose.orientation=screen.orientation*circlevr::Quat::fromAxisAngle({1,0,0},-angle);
 }else{
  constexpr float angle=25.f*rad;const float side=which==ControllerGuide::Left?-1.f:1.f;
  out.height=screenHeight*.85f;out.width=out.height*imageAspect;
  offset={side*(screenWidth*.5f+gap+out.width*.5f*std::cos(angle)),0,out.width*.5f*std::sin(angle)};
  out.pose.orientation=screen.orientation*circlevr::Quat::fromAxisAngle({0,1,0},-side*angle);
 }
 out.pose.position=screen.position+circlevr::rotate(screen.orientation,offset);return out;
}
}

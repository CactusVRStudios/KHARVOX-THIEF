#pragma once
#include "common/pose.hpp"
#include "manual_reload_policy.hpp"
#include <initializer_list>
namespace thief {
// Compare the carried and seated magazine in seat space. Matching a length
// of the top rail allows either end to lead without accepting an end-on poke.
inline bool topFeedInsertion(const circlevr::Pose& carried,const circlevr::Pose& seat,
                             circlevr::Vec3 low,circlevr::Vec3 high,float scale){
 using namespace circlevr;
 const auto relative=compose(inverse(seat),carried);
 const auto centre=(low+high)*.5f;
 const auto axis=rotate(relative.orientation,{0,0,1});
 if(!std::isfinite(scale)||scale<=0)return false;
 if(magazineInsertionContact(length(relative.position)/scale,false))return true;
 if(std::abs(axis.z)<.65f)return false;
 const float quarter=(high.z-low.z)*.25f;
 for(float offset:{-quarter,0.f,quarter}){
  const auto point=transformPoint(relative,centre+Vec3{0,0,offset});
  if(std::abs(point.x-centre.x)<.055f*scale&&std::abs(point.y-centre.y)<.065f*scale&&
     std::abs(point.z-centre.z)<quarter+.025f*scale)return true;
 }
 return false;
}
}

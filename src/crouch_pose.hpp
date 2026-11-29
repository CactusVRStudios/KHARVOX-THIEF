#pragma once
#include "common/pose.hpp"
#include <algorithm>
#include <cmath>

namespace thief::crouchpose {
using circlevr::Vec3;using circlevr::Quat;using circlevr::Pose;
inline bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
inline Quat between(Vec3 a,Vec3 b){
 const double an=std::sqrt(double(a.x)*a.x+double(a.y)*a.y+double(a.z)*a.z);
 const double bn=std::sqrt(double(b.x)*b.x+double(b.y)*b.y+double(b.z)*b.z);
 if(!std::isfinite(an)||!std::isfinite(bn)||an<1e-12||bn<1e-12)return Quat::identity();
 const double ax=a.x/an,ay=a.y/an,az=a.z/an,bx=b.x/bn,by=b.y/bn,bz=b.z/bn;
 const double x=ay*bz-az*by,y=az*bx-ax*bz,z=ax*by-ay*bx;
 const double sine=std::sqrt(x*x+y*y+z*z),cosine=std::clamp(ax*bx+ay*by+az*bz,-1.,1.);
 // Do not round a nearly reversed direction to180 degrees. At the old
 // cutoff that lost up to0.8 degrees, enough to fail planted-foot validation.
 if(sine<1e-12){
  if(cosine>=0)return Quat::identity();
  auto axis=circlevr::cross(a,{1,0,0});if(circlevr::length(axis)<.01f*an)axis=circlevr::cross(a,{0,1,0});
  axis=circlevr::normalize(axis);return {axis.x,axis.y,axis.z,0};
 }
 const double half=.5*std::atan2(sine,cosine),factor=std::sin(half)/sine;
 return circlevr::normalize(Quat{float(x*factor),float(y*factor),float(z*factor),float(std::cos(half))});
}
// Lower the pelvis while retaining the current animated foot contact, foot
// rotation and BOTH segment lengths. The existing knee selects the bend
// plane; only a straight-leg singularity uses the character's forward axis.
// Inputs/outputs are world-space poses, applied as local rotations by caller.
inline bool lowerLeg(const Pose (&old)[3],Vec3 drop,Vec3 forward,Pose (&out)[3]){
 const float upper=circlevr::length(old[1].position-old[0].position);
 const float lower=circlevr::length(old[2].position-old[1].position);
 const auto hip=old[0].position+drop,target=old[2].position;
 const auto delta=target-hip;const float distance=circlevr::length(delta);
 if(!finite(drop)||!finite(delta)||!std::isfinite(upper)||!std::isfinite(lower)||
    upper<.08f||lower<.08f||upper>1.5f||lower>1.5f||distance<.001f||
    distance>=upper+lower-.00001f||distance<=std::abs(upper-lower)+.00001f)return false;
 const auto axis=delta*(1.f/distance);
 auto bend=old[1].position-old[0].position;
 bend=bend-axis*circlevr::dot(bend,axis);
 if(circlevr::length(bend)<.001f){bend=forward-axis*circlevr::dot(forward,axis);}
 if(!finite(bend)||circlevr::length(bend)<.001f)return false;
 bend=circlevr::normalize(bend);
 const float along=(upper*upper-lower*lower+distance*distance)/(2*distance);
 const float perpendicular=std::sqrt(std::max(0.f,upper*upper-along*along));
 const auto kneeDelta=axis*along+bend*perpendicular,knee=hip+kneeDelta;
 // Solve directions near the hip, before adding large world coordinates.
 out[0]={circlevr::normalize(between(old[1].position-old[0].position,kneeDelta)*old[0].orientation),hip};
 out[1]={circlevr::normalize(between(old[2].position-old[1].position,delta-kneeDelta)*old[1].orientation),knee};
 out[2]=old[2];
 return finite(knee);
}
// Find ONE reachable pelvis drop for both feet. The previous all-or-nothing
// solve discarded the entire correction as soon as an animated/raised
// foot made it unreachable. Work in world-up, including tilted platforms;
// keep the hip above each foot and stay away from both IK singularities.
inline float commonDepth(const Pose (&legs)[2][3],float requested){
 if(!std::isfinite(requested)||requested<=0)return 0;
 float minimum=0,maximum=requested;
 for(const auto& leg:legs){
  const float a=circlevr::length(leg[1].position-leg[0].position);
  const float b=circlevr::length(leg[2].position-leg[1].position);
  const auto d=leg[0].position-leg[2].position;
  if(!finite(d)||!std::isfinite(a)||!std::isfinite(b)||a<.08f||b<.08f||a>1.5f||b>1.5f)return 0;
  const float margin=.001f*(a+b),innerRadius=std::abs(a-b)+margin,outerRadius=a+b-margin;
  const float horizontal=d.x*d.x+d.z*d.z;
  if(horizontal>=outerRadius*outerRadius)return 0;
  const float highest=std::sqrt(outerRadius*outerRadius-horizontal);
  const float lowest=std::max(.03f*(a+b),std::sqrt(std::max(0.f,innerRadius*innerRadius-horizontal)));
  minimum=std::max(minimum,d.y-highest);
  maximum=std::min(maximum,d.y-lowest);
 }
 return maximum>0&&maximum>=minimum?maximum:0;
}
// Metres converted once at the character boundary. Blend during native
// entry rather than adding an instantaneous camera step. The extra depth is
// the previous38cm plus the requested10cm; camera follows the solved pelvis.
inline float extraDepth(float nativeDrop,float scale){
 return std::clamp(nativeDrop/(.20f*scale),0.f,1.f)*(.48f*scale);
}
// Native float hierarchy evaluation introduces millimetre rounding on remote
// or tilted surfaces. Retain strict gross-error rejection without discarding
// the whole upright pose for an otherwise correct1--1.5mm foot reconstruction.
inline bool footPositionValid(float error,float scale){
 return std::isfinite(error)&&std::isfinite(scale)&&scale>0&&error<.003f*scale;
}
}

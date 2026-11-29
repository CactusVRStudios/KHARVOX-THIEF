#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
namespace thief {
// Presentation identity is not the address of a temporary camera controller.
// Each render still freezes and verifies its full native camera for both eyes.
struct StereoRouteIdentity {
 uintptr_t owner{};uint32_t generation{};unsigned presentation{};
 bool operator==(const StereoRouteIdentity&)const=default;
};
inline bool stereoRouteChanged(bool valid,bool previousValid,StereoRouteIdentity now,StereoRouteIdentity old){
 return valid!=previousValid||now!=old;
}
inline bool stereoWaitInvalidated(bool valid,uint64_t epoch,uint64_t awaited){return !valid||epoch!=awaited;}
enum class CinemaHistoryReason:unsigned {Continuous,NoPrevious,Route,FrameGap,Age,Projection,Invalid,DepthChange,CameraCut,LensCut};
struct CinemaHistoryDecision {bool reuse{};CinemaHistoryReason reason{CinemaHistoryReason::Invalid};float projectionDelta{},distance{},angle{};};
// Full previous transforms are retained for a gradual zoom. Native DLSS Reset
// remains authoritative. Large pose/lens jumps and depth-convention changes
// reset even if the engine does not provide its own cut flag.
inline CinemaHistoryDecision cinemaHistory(const float* oldP,const float* p,const float* oldW,const float* w,float scale){
 CinemaHistoryDecision d;
 if(!std::isfinite(scale)||scale<=0)return d;
 for(unsigned i=0;i<16;++i)if(!std::isfinite(p[i])||!std::isfinite(oldP[i])||!std::isfinite(w[i])||!std::isfinite(oldW[i]))return d;
 if(p[0]>=-.001f||oldP[0]>=-.001f||p[5]<=.001f||oldP[5]<=.001f||
    std::abs(p[11]-1)>1e-5f||std::abs(oldP[11]-1)>1e-5f||std::abs(p[15])+std::abs(oldP[15])>1e-5f)return d;
 for(unsigned i=0;i<16;++i){
  const float delta=std::abs(p[i]-oldP[i])/std::max(1.f,std::abs(oldP[i]));
  d.projectionDelta=std::max(d.projectionDelta,delta);
  if(i!=0&&i!=5&&i!=8&&i!=9&&delta>1e-5f){d.reason=CinemaHistoryReason::DepthChange;return d;}
 }
 float trace{};
 for(unsigned col=0;col<3;++col){
  float a{},b{};for(unsigned row=0;row<3;++row){const unsigned i=4*col+row;a+=oldW[i]*oldW[i];b+=w[i]*w[i];trace+=oldW[i]*w[i];}
  if(std::abs(a-1)>.02f||std::abs(b-1)>.02f)return d;
 }
 float length{};for(unsigned i=12;i<15;++i){const float delta=w[i]-oldW[i];length+=delta*delta;}
 d.distance=std::sqrt(length)/scale;d.angle=std::acos(std::clamp((trace-1)*.5f,-1.f,1.f))*57.2957795f;
 if(d.distance>1.f||d.angle>20.f){d.reason=CinemaHistoryReason::CameraCut;return d;}
 const float lens=std::max(std::abs(p[0]/oldP[0]-1),std::abs(p[5]/oldP[5]-1));
 if(lens>.05f||std::abs(p[8]-oldP[8])>.05f||std::abs(p[9]-oldP[9])>.05f){d.reason=CinemaHistoryReason::LensCut;return d;}
 d.reuse=true;d.reason=CinemaHistoryReason::Continuous;return d;
}
}

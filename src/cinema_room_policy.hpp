#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <array>
namespace thief {
struct RoomExtent {uint32_t width{},height{};};
inline RoomExtent roomExtent(uint32_t width,uint32_t height,uint32_t maxWidth,uint32_t maxHeight){
 if(!width||!height||!maxWidth||!maxHeight)return {};
 const double scale=std::min({1.,4096./std::max(width,height),double(maxWidth)/width,double(maxHeight)/height});
 return {std::max(1u,uint32_t(width*scale)),std::max(1u,uint32_t(height*scale))};
}
struct RoomGains {float room{},sky{},fire{};};
inline RoomGains roomGains(float luminance){
 const float y=std::clamp(luminance,.01f,.6f);
 float t=(std::log(y)-std::log(.01f))/(std::log(.6f)-std::log(.01f));t=t*t*(3-2*t);
 // Late-evening baseline with a deliberately narrow scene-driven range.
 // Neither a black loading screen nor a white flash can leave this envelope.
 return {.14f+.04f*t,.06f+.015f*t,.22f+.04f*t};
}
class RoomBrightness {
 float filtered{.04f},target{.04f};
public:
 void sample(float value){if(std::isfinite(value)&&value>=0)target=std::clamp(value,0.f,1.f);}
 RoomGains advance(double seconds){
  if(std::isfinite(seconds)&&seconds>0){const float tau=target>filtered?2.f:1.5f;filtered+=(target-filtered)*float(-std::expm1(-std::min(seconds,.1)/tau));}
  return roomGains(filtered);
 }
 float luminance()const{return filtered;}
};
// Eight zones across top/bottom, four down each side, in screen coordinates.
// Values are linear RGB, smoothed once per XR frame, identically for both eyes.
struct RoomEdgeColor {float r{},g{},b{},pad{};};
class RoomAmbilight {
 std::array<RoomEdgeColor,24> filtered{},target{};
public:
 void sample(const float* values){for(unsigned i=0;i<24;++i){const float r=values[i*4],g=values[i*4+1],b=values[i*4+2];
  if(std::isfinite(r)&&std::isfinite(g)&&std::isfinite(b))target[i]={std::clamp(r,0.f,1.f),std::clamp(g,0.f,1.f),std::clamp(b,0.f,1.f),0};}}
 void advance(double seconds){if(!std::isfinite(seconds)||seconds<=0)return;const float alpha=float(-std::expm1(-std::min(seconds,.1)/.28));
  for(unsigned i=0;i<24;++i){filtered[i].r+=(target[i].r-filtered[i].r)*alpha;filtered[i].g+=(target[i].g-filtered[i].g)*alpha;filtered[i].b+=(target[i].b-filtered[i].b)*alpha;}}
 const auto& colors()const{return filtered;}
};
inline bool showCinemaRoom(bool enabled,bool cinema,bool anchored,bool validViews,bool shouldRender){return enabled&&cinema&&anchored&&validViews&&shouldRender;}
}

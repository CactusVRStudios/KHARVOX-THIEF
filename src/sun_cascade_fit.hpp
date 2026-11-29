#pragma once
#include <array>
#include <algorithm>
#include <cmath>

namespace thief {
// Keep the light's raster axes independent of the viewer. The native fitter
// normally rolls this basis towards the view's forward/up vector.
inline bool stableSunUp(const float* direction,std::array<float,4>& up){
 double length{};
 for(unsigned i=0;i<4;++i)if(!std::isfinite(direction[i]))return false;
 for(unsigned i=0;i<3;++i)length+=double(direction[i])*direction[i];
 if(length<.99||length>1.01||std::abs(direction[3])>1e-5)return false;
 // World up, with a deterministic nonparallel fallback for overhead light.
 up=std::abs(direction[1])<.95f?std::array<float,4>{0,1,0,0}:std::array<float,4>{1,0,0,0};
 return true;
}
struct StableSunFit {float x{},y{},radius{};};
inline bool stableSunFit(const std::array<std::array<float,4>,8>& corners,StableSunFit& out){
 std::array<double,3> center{};
 for(const auto& p:corners){
  for(float v:p)if(!std::isfinite(v))return false;
  if(std::abs(p[3]-1.f)>.001f)return false;
  for(unsigned a=0;a<3;++a)center[a]+=double(p[a])/8;
 }
 double radius2{};
 for(const auto& p:corners){double d{};for(unsigned a=0;a<3;++a)d+=(p[a]-center[a])*(p[a]-center[a]);radius2=std::max(radius2,d);}
 if(radius2<1e-6||radius2>1e10)return false;
 // A sphere around the native split is invariant under head rotation. Round
 // outward, so float noise cannot continuously rescale the shadow texels.
 // Keep native Z fitting/caster extrusion, texel snapping and visibility.
 const double radius=std::ceil((std::sqrt(radius2)+.001)*8)/8;
 out={float(center[0]),float(center[1]),float(radius)};return true;
}
}

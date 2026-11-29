#pragma once
#include <cmath>

namespace thief {
// Both the camera fit and the child view read the native weather override.
// The frozen scene supplied (NaN, NaN, NaN, 0) with a valid shadow range.
inline bool repairMissingRainDirection(float* direction){
 if(direction[3]!=0.f)return false;
 const bool zero=direction[0]==0.f&&direction[1]==0.f&&direction[2]==0.f;
 const bool missing=std::isnan(direction[0])&&std::isnan(direction[1])&&std::isnan(direction[2]);
 if(!zero&&!missing)return false;
 direction[0]=0.f;direction[1]=-1.f;direction[2]=0.f;direction[3]=0.f;
 return true;
}
// Native rain-shadow fitting orthogonalizes its chosen up vector against
// the light direction, then normalizes. Vertical rain + world-up is singular.
// Repair only that singular basis, using a deterministic WORLD axis shared by
// both eyes. Do not rotate the game camera or accept nonfinite input.
inline bool repairParallelShadowUp(float* up,const float* direction){
 float upLength{},normalLength{},dot{};
 for(unsigned i=0;i<4;++i)if(!std::isfinite(up[i])||!std::isfinite(direction[i]))return false;
 for(unsigned i=0;i<3;++i){upLength+=up[i]*up[i];normalLength+=direction[i]*direction[i];dot+=up[i]*direction[i];}
 if(normalLength<.99f||normalLength>1.01f||upLength<.99f||upLength>1.01f)return false;
 float perpendicularLength{};
 for(unsigned i=0;i<3;++i){float v=up[i]-dot/normalLength*direction[i];perpendicularLength+=v*v;}
 if(perpendicularLength>1e-8f)return false;
 unsigned axis=0;for(unsigned i=1;i<3;++i)if(std::abs(direction[i])<std::abs(direction[axis]))axis=i;
 for(unsigned i=0;i<4;++i)up[i]=i==axis?1.f:0.f;
 return true;
}
}

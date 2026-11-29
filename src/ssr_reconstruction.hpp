#pragma once
#include <array>
#include <cmath>
#include <cstddef>

namespace thief {
// Native PS_Ssr reconstructs ((2u-1)/P00, (1-2v)/P11, 1)*Z,
// then applies the three ROWS at cb0[0..2]. These rows are used ONLY here;
// normals are world-space, reflection rays use worldToScreen independently.
// Fold the missing -P20/P00 and -P21/P11 terms into those rows' Z column.
// This is a reconstruction transform, NEVER a replacement camera/normal basis.
inline bool correctSsrReconstruction(std::array<float,60>& constants,
 const std::array<float,16>& projection,const std::array<float,16>& world){
 const auto& p=projection;
 for(float v:p)if(!std::isfinite(v))return false;
 for(float v:world)if(!std::isfinite(v))return false;
 if(p[0]>=-.001f||p[5]<=.001f||std::abs(p[11]-1.f)>1e-5f||std::abs(p[15])>1e-5f)return false;
 // Refuse an unexpected layout or a second application. Native builder stores
 // the transposed camera matrix and reciprocal projection at offsets 90/94.
 for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)
  if(!std::isfinite(constants[r*4+c])||constants[r*4+c]!=world[c*4+r])return false;
 if(!std::isfinite(constants[36])||!std::isfinite(constants[37])||
    std::abs(constants[36]*p[0]-1.f)>1e-4f||std::abs(constants[37]*p[5]-1.f)>1e-4f)return false;
 const float sx=-p[8]/p[0],sy=-p[9]/p[5];
 if(std::abs(sx)>5||std::abs(sy)>5)return false;
 std::array<float,3> z{};
 for(unsigned r=0;r<3;++r){z[r]=constants[r*4+2]+sx*constants[r*4]+sy*constants[r*4+1];if(!std::isfinite(z[r]))return false;}
 for(unsigned r=0;r<3;++r)constants[r*4+2]=z[r];
 return true;
}
}

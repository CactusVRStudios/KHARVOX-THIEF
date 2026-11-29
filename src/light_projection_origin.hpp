#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace thief {
// Orthographic lights have no finite perspective center. Inverting their VP
// and dividing inverse[11] therefore cannot recover the floating origin.
// Native preparation copies Camera+1c0 verbatim to RuntimeLight+110, retaining
// that camera's origin at +240. Accept the origin only with its matching VP.
inline std::optional<std::array<float,3>> preparedOrthographicOriginDelta(
 uint32_t type,const std::array<float,16>& runtimeMatrix,
 const std::array<float,16>& preparedMatrix,const std::array<float,3>& preparedOrigin,
 const std::array<float,3>& eyeOrigin){
 if((type&0x40f)!=0x401||(type&0x70)>0x10)return {};
 for(unsigned i=0;i<16;++i)
  if(!std::isfinite(runtimeMatrix[i])||runtimeMatrix[i]!=preparedMatrix[i])return {};
 if(std::abs(runtimeMatrix[3])+std::abs(runtimeMatrix[7])+std::abs(runtimeMatrix[11])>1e-6f||
    std::abs(runtimeMatrix[15]-1)>1e-6f)return {};
 // Reject an empty or degenerate transform even if the two snapshots match.
 std::array<double,3> lengths{};
 for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)
  lengths[row]+=double(runtimeMatrix[row*4+col])*runtimeMatrix[row*4+col];
 const auto& m=runtimeMatrix;
 const double determinant=double(m[0])*(double(m[5])*m[10]-double(m[6])*m[9])-
  double(m[1])*(double(m[4])*m[10]-double(m[6])*m[8])+
  double(m[2])*(double(m[4])*m[9]-double(m[5])*m[8]);
 if(lengths[0]*lengths[1]*lengths[2]<=0||
    determinant*determinant<=1e-10*lengths[0]*lengths[1]*lengths[2])return {};
 std::array<float,3> delta{};
 for(unsigned axis=0;axis<3;++axis){
  if(!std::isfinite(preparedOrigin[axis])||!std::isfinite(eyeOrigin[axis]))return {};
  delta[axis]=eyeOrigin[axis]-preparedOrigin[axis];
  if(!std::isfinite(delta[axis]))return {};
 }
 // Cached native cameras can retain an older origin. Its explicit, validated
 // provenance permits rebasing that origin too; do not assume half an IPD.
 return delta;
}
}

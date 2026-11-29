#pragma once
#include <array>
#include <cmath>
#include <optional>

namespace thief {
// Native 1595900 computes radial flare layout about NDC (0,0), and
// 1595d10 places the quads about (width/2,height/2). With off-axis OpenXR
// projections those are not the optical center. Work in centered coordinates
// for radial distance/rotation/size, then restore the principal point once.
struct LensFlareProjection {
 float x{},y{},pixelX{},pixelY{};
 static std::optional<LensFlareProjection> make(const std::array<float,16>& p,unsigned width,unsigned height){
  for(float v:p)if(!std::isfinite(v))return {};
  if(!width||!height||width>16384||height>16384||p[0]>=0||p[5]<=0||
     std::abs(p[11]-1)>1e-5f||std::abs(p[15])>1e-5f||
     std::abs(p[8])>=1||std::abs(p[9])>=1)return {};
  // The existing authored/symmetric cinema and flat projections need no fix.
  if(p[8]==0&&p[9]==0)return {};
  return LensFlareProjection{p[8],p[9],p[8]*width*.5f,-p[9]*height*.5f};
 }
 bool center(float& ndcX,float& ndcY)const{
  const float a=ndcX-x,b=ndcY-y;
  if(!std::isfinite(a)||!std::isfinite(b))return false;
  ndcX=a;ndcY=b;return true;
 }
 bool restore(float& px,float& py)const{
  const float a=px+pixelX,b=py+pixelY;
  if(!std::isfinite(a)||!std::isfinite(b))return false;
  px=a;py=b;return true;
 }
};
}

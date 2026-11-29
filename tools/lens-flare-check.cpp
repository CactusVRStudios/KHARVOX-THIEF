#include "lens_flare_projection.hpp"
#include <cstdio>
#include <limits>

int main(){
 bool ok=true;auto expect=[&](bool yes,const char* why){if(!yes){std::printf("FAIL %s\n",why);ok=false;}};
 // Optical ray ratios are independent of off-axis viewport placement. Check
 // the native radial layout against ray-space placement, including the exact
 // five element factors seen in the active game's flare asset.
 for(unsigned width:{1160u,2000u,2496u})for(unsigned height:{1248u,2152u,2688u})
 for(float shiftX:{-.2428f,.2428f})for(float shiftY:{-.19f,0.f,.1932f}){
  std::array<float,16> p{};p[0]=-.9027f;p[5]=.8355f;p[8]=shiftX;p[9]=shiftY;p[10]=1.00001f;p[11]=1;p[14]=-.05f;
  auto fix=thief::LensFlareProjection::make(p,width,height);expect(bool(fix),"valid native off-axis perspective");if(!fix)continue;
  for(float rayX:{-.6f,0.f,.3f})for(float rayY:{-.4f,0.f,.5f})for(float radial:{1.f,.99f,.245f,.125f,.0525f,-.4f}){
   float x=rayX*p[0]+shiftX,y=rayY*p[5]+shiftY;
   expect(fix->center(x,y),"finite source");
   // Same radial distance as a symmetric projection, hence same size/fade.
   expect(std::abs(x-rayX*p[0])<1e-6f&&std::abs(y-rayY*p[5])<1e-6f,"ray-space radial coordinates");
   float px=width*.5f*(1+radial*x),py=height*.5f*(1-radial*y);
   expect(fix->restore(px,py),"finite element");
   const float projectedX=width*.5f*(1+radial*rayX*p[0]+shiftX);
   const float projectedY=height*.5f*(1-radial*rayY*p[5]-shiftY);
   expect(std::abs(px-projectedX)<.001f&&std::abs(py-projectedY)<.001f,"ghost reprojects to its correct eye ray");
   if(radial==1)expect(std::abs(px-width*.5f*(1+rayX*p[0]+shiftX))<.001f,"source glow stays on light, no added disparity");
  }
  p[8]=p[9]=0;expect(!thief::LensFlareProjection::make(p,width,height),"symmetric cinema/flat unchanged");
  p[8]=.24f;p[11]=0;expect(!thief::LensFlareProjection::make(p,width,height),"orthographic/light camera rejected");
 }
 std::array<float,16> p{};p[0]=-1;p[5]=1;p[8]=.24f;p[11]=1;
 expect(!thief::LensFlareProjection::make(p,0,2000),"zero viewport rejected");
 p[9]=std::numeric_limits<float>::quiet_NaN();expect(!thief::LensFlareProjection::make(p,2000,2000),"nonfinite projection rejected");
 std::printf("Lens flare optical-center checks: %s\n",ok?"PASS":"FAIL");return ok?0:1;
}

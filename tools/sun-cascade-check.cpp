#include "sun_cascade_fit.hpp"
#include <cstdio>
#include <limits>

int main(){
 bool ok=true;unsigned cases{};auto expect=[&](bool good,const char* text){if(!good){std::printf("FAIL %s\n",text);ok=false;}};
 // Project the SAME frustum through changing head rotations and translations
 // into a fixed light basis. The enclosing radius must not breathe, and every
 // near/far corner must remain inside the fitted XY rectangle.
 for(bool asymmetric:{false,true})for(float far:{6.f,24.f,120.f}){
  float radius{};
  for(unsigned step=0;step<360;++step){
   const double yaw=step*.0174532925199433,pitch=.7*std::sin(yaw*2);
   const double cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
   std::array<std::array<float,4>,8> corners{};unsigned i{};
   for(float z:{.05f,far})for(float x:{-1.5f,asymmetric?1.1f:1.5f})for(float y:{-1.4f,asymmetric?1.2f:1.4f}){
    const double px=x*z,py=y*z,pz=z;
    // Rigid view orientation, then arbitrary world/light origin.
    corners[i++]={float(cy*px+sy*(cp*pz-sp*py)-56.9),float(cp*py+sp*pz+10.8),float(-sy*px+cy*(cp*pz-sp*py)-21.3),1};
   }
   thief::StableSunFit fit{};expect(thief::stableSunFit(corners,fit),"finite live-sized split accepted");
   if(!step)radius=fit.radius;else expect(fit.radius==radius,"head rotation does not rescale texels");
   for(auto p:corners)expect(std::abs(p[0]-fit.x)<=fit.radius&&std::abs(p[1]-fit.y)<=fit.radius,"all native split corners retained");
   ++cases;
  }
 }
 for(std::array<float,4> d:std::array<std::array<float,4>,4>{{{.39345947f,-.89704752f,-.201235f,0},{0,1,0,0},{0,-1,0,0},{1,0,0,0}}}){
  std::array<float,4> up{};expect(thief::stableSunUp(d.data(),up),"world light direction accepted");
  float dot{};for(unsigned a=0;a<3;++a)dot+=up[a]*d[a];expect(std::abs(dot)<.95f,"overhead sun has nonparallel up");
 }
 std::array<std::array<float,4>,8> invalid{};thief::StableSunFit fit{1,2,3};
 expect(!thief::stableSunFit(invalid,fit)&&fit.x==1&&fit.y==2&&fit.radius==3,"invalid homogeneous corners leave native bounds");
 for(auto& p:invalid)p={0,0,0,1};expect(!thief::stableSunFit(invalid,fit),"degenerate frustum refused");
 invalid[0][0]=std::numeric_limits<float>::quiet_NaN();expect(!thief::stableSunFit(invalid,fit),"NaN refused");
 float absent[4]{};std::array<float,4> up{1,2,3,4};expect(!thief::stableSunUp(absent,up)&&up[0]==1&&up[3]==4,"missing light direction unchanged");
 std::printf("sun cascade checks %s (%u rotated frusta)\n",ok?"passed":"FAILED",cases);return ok?0:1;
}

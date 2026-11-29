#include "bounce_light_policy.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>
static void require(bool ok,const char* what){if(!ok){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}}
int main(){
 // Reproject arbitrary world points for two asymmetric eyes, with jitter,
 // a rotated/translated camera, near/far depth and both native buffer layouts.
 for(float center:{-.24f,.24f})for(float depth:{.07f,2.f,80.f})for(bool low:{false,true}){
  std::array<float,16> p{-1.3f,0,0,0,0,1.1f,0,0,center+.0003f,.18f-.0002f,1.00001f,1,0,0,-.05f,0};
  std::array<float,16> w{.8f,0,-.6f,0,0,1,0,0,.6f,0,.8f,0,-47,-6,-6,1};
  std::array<float,4> screen{1/p[0],1/p[5],p[10],p[14]};std::array<float,92> data{};
  float* rows=data.data()+(low?16:12);
  for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)rows[r*4+c]=w[c*4+r];
  require(thief::correctBounceReconstruction(rows,screen,p,w),"accepted native layout");
  for(float nx:{-.8f,.2f,.9f})for(float ny:{-.7f,.1f,.8f}){
   const float z=p[14]/((p[10]+p[14]/depth)-p[10]);
   const float x=(nx-p[8])*z/p[0],y=(ny-p[9])*z/p[5];
   for(unsigned r=0;r<3;++r){
    const float expected=w[r]*x+w[4+r]*y+w[8+r]*z+w[12+r];
    const float actual=rows[r*4]*(nx*z/p[0])+rows[r*4+1]*(ny*z/p[5])+rows[r*4+2]*z+rows[r*4+3];
    require(std::abs(expected-actual)<.0001f,"off-axis reconstruction roundtrip");
   }
  }
  const auto saved=data;require(!thief::correctBounceReconstruction(rows,screen,p,w)&&data==saved,"reject duplicate correction");
  p[8]=std::numeric_limits<float>::quiet_NaN();require(!thief::correctBounceReconstruction(rows,screen,p,w)&&data==saved,"reject invalid camera atomically");
 }
 thief::BouncePairSeeds seeds;std::array<unsigned char,224> l{},r{};
 auto put=[](auto& d,uint32_t seed){memcpy(d.data()+0xc8,&seed,4);};
 auto get=[](const auto& d){uint32_t seed{};memcpy(&seed,d.data()+0xc8,4);return seed;};
 put(l,123);put(r,456);require(!seeds.apply(10,2,100,1,r)&&get(r)==456,"missing first eye unchanged");
 require(seeds.apply(10,2,100,0,l)&&seeds.apply(10,2,100,1,r)&&get(r)==123,"same pair same samples");
 put(r,456);require(!seeds.apply(11,2,100,1,r)&&get(r)==456,"no previous frame reuse");
 require(!seeds.apply(10,3,100,1,r),"no history epoch reuse");
 require(!seeds.apply(10,2,101,1,r),"no different renderer reuse");
 r[4]=1;require(!seeds.apply(10,2,100,1,r),"no different light/camera reuse");
 l[4]=1;put(l,789);require(seeds.apply(11,2,100,0,l)&&seeds.apply(11,2,100,1,r)&&get(r)==789,"samples change next frame");
 std::puts("Bounce light projection and stereo sample ownership checks passed");
}

#include "area_light_projection.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>
static void require(bool ok,const char* why){if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
struct Fixture {std::array<float,83> light;std::array<float,16> world;std::array<float,3> origin;};
static double project(const std::array<float,8>& m,unsigned row,const std::array<double,3>& point){
 double value=m[row*4+3];for(unsigned a=0;a<3;++a)value+=m[row*4+a]*point[a];return value;
}
int main(int argc,char** argv){
 require(argc==2,"pass captured fixture path");FILE* f{};fopen_s(&f,argv[1],"rb");require(f!=nullptr,"open fixture");
 std::array<Fixture,6> records{};require(fread(records.data(),sizeof(Fixture),6,f)==6,"read real captured lights");fclose(f);
 std::array<std::array<float,8>,2> projections{};
 for(unsigned eye=0;eye<2;++eye){
  auto original=records[eye*3];auto& r=records[eye*3];
  auto result=thief::missingAreaLightProjection(r.light,r.world,r.origin);require(bool(result),"repair captured missing projection");projections[eye]=*result;
  require(!memcmp(&original,&r,sizeof(r)),"pure repair leaves input untouched");
  const double expected[][2]{{-1,-1},{-1,1},{1,1},{1,-1}};
  for(unsigned n=0;n<8;++n){
   std::array<double,3> point{};
   for(unsigned a=0;a<3;++a){point[a]=double(r.world[12+a])-r.origin[a];
    for(unsigned c=0;c<3;++c)point[a]+=double(r.light[55+n*3+c])*r.world[c*4+a];}
   for(unsigned row=0;row<2;++row)require(std::abs(project(*result,row,point)-expected[n%4][row])<.0002,"both ends of actual volume map to exact pixel bounds");
  }
  for(unsigned i=1;i<3;++i){auto& prepared=records[eye*3+i];
   require(!thief::missingAreaLightProjection(prepared.light,prepared.world,prepared.origin),"prepared native projection preserved");}
  auto patched=r.light;std::copy(result->begin(),result->end(),patched.begin()+30);
  require(!thief::missingAreaLightProjection(patched,r.world,r.origin),"idempotent repair");
  auto invalid=r;invalid.light[26]=0;require(!thief::missingAreaLightProjection(invalid.light,invalid.world,invalid.origin),"shadow atlas mapping must never be synthesized");
  invalid=r;uint32_t type=0x181;memcpy(&invalid.light[8],&type,4);require(!thief::missingAreaLightProjection(invalid.light,invalid.world,invalid.origin),"perspective projector unchanged");
  invalid=r;invalid.light[55]=std::numeric_limits<float>::quiet_NaN();require(!thief::missingAreaLightProjection(invalid.light,invalid.world,invalid.origin),"reject nonfinite geometry");
  invalid=r;invalid.light[80]*=2;require(!thief::missingAreaLightProjection(invalid.light,invalid.world,invalid.origin),"reject inconsistent light dimensions");
  invalid=r;invalid.light[70]+=1;require(!thief::missingAreaLightProjection(invalid.light,invalid.world,invalid.origin),"reject nonbox volume");
  invalid=r;invalid.world[0]*=2;require(!thief::missingAreaLightProjection(invalid.light,invalid.world,invalid.origin),"reject nonrigid camera");
 }
 // Same world points must receive the same rectangular coordinates in both
 // eyes, including points beyond an edge (previously XY remained zero there).
 const auto& left=records[0];
 for(double x:{-1.1,-.5,0.,.8,1.1})for(double y:{-1.1,0.,1.1}){
  std::array<double,3> point{};
  for(unsigned a=0;a<3;++a){point[a]=left.world[12+a];for(unsigned c=0;c<3;++c){
   double local=left.light[55+c]+(x+1)*.5*(left.light[64+c]-left.light[55+c])+(y+1)*.5*(left.light[58+c]-left.light[55+c]);
   point[a]+=local*left.world[c*4+a];}}
  for(unsigned eye=0;eye<2;++eye){auto relative=point;for(unsigned a=0;a<3;++a)relative[a]-=records[eye*3].origin[a];
   require(std::abs(project(projections[eye],0,relative)-x)<.0003&&std::abs(project(projections[eye],1,relative)-y)<.0003,"stereo world position invariance and outside rejection");}
 }
 std::puts("Area light: captured stereo volume, per-pixel bounds, preservation and invalid-data checks passed");
}

#include "body_visibility_policy.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <limits>
using namespace thief;
using circlevr::Vec3;
int main(int argc,char** argv){
 BodyVisibilityRegion region;
 region.arms={BodyVisibilityRegion::Arm{{.2f,1.5f,0},{.42f,1.27f,0},{.58f,1.1f,0},{.63f,1.05f,0}},BodyVisibilityRegion::Arm{{-.2f,1.5f,0},{-.42f,1.27f,0},{-.58f,1.1f,0},{-.63f,1.05f,0}}};
 region.pelvis={0,1.05f,0};
 assert(region.valid());
 assert(handSkinMaterial("objects/characters/drake/newarm-ingame:default,shader"));
 assert(handSkinMaterial("objects/characters/chloe/chloe-arms:default,shader"));
 assert(!handSkinMaterial("objects/characters/chloe/chloe-arm-bandage-clean:default,shader"));
 assert(!handSkinMaterial("objects/characters/chloe-arms/chloe-kurta:default,shader"));
 assert(!handSkinMaterial(""));
 assert(!region.triangle({.64f,1.04f,0},{.64f,1.03f,0},{.57f,1.11f,0},BodyVisibility::HandsOnly));
 assert(!region.triangle({.64f,1.04f,0},{.64f,1.03f,0},{-.64f,1.04f,0},BodyVisibility::HandsOnly));
 for(auto mode:{BodyVisibility::ArmsOnly,BodyVisibility::HandsOnly}){
  assert(region.contains({.64f,1.04f,0},mode));assert(region.contains({-.64f,1.04f,0},mode));
  assert(!region.contains({0,1.25f,0},mode));
  assert(!region.contains({.1f,.2f,0},mode));
 }
 assert(region.contains({.4f,1.3f,0},BodyVisibility::ArmsOnly));assert(!region.contains({.4f,1.3f,0},BodyVisibility::HandsOnly));
 auto child=region;for(auto& arm:child.arms){arm.shoulder=arm.shoulder*.62f;arm.elbow=arm.elbow*.62f;arm.wrist=arm.wrist*.62f;arm.palm=arm.palm*.62f;}
 child.pelvis=child.pelvis*.62f;
 assert(child.valid());assert(child.contains(Vec3{.64f,1.04f,0}*.62f,BodyVisibility::HandsOnly));
 assert(!child.contains(Vec3{.1f,.2f,0}*.62f,BodyVisibility::ArmsOnly));
 assert(!child.contains(Vec3{0,1.25f,0}*.62f,BodyVisibility::ArmsOnly));
 std::vector<Vec3> v{{.63f,1.05f,0},{.64f,1.04f,0},{.65f,1.04f,0},{0,1.2f,0},{.01f,1.2f,0},{0,1.21f,0}};
 std::vector<uint16_t> in{0,1,2,3,4,5},out;
 assert(selectBodyTriangles(region,BodyVisibility::FullBody,v,in,out)&&out==in);
 assert(selectBodyTriangles(region,BodyVisibility::HandsOnly,v,in,out)&&out==std::vector<uint16_t>({0,1,2}));
 in[5]=99;assert(!selectBodyTriangles(region,BodyVisibility::HandsOnly,v,in,out)&&out.empty());
 assert(bodyVisibilityMode("invalid")==BodyVisibility::FullBody);
 if(argc>=3){
  const auto mode=argc>=4?bodyVisibilityMode(argv[3]):BodyVisibility::HandsOnly;
  std::ifstream f(argv[1],std::ios::binary);f.read(reinterpret_cast<char*>(&region),sizeof(region));
  uint32_t meshes{};f.read(reinterpret_cast<char*>(&meshes),4);assert(f&&meshes<1024&&region.valid());
  std::ofstream obj(argv[2]);size_t offset=1;unsigned total{},selected{};
  for(unsigned n=0;n<meshes;++n){uint32_t nv{},ni{};f.read(reinterpret_cast<char*>(&nv),4);f.read(reinterpret_cast<char*>(&ni),4);assert(nv<=65536&&ni<=1000000);
   v.resize(nv);in.resize(ni);f.read(reinterpret_cast<char*>(v.data()),v.size()*sizeof(Vec3));f.read(reinterpret_cast<char*>(in.data()),in.size()*2);assert(f);
   assert(selectBodyTriangles(region,mode,v,in,out));
   total+=unsigned(in.size());selected+=unsigned(out.size());
   for(auto p:v)obj<<"v "<<p.x<<" "<<p.y<<" "<<p.z<<"\n";
   for(size_t i=0;i<out.size();i+=3)obj<<"f "<<out[i]+offset<<" "<<out[i+1]+offset<<" "<<out[i+2]+offset<<"\n";
   printf("mesh %u: hands %zu/%zu indices\n",n,out.size(),in.size());offset+=v.size();
  }
  assert(selected>100&&(mode==BodyVisibility::FullBody?selected==total:selected<total));printf("Live bind geometry: %u/%u indices\n",selected,total);
 }
 puts("Body visibility checks passed: scaled rigs, hidden legs and torso in reduced modes, wrist separation, malformed indices, native full-body identity.");
}

#include "light_projection_origin.hpp"
#include "common/mat4.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>
static void require(bool value,const char* why){if(!value){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
using M=std::array<float,16>;using V=std::array<float,3>;
struct Fixture {std::array<unsigned char,0x160> light;std::array<unsigned char,0x400> prepared,eye;};
template<class T,class Bytes>T get(const Bytes& bytes,unsigned offset){T v{};memcpy(&v,bytes.data()+offset,sizeof(v));return v;}
static std::array<double,4> transformRow(const M& m,const std::array<double,4>& point){
 std::array<double,4> out{};for(unsigned c=0;c<4;++c)for(unsigned r=0;r<4;++r)out[c]+=point[r]*m[r*4+c];return out;
}
int main(int argc,char** argv){
 require(argc==2,"pass captured fixture");FILE* f{};fopen_s(&f,argv[1],"rb");require(f!=nullptr,"open fixture");
 uint32_t count{};require(fread(&count,4,1,f)==1&&count==12,"two eyes / six real prepared lights");
 std::vector<Fixture> records(count);require(fread(records.data(),sizeof(Fixture),count,f)==count,"complete snapshots");require(fgetc(f)==EOF,"exact fixture size");fclose(f);
 double worstBefore{},worstAfter{};unsigned shadowed{},unshadowed{};
 for(const auto& r:records){
  const auto type=get<uint32_t>(r.light,0x74);const auto matrix=get<M>(r.light,0x110),prepared=get<M>(r.prepared,0x1c0);
  const auto origin=get<V>(r.prepared,0x240),eye=get<V>(r.eye,0x240),light=get<V>(r.light,0);
  const auto result=thief::preparedOrthographicOriginDelta(type,matrix,prepared,origin,eye);
  require(bool(result),"accept verified native orthographic camera");
  (r.light[0x81]==255?unshadowed:shadowed)++;
  auto fixed=matrix;for(unsigned c=0;c<4;++c){double v=fixed[12+c];for(unsigned a=0;a<3;++a)v+=double((*result)[a])*fixed[a*4+c];fixed[12+c]=float(v);}
  require(std::equal(matrix.begin(),matrix.begin()+12,fixed.begin()),"only origin translation changes; native shape, shadow scale and axes retained");
  // Same authored world points must address the native atlas/rectangle in
  // each eye exactly as they do through its original prepared light camera.
  for(double x:{-2.,0.,2.})for(double y:{-3.,0.,3.})for(double z:{-4.,0.,4.}){
   std::array<double,4> world{light[0]+x,light[1]+y,light[2]+z,1},p=world,q=world;
   for(unsigned a=0;a<3;++a){p[a]-=origin[a];q[a]-=eye[a];}
   const auto native=transformRow(matrix,p),before=transformRow(matrix,q),after=transformRow(fixed,q);
   for(unsigned c=0;c<4;++c){worstBefore=std::max(worstBefore,std::abs(before[c]-native[c]));worstAfter=std::max(worstAfter,std::abs(after[c]-native[c]));
    require(std::abs(after[c]-native[c])<.00002,"same world point, same shadow texel and light fade for both eyes");}
  }
  // Independent volume oracle: rebase the full biased shadow VP first, then
  // compose the captured view-to-relative-world transform. Compare with the
  // existing hook's translation-only correction AFTER native composition.
  auto biased=matrix;
  for(unsigned row=0;row<4;++row){biased[row*4]=.5f*(matrix[row*4]+matrix[row*4+3]);biased[row*4+1]=.5f*(matrix[row*4+3]-matrix[row*4+1]);}
  const circlevr::Mat4 relative{get<M>(r.eye,0x180)};
  auto volume=circlevr::Mat4{biased}*relative;
  auto rebased=biased;
  for(unsigned c=0;c<4;++c){double v=rebased[12+c],w=volume.m[12+c];for(unsigned a=0;a<3;++a){v+=double((*result)[a])*biased[a*4+c];w+=double((*result)[a])*biased[a*4+c];}rebased[12+c]=float(v);volume.m[12+c]=float(w);}
  const auto expected=circlevr::Mat4{rebased}*relative;
  for(unsigned i=0;i<16;++i)require(std::abs(volume.m[i]-expected.m[i])<.00002,"volume and surface use same prepared origin");
  auto stale=prepared;stale[12]+=.001f;require(!thief::preparedOrthographicOriginDelta(type,matrix,stale,origin,eye),"reject unrelated/stale camera metadata");
  require(!thief::preparedOrthographicOriginDelta(0x91,matrix,prepared,origin,eye),"perspective spotlight path unchanged");
  auto nanOrigin=origin;nanOrigin[1]=std::numeric_limits<float>::quiet_NaN();require(!thief::preparedOrthographicOriginDelta(type,matrix,prepared,nanOrigin,eye),"reject nonfinite origin");
  auto empty=M{};empty[15]=1;require(!thief::preparedOrthographicOriginDelta(type,empty,empty,origin,eye),"missing matrices remain the separate area-light fallback");
  auto older=origin;older[0]-=3;require(bool(thief::preparedOrthographicOriginDelta(type,matrix,prepared,older,eye)),"explicit cached origin is not limited to half IPD");
 }
 require(shadowed==6&&unshadowed==6,"capture covers shadowed and unshadowed/gobo projectors");
 require(worstBefore>.03&&worstAfter<.00002,"captured regression reproduced then corrected");
 std::printf("Orthographic lights: 12 captured records; worst projection error %.8f -> %.8f; surface/volume and validation checks passed\n",worstBefore,worstAfter);
}

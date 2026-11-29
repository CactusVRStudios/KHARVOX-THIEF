#include "view_world_reconstruction.hpp"
#include <cstdio>
#include <limits>
#include <algorithm>

int main(){
 bool ok=true;unsigned points{};float worst{},cloudWorst{},doubleOffsetWorst{};
 const auto expect=[&](bool v,const char* message){if(!v){std::printf("FAIL %s\n",message);ok=false;}};
 // Independent forward projection, followed by the captured cell-symbol
 // pixel shader's depth/ray reconstruction (not an inverse of the helper).
 for(float ox:{-.2425f,0.f,.2425f})for(float oy:{0.f,.1932f})
 for(float jitter:{0.f,.00043f})for(float angle:{0.f,.7f,-1.2f}){
  const float ca=std::cos(angle),sa=std::sin(angle),cb=std::cos(.31f),sb=std::sin(.31f);
  std::array<float,16> w{ca,0,-sa,0,sa*sb,cb,ca*sb,0,sa*cb,-sb,ca*cb,0,-142.86f,31.89f,93.33f,1};
  std::array<float,16> p{};p[0]=-.9027f;p[5]=.8355f;p[8]=ox+jitter;p[9]=oy-jitter;p[10]=5000/(5000.f-.05f);p[11]=1;p[14]=-.05f*p[10];
  std::array<unsigned char,0x400> camera{};std::array<unsigned char,0x430> block{};
  std::memcpy(camera.data(),w.data(),64);std::memcpy(camera.data()+0x80,p.data(),64);
  std::array<float,16> transposed{};for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)transposed[r*4+c]=p[c*4+r];
  std::memcpy(block.data()+0xc0,transposed.data(),64);
  const float j[4]{jitter,-jitter,-.0002f,.0001f};std::memcpy(block.data()+0x360,j,sizeof(j));
  float nativeRows[12]{};for(unsigned r=0;r<3;++r){nativeRows[r*4]=w[r]/p[0];nativeRows[r*4+1]=w[4+r]/p[5];nativeRows[r*4+2]=w[8+r];nativeRows[r*4+3]=w[12+r];}
  std::memcpy(block.data()+0x320,nativeRows,sizeof(nativeRows));const auto before=block;
  std::array<unsigned char,0x430> cloudBlock{};
  expect(thief::correctViewWorldReconstruction(block,camera,&cloudBlock),"native private viewport accepted");
  expect(cloudBlock==before,"screen-ray consumer retains native immutable viewport");
  for(unsigned i=0;i<block.size();++i){const bool changed=(i>=0x328&&i<0x32c)||(i>=0x338&&i<0x33c)||(i>=0x348&&i<0x34c);if(!changed)expect(block[i]==before[i],"unrelated constants unchanged");}
  float rows[12];std::memcpy(rows,block.data()+0x320,sizeof(rows));
  float cloudRows[12];std::memcpy(cloudRows,cloudBlock.data()+0x320,sizeof(cloudRows));
  for(float z:{.06f,.5f,2.f,15.f})for(float x:{-.8f,.1f,.7f})for(float y:{-.6f,.2f,.8f}){
   const float local[]{x*z,y*z,z};const float nx=p[0]*x+p[8],ny=p[5]*y+p[9];
   const float depth=p[10]+p[14]/z,rz=p[14]/(depth-p[10]);
   const float ray[]{(nx-j[0])*rz,(ny-j[1])*rz,rz};
   // Captured CloudShadow PS 2595ec11316d81de: c4[141] turns
   // normalized UV into a view ray; c4[140].zw scales the first two
   // ViewWorld columns back by P00/P11. This includes optical center AND
   // jitter, so using the decal-corrected Z column doubles the offset.
   const float u=(nx+1)*.5f,v=(1-ny)*.5f;
   const float screenRay[]{(u*2/p[0]-(1+p[8])/p[0])*rz,
    (v*-2/p[5]+(1-p[9])/p[5])*rz,rz};
   for(unsigned r=0;r<3;++r){
    float expected=w[12+r],actual=rows[r*4+3];
    for(unsigned c=0;c<3;++c){expected+=w[c*4+r]*local[c];actual+=rows[r*4+c]*ray[c];}
    const float delta=std::abs(actual-expected);worst=std::max(worst,delta);
    expect(delta<.0005f,"decal depth point reconstructed at its world position");
    const float cloud=cloudRows[r*4]*p[0]*screenRay[0]+cloudRows[r*4+1]*p[5]*screenRay[1]+cloudRows[r*4+2]*rz+cloudRows[r*4+3];
    const float broken=rows[r*4]*p[0]*screenRay[0]+rows[r*4+1]*p[5]*screenRay[1]+rows[r*4+2]*rz+rows[r*4+3];
    cloudWorst=std::max(cloudWorst,std::abs(cloud-expected));
    doubleOffsetWorst=std::max(doubleOffsetWorst,std::abs(broken-expected));
    expect(std::abs(cloud-expected)<.0005f,"cloud shadow reconstructs same world point with asymmetric jittered lens");
   }++points;
  }
  auto invalid=before;float nan=std::numeric_limits<float>::quiet_NaN();std::memcpy(invalid.data()+0x320,&nan,4);auto unchanged=invalid;
  auto cloudUnchanged=cloudBlock;
  expect(!thief::correctViewWorldReconstruction(invalid,camera,&cloudBlock)&&invalid==unchanged&&cloudBlock==cloudUnchanged,"invalid constants rejected atomically for both consumers");
  auto second=block;if(ox||oy)expect(!thief::correctViewWorldReconstruction(second,camera)&&second==block,"double correction rejected");
  else expect(block==before,"centered lens including temporal jitter unchanged");
 }
 expect(doubleOffsetWorst>1.f,"test exposes the previous double optical-center correction");
 std::printf("ViewWorld decal/cloud reconstruction: %s, %u projected points, max errors %.8f/%.8f; previous cloud error %.5f\n",ok?"PASS":"FAIL",points,worst,cloudWorst,doubleOffsetWorst);
 return ok?0:1;
}

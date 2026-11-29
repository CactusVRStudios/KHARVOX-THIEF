#include "eye_resolution.hpp"
#include "ssr_reconstruction.hpp"
#include "stereo_reflection_policy.hpp"
#include <cstdio>
#include <cstring>
#include <limits>

int main(){
 bool ok=true;auto expect=[&](bool v,const char* s){if(!v){std::printf("FAIL %s\n",s);ok=false;}};
 XrViewConfigurationView views[2]{};
 for(auto& v:views){v.recommendedImageRectWidth=2496;v.recommendedImageRectHeight=2688;v.maxImageRectWidth=v.maxImageRectHeight=8192;}
 const auto plan=thief::planDirectEyeResolution(views);
 expect(plan.width==2496&&plan.height==2688,"Quest visible allocation without overscan");
 for(auto& v:views){v.recommendedImageRectWidth=2064;v.recommendedImageRectHeight=2208;}
 const auto simulator=thief::planDirectEyeResolution(views);
 expect(simulator.width==2064&&simulator.height==2208,"simulator visible allocation");
 auto aligned=thief::planDirectEyeResolution(views,1.03);
 expect(aligned.width%8==0&&aligned.height%8==0&&aligned.width>=std::round(2064*1.03)&&aligned.width<std::round(2064*1.03)+8,"tile rounding bounded to seven pixels");
 expect(!thief::planDirectEyeResolution(views,0).width&&!thief::planDirectEyeResolution(nullptr).width,"invalid allocation rejected");
 views[1].maxImageRectWidth=1024;expect(!thief::planDirectEyeResolution(views).width,"limits of both eyes respected");views[1].maxImageRectWidth=8192;
 const XrFovf fovs[2]{{-.94f,.70f,.76f,-.96f},{-.70f,.94f,.76f,-.96f}};
 for(unsigned eye=0;eye<2;++eye){
  const auto& f=fovs[eye];auto crop=thief::planEyeOutput(views[eye],f,f);
  expect(crop.width==2064&&crop.height==2208&&crop.scaleX==1&&crop.scaleY==1&&crop.offsetX==0&&crop.offsetY==0,"asymmetric image uses full extent");
  // Independent projection oracle: project known camera-space points, then
  // execute the ACTUAL PS_Ssr arithmetic with corrected production constants.
  const float l=std::tan(f.angleLeft),r=std::tan(f.angleRight),d=std::tan(f.angleDown),u=std::tan(f.angleUp);
  for(float jitter:{0.f,.0004f})for(bool rotated:{false,true}){
   std::array<float,16> p{};p[0]=-2/(r-l);p[5]=2/(u-d);p[8]=-(r+l)/(r-l)+jitter;p[9]=-(u+d)/(u-d)-jitter;p[10]=100/(100.f-.05f);p[11]=1;p[14]=-.05f*p[10];
   // General rigid camera including yaw, pitch and world translation.
   const float a=rotated?.7f:0.f,b=rotated?-.3f:0.f,ca=std::cos(a),sa=std::sin(a),cb=std::cos(b),sb=std::sin(b);
   std::array<float,16> w{ca,0,-sa,0,sa*sb,cb,ca*sb,0,sa*cb,-sb,ca*cb,0,12,-8,3,1};
   std::array<float,60> constants{};
   for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col)constants[row*4+col]=w[col*4+row];
   constants[36]=1/p[0];constants[37]=1/p[5];constants[38]=p[10];constants[39]=p[14];
   const auto before=constants;expect(thief::correctSsrReconstruction(constants,p,w),"known native SSR layout accepted");
   for(unsigned i=0;i<60;++i)if(i!=2&&i!=6&&i!=10)expect(constants[i]==before[i],"only reconstruction Z column changes");
   for(float z:{.06f,.5f,4.f,50.f})for(float nx:{-.95f,0.f,.9f})for(float ny:{-.9f,.1f,.95f}){
    float local[]{(nx-p[8])*z/p[0],(ny-p[9])*z/p[5],z};
    float depth=p[10]+p[14]/z,rz=constants[39]/(depth-constants[38]);
    // Match shader: centered inverse scales first, then dot its stored rows.
    const float reconstructed[]{nx*rz*constants[36],ny*rz*constants[37],rz};
    for(unsigned row=0;row<3;++row){
     float expected=w[12+row],actual=constants[row*4+3];
     for(unsigned col=0;col<3;++col){expected+=w[col*4+row]*local[col];actual+=constants[row*4+col]*reconstructed[col];}
     expect(std::abs(actual-expected)<.005f+.0005f*std::abs(expected),"SSR matches world point across eye, depth, rotation and jitter");
    }
   }
   auto repeated=constants;expect(!thief::correctSsrReconstruction(repeated,p,w)&&repeated==constants,"double application refused");
   auto zeroP=p;zeroP[8]=zeroP[9]=0;auto centered=before;
   expect(thief::correctSsrReconstruction(centered,zeroP,w)&&centered==before,"centered compatibility bitwise unchanged");
   auto bad=p;bad[0]=std::numeric_limits<float>::quiet_NaN();auto untouched=before;
   expect(!thief::correctSsrReconstruction(untouched,bad,w)&&untouched==before,"bad matrices fail without partial mutation");
  }
 }
 // The opt-in SSR fallback must never alter native shadows, material data,
 // camera rows, depth, motion or the non-eye baseline pass. Cinema stereo
 // needs the same fallback as world stereo; presentation is not an exemption.
 std::array<float,60> ssr{};ssr[15]=1;ssr[36]=-1.1f;ssr[37]=1.2f;
 ssr[42]=.13f;ssr[43]=.2f;ssr[56]=1448;ssr[57]=1559;ssr[58]=1/ssr[56];ssr[59]=1/ssr[57];
 uint32_t steps=8;std::memcpy(&ssr[47],&steps,4);
 for(bool baseline:{false,true}){
  auto c=ssr;const bool changed=thief::applyStereoReflectionFallback(c,baseline);
  expect(changed==!baseline,"reflection fallback applies to any native eye, baseline remains native");
  for(unsigned i=0;i<c.size();++i)expect(c[i]==(changed&&i==43?-1:ssr[i]),"fallback changes only SSR hit acceptance");
  if(changed)for(float roughness:{0.f,.13f,.2f,1.f})
   expect(roughness>c[43],"native shader returns no SSR hit for every material roughness");
 }
 for(unsigned field:{15u,36u,37u,42u,43u,56u,57u,58u,59u}){
  auto c=ssr;c[field]=std::numeric_limits<float>::quiet_NaN();const auto before=c;
  expect(!thief::applyStereoReflectionFallback(c,false)&&!std::memcmp(c.data(),before.data(),sizeof(c)),"invalid SSR allocation fails without writes");
 }
 std::puts(ok?"direct eye projection and reflection fallback checks passed":"direct eye projection checks FAILED");return ok?0:1;
}

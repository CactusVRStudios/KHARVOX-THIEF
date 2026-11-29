#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "common/mat4.hpp"
#include "shadow_comparison.hpp"
#include "area_light_projection.hpp"
#include "native_light_origin.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <cmath>

namespace thief {
// RuntimeLight::shadowVP is relative to the once-prepared center camera.
// 18e37c0 packs its X/Y/W columns unchanged into a fresh 0x14c light record.
// Deferred lighting reconstructs positions relative to the actual raster eye.
// Rebase ONLY the record, before the native copies to both light buffers.
// Never modify the shared RuntimeLight, its shadow camera or the shadow atlas.
struct LocalShadowViews {
 static void packedLight(safetyhook::Context& c){
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(c.r13,sample))return;
  static std::array<unsigned,8> refused{};
  const auto reject=[&](unsigned reason){
   if(++refused[reason]<=2)logf("local shadow eye origin declined reason=%u frame=%llu eye=%u light=%p",reason,sample.frame,sample.eye,(void*)c.rdi);
  };
  uintptr_t camera{},packedCamera{};
  // +48 holds SceneWindow.primaryView.camera (18e4837/18e4842).
  // +80 is the render settings object, NOT the packer's camera argument.
  if(c.rax!=c.rsp+0x1f0||!readField(c.rsp+0x48,packedCamera)||
     !readField(c.r13+gameRva(0x108b0,0x10910),camera)||camera!=packedCamera){reject(0);return;}
  ShadowComparison::local(c.rax,sample);
  uint32_t type{},flags{};unsigned char protectedEye{},slot{};
  if(!readField(camera+0x3e3,protectedEye)||protectedEye!=1||
     !readField(c.rdi+0x74,type)||!readField(c.rdi+0x90,flags))return;
  if((type&0x47f)==0x401&&!(flags&0x10000000)){
   std::array<float,83> light{};std::array<float,16> world{};std::array<float,3> origin{};
   if(readField(c.rax,light)&&readField(camera+0x350,world)&&readField(camera+0x240,origin)){
    if(auto rows=missingAreaLightProjection(light,world,origin)){
     memcpy(reinterpret_cast<void*>(c.rax+0x78),rows->data(),sizeof(*rows));
     static std::atomic<unsigned> reports{};const auto n=++reports;
     if(n<=4||n%7200==0)logf("area light projection restored frame=%llu eye=%u light=%p type=%x; private unshadowed rectangle, native bounds/fade preserved",sample.frame,sample.eye,(void*)c.rdi,type);
    }
   }
  }
  const bool orthographic=(type&0x40f)==0x401&&(type&0x70)<=0x10;
  if(!(flags&0x10000000)||!readField(c.rdi+0x81,slot))return;
  // ConvertToLightDesc sets mask mode 1 (bits 9..11) for a resolved static
  // gobo. Deferred lighting projects this texture onto the receiving geometry
  // even when the spotlight never allocated a shadow map.
  uint32_t packedType{};
  const bool maskOnly=(type&0x47f)==1&&slot==255&&readField(c.rax+0x20,packedType)&&
                      (packedType&0xe00)==0x200;
  if(!orthographic&&!maskOnly&&((type&0x70)!=0x10||slot==255))return;
  circlevr::Mat4 matrix;
  std::array<float,3> light{},eyeOrigin{},delta{};
  std::array<float,12> packed{};
  if(!readField(c.rdi,light)||!readField(c.rdi+gameRva(0x110,0x120),matrix.m)||
     !readField(camera+0x240,eyeOrigin)||!readField(c.rax+0x78,packed)){reject(1);return;}
  // The native shadow family is bits4..6, independent of the light's shape
  // in the low nibble. In particular area/projector lights (..11) also use
  // these shadow maps. 18e425f selects Z instead of W only for shape1+bit10.
  const unsigned columns[]{0,1,((type&0xf)==1&&(type&0x400))?2u:3u};
  for(unsigned row=0;row<3;++row)for(unsigned component=0;component<4;++component){
   const float expected=matrix.m[component*4+columns[row]];
   if(!std::isfinite(expected)||packed[row*4+component]!=expected){reject(2);return;}
  }
  if(orthographic){
   // Includes prepared unshadowed/gobo projectors: their XY bounds also use
   // this origin, independently of whether an atlas slot exists this frame.
   const auto preparedDelta=nativeOrthographicOriginDelta(c.rdi,type,matrix.m,eyeOrigin);
   if(!preparedDelta){reject(7);return;}
   delta=*preparedDelta;
  }else{
   const auto inverse=circlevr::inverse(matrix);
   if(!inverse||std::abs(inverse->m[11])<1e-8f){reject(3);return;}
   // In native row-vector notation: (0,0,1,0) * inverse(VP) is the
   // perspective light center. Infer the origin rather than assuming it was
   // refreshed this frame; cached light cameras may retain a previous origin.
   float distance2{};
   for(unsigned axis=0;axis<3;++axis){
    const float origin=light[axis]-inverse->m[8+axis]/inverse->m[11];
    delta[axis]=eyeOrigin[axis]-origin;
    if(!std::isfinite(delta[axis])){reject(4);return;}
    distance2+=delta[axis]*delta[axis];
   }
   // The measured discrepancy is half the IPD (~0.032 m). Reject unrelated
   // cameras/layouts instead of inventing a large correction for them.
   if(distance2>1.0f){reject(5);return;}
   if(maskOnly){
    const auto exact=nativeMaskedProjectorOriginDelta(c.rdi,matrix.m,eyeOrigin,delta);
    if(!exact){reject(7);return;}
    delta=*exact;
   }
  }
  std::array<float,3> before{},after{};
  for(unsigned row=0;row<3;++row){
   before[row]=packed[row*4+3];
   double w=before[row];
   for(unsigned axis=0;axis<3;++axis)w+=double(delta[axis])*packed[row*4+axis];
   after[row]=float(w);if(!std::isfinite(after[row])){reject(6);return;}
  }
  for(unsigned row=0;row<3;++row)
   memcpy(reinterpret_cast<void*>(c.rax+0x84+row*0x10),&after[row],sizeof(float));
  static std::array<unsigned,32> reports{};const auto index=sample.eye*16+(type&0xf);
  if(sample.eye<2&&(++reports[index]<=3||reports[index]%3600==0))
   logf("local shadow eye origin corrected frame=%llu eye=%u light=%p slot=%u type=%x orthographic=%d maskOnly=%d delta=(%.6f %.6f %.6f) packedW=(%.6f %.6f %.6f)->(%.6f %.6f %.6f); fresh native light upload, shared shadow unchanged",
    sample.frame,sample.eye,(void*)c.rdi,unsigned(slot),type,orthographic,maskOnly,delta[0],delta[1],delta[2],
    before[0],before[1],before[2],after[0],after[1],after[2]);
 }
 static void install(uintptr_t base){
  // Post-call point: RAX is the freshly packed stack record, RDI RuntimeLight,
  // R13 FrameParams. Both native light-buffer copies follow this point.
  const std::array<unsigned char,5> call{0xe8,0xdc,0xee,0xff,0xff};
  const std::array<unsigned char,11> post{0x48,0x8b,0xc8,0x48,0x8d,0x94,0x24,0xa0,0,0,0};
  std::array<unsigned char,5> a{};std::array<unsigned char,11> b{};
  if(!readField(base+gameRva(0x18e48df,0x19dfcff),a)||a!=call||!readField(base+gameRva(0x18e48e4,0x19dfd04),b)||b!=post){
   logf("local shadow eye origin hook refused: native pack/copy signature mismatch");return;
  }
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x18e48e4,0x19dfd04)),packedLight));
  logf("local shadow eye origin hook installed=%d; perspective/orthographic origin and missing area-light projection repair",bool(*hook));
 }
};
}

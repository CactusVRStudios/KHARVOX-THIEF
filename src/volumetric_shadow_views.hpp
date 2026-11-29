#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "common/mat4.hpp"
#include "native_light_origin.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <cmath>

namespace thief {
// The volumetric spotlight builds a view-space shadow lookup separately from
// the deferred surface-light upload. RuntimeLight::shadowVP retains the prepared
// floating origin, whereas the private eye's relative inverse view uses its eye
// origin. Reconcile those origins in the fresh stack matrix, before it is packed
// into VolSpotLightParams::m_worldShadowMat and uploaded by the native renderer.
// No change to the RuntimeLight, shadow atlas, simulation, or pass eligibility.
struct VolumetricShadowViews {
 inline static std::array<std::atomic<unsigned>,32> reports{};
 inline static std::array<std::atomic<unsigned>,5> refusals{};
 static void packedView(safetyhook::Context& c){
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(c.r15,sample)||sample.eye>1)return;
  auto reject=[&](unsigned reason){if(refusals[reason].fetch_add(1)<2)
   logf("volumetric shadow view declined reason=%u frame=%llu eye=%u light=%p",reason,sample.frame,sample.eye,(void*)c.rdi);};
  uintptr_t camera{};uint32_t type{},flags{};unsigned char eyeFlag{};
  if(!readField(c.r15+gameRva(0x108b0,0x10910),camera)||camera!=c.r14||
     !readField(camera+0x3e3,eyeFlag)||eyeFlag!=1||
     !readField(c.rdi+0x74,type)||
     !readField(c.rdi+0x90,flags)||!(flags&0x10000000))return;
  const bool orthographic=(type&0x40f)==0x401&&(type&0x70)<=0x10;
  // For a perspective gobo without a shadow atlas, the game resolves the mask
  // at 1906d84 and chooses CS_VolSpotLightLineSampleNoShadowWithMaskCreate.
  // Its mask UV uses the same three projector rows as the shadowed shader.
  unsigned char resolvedMask{};
  const bool maskOnly=(type&0x47f)==1&&readField(c.rsp+0x55,resolvedMask)&&resolvedMask==1;
  if(!orthographic&&(type&0x70)!=0x10&&!maskOnly)return;
  circlevr::Mat4 shadow,biased,relative,result;
  std::array<float,3> light{},origin{},delta{};
  if(!readField(c.rdi,light)||!readField(c.rdi+gameRva(0x110,0x120),shadow.m)||
     !readField(camera+0x240,origin)||!readField(camera+0x180,relative.m)||
     !readField(c.rsp+gameRva(0x140,0x130),biased.m)||!readField(c.rsp+gameRva(0x180,0x170),result.m)) {reject(0);return;}
  // Confirm the exact native multiplication and shadow X/Y/W bias layout.
  const auto expected=biased*relative;
  for(unsigned i=0;i<16;++i)
   if(!std::isfinite(result.m[i])||!std::isfinite(expected.m[i])||
      std::abs(result.m[i]-expected.m[i])>0.001f*(1+std::abs(expected.m[i]))) {reject(1);return;}
  for(unsigned row=0;row<4;++row){
   const float x=.5f*(shadow.m[row*4]+shadow.m[row*4+3]);
   const float y=.5f*(shadow.m[row*4+3]-shadow.m[row*4+1]);
   if(!std::isfinite(x)||!std::isfinite(y)||
      std::abs(biased.m[row*4]-x)>.001f*(1+std::abs(x))||
      std::abs(biased.m[row*4+1]-y)>.001f*(1+std::abs(y))||
      std::abs(biased.m[row*4+3]-shadow.m[row*4+3])>.001f) {reject(2);return;}
  }
  if(orthographic){
   const auto preparedDelta=nativeOrthographicOriginDelta(c.rdi,type,shadow.m,origin);
   if(!preparedDelta){reject(3);return;}
   delta=*preparedDelta;
  }else{
   const auto inverse=circlevr::inverse(shadow);
   if(!inverse||std::abs(inverse->m[11])<1e-8f) {reject(3);return;}
   float distance2{};
   for(unsigned axis=0;axis<3;++axis){
    const float preparedOrigin=light[axis]-inverse->m[8+axis]/inverse->m[11];
    delta[axis]=origin[axis]-preparedOrigin;
    if(!std::isfinite(delta[axis])) {reject(3);return;}
    distance2+=delta[axis]*delta[axis];
   }
   if(distance2>1.f) {reject(4);return;}
   if(maskOnly){
    const auto exact=nativeMaskedProjectorOriginDelta(c.rdi,shadow.m,origin,delta);
    if(!exact){reject(3);return;}
    delta=*exact;
   }
  }
  std::array<float,4> translation{};
  for(unsigned col=0;col<4;++col){
   double value=result.m[12+col];
   for(unsigned axis=0;axis<3;++axis)value+=double(delta[axis])*biased.m[axis*4+col];
   translation[col]=float(value);
   if(!std::isfinite(translation[col])) {reject(4);return;}
  }
  memcpy(reinterpret_cast<void*>(c.rsp+gameRva(0x1b0,0x1a0)),translation.data(),16);
  const auto count=reports[sample.eye*16+(type&0xf)].fetch_add(1)+1;
  if(count<=5||count%9000==0)
   logf("volumetric shadow view corrected frame=%llu eye=%u light=%p type=%x orthographic=%d maskOnly=%d originDelta=(%.6f %.6f %.6f) lookupW=(%.6f %.6f %.6f)->(%.6f %.6f %.6f); fresh native spotlight constants, shadows retained",
    sample.frame,sample.eye,(void*)c.rdi,type,orthographic,maskOnly,delta[0],delta[1],delta[2],
    result.m[12],result.m[13],result.m[15],translation[0],translation[1],translation[3]);
 }
public:
 static void install(uintptr_t base){
  const auto call=lostLegacy()?std::array<unsigned char,5>{0xe8,0x12,0xd5,0x7,0xff}:std::array<unsigned char,5>{0xe8,0x78,0xd0,0x10,0xff};
  const auto post=lostLegacy()?std::array<unsigned char,9>{0xc5,0x78,0x10,0x84,0x24,0x70,0x1,0x0,0x0}:std::array<unsigned char,9>{0xc5,0x78,0x10,0x84,0x24,0x80,0x01,0,0};
  std::array<unsigned char,5> a{};std::array<unsigned char,9> b{};
  if(!readField(base+gameRva(0x1907c53,0x1a01b79),a)||a!=call||!readField(base+gameRva(0x1907c58,0x1a01b7e),b)||b!=post){
   logf("volumetric shadow view hook refused: native matrix/pack signature");return;
  }
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1907c58,0x1a01b7e)),packedView));
  logf("volumetric shadow view hook installed=%d; per-eye origin in native light-shaft visibility lookup",bool(*hook));
 }
};
}

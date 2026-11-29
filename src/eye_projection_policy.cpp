#include "eye_projection_policy.hpp"
#include "ssr_reconstruction.hpp"
#include "bounce_light_views.hpp"
#include "lens_flare_eye_views.hpp"
#include "lens_flare_suppression.hpp"
#include "sun_glare_suppression.hpp"
#include "stereo_reflection_fallback.hpp"
#include "native_color_capture.hpp"
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>

namespace thief {
namespace {
std::atomic<bool> ready{};
void ssrConstants(safetyhook::Context& ctx){
 NativeTemporalSample sample;
 uintptr_t params=ctx.rbp;
 if(lostLegacy()){
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  params=reinterpret_cast<uintptr_t(*)()>(base+gameRva(0x1520fc0,0x160c120))();
  uintptr_t camera{};
  if(!readField(params+gameRva(0x108b0,0x10910),camera)||camera!=ctx.rcx)return;
 }
 if(!nativeEyeTemporalSample(params,sample))return;
 // At 18ec9a8: RCX is the bound SceneView camera, RBX the freshly allocated
 // per-job SSR constants. The matrix and screenToView fields are complete.
 std::array<float,16> p{},world{};std::array<float,60> c{};
 if(!readMemory(ctx.rcx+0x80,p.data(),sizeof(p))||!readMemory(ctx.rcx,world.data(),sizeof(world))||
    !readMemory(ctx.rbx,c.data(),38*sizeof(float)))return;
 if(p[8]==0.f&&p[9]==0.f)return;
 if(!correctSsrReconstruction(c,p,world)){
  static std::atomic<unsigned> rejected{};if(rejected.fetch_add(1)<4)logf("direct eye SSR reconstruction rejected eye=%u frame=%llu camera=%p constants=%p",sample.eye,sample.frame,(void*)ctx.rcx,(void*)ctx.rbx);
  return;
 }
 // No shared camera mutation and no shader recompilation. This allocation is
 // retained by the existing native job/submission lifetime for its own eye.
 for(unsigned r=0;r<3;++r)memcpy(reinterpret_cast<void*>(ctx.rbx+(r*4+2)*sizeof(float)),&c[r*4+2],sizeof(float));
 static std::atomic<unsigned> applied[2]{};const auto n=applied[sample.eye&1].fetch_add(1);
 if(n<2||n%1800==0)logf("direct eye SSR reconstruction eye=%u frame=%llu shift=(%.6f %.6f) correction=(%.6f %.6f) count=%u",sample.eye,sample.frame,p[8],p[9],-p[8]/p[0],-p[9]/p[5],n+1);
}
}
bool installDirectEyeReconstruction(){
 LensFlareSuppression::install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
 SunGlareSuppression::install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
 StereoReflectionFallback::install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
 if(!directEyeRenderingRequested())return true;
 static std::once_flag once;std::call_once(once,[]{
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  const auto expected=lostLegacy()?std::array<unsigned char,14>{0xc5,0xfa,0x11,0x93,0x9c,0x0,0x0,0x0,0x8b,0x86,0x44,0x1,0x0,0x0}:std::array<unsigned char,14>{0xc5,0xfa,0x11,0x93,0x9c,0,0,0,0x8b,0x86,0x18,0x01,0,0};
  std::array<unsigned char,14> actual{};
  if(!readMemory(base+gameRva(0x18ec9a0,0x19e7de3),actual.data(),actual.size())||actual!=expected){logf("direct eye reconstruction refused: SSR builder signature");return;}
  auto h=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x18ec9a8,0x19e7deb)),ssrConstants);
  if(h){new safetyhook::MidHook(std::move(h));ready=LensFlareEyeViews::install(base)&&BounceLightViews::install(base);}
  logf("direct eye reconstruction installed=%d; SSR off-axis terms folded into private reconstruction rows, world/projection/depth unchanged",ready.load());
 });
 return ready.load();
}
bool directEyeReconstructionReady(){return !directEyeRenderingRequested()||ready.load();}
}

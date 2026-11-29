#include "native_resolution.hpp"
#include "scene_state.hpp"
#include "cinema_canvas.hpp"
#include <safetyhook.hpp>
#include <array>
#include <mutex>
#include <atomic>
#include <vector>
namespace {
uint32_t targetWidth{},targetHeight{};
bool fullScene{};
std::atomic<bool> applied{};
std::atomic<uint64_t> sceneExtent{};
void dimensions(safetyhook::Context& c){
 static unsigned reports{};if(reports++<4)logf("native render size request original=%ux%u XR=%ux%u",unsigned(c.rdx),unsigned(c.r8),targetWidth,targetHeight);
 c.rdx=targetWidth;c.r8=targetHeight;
}
void resolved(safetyhook::Context& c){
 auto width=uint32_t(c.rdi),height=uint32_t(c.rdi>>32);
 bool valid=width==targetWidth&&height==targetHeight;applied=valid;
 logf("native render size resolved=%ux%u matchesXR=%d; allocation verification pending",width,height,valid);
}
void recordScene(safetyhook::Context& c,bool reapply){
 if(!applied.load())return;
 // Both Display::SetResolution and RenderTargetMgr's SetNeo4KMode calculate
 // this extent. Overriding only the first left allocated textures taller than
 // the later global scene/viewport, producing clamped rows in final output.
 // Replace the packed extent at its store, before the separate 16:9 cinema
 // calculation. No rounding through an aspect-ratio float; no global patch.
 const uint64_t requested=uint64_t(targetWidth)|(uint64_t(targetHeight)<<32);
 const auto nativeCrop=c.r8;
 if(fullScene&&c.rdi==requested)c.r8=requested;
 auto width=uint32_t(c.r8),height=uint32_t(c.r8>>32);
 if(width<64||height<64||width>targetWidth||height>targetHeight){sceneExtent=0;return;}
 const auto previous=sceneExtent.exchange(c.r8);
 static std::atomic<unsigned> reports[2]{};
 if(reports[reapply].fetch_add(1)<2||previous!=c.r8)
  logf("native scene extent=%ux%u requestedAllocation=%ux%u path=%s fullScene=%d nativeCrop=%ux%u; visible density checked in XR presenter",width,height,targetWidth,targetHeight,reapply?"SetNeo4KMode":"SetResolution",fullScene,uint32_t(nativeCrop),uint32_t(nativeCrop>>32));
}
void sceneDimensions(safetyhook::Context& c){recordScene(c,false);}
void reappliedSceneDimensions(safetyhook::Context& c){recordScene(c,true);}
bool loadingCanvas(uint32_t& w,uint32_t& h){
 if(!applied.load()||!fullScene)return false;
 const auto extent=sceneExtent.load();w=uint32_t(extent);h=uint32_t(extent>>32);
 return w==targetWidth&&h==targetHeight;
}
void loadingAspect(safetyhook::Context& c){
 uint32_t w{},h{};if(!loadingCanvas(w,h))return;
 const auto r=thief::cinemaCanvasRect(w,h);
 // After the native extent load, before its spinner-aspect calculation.
 if(c.rax==(uint64_t(w)|(uint64_t(h)<<32))&&r.width&&r.height)c.rax=uint64_t(r.width)|(uint64_t(r.height)<<32);
}
template<bool alternate> void loadingPlacement(safetyhook::Context& c){
 uint32_t w{},h{};if(!loadingCanvas(w,h))return;
 // Both TLL draws use the same native routine and the same argument layout as U4.
 thief::CinemaCanvasRect input{uint32_t(c.r9),0,0,0};
 if(!thief::readField(c.rsp+0x20,input.y)||!thief::readField(c.rsp+0x28,input.width)||!thief::readField(c.rsp+0x30,input.height))return;
 const auto out=thief::loadingIndicatorRect(w,h,input);if(!out.width||!out.height)return;
 c.r9=out.x;
 memcpy(reinterpret_cast<void*>(c.rsp+0x20),&out.y,4);
 memcpy(reinterpret_cast<void*>(c.rsp+0x28),&out.width,4);
 memcpy(reinterpret_cast<void*>(c.rsp+0x30),&out.height,4);
 static unsigned reports{};if(reports++<3)logf("loading indicator in cinema canvas alternate=%d source=%ux%u authored=(%u,%u %ux%u) mapped=(%u,%u %ux%u)",alternate,w,h,input.x,input.y,input.width,input.height,out.x,out.y,out.width,out.height);
}
void installLoadingCanvas(uintptr_t base){
 const unsigned char aspect[]{0x48,0x8b,0x05,0xef,0x82,0x27,0x06,0x8d,0x14,0xc0};
 const unsigned char aspectTll[]{0x48,0x8b,0x5,0x60,0x6d,0x41,0x6,0x8d,0x14,0xc0};
 const unsigned char draw[]{0x4c,0x8b,0x05,0x22,0x4e,0x25,0x03,0x49,0x8b,0x4d,0x08,0xe8,0xb9,0xe1,0x55,0x01};
 const unsigned char drawTll[]{0x4c,0x8b,0x5,0x1a,0x2a,0x3b,0x3,0x49,0x8b,0x4d,0x8,0xe8,0xc9,0x18,0x64,0x1};
 const unsigned char alternateTll[]{0x89,0x7c,0x24,0x30,0x89,0x74,0x24,0x28,0x44,0x89,0x74,0x24,0x20,0x45,0x8b,0xcf,
  0x4c,0x8b,0x05,0x19,0x2b,0x3b,0x03,0x49,0x8b,0x4d,0x08,0xe8,0xc8,0x19,0x64,0x01};
 unsigned char a[sizeof(aspect)]{},b[sizeof(draw)]{},alt[sizeof(alternateTll)]{};
 if(!thief::readMemory(base+thief::gameRva(0x2bac1a,0x2d02e9),a,sizeof(a))||memcmp(a,thief::lostLegacy()?aspectTll:aspect,sizeof(a))||
    !thief::readMemory(base+thief::gameRva(0x2bad07,0x2d04d7),b,sizeof(b))||memcmp(b,thief::lostLegacy()?drawTll:draw,sizeof(b))||
    (thief::lostLegacy()&&(!thief::readMemory(base+0x2d03c8,alt,sizeof(alt))||memcmp(alt,alternateTll,sizeof(alt))))){logf("loading canvas adapter refused: native signature mismatch");return;}
 std::vector<safetyhook::MidHook> hooks;
 hooks.push_back(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x2bac21,0x2d02f0)),loadingAspect));
 hooks.push_back(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x2bad12,0x2d04e2)),loadingPlacement<false>));
 if(thief::lostLegacy())hooks.push_back(safetyhook::create_mid(reinterpret_cast<void*>(base+0x2d03e3),loadingPlacement<true>));
 for(const auto& hook:hooks)if(!hook){logf("loading canvas adapter refused: incomplete hook set");return;}
 new std::vector<safetyhook::MidHook>(std::move(hooks));
 logf("loading canvas adapter installed=1; native indicator aspect and position share centred 16:9 screen");
}
}
void installNativeResolutionAdapter(){
 static std::once_flag once;std::call_once(once,[]{
  wchar_t w[16]{},h[16]{};GetEnvironmentVariableW(L"THIEF_EYE_WIDTH",w,16);GetEnvironmentVariableW(L"THIEF_EYE_HEIGHT",h,16);
  targetWidth=wcstoul(w,nullptr,10);targetHeight=wcstoul(h,nullptr,10);
  if(targetWidth<64||targetHeight<64||targetWidth>16384||targetHeight>16384)return;
  wchar_t mode[2]{};GetEnvironmentVariableW(L"THIEF_NATIVE_EYE_ASPECT",mode,2);fullScene=mode[0]==L'1';
  auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  const std::array<unsigned char,10> entry{0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x4c,0x24,0x08};std::array<unsigned char,10> actual{};
  const std::array<unsigned char,7> result=thief::lostLegacy()?std::array<unsigned char,7>{0x48,0x89,0x3d,0x43,0x98,0xf3,0x04}:std::array<unsigned char,7>{0x48,0x89,0x3d,0x13,0x6b,0xe7,0x04};std::array<unsigned char,7> resultActual{};
  const std::array<unsigned char,7> extent=thief::lostLegacy()?std::array<unsigned char,7>{0x4c,0x89,0x05,0x1e,0x98,0xf3,0x04}:std::array<unsigned char,7>{0x4c,0x89,0x05,0xee,0x6a,0xe7,0x04};std::array<unsigned char,7> extentActual{};
  const std::array<unsigned char,7> reapply=thief::lostLegacy()?std::array<unsigned char,7>{0x4c,0x89,0x05,0xc6,0x99,0xf3,0x04}:std::array<unsigned char,7>{0x4c,0x89,0x05,0x96,0x6c,0xe7,0x04};std::array<unsigned char,7> reapplyActual{};
  if(!thief::readMemory(base+thief::gameRva(0x16bc3b0,0x17ad7c0),actual.data(),actual.size())||actual!=entry||!thief::readMemory(base+thief::gameRva(0x16bc3ee,0x17ad7fe),resultActual.data(),resultActual.size())||resultActual!=result||!thief::readMemory(base+thief::gameRva(0x16bc41b,0x17ad82b),extentActual.data(),extentActual.size())||extentActual!=extent||!thief::readMemory(base+thief::gameRva(0x16bc273,0x17ad683),reapplyActual.data(),reapplyActual.size())||reapplyActual!=reapply){logf("native resolution refused: signature mismatch");return;}
  std::vector<safetyhook::MidHook> hooks;
  hooks.push_back(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x16bc41b,0x17ad82b)),sceneDimensions));
  hooks.push_back(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x16bc273,0x17ad683)),reappliedSceneDimensions));
  hooks.push_back(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x16bc3ee,0x17ad7fe)),resolved));
  hooks.push_back(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x16bc3b0,0x17ad7c0)),dimensions));
  for(auto& hook:hooks)if(!hook){applied=false;sceneExtent=0;logf("native resolution refused: incomplete hook set");return;}
  new std::vector<safetyhook::MidHook>(std::move(hooks));
  if(fullScene)installLoadingCanvas(base);
  logf("native renderer resolution adapter installed=1 requested=%ux%u fullScene=%d both size paths coherent; HWND and cinema aspect policy unchanged",targetWidth,targetHeight,fullScene);
 });
}
bool matchesNativeEyeOutputSize(uint64_t width,uint32_t height){
 if(!applied.load())return matchesGameOutputSize(width,height);
 auto extent=sceneExtent.load();
 return extent&&width==uint32_t(extent)&&height==uint32_t(extent>>32);
}
bool nativeSceneRenderExtent(uint32_t& width,uint32_t& height){
 auto extent=sceneExtent.load();if(!applied.load()||!extent)return false;
 width=uint32_t(extent);height=uint32_t(extent>>32);return width>=64&&height>=64;
}

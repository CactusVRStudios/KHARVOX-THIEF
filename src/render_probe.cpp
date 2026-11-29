#include "render_probe.hpp"
#include "scene_state.hpp"
#include "native_eye_camera.hpp"
#include "native_color_capture.hpp"
#include "native_dlss.hpp"
#include "exception_probe.hpp"
#include "renderer_path_probe.hpp"
#include "camera_hook.hpp"
#include "gpu_diagnostic.hpp"
#include "focus_vignette_policy.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <wrl/client.h>

namespace {
// Bounded observation at two proven call sites. Never replay or modify native data.
struct Snapshot {
 uint64_t frame{}, simulation{}, params{}, pointers[12]{};
 uint32_t valid{}, scene{};
 std::array<unsigned char,0x400> camera[2];
};
struct Record { Snapshot prepared{}, dispatched{}; };
std::array<Record,8> records{};
std::mutex mutex;
std::atomic<bool> completed{}, flushed{}, enabled{};
size_t used{};
safetyhook::MidHook* hooks[2]{};
safetyhook::MidHook* temporalHook{};
void fogCameraAudit(safetyhook::Context& ctx){auditEffectCamera("volumetric",ctx.rdx);}
void fogLightAudit(safetyhook::Context& ctx){auditEffectCamera("volumetric-light",ctx.r9);}
void prepareNativeFocusVignette(safetyhook::Context& ctx){
 NativeTemporalSample sample{};
 if(!nativeEyeTemporalSample(thief::lostLegacy()?ctx.r14:ctx.r15,sample)||sample.eye>1||!sample.nativeHandFocus||
    sample.cinema||sample.baseline||ctx.rax!=ctx.rsi)return;
 // The native constant builder has just finished its private allocation.
 // RSI/RAX is its CPU address, R8 at entry supplies the matching render parameters. Alter it
 // before either post-processing consumer; never edit the shared settings,
 // focus task, reticle/progress UI, or a buffer already submitted to the GPU.
 std::array<float,112> constants{};
 if(!thief::readField(ctx.rsi,constants)||
    !thief::suppressNativeFocusVignette(constants,sample.nativeHandFocus,sample.cinema,sample.baseline))return;
 std::memcpy(reinterpret_cast<void*>(ctx.rsi+0xb0),&constants[44],sizeof(float));
 static std::atomic<unsigned> applied[2]{};const auto n=applied[sample.eye].fetch_add(1)+1;
 if(n<=2||n%1800==0)logf("native focus vignette suppressed eye=%u frame=%llu count=%u; private post constants, native hand action and HUD retained",sample.eye,sample.frame,n);
}
void prepareSharpModFrame(safetyhook::Context& ctx){
 if(!thief::alphaEnabled()||thief::cinemaGame())return;
 const auto scene=thief::observeScene();
 if(scene.kind!=thief::NativeScene::GameplayCandidate)return;
 // Clear the native per-frame DOF predicate for the active title before the
 // allocation, temporal resolve and both DOF variants consume
 // it. Every full-world gameplay state and owned document transition takes
 // this path. Authored film cameras, stereo cinema and menu/text screens keep
 // native focus. Do not write shared settings or skip combined bloom/tonemap.
 const auto original=unsigned(ctx.rbx&0xff);ctx.rbx&=~uintptr_t(0xff);
 static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+2000))
  logf("ALPHA sharp focus nativeDOF=%u ->0 params=%p; gameplay no-DOF path, bloom/color grading retained",original,(void*)ctx.r14);
}
void prepareVisibilityCamera(safetyhook::Context& ctx){
 latchPreparedCameraTracking(ctx.r14,ctx.rax);
 if(!nativeStereoRequested()||thief::cinemaGame())return;
 const auto scene=thief::observeScene();
 if(scene.kind!=thief::NativeScene::GameplayCandidate||thief::stereoCinemaScene(scene))return;
 auto rig=thief::stereoRig();if(!thief::stereoRigMatches(rig,scene)||rig.cinema||GetTickCount64()-rig.locatedAt>150)return;
 // 13e594: RAX is the freshly allocated primary camera copy, before storage in
 // FrameParams and all visibility/lighting preparation. Never modify its source.
 thief::NativeCameraBlock camera;
 if(!thief::readMemory(ctx.rax,camera.bytes.data(),camera.bytes.size())||!thief::widenNativeVisibilityCamera(camera,rig))return;
 memcpy(reinterpret_cast<void*>(ctx.rax),camera.bytes.data(),camera.bytes.size());
 static std::atomic<unsigned> count{};auto n=++count;
 if(n==1||n%1200==0)logf("stereo union visibility camera prepared=%u camera=%p before culling and shadow setup",n,(void*)ctx.rax);
}
void inspectSurface(const char* label,uintptr_t surface){
 uintptr_t resource{},vtable{};HMODULE module{};
 if(!thief::readField(surface+8,resource)||!thief::readField(resource,vtable)||
    !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(vtable),&module))return;
 if(module!=GetModuleHandleW(L"D3D12Core.dll")&&module!=GetModuleHandleW(L"d3d12.dll")&&module!=GetModuleHandleW(L"D3D12SDKLayers.dll")){logf("temporal surface %s: unrecognized COM owner; skipped",label);return;}
 Microsoft::WRL::ComPtr<ID3D12Resource> image;
 auto hr=reinterpret_cast<IUnknown*>(resource)->QueryInterface(IID_PPV_ARGS(&image));
 if(FAILED(hr)){logf("temporal surface %s: not ID3D12Resource hr=%08lx",label,hr);return;}
 auto d=image->GetDesc();
 logf("temporal surface %s wrapper=%p resource=%p dimension=%u size=%llux%u format=%u flags=%u",label,(void*)surface,image.Get(),d.Dimension,d.Width,d.Height,d.Format,d.Flags);
}
void postColorCandidate(safetyhook::Context& ctx){
 captureNativePostColor(ctx.rsi,ctx.r14);
 // RenderPost after its DOF/composite calls, before downstream presentation.
 // Observe only: the exact resource state/encoding must be established before copy.
 if(!nativeEyeSampleActive(ctx.rsi))return;
 {
  static std::atomic<uint64_t> next[2]{};NativeTemporalSample eye{};
  if(nativeEyeTemporalSample(ctx.rsi,eye)&&eye.eye<2){
   const auto now=GetTickCount64();auto due=next[eye.eye].load();
   if(now>=due&&next[eye.eye].compare_exchange_strong(due,now+2000)){
    unsigned char dof{};
    if(thief::alphaEnabled()&&thief::readField(ctx.rsi+0x10978,dof))
     logf("ALPHA sharp focus eye=%u frame=%llu DOF=%u",eye.eye,eye.frame,unsigned(dof));
   }
  }
 }
 static std::atomic<unsigned> observations{};if(observations.fetch_add(1)>=2)return;
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uint64_t frame{};
 thief::readField(ctx.rsi,frame);
 logf("post-color candidate reached frame=%llu params=%p deviceContext=%p; observation only",frame,(void*)ctx.rsi,(void*)ctx.r14);
 for(unsigned tag:{82u,83u}){
  uintptr_t surface{};thief::readField(base+0x64d7770+40*tag,surface);
  logf("post-color candidate tag=%u surface=%p",tag,(void*)surface);
  if(surface)inspectSurface(tag==82?"tonemapped82":"tonemappedFull83",surface);
 }
}
void temporal(safetyhook::Context& ctx){
 // At the verified call to the TAA constant builder, RSI is FrameParams,
 // RBX/RDI are the already-resolved native current/history surface wrappers.
 static std::atomic<unsigned> count{};
 if(count>=4||thief::observeScene().kind!=thief::NativeScene::GameplayCandidate)return;
 if(count.fetch_add(1)>=4)return;
 uint64_t frame{};int32_t historyTag{};thief::readField(ctx.rsi,frame);thief::readField(ctx.rsi+0xa2ec,historyTag);
 logf("temporal observed frame=%llu historyTag=%d current=%p history=%p",frame,historyTag,(void*)ctx.rbx,(void*)ctx.rdi);
 inspectSurface("current",ctx.rbx);inspectSurface("history",ctx.rdi);
}
bool snapshot(uintptr_t params,Snapshot& s){
 s.params=params;
 auto base=(uintptr_t)GetModuleHandleW(nullptr);uintptr_t simulation{};
 if(!thief::readField(params,s.frame))return false;
 if(thief::readField(base+thief::gameRva(0x3644748,0x37e0250),simulation)&&thief::readField(simulation+0x48,s.simulation))s.valid|=1;
 if(thief::readMemory(params+thief::gameRva(0x108b0,0x10910),s.pointers,sizeof(s.pointers)))s.valid|=2;
 for(unsigned i=0;i<2;++i)if(thief::readMemory(s.pointers[i],s.camera[i].data(),s.camera[i].size()))s.valid|=4u<<i;
 return true;
}
void prepared(safetyhook::Context& ctx){
 if(enabled&&!thief::lostLegacy())thief::observeNativeEyeCameras(ctx.rdi);
 if(!enabled||completed)return;
 auto scene=thief::observeScene();
 if(scene.kind!=thief::NativeScene::GameplayCandidate&&!(thief::lostLegacy()&&scene.dt>0&&!scene.loading&&thief::observeNativePlayer(scene.manager,false).rootValid))return;
 std::lock_guard lock(mutex);if(used==records.size())return;
 auto& r=records[used];
 if(snapshot(ctx.rdi,r.prepared)){r.prepared.scene=static_cast<uint32_t>(scene.kind);++used;}
}
void dispatched(safetyhook::Context& ctx){
 if(!enabled||completed)return;
 std::lock_guard lock(mutex);
 uint64_t frame{};if(!thief::readField(ctx.rdx,frame))return;
 for(size_t i=0;i<used;++i){auto& r=records[i];
  if(r.prepared.frame==frame&&r.prepared.params==ctx.rdx&&!r.dispatched.params){
   snapshot(ctx.rdx,r.dispatched);r.dispatched.scene=r.prepared.scene;
   break;
  }
 }
 if(used==records.size()){
  bool all=true;for(auto& r:records)all&=r.dispatched.params!=0;
  if(all)completed=true;
 }
}
template<size_t N> bool matches(uintptr_t p,const std::array<unsigned char,N>& expected){
 std::array<unsigned char,N> actual{};return thief::readMemory(p,actual.data(),N)&&actual==expected;
}
void installGameplayFocus(uintptr_t base){
 const auto vignetteSite=thief::gameRva(0x17341d9,0x18272c9);
 const auto focusSite=thief::gameRva(0x13fdd2,0x149a7a);
 const unsigned char displacement=thief::lostLegacy()?0xd8:0x78;
 if(matches(base+vignetteSite-6,std::array<unsigned char,14>{0x89,0x8e,0x7c,0x01,0,0,0x4c,0x8d,0x9c,0x24,0xd0,0x01,0,0})){
  auto* vignette=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+vignetteSite),prepareNativeFocusVignette));
  logf("native focus vignette hook installed=%d; full-VR native hand actions only, flat/cinema/menu unchanged",bool(*vignette));
 }else logf("native focus vignette hook refused: completed post constants signature mismatch");
 if(matches(base+focusSite,std::array<unsigned char,7>{0x41,0x88,0x9e,displacement,0x09,0x01,0x00})){
  auto* focus=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+focusSite),prepareSharpModFrame));
  logf("ALPHA sharp focus hook installed=%d; gameplay DOF disabled, cinema/menu focus and bloom/color grading retained",bool(*focus));
 }else logf("ALPHA sharp focus hook refused: preparation signature mismatch");
}
}
void installRenderProbe(){
 installExceptionProbe();
 wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_CAMERA_PROBE",flag,2);if(flag[0]!=L'1')return;
 installGameplayFocus(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
 if(thief::lostLegacy()){
  installNativeColorCapture();
  installNativeFsr();
  installNativeDlss();
  const auto image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  if(matches(image+0x1481aa,std::array<unsigned char,7>{0x49,0x89,0x86,0x10,0x09,0x01,0x00})){
   auto* visibility=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(image+0x1481aa),prepareVisibilityCamera));
   logf("TLL camera preparation installed=%d",bool(*visibility));
  }
  wchar_t logPath[2]{};if(!GetEnvironmentVariableW(L"THIEF_LOG",logPath,2))return;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  if(!matches(base+0x14c59c,std::array<unsigned char,11>{0x83,0x65,0x78,0xf0,0x48,0x8d,0x05,0x79,0x84,0xff,0xff})||
     !matches(base+0x144dcb,std::array<unsigned char,10>{0xe8,0x00,0x34,0x52,0x01,0xe8,0x9b,0xe8,0xff,0xff}))return;
  hooks[0]=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x14c59c),prepared));
  hooks[1]=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x144dcb),dispatched));
  enabled=bool(*hooks[0])&&bool(*hooks[1]);
  logf("TLL render camera observation enabled=%d; eight prepared and dispatched frames",enabled.load());
  return;
 }
 installNativeColorCapture();
 installNativeFsr();
 installNativeDlss();
 auto base=(uintptr_t)GetModuleHandleW(nullptr);
 wchar_t gpuCapture[2]{};GetEnvironmentVariableW(L"THIEF_GPU_CAPTURE",gpuCapture,2);
 wchar_t effectAudit[2]{};GetEnvironmentVariableW(L"THIEF_EFFECT_CAMERA_AUDIT",effectAudit,2);
 if(gpuCapture[0]==L'1'||effectAudit[0]==L'1'){
  if(matches(base+0x18fe290,std::array<unsigned char,7>{0x48,0x8b,0xc4,0x48,0x89,0x58,0x18})){
   auto* audit=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+0x18fe290),fogCameraAudit));logf("volumetric camera audit installed=%d",bool(*audit));
  }
  if(matches(base+0x19035e0,std::array<unsigned char,6>{0x40,0x53,0x56,0x57,0x41,0x54})){
   auto* audit=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+0x19035e0),fogLightAudit));logf("volumetric light camera audit installed=%d",bool(*audit));
  }
 }
 if(matches(base+0x192c235,std::array<unsigned char,6>{0x41,0xb8,0x2e,0,0,0})){
  auto* colorObserver=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x192c235),postColorCandidate));
  logf("post-color resource observer installed=%d; two native eye observations, no GPU mutation",bool(*colorObserver));
 }
 if(matches(base+0x13e594,std::array<unsigned char,7>{0x49,0x89,0x86,0xb0,0x08,0x01,0x00})){
  auto* visibilityHook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x13e594),prepareVisibilityCamera));
  logf("stereo union visibility preparation installed=%d",bool(*visibilityHook));
 }
 if(!matches(base+0x1428ec,std::array<unsigned char,8>{0x83,0x65,0x78,0xf0,0x48,0x8d,0x05,0xa9})||
    !matches(base+0x13b2bb,std::array<unsigned char,10>{0xe8,0xa0,0x16,0x44,0x01,0xe8,0x2b,0xe9,0xff,0xff})){
  logf("render probe refused: call-site signature mismatch");return;
 }
 hooks[0]=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+0x1428ec),prepared));
 hooks[1]=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+0x13b2bb),dispatched));
 enabled=bool(*hooks[0])&&bool(*hooks[1]);
 logf("render probe enabled=%d: eight gameplay frames, preparation -> dispatch; NO render replay",enabled.load());
 if(matches(base+0x15bc5db,std::array<unsigned char,8>{0xe8,0xe0,0xfa,0xff,0xff,0x44,0x8b,0x8e})){
  temporalHook=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+0x15bc5db),temporal));
  logf("temporal resource observer installed=%d; four observations, no resource replacement",bool(*temporalHook));
 }
}
void flushRenderProbe(){
 if(!completed||flushed.exchange(true))return;
 // All records are immutable after the release/acquire completed flag.
 wchar_t path[32768]{};auto n=GetEnvironmentVariableW(L"THIEF_LOG",path,32768);
 if(!n||n>=32768)return;
 auto name=std::wstring(path)+L".rendertrace.bin";
 HANDLE file=CreateFileW(name.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(file==INVALID_HANDLE_VALUE){logf("render trace create failed=%lu",GetLastError());return;}
 const uint32_t header[]{0x31524854,1,sizeof(Record),static_cast<uint32_t>(records.size())};DWORD done{};
 bool ok=WriteFile(file,header,sizeof(header),&done,nullptr)&&done==sizeof(header);
 ok=ok&&WriteFile(file,records.data(),sizeof(records),&done,nullptr)&&done==sizeof(records);CloseHandle(file);
 for(const auto& r:records)logf("render trace frame=%llu sim prepare=%llu dispatch=%llu valid=%x/%x params=%p cameras=%p/%p stable=%d/%d",r.prepared.frame,r.prepared.simulation,r.dispatched.simulation,r.prepared.valid,r.dispatched.valid,(void*)r.prepared.params,(void*)r.prepared.pointers[0],(void*)r.prepared.pointers[1],r.prepared.camera[0]==r.dispatched.camera[0],r.prepared.camera[1]==r.dispatched.camera[1]);
 logf("render trace saved=%d records=%zu recordBytes=%zu; same frame number alone does NOT prove replay safety",ok,records.size(),sizeof(Record));
}

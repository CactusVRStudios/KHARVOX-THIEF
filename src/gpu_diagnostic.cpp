#include "gpu_diagnostic.hpp"
#include "transport.hpp"
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "../third_party/renderdoc/renderdoc_app.h"
#include <atomic>
#include <mutex>
#include <string>
#include <cstdio>
#include <algorithm>

namespace {
RENDERDOC_API_1_6_0* api{};
std::wstring requestPath;
std::atomic<unsigned> observations{};
unsigned captures{};
}
void initializeGpuDiagnostic(){
 static std::once_flag once;std::call_once(once,[]{
  wchar_t enabled[2]{};GetEnvironmentVariableW(L"THIEF_GPU_CAPTURE",enabled,2);
  if(enabled[0]!=L'1')return;
  auto module=GetModuleHandleW(L"renderdoc.dll");
  auto get=module?reinterpret_cast<pRENDERDOC_GetAPI>(GetProcAddress(module,"RENDERDOC_GetAPI")):nullptr;
  if(!get||!get(eRENDERDOC_API_Version_1_6_0,reinterpret_cast<void**>(&api))){logf("GPU diagnostic unavailable: RenderDoc was not injected before device creation");return;}
  api->MaskOverlayBits(0,0);api->SetCaptureKeys(nullptr,0);api->SetFocusToggleKeys(nullptr,0);
  wchar_t path[32768]{};GetEnvironmentVariableW(L"THIEF_LOG",path,32768);
  requestPath=std::wstring(path)+L".gpu-request";
  logf("GPU diagnostic ready: create run.log.gpu-request during gameplay; one full D3D12 frame per request, no automatic captures");
 });
}
bool gpuDiagnosticEnabled(){return api!=nullptr;}
bool gpuDiagnosticCapturing(){return api&&api->IsFrameCapturing()!=0;}
void pollGpuDiagnostic(void* device,void* window){
 if(!api)return;
 auto n=api->GetNumCaptures();
 if(n!=captures){captures=n;char path[4096]{};uint32_t length=sizeof(path);uint64_t time{};
  if(n&&api->GetCapture(n-1,path,&length,&time))logf("GPU diagnostic saved capture=%u file=%s",n,path);
 }
 if(gpuDiagnosticCapturing()||thief::observeScene().kind!=thief::NativeScene::GameplayCandidate)return;
 if(GetFileAttributesW(requestPath.c_str())==INVALID_FILE_ATTRIBUTES)return;
 if(!DeleteFileW(requestPath.c_str()))return;
 observations=0;api->SetActiveWindow(device,window);api->SetCaptureTitle("THIEF same-state eye pair / effect camera diagnosis");
 api->TriggerCapture();logf("GPU diagnostic requested at gameplay Present; waiting for next complete native frame");
}
void auditEffectCamera(const char* stage,uintptr_t params){
 static const bool standalone=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_EFFECT_CAMERA_AUDIT",flag,2);return flag[0]==L'1';}();
 if((!standalone&&!gpuDiagnosticCapturing())||!nativeEyeSampleActive(params))return;
 unsigned index=observations.fetch_add(1);if(index>=8)return;
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t camera{},view{},viewCamera{},constants{};uint64_t frame{};
 std::array<unsigned char,0x830> bytes{};
 bool valid=thief::readField(params,frame)&&thief::readField(params+0x108b0,camera)&&
  thief::readField(base+0x62cc358,view)&&thief::readField(view+0x28,viewCamera)&&
  thief::readField(view+0x30,constants)&&thief::readMemory(camera,bytes.data(),0x400)&&
  thief::readMemory(constants,bytes.data()+0x400,0x430);
 float delta{};
 if(valid){float p[16],gpu[16];memcpy(p,bytes.data()+0x80,64);memcpy(gpu,bytes.data()+0x4c0,64);
  for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)delta=std::max(delta,std::abs(p[r*4+c]-gpu[c*4+r]));
 }
 logf("GPU effect audit index=%u stage=%s frame=%llu params=%p camera=%p viewCamera=%p valid=%d projectionDelta=%.9g",index,stage,frame,(void*)params,(void*)camera,(void*)viewCamera,valid,delta);
 if(!valid)return;
 wchar_t path[32768]{};GetEnvironmentVariableW(L"THIEF_LOG",path,32768);
 auto file=std::wstring(path)+L".effect-"+std::to_wstring(index)+L".bin";
 FILE* output{};if(!_wfopen_s(&output,file.c_str(),L"wb")){fwrite(bytes.data(),1,bytes.size(),output);fclose(output);}
}

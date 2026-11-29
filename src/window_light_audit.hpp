#pragma once
#include "lighting_surface_audit.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <filesystem>

namespace thief {
// Opt-in CPU snapshots on the same selected pair as LightingSurfaceAudit.
// No debugger attachment, thread suspension, GPU waits or native data writes.
// Large storage is on the heap; native render jobs use small fiber stacks.
class WindowLightAudit {
 struct Shot {
  std::atomic<unsigned> state{};
  NativeTemporalSample sample{};
  uintptr_t camera{},prepared{};
  unsigned kind{},count{},constantBytes{};
  std::array<unsigned char,0x400> cameraBytes{};
  std::array<unsigned char,0x488> preparedBytes{};
  std::array<unsigned char,3648> constants{};
  std::array<unsigned char,332*256> lights{};
 };
 inline static std::array<Shot,8>* shots{};
 static void capture(safetyhook::Context& c,unsigned kind){
  NativeTemporalSample sample{};
  if(!nativeEyeTemporalSample(c.rbx,sample)||sample.eye>1||sample.cinema||
     !LightingSurfaceAudit::windowConstantsSelected(sample))return;
  auto& s=(*shots)[kind*2+sample.eye];unsigned expected{};
  if(!s.state.compare_exchange_strong(expected,1))return;
  s.sample=sample;s.kind=kind;s.prepared=kind==3?c.r12:c.rsi;
  uintptr_t packed{};
  const bool vol=kind>=2;
  // Last site precedes the per-light projection loop: only its 64-byte
  // header has been initialized here. Do not read uninitialized stack data.
  s.constantBytes=kind==3?64:120;
  const auto cb=c.rsp+(kind==3?0x4a0:kind==1?0xb0:0xc0);
  bool ok=readField(c.rbx+0x108b0,s.camera)&&
   readField(s.camera,s.cameraBytes)&&s.cameraBytes[0x3e3]==1&&
   readField(s.prepared+(vol?0x70:0x3e0),s.count)&&s.count<=256&&
   readField(s.prepared+(vol?0x68:0xd8),packed)&&
   readMemory(s.prepared,s.preparedBytes.data(),vol?0x78:0x488)&&
   readMemory(cb,s.constants.data(),s.constantBytes)&&
   (!s.count||readMemory(packed,s.lights.data(),s.count*332));
  s.state.store(ok?2:4,std::memory_order_release);
 }
 static void mainCull(safetyhook::Context& c){capture(c,0);}
 static void asyncCull(safetyhook::Context& c){capture(c,1);}
 static void volumeCull(safetyhook::Context& c){capture(c,2);}
 static void volumeProjection(safetyhook::Context& c){capture(c,3);}
public:
 static void install(uintptr_t base){
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHTING_AUDIT_WINDOW",flag,2);if(flag[0]!=L'1')return;
  constexpr std::array<uintptr_t,4> sites{0x18e8a32,0x18e9122,0x18e97be,0x190384f};
  constexpr std::array<std::array<unsigned char,5>,4> expected{{
   {0x8b,0x86,0xe0,0x03,0x00},{0x8b,0x86,0xe0,0x03,0x00},
   {0x44,0x89,0xa4,0x24,0xa0},{0xc4,0xc1,0x7c,0x10,0x44}}};
  for(unsigned i=0;i<sites.size();++i){std::array<unsigned char,5> code{};
   if(!readField(base+sites[i],code)||code!=expected[i]){logf("window light audit refused: signature %u",i);return;}}
  shots=new std::array<Shot,8>;
  auto* hooks=new std::array<safetyhook::MidHook,4>;
  void(*callbacks[])(safetyhook::Context&){mainCull,asyncCull,volumeCull,volumeProjection};
  bool ok=true;for(unsigned i=0;i<sites.size();++i){(*hooks)[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+sites[i]),callbacks[i]);ok=ok&&bool((*hooks)[i]);}
  if(!ok)for(auto& hook:*hooks)hook.reset();
  logf("window light audit installed=%d; bounded internal snapshots, no hardware breakpoints",ok);
 }
 static void poll(){
  if(!shots)return;
  for(auto& s:*shots){unsigned ready=2;if(!s.state.compare_exchange_strong(ready,3))continue;
   wchar_t path[32768]{};GetEnvironmentVariableW(L"THIEF_LOG",path,32768);auto p=std::filesystem::path(path);
   p.replace_extension();p+=L".window-"+std::to_wstring(s.sample.frame)+L"-eye"+std::to_wstring(s.sample.eye)+L"-"+std::to_wstring(s.kind)+L".json";
   FILE* f{};_wfopen_s(&f,p.c_str(),L"wb");if(!f)continue;
   auto hex=[&](const auto& data,size_t n){for(size_t i=0;i<n;++i)fprintf(f,"%02x",data[i]);};
   fprintf(f,"{\"kind\":%u,\"frame\":%llu,\"eye\":%u,\"count\":%u,\"camera\":\"%llx\",\"cameraHex\":\"",s.kind,s.sample.frame,s.sample.eye,s.count,s.camera);
   hex(s.cameraBytes,s.cameraBytes.size());fprintf(f,"\",\"prepHex\":\"");hex(s.preparedBytes,s.kind>=2?0x78:0x488);
   fprintf(f,"\",\"cullHex\":\"");hex(s.constants,s.constantBytes);fprintf(f,"\",\"dataHex\":\"");hex(s.lights,s.count*332);fprintf(f,"\"}");fclose(f);
   logf("window light audit saved frame=%llu eye=%u kind=%u count=%u",s.sample.frame,s.sample.eye,s.kind,s.count);
  }
 }
};
}

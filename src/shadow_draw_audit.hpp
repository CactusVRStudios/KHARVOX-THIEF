#pragma once
#include "scene_state.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <filesystem>
#include <cstdio>

namespace thief {
// Opt-in, bounded comparison of the actual spotlight caster draws, including
// the D3D12 pipeline chosen inside each native drawable. Never changes a draw.
class ShadowDrawAudit {
 struct Record {uintptr_t object{},method{},key{},pso{};unsigned part{},stage{},draws{},indices{},pipelines{};};
 struct Scope {Record record{};bool active{};};
 inline static std::atomic<bool> installed{},collecting{};
 inline static std::mutex mutex;
 inline static std::array<Record,16384> records{};
 inline static unsigned count{},overflow{},eye{},samples[2]{};
 inline static uint64_t frame{};
 inline static std::unordered_map<void*,uintptr_t> pipelines;
 static Scope& local(){thread_local Scope scope;return scope;}
 static void enter(safetyhook::Context& c){
  auto& scope=local();scope={};if(!collecting.load(std::memory_order_acquire))return;
  unsigned pass{};if(!readField(c.rsp+0x20,pass)||pass!=7)return;
  Record r{};r.object=c.rcx;
  uint16_t part{};
  if(!readField(c.r10,r.method)||!readField(c.r15-8,r.key)||!readField(c.r15+8,part)||!readField(c.rsp+0x28,r.stage))return;
  r.part=part;scope={r,true};
 }
 static void leave(safetyhook::Context&){
  auto& scope=local();if(!scope.active)return;scope.active=false;
  std::lock_guard lock(mutex);if(count<records.size())records[count++]=scope.record;else ++overflow;
 }
public:
 static bool enabled(){return installed.load(std::memory_order_relaxed);}
 static void pipeline(void* list,void* pso){
  if(!collecting.load(std::memory_order_relaxed))return;
  std::lock_guard lock(mutex);pipelines[list]=reinterpret_cast<uintptr_t>(pso);
 }
 static void draw(void* list,unsigned vertices,unsigned instances){
  auto& s=local();if(!s.active)return;
  std::lock_guard lock(mutex);auto found=pipelines.find(list);
  const auto pso=found==pipelines.end()?0:found->second;
  if(pso!=s.record.pso){++s.record.pipelines;s.record.pso=pso;}
  ++s.record.draws;s.record.indices+=vertices*instances;
 }
 static void begin(uint64_t f,unsigned e){
  if(!enabled()||e>1)return;
  const bool sample=samples[e]<24&&(samples[e]<4||f%120==0);
  if(!sample)return;
  std::lock_guard lock(mutex);frame=f;eye=e;count=overflow=0;pipelines.clear();collecting.store(true,std::memory_order_release);
 }
 static void end(){
  if(!collecting.exchange(false,std::memory_order_acq_rel))return;
  std::lock_guard lock(mutex);++samples[eye];
  FILE* file{};wchar_t name[32768]{};
  if(GetEnvironmentVariableW(L"THIEF_LOG",name,32768)){auto p=std::filesystem::path(name);p.replace_extension(L"shadow-draws.csv");_wfopen_s(&file,p.c_str(),L"a");}
  if(file&&samples[0]+samples[1]==1)fprintf(file,"frame,eye,object,method,key,part,stage,pso,pipelines,draws,indices\n");
  unsigned draws{},unknown{};auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  for(unsigned i=0;i<count;++i){const auto& r=records[i];draws+=r.draws;if(r.draws&&!r.pso)++unknown;
   if(file)fprintf(file,"%llu,%u,%llx,%llx,%llx,%u,%u,%llx,%u,%u,%u\n",frame,eye,r.object,r.method-base,r.key,r.part,r.stage,r.pso,r.pipelines,r.draws,r.indices);
  }
  if(file)fclose(file);
  logf("shadow draw audit frame=%llu eye=%u objects=%u draws=%u unknownPipeline=%u overflow=%u; read-only spotlight casters",frame,eye,count,draws,unknown,overflow);
 }
 static void install(uintptr_t base){
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LIGHT_PASS_AUDIT",flag,2);if(flag[0]!=L'1')return;
  const unsigned char before[]{0x4c,0x8b,0xce,0x4c,0x8b,0xc7,0x49,0x8b,0xd6,0x41,0xff,0x12};
  const unsigned char after[]{0x8b,0x95,0xb0,0x1c,0,0};
  std::array<unsigned char,12> a{};std::array<unsigned char,6> b{};
  if(!readField(base+0x17744ac,a)||memcmp(a.data(),before,sizeof(before))||!readField(base+0x17744b8,b)||memcmp(b.data(),after,sizeof(after))){logf("shadow draw audit refused: call signature");return;}
  auto* first=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x17744ac),enter));
  auto* second=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x17744b8),leave));
  if(!*first||!*second){first->reset();second->reset();return;}
  installed=true;logf("shadow draw audit installed; bounded native caster and GPU pipeline comparison");
 }
};
}

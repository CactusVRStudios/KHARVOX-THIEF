#pragma once
#include "scene_state.hpp"
#include "stereo_timing.hpp"
#include <safetyhook.hpp>
#include <array>
#include <mutex>

namespace thief {
// Bounded observations of MainDrawCore's existing dispatcher/join. Never changes
// a counter, native job, dependency, camera or GPU resource.
class NativeJobAudit {
 struct Job {std::array<uintptr_t,6> refs{};};
 struct Eye {
  uint64_t frame{};unsigned eye{},count{};uintptr_t pool{},params{},camera{};DWORD beginThread{};
  int64_t start{},queued{},joined{};bool valid{};
  std::array<Job,160> jobs{};
 };
 // Native jobs can resume a render invocation on another worker. OS-thread
 // local state is not an invocation identity. Scope by frame/eye/params/camera,
 // with one admitted native invocation; refuse unexpected concurrent reentry.
 inline static std::mutex mutex;
 inline static Eye* active{};
 inline static std::array<Eye,2> eyes{};
 inline static bool installed{};
 inline static bool refused{};
 inline static unsigned completed{},attempts{},incomplete{},migrations{};
 inline static double totals[2][3]{};
 inline static unsigned samples[2]{};
 inline static constexpr std::array<size_t,6> offsets{0x0,0x18,0x40,0x80,0xa8,0xd8};
 static bool matches(const safetyhook::Context& c,const Eye& eye){
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uintptr_t params{},camera{};uint64_t frame{};
  return c.r15==base+0x62cc330&&readField(c.r15+8,params)&&params==eye.params&&
   readField(params,frame)&&frame==eye.frame&&readField(params+0x108b0,camera)&&camera==eye.camera;
 }
 static void queued(safetyhook::Context& c){
  std::lock_guard lock(mutex);auto* eye=active;if(!eye||refused||!matches(c,*eye))return;eye->queued=performanceTick();
  uint32_t count{};if(!readField(c.rbp+0xc008,count)||count>160)return;
  eye->pool=c.rbp+0x700;eye->count=count;eye->valid=true;
  if(completed>=4)return;
  for(unsigned j=0;j<count;++j)for(unsigned f=0;f<offsets.size();++f)
   if(!readField(eye->pool+j*0x128+offsets[f],eye->jobs[j].refs[f]))eye->valid=false;
 }
 static void joined(safetyhook::Context& c){std::lock_guard lock(mutex);if(active&&!refused&&matches(c,*active))active->joined=performanceTick();}
public:
 static void install(uintptr_t base){
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_RENDER_JOB_AUDIT",flag,2);if(flag[0]!=L'1')return;
  const std::array<unsigned char,7> a{0x83,0xbd,0x08,0xc0,0,0,0},b{0xc7,0x45,0x18,0x51,0,0,0};
  std::array<unsigned char,7> actual{};
  if(!readMemory(base+0x157859e,actual.data(),actual.size())||actual!=a||
     !readMemory(base+0x157862d,actual.data(),actual.size())||actual!=b){logf("native job audit refused: dispatcher/join signatures");return;}
  auto* first=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x157859e),queued));
  auto* second=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x157862d),joined));
  installed=bool(*first)&&bool(*second);
  logf("native job audit installed=%d; invocation identity, read-only ownership first4 pairs, at most256 native calls even if incomplete; no parallel execution",installed);
 }
 static void begin(uint64_t frame,unsigned which,uintptr_t params,uintptr_t camera){
  std::lock_guard lock(mutex);
  if(!installed||refused||attempts>=256||which>=2)return;
  if(active){refused=true;logf("native job audit disabled: concurrent native invocation; no render state modified");return;}
  ++attempts;auto& eye=eyes[which];eye={};eye.frame=frame;eye.eye=which;eye.params=params;eye.camera=camera;eye.beginThread=GetCurrentThreadId();eye.start=performanceTick();active=&eye;
 }
 static void end(uint64_t frame,unsigned which){
  std::lock_guard lock(mutex);auto* eye=active;
  if(!eye||eye->frame!=frame||eye->eye!=which)return;
  active=nullptr;if(refused)return;
  const auto ended=performanceTick();
  if(eye->beginThread!=GetCurrentThreadId()&&++migrations<=4)logf("native job invocation migrated frame=%llu eye=%u beginThread=%lu endThread=%lu; identity preserved",frame,which,eye->beginThread,GetCurrentThreadId());
  if(!eye->valid||!eye->queued||!eye->joined||eye->queued<eye->start||eye->joined<eye->queued||ended<eye->joined){
   if(++incomplete<=4||attempts==256)logf("native job audit incomplete eye=%u frame=%llu attempts=%u/256; sample discarded",eye->eye,eye->frame,attempts);return;
  }
  auto i=eye->eye;totals[i][0]+=performanceMs(eye->queued-eye->start);totals[i][1]+=performanceMs(eye->joined-eye->queued);totals[i][2]+=performanceMs(ended-eye->joined);++samples[i];
  if(eyes[0].frame!=eyes[1].frame||!eyes[0].valid||!eyes[1].valid||!eyes[0].joined||!eyes[1].joined)return;
  if(completed<4){
   auto& l=eyes[0];auto& r=eyes[1];
   logf("native job ownership frame=%llu jobs=(%u %u) pools=(%p %p); stack storage can be reused serially, pointer equality alone is not a race",eye->frame,l.count,r.count,(void*)l.pool,(void*)r.pool);
   const char* names[]{"deviceContext","sceneView","sceneWindow","viewConstantTables","frameParams","reflectionView"};
   for(unsigned f=0;f<offsets.size();++f){unsigned shared{};uintptr_t example{};
    for(unsigned a=0;a<l.count;++a){auto p=l.jobs[a].refs[f];if(!p)continue;for(unsigned b=0;b<r.count;++b)if(p==r.jobs[b].refs[f]){++shared;example=p;break;}}
    logf("native job alias frame=%llu field=%s offset=%zx leftJobsReferencingRightState=%u/%u example=%p; alias is not proof of mutability",eye->frame,names[f],offsets[f],shared,l.count,(void*)example);
   }
  }
  if(++completed%32==0){
   for(unsigned e=0;e<2;++e)if(samples[e])logf("native job timing eye=%u samples=%u setupAndSchedule=%.3f firstJoin=%.3f finalizeAndJoin=%.3f ms; CPU wall includes workers, not pure draw-call cost",e,samples[e],totals[e][0]/samples[e],totals[e][1]/samples[e],totals[e][2]/samples[e]);
  }
 }
};
}

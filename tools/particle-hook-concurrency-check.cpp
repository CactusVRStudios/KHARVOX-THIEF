// Exercise real SafetyHook trampolines without touching the game. The two
// nested detours use the particle composite (11 args) and batch (13 args) ABI.
// A bounded rendezvous detects serialization; it must fail with call() and
// succeed with unsafe_call(). Workers also verify private argument isolation.
#include <Windows.h>
#include <safetyhook.hpp>
#include "particle_table_read_lock.hpp"
#include "particle_origin_layout.hpp"
#include "world_effect_capture.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>
#include <stdexcept>
namespace {
constexpr unsigned workers=6;
struct Item {uintptr_t value{},result{};};
using Composite=void(*)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uint32_t,uint32_t,uint32_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
using Batch=uint32_t(*)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
safetyhook::InlineHook *compositeHook{},*batchHook{};
Composite composite{};Batch batch{};
bool serialized{};
std::atomic<unsigned> errors{},inside{},peak{};
struct Rendezvous {
 std::mutex mutex;std::condition_variable cv;unsigned arrived{};bool expired{};
 void enter(){
  std::unique_lock lock(mutex);++arrived;cv.notify_all();
  if(!expired&&!cv.wait_for(lock,std::chrono::seconds(2),[&]{return arrived==workers;})){
   expired=true;cv.notify_all();
  }
 }
} gate;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void checkParticleTableReaders(){
 alignas(8) volatile LONG64 word=1; // A native reader already owns this table.
 constexpr LONG64 writer=(std::numeric_limits<LONG64>::min)();
 require(InterlockedCompareExchange64(&word,writer,0)==1,"old exclusive snapshot loses the particle origin with another reader");
 std::array<std::thread,workers> readers;
 std::atomic<unsigned> acquired{};
 Rendezvous holding;
 for(auto& worker:readers)worker=std::thread([&]{
  thief::ParticleTableReadLock lock(&word);
  if(lock)++acquired;
  holding.enter();
 });
 for(auto& worker:readers)worker.join();
 require(!holding.expired&&acquired==workers&&word==1,"overlapping snapshots share the native reader and release only their own counts");
 {
  thief::ParticleTableReadLock lock(&word);
  require(lock&&InterlockedCompareExchange64(&word,writer,0)==2,"writer is excluded throughout a snapshot");
 }
 require(InterlockedDecrement64(&word)==0,"native reader can release after the snapshots");
 require(InterlockedCompareExchange64(&word,writer,0)==0,"native writer can acquire after the final reader");
 {thief::ParticleTableReadLock lock(&word);require(!lock,"active writer declines snapshot immediately");}
 require(InterlockedExchange64(&word,0)==writer,"declined snapshot preserves native writer ownership");
 {thief::ParticleTableReadLock lock(&word);require(bool(lock),"next draw can reacquire after writer release");}
 require(word==0,"final reader releases table");
 puts("Particle table: six simultaneous snapshots, native reader/writer interop and fallback recovery passed.");
}
uint32_t nativeBatch(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,uintptr_t e,uintptr_t f,uintptr_t g,
                     uintptr_t h,uintptr_t i,uintptr_t j,uintptr_t k,uintptr_t l,uintptr_t m){
 const auto concurrent=++inside;auto old=peak.load();while(old<concurrent&&!peak.compare_exchange_weak(old,concurrent)){}
 if(m==1)gate.enter();
 const auto result=uint32_t(a+3*b+5*c+7*d+11*e+13*f+17*g+19*h+23*i+29*j+31*k+37*l+41*m);
 --inside;return result;
}
uint32_t drawBatch(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,uintptr_t e,uintptr_t f,uintptr_t g,
                   uintptr_t h,uintptr_t i,uintptr_t j,uintptr_t k,uintptr_t l,uintptr_t m){
 return serialized?batchHook->call<uint32_t>(a,b,c,d,e,f,g,h,i,j,k,l,m):
                   batchHook->unsafe_call<uint32_t>(a,b,c,d,e,f,g,h,i,j,k,l,m);
}
void nativeComposite(uintptr_t item,uintptr_t b,uintptr_t c,uintptr_t d,uint32_t e,uint32_t f,uint32_t g,
                     uintptr_t h,uintptr_t i,uintptr_t j,uintptr_t round){
 auto& record=*reinterpret_cast<Item*>(item);
 record.result=batch(record.value,b,c,d,e,f,g,h,i,j,record.value+101,record.value+103,round);
}
void drawComposite(uintptr_t item,uintptr_t b,uintptr_t c,uintptr_t d,uint32_t e,uint32_t f,uint32_t g,
                   uintptr_t h,uintptr_t i,uintptr_t j,uintptr_t round){
 auto& source=*reinterpret_cast<Item*>(item);
 Item local=source;local.value+=17; // private replacement, as in the real draw
 const auto selected=reinterpret_cast<uintptr_t>(&local);
 if(serialized)compositeHook->call<void>(selected,b,c,d,e,f,g,h,i,j,round);
 else compositeHook->unsafe_call<void>(selected,b,c,d,e,f,g,h,i,j,round);
 source.result=local.result;
}
void* stub(void* target){
 auto* code=static_cast<unsigned char*>(VirtualAlloc(nullptr,64,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
 require(code!=nullptr,"stub allocation");
 memset(code,0x90,64);code[0]=0x48;code[1]=0xb8;memcpy(code+2,&target,8);code[10]=0xff;code[11]=0xe0;
 FlushInstructionCache(GetCurrentProcess(),code,64);return code;
}
void run(bool locked,unsigned rounds){
 serialized=locked;gate.arrived=0;gate.expired=false;inside=0;peak=0;
 std::vector<std::thread> threads;
 for(unsigned worker=0;worker<workers;++worker)threads.emplace_back([=]{
  for(unsigned round=1;round<=rounds;++round){
   const uintptr_t seed=0x100000000ull+worker*100000+round;Item item{seed,0};
   composite(reinterpret_cast<uintptr_t>(&item),seed+2,seed+3,seed+4,0x16,10,0xf1234567,seed+8,seed+9,seed+10,round);
   const auto v=seed+17;
   const auto expected=uint32_t(v+3*(seed+2)+5*(seed+3)+7*(seed+4)+11*uintptr_t(0x16)+13*uintptr_t(10)+17*uintptr_t(0xf1234567)+19*(seed+8)+23*(seed+9)+29*(seed+10)+31*(v+101)+37*(v+103)+41*uintptr_t(round));
   if(item.value!=seed||item.result!=expected)++errors;
  }
 });
 for(auto& t:threads)t.join();
 require(errors==0,"11/13-argument trampoline ABI and private data isolation");
 if(locked)require(gate.expired&&peak==1,"negative control: call() must serialize native jobs");
 else require(!gate.expired&&peak==workers,"all render workers must enter the original concurrently");
 printf("%s: peak original concurrency=%u, rendezvous timeout=%d, calls=%u, argument errors=%u\n",locked?"locked negative control":"concurrent draw",peak.load(),gate.expired,rounds*workers,errors.load());
}
}
int main(){try{
 using thief::WorldParticle;
 require(thief::worldParticle("general/particles/big4/squibs-category/explosion-fireball-flipbook:default,abc")==WorldParticle::Blast,"explosion technique label");
 require(thief::worldParticle("general/particles/big4/squibs-category/explosion-sandy-flipbook:default")==WorldParticle::Blast,"TLL grenade material");
 require(thief::worldParticle("general/particles/big4/squibs-category/explosion-puffy-flipbook:default")==WorldParticle::Blast,"TLL propane material");
 require(thief::worldParticle("general/particles/big4/water-category/splash-threshold-squib:main")==WorldParticle::WaterImpact,"water hit label");
 require(thief::worldParticle("general/particles/big4/levels/rural/foam-patch:default")==WorldParticle::Other,"ambient foam cannot trigger a hit");
 require(thief::worldParticle("general/particles/big4/squibs-category/fire-hit-2:default")==WorldParticle::Other,"impact sparks cannot trigger a blast");
 thief::WorldEffectFrames samples;
 samples.observe(19,0);samples.observe(20,1);
 require(!samples.paired(19)&&!samples.paired(20),"mixed frames must be rejected");
 samples.observe(19,1);
 require(samples.paired(19),"both original eyes of the requested frame");
 samples.observe(35,0);
 require(!samples.paired(19)&&!samples.paired(35),"overwritten and incomplete pairs must be rejected");
 for(bool legacy:{false,true}){
  const auto layout=thief::particleOriginLayout(legacy);
  std::array<unsigned char,0x740> bytes;bytes.fill(0x5b);
  auto expected=bytes;
  const float current[3]{-801.65f,-34.48f,36.79f},previous[3]{-801.68f,-34.49f,36.78f};
  const size_t native=legacy?0x6b0:0x620;
  memcpy(expected.data()+native,current,12);memcpy(expected.data()+native+16,previous,12);
  layout.rebase(bytes.data(),current,previous);
  require(bytes==expected&&layout.isOrigin(native)&&layout.isOrigin(native+16)&&
          !layout.isOrigin(legacy?0x620:0x6b0),"only current and previous native XYZ may change");
  require(layout.extent>=(legacy?0x724u:0x674u),"complete reflected global data");
 }
 checkParticleTableReaders();
 auto* cs=stub(reinterpret_cast<void*>(nativeComposite));auto* bs=stub(reinterpret_cast<void*>(nativeBatch));
 composite=reinterpret_cast<Composite>(cs);batch=reinterpret_cast<Batch>(bs);
 // Production uses the same publication order and retains these objects until
 // process exit. Test teardown occurs only after ALL callers have joined.
 batchHook=new safetyhook::InlineHook(safetyhook::create_inline(bs,reinterpret_cast<void*>(drawBatch),safetyhook::InlineHook::StartDisabled));
 compositeHook=new safetyhook::InlineHook(safetyhook::create_inline(cs,reinterpret_cast<void*>(drawComposite),safetyhook::InlineHook::StartDisabled));
 require(bool(*batchHook)&&bool(*compositeHook),"disabled trampoline creation");
 require(bool(batchHook->enable())&&bool(compositeHook->enable()),"published detour enable");
 run(true,1);run(false,2048);
 require(bool(compositeHook->disable())&&bool(batchHook->disable()),"quiescent test teardown");
 delete compositeHook;delete batchHook;VirtualFree(cs,0,MEM_RELEASE);VirtualFree(bs,0,MEM_RELEASE);
 puts("Particle concurrency, nested native calls, stack enums and private records passed.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}

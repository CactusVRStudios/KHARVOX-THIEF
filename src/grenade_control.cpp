#include "grenade_control.hpp"
#include "first_person.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>
#include <vector>
#include <cstring>
namespace thief {namespace {
uintptr_t base{};std::atomic<bool> installed{},queryReady{};
std::mutex inputMutex;GrenadeButton button;
struct Intent {NativeObjectIdentity owner;circlevr::Pose releaseView;uint64_t at{},releasedAt{};
 bool held{},cancel{},releaseValid{};} intent;
safetyhook::InlineHook* releaseHook{};
bool controller(const NativePlayerSample& p,uintptr_t& ctl){
 uintptr_t vt{},owner{},again{};
 if(!p.player||resolveNativeIdentity(playerIdentity(p),[](uintptr_t a,auto& v){return readField(a,v);})!=p.player||
    !readField(p.player,vt)||vt!=base+gameRva(0x28fd958,0x2a4bfe8)||!readField(p.player+gameRva(0x1bf0,0x1e50),ctl)||!ctl||
    !readField(ctl,vt)||vt!=base+gameRva(0x28d5208,0x2a227a0)||!readField(ctl+0x108,owner)||owner!=p.player)return false;
 return readField(p.player+gameRva(0x1bf0,0x1e50),again)&&again==ctl&&
  resolveNativeIdentity(playerIdentity(p),[](uintptr_t a,auto& v){return readField(a,v);})==p.player;
}
bool nativeContext(uintptr_t ctl,NativePlayerSample& p){
 if(!installed.load(std::memory_order_acquire)||cinemaGame()||alphaFlatTestEnabled())return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 p=observeNativePlayer(scene.manager,false);uintptr_t current{};
 return controller(p,current)&&current==ctl;
}
bool cancel(uintptr_t ctl){
 NativePlayerSample p;if(!nativeContext(ctl,p))return false;
 bool abort=false;
 {std::lock_guard lock(inputMutex);
  if(intent.owner!=playerIdentity(p))return false;
  const auto now=GetTickCount64();
  if(intent.held&&(now<intent.at||now-intent.at>250)){
   intent.held=false;intent.cancel=true;intent.releaseValid=false;intent.at=now;
  }
  abort=intent.cancel&&now>=intent.at&&now-intent.at<1000;
 }
 if(abort){unsigned state{};
  if(readField(ctl+0x120,state)&&state){
   // Native Abort: destroys the held grenade, clears the aim state and its
   // animation, without Release, ammunition consumption or projectile spawn.
   reinterpret_cast<void(*)(uintptr_t)>(base+gameRva(0xd901f0,0xe1d850))(ctl);
   logf("ALPHA grenade aim cancelled owner=%p state=%u; no throw on recenter/tracking/context loss",(void*)p.player,state);
  }
 }
 return abort;
}
void update(safetyhook::Context& c){cancel(c.rcx);}
void release(uintptr_t ctl){
 if(cancel(ctl))return;
 NativePlayerSample p;circlevr::Pose view;
 const bool owned=nativeContext(ctl,p)&&grenadeAimView(p,view);
 unsigned state{};unsigned char flags{};float velocity[4]{};
 if(owned){readField(ctl+0x120,state);readField(ctl+0x1a0,flags);readMemory(ctl+0x500,velocity,sizeof(velocity));}
 releaseHook->call<void>(ctl);
 if(owned){const auto d=circlevr::rotate(view.orientation,{0,0,1});
  logf("ALPHA grenade native release state=%u flags=%02x velocity=(%.3f %.3f %.3f) HMD=(%.4f %.4f %.4f); native spawn/ammo/ballistics retained",state,unsigned(flags),velocity[0],velocity[1],velocity[2],d.x,d.y,d.z);}
}
void pose(safetyhook::Context& c,uintptr_t ctl){
 NativePlayerSample p;circlevr::Pose view;
 if(!nativeContext(ctl,p)||!grenadeAimView(p,view))return;
 float data[8]{};if(!readMemory(c.rax,data,sizeof(data)))return;
 memcpy(data,&view.position,12);memcpy(data+4,&view.orientation,16);
 memcpy(reinterpret_cast<void*>(c.rax),data,sizeof(data));
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1)<12)logf("ALPHA grenade camera owner=%p origin=(%.3f %.3f %.3f); centered HMD, native arc/collision/range",(void*)p.player,view.position.x,view.position.y,view.position.z);
}
void poseRdi(safetyhook::Context& c){pose(c,c.rdi);}
void poseRbx(safetyhook::Context& c){pose(c,c.rbx);}
}
void setGrenadeQueryReady(bool value){queryReady.store(value,std::memory_order_release);}
bool grenadeControlReady(){return installed.load(std::memory_order_acquire)&&queryReady.load(std::memory_order_acquire);}
bool grenadeControls(const NativePlayerSample& p,NativeInputIdentity id,uint64_t session,uint64_t epoch,
 bool eligible,bool ready,bool left,bool right,uint64_t now){
 if(!grenadeControlReady())return false;
 uintptr_t ctl{};eligible=eligible&&controller(p,ctl);
 circlevr::Pose view;const bool haveView=eligible&&firstPersonView(p,view);
 std::lock_guard lock(inputMutex);
 const auto result=button.update(id,session,epoch,eligible&&haveView,ready,left,right,now);
 if(result.cancel&&intent.owner==result.cancelOwner){intent.cancel=true;intent.held=false;intent.releaseValid=false;intent.at=now;}
 if(result.down){
  // A fresh press clears a previous cancelled aim only after neutral rearm.
  intent.owner=id.actor;intent.held=true;intent.cancel=false;intent.releaseValid=false;intent.at=now;
 }else if(result.released&&intent.owner==id.actor){
  intent.held=false;intent.releaseValid=haveView;intent.releaseView=view;intent.releasedAt=now;intent.at=now;
  logf("ALPHA grenade aim released owner=%p; HMD view latched through native throw",(void*)p.player);
 }
 return result.down;
}
bool grenadeAiming(const NativePlayerSample& p){
 if(!grenadeControlReady()||cinemaGame()||alphaFlatTestEnabled())return false;
 uintptr_t ctl{};unsigned state{};if(!controller(p,ctl))return false;
 {std::lock_guard lock(inputMutex);if(intent.owner==playerIdentity(p)){
   const auto now=GetTickCount64();
   if((intent.held&&now>=intent.at&&now-intent.at<250)||
      (intent.releaseValid&&now>=intent.releasedAt&&now-intent.releasedAt<150))return true;
 }}
 return readField(ctl+0x120,state)&&state>0&&state<=8;
}
bool grenadeAimView(const NativePlayerSample& p,circlevr::Pose& view){
 if(!grenadeAiming(p))return false;
 {std::lock_guard lock(inputMutex);const auto now=GetTickCount64();
  if(intent.owner==playerIdentity(p)&&intent.releaseValid&&now>=intent.releasedAt&&now-intent.releasedAt<1500){view=intent.releaseView;return true;}
 }
 return firstPersonView(p,view);
}
void installGrenadeControl(){
 if(!alphaEnabled()||cinemaGame()||alphaFlatTestEnabled()||flatGameplayProbeEnabled()||!alphaSettings().firstPerson)return;
 static std::once_flag once;std::call_once(once,[]{
  base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  struct Site{uintptr_t rva;const char* bytes;size_t size;void(*fn)(safetyhook::Context&);};
  // Caller-local camera copies for release origin, cover origin, both native
  // velocity/ballistic branches. No camera singleton or NPC query is changed.
  const Site sites[]{
   {gameRva(0xd960d0,0xe23920),"\x48\x89\x5c\x24\x18\x48\x89\x74\x24\x20",10,update},
   {gameRva(0xd8e0e1,0xe1b591),"\xc5\xf8\x10\x44\x24\x30",6,poseRdi},
   {gameRva(0xd8dcff,0xe1b1af),"\xc4\x41\x30\x57\xc9",5,poseRbx},
   {gameRva(0xd8dda9,0xe1b259),"\xc5\xf8\x10\x40\x10",5,poseRbx},
   {gameRva(0xd9525d,0xe228ed),"\x4c\x8d\x9c\x24\xa0\x00\x00\x00",8,poseRdi},
   {gameRva(0xd953c9,0xe22a59),"\xba\x01\x00\x00\x00\x48\x8b\xcf",8,poseRdi}};
  auto match=[](uintptr_t rva,const char* bytes,size_t size){unsigned char data[24]{};return size&&size<=24&&readMemory(base+rva,data,size)&&!memcmp(data,bytes,size);};
  for(const auto& site:sites)if(!match(site.rva,site.bytes,site.size)){logf("ALPHA grenade control refused: signature %llx",site.rva);return;}
  if(!match(gameRva(0xd8e390,0xe1b900),"\x48\x89\x74\x24\x20\x55\x57\x41\x56",9)||
     !match(gameRva(0xd901f0,0xe1d850),"\x4c\x8b\xdc\x55\x56\x41\x57",7)){logf("ALPHA grenade control refused: Release/Abort signature");return;}
  auto* hooks=new std::vector<safetyhook::MidHook>;bool ok=true;
  for(const auto& site:sites){hooks->push_back(safetyhook::create_mid((void*)(base+site.rva),site.fn,safetyhook::MidHook::StartDisabled));ok=ok&&bool(hooks->back());}
  releaseHook=new safetyhook::InlineHook(safetyhook::create_inline((void*)(base+gameRva(0xd8e390,0xe1b900)),(void*)release,safetyhook::InlineHook::StartDisabled));
  ok=ok&&bool(*releaseHook);
  if(ok){for(auto& h:*hooks)if(!h.enable()){ok=false;break;}if(ok)ok=bool(releaseHook->enable());}
  if(!ok){for(auto& h:*hooks)(void)h.disable();(void)releaseHook->disable();}
  installed.store(ok,std::memory_order_release);
  logf("ALPHA grenade control installed=%d queryReady=%d; held R3 aims, release throws, recenter cancels, native grenade/dynamite physics",ok,queryReady.load());
 });
}
}

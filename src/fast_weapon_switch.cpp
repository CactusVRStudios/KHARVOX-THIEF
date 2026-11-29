#include "fast_weapon_switch.hpp"
#include "fast_weapon_switch_policy.hpp"
#include "alpha_settings.hpp"
#include "first_person.hpp"
#include "combat_control.hpp"
#include "arm_ik.hpp"
#include "manual_reload.hpp"
#include "native_hand_action.hpp"
#include "shoulder_grab.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <cstring>
#include <mutex>

namespace thief {namespace {
std::atomic<bool> ready{};
uintptr_t image(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
uintptr_t ptr(uintptr_t a){uintptr_t p{};readField(a,p);return p;}
bool signature(uintptr_t rva,const char* bytes,size_t size){
 unsigned char actual[24]{};return size<=sizeof(actual)&&readMemory(image()+rva,actual,size)&&!memcmp(actual,bytes,size);
}
NativeObjectIdentity inventory(const NativePlayerSample& p,int slot,uintptr_t& object){
 object=0;if(slot<0||slot>1)return {};
 NativeObjectIdentity id;id.handle=ptr(p.weapon+0x148+16*slot);readField(p.weapon+0x150+16*slot,id.generation);
 object=resolveNativeIdentity(id,[](uintptr_t a,auto& v){return readField(a,v);});
 if(!object||!inventoryWeaponClass(image(),ptr(object),lostLegacy())){object=0;return {};}
 return id;
}
struct Request {NativePlayerSample player;NativeObjectIdentity target;int slot;bool committed{},inside{};};
thread_local Request* request{};
void validatedSwitch(safetyhook::Context& c){
 auto* r=request;
 if(!r||r->inside||r->committed||c.rsi!=r->player.weapon)return;
 // 1017b7a is AFTER SwitchToWeapon's script/action restrictions, inventory
 // lookup and missing-target refusal, but BEFORE the animation factories.
 // Other callers, shoulder holster, NPCs and authored switches stay native.
 const auto scene=observeScene();const auto p=observeNativePlayer(scene.manager);
 uintptr_t target{};const auto id=inventory(p,r->slot,target);
 int current=-2;readField(p.weapon+0x120,current);
 if(scene.kind!=NativeScene::GameplayCandidate||p.weapon!=c.rsi||
    !fastWeaponSwitchEligible(p)||target!=c.r13||
    !fastSwitchCommit(playerIdentity(r->player),playerIdentity(p),r->target,id,
                      r->slot,int(c.r12),controllerWeaponStartup(p),current)){
  c.rip=image()+gameRva(0x1018437,0x10a35d7);return; // native false + original stack epilogue
 }
 const auto input=hands::latest();
 const bool support=twoHandAim(p,input);
 const auto oldWeapon=controllerWeaponStartup(p).weapon;
 r->inside=true;
 // Revoke both the insertion ticket and the published original part before
 // changing the inventory. This is not a reload and never consumes ammo/sound.
 cancelManualReloadForWeaponSwitch(p);
 reinterpret_cast<void(*)(uintptr_t,int,unsigned,bool)>(image()+gameRva(0x1018a10,0x10a3bb0))(p.weapon,r->slot,weaponHand(),true);
 r->committed=true;
 const auto after=controllerWeaponStartup(p);
 int selected=-2;readField(p.weapon+0x120,selected);
 const bool attached=selected==r->slot&&after.equipped()&&after.weapon==id&&after.side==after.desiredSide;
 if(attached&&support){
  transferTwoHandWeaponSupport(p,oldWeapon,id,input);
  // Immediate selection resets firing/aim presentation. Restore only an
  // actually held support grip via the original aim entry and valid graph.
  const auto anim=ptr(p.player+0x1a0),handle=ptr(anim+0x58),graph=ptr(handle);
  unsigned parameter{};
  if(anim&&handle&&graph&&readField(graph+0x1d4,parameter))
   reinterpret_cast<void(*)(uintptr_t,bool)>(image()+gameRva(0x1023660,0x10af210))(p.weapon,true);
 }
 r->inside=false;
 logf("ALPHA fast weapon switch slot=%d previous=%d attached=%d support=%d mode=%u; native permissions retained, magazine cancelled",r->slot,current,attached,support,after.mode);
 // Both helper and this native success tail clear the transient bookkeeping.
 // Do NOT run the ordinary switch tail, which publishes slot=-2 and queues Draw.
 c.rip=image()+gameRva(0x101879f,0x10a393f);
}
}
bool fastWeaponSwitchEligible(const NativePlayerSample& p){
 if(!ready||!alphaSettings().fastWeaponSwitch||alphaFlatTestEnabled()||!firstPersonActive()||
    vrInputSuspended()||!p.player||!p.weapon||!shoulderGrabContext(p.state)||nativeHandAction(p)||
    firstPersonRopePullActive(p)||ptr(p.weapon)!=image()+gameRva(0x28fa708,0x2a47f90)||ptr(p.weapon+0x108)!=p.player)return false;
 int current=-2;if(!readField(p.weapon+0x120,current))return false;
 return fastSwitchLoadout(controllerWeaponStartup(p),current);
}
bool dispatchFastWeaponSwitch(const NativePlayerSample& p,int slot){
 if(request||!fastWeaponSwitchEligible(p))return false;
 uintptr_t target{};const auto id=inventory(p,slot,target);if(!target)return false;
 Request scope{p,id,slot};request=&scope;
 // Same native method/flags that Draw/select uses. The scoped mid-hook only
 // replaces its accepted animation phase; a refused native request stays false.
 const bool accepted=reinterpret_cast<bool(*)(uintptr_t,int,bool,bool,bool)>(image()+gameRva(0x1017700,0x10a28a0))(p.weapon,slot,false,false,true);
 request=nullptr;
 return accepted;
}
void installFastWeaponSwitch(){
 if(!alphaSettings().fastWeaponSwitch||!alphaSettings().controllers||!alphaSettings().armIK||
    !alphaSettings().independentAim||alphaFlatTestEnabled())return;
 static std::once_flag once;std::call_once(once,[]{
  if(ptr(image()+gameRva(0x28fa708,0x2a47f90)+0x48)!=image()+gameRva(0x1017700,0x10a28a0)||ptr(image()+gameRva(0x28fa708,0x2a47f90)+0x50)!=image()+gameRva(0x1018a10,0x10a3bb0)||
     !signature(gameRva(0x1017700,0x10a28a0),"\x48\x89\x5c\x24\x18\x55\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57",16)||
     !signature(gameRva(0x1017b6b,0x10a2d0b),"\x4d\x85\xed\x75\x0a\x41\x83\xfc\xff\x0f\x85\xbd\x08\x00\x00",15)||
     !signature(gameRva(0x1017b7a,0x10a2d1a),lostLegacy()?"\x48\x85\xff\x74\x05\xe8\xdc\x7a\x45\x00":"\x48\x85\xff\x74\x05\xe8\xec\x69\x41\x00",10)||
     !signature(gameRva(0x1018a10,0x10a3bb0),"\x48\x83\xec\x38\xc6\x44\x24\x20\x00\xe8\xd2\xfd\xff\xff\x48\x83\xc4\x38\xc3",19)||
     !signature(gameRva(0x1018437,0x10a35d7),"\x32\xc0\xc5\xf8\x77\x48\x8b\x8d\x60\x03\x00\x00",12)||
     !signature(gameRva(0x101879f,0x10a393f),lostLegacy()?"\xc6\x86\x4a\x04\x00\x00\x00\xb0\x01\xc6\x86\x4c\x04\x00\x00\x00\xe9\x85\xfc\xff\xff":"\xc6\x86\x8a\x03\x00\x00\x00\xb0\x01\xc6\x86\x8c\x03\x00\x00\x00\xe9\x85\xfc\xff\xff",21)||
     !signature(gameRva(0x1023660,0x10af210),"\x40\x55\x56\x41\x57\x48\x81\xec\x60\x04\x00\x00",12)){
   logf("ALPHA fast weapon switch refused: native contract mismatch; ordinary selection retained");return;
  }
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(image()+gameRva(0x1017b7a,0x10a2d1a)),validatedSwitch));
  ready=bool(*hook);logf("ALPHA fast weapon switch installed=%d; right-stick-up only, checked native immediate attachment",bool(ready));
 });
}
}

#include "sniper_scope.hpp"
#include "first_person.hpp"
#include "combat_control.hpp"
#include "native_hand_action.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <mutex>

namespace thief {namespace {
std::array<safetyhook::InlineHook*,2> predicates{};
std::array<safetyhook::InlineHook*,2> hideHooks{};
std::atomic<uintptr_t> watchedMesh{};
std::atomic<uintptr_t> watchedOwnerHandle{};
std::atomic<uint32_t> watchedOwnerGeneration{};
std::atomic<bool> installed{};
uintptr_t image(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
bool playerContext(NativePlayerSample& p,SceneSample* observed=nullptr){
 const auto& s=alphaSettings();
 if(!installed.load(std::memory_order_acquire)||cinemaGame()||alphaFlatTestEnabled()||
    !s.firstPerson||!s.controllers||!s.armIK||!s.independentAim||!firstPersonActive())return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 if(observed)*observed=scene;
 p=observeNativePlayer(scene.manager);
 return p.player&&p.rootValid&&controllerWeaponState(p.body,p.state)&&!nativeHandAction(p);
}
bool nativeScope(uintptr_t weapon){
 return predicates[0]->call<bool>(weapon)||predicates[1]->call<bool>(weapon);
}
void showMesh(uintptr_t mesh,unsigned index){
 // Native paired visibility methods, including all resident LOD drawables.
 // Clear only the matching main-view exclusion (mesh bit0/drawable bit6,
 // or drawable bit7), retaining culling, shadows and unrelated flags.
 const uintptr_t show[]{gameRva(0x1660970,0x1754820),gameRva(0x16609d0,0x1754880)};
 reinterpret_cast<void(*)(uintptr_t)>(image()+show[index])(mesh);
}
template<unsigned Index> void hideMesh(uintptr_t mesh){
 // Other scene objects pay only one atomic pointer comparison. This is an
 // admission hint, never ownership: re-resolve handles and the live camera.
 const NativeObjectIdentity owner{watchedOwnerHandle.load(std::memory_order_acquire),watchedOwnerGeneration.load(std::memory_order_acquire)};
 const auto actor=resolveNativeIdentity(owner,[](uintptr_t at,auto& value){return readField(at,value);});
 uintptr_t bodyMesh{};if(actor)readField(actor+0x198,bodyMesh);
 uintptr_t anim{},node{},currentWeapon{},currentMesh{};
 if(actor&&readField(actor+gameRva(0x1b90,0x1df0),anim)&&readField(anim+0x30,node)&&readField(node+8,currentWeapon))readField(currentWeapon+0x198,currentMesh);
 // The native heap can move the weapon/mesh between Prepare and this call.
 // A cached mesh pointer alone cannot admit those relocated owned objects.
 if(mesh&&(mesh==bodyMesh||mesh==currentMesh||mesh==watchedMesh.load(std::memory_order_acquire))){
  NativePlayerSample p;SceneSample scene;
  if(playerContext(p,&scene)){
   const auto weapon=activeControllerWeapon(p);
   uintptr_t weaponMesh{};readField(weapon+0x198,weaponMesh);
   if((mesh==weaponMesh||(p.player==actor&&mesh==bodyMesh))&&ownedScopeMesh(image(),playerIdentity(p),p.player,weapon,scene.controller,weaponMesh,
      [](uintptr_t at,auto& value){return readField(at,value);},weaponHand(p.body),lostLegacy())&&nativeScope(weapon)){
    showMesh(mesh,Index);
    static std::atomic<unsigned> reports{};
    if(reports.fetch_add(1,std::memory_order_relaxed)<4)
     logf("ALPHA sniper mesh visibility retained path=%u weapon=%p mesh=%p; owned weapon-hand scoped aim only",Index,(void*)weapon,(void*)mesh);
    return;
   }
  }
 }
 hideHooks[Index]->call<void>(mesh);
}
template<unsigned Index> bool scopePredicate(uintptr_t weapon){
 // Native getters honor weapon upgrades. Leave the original data untouched
 // and reject only a true result for the current Full VR player's held gun.
 const bool native=predicates[Index]->call<bool>(weapon);
 if(!native)return false;
 NativePlayerSample p;
 if(!playerContext(p)||!ownedScopeWeapon(image(),playerIdentity(p),p.player,weapon,
    [](uintptr_t at,auto& value){return readField(at,value);},lostLegacy()))return native;
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1,std::memory_order_relaxed)<4)
  logf("ALPHA sniper scope predicate=%u suppressed weapon=%p; native aim/fire and two-hand laser retained",Index,(void*)weapon);
 return false;
}
void prepareZoom(safetyhook::Context& c){
 // CameraControlZoom::Prepare. Clear a restored/previous optional zoom latch
 // BEFORE native camera preparation, not on an eye render or after the HUD.
 // The original function recomputes scope/FOV/DOF state through the getters.
 watchedMesh.store(0,std::memory_order_release);
 watchedOwnerHandle.store(0,std::memory_order_release);
 NativePlayerSample p;if(!playerContext(p))return;
 if(!ownedScopeWeapon(image(),playerIdentity(p),p.player,activeControllerWeapon(p),
    [](uintptr_t at,auto& value){return readField(at,value);},lostLegacy()))return;
 uintptr_t vt{};NativeObjectIdentity target;
 if(!readField(c.rcx,vt)||vt!=image()+gameRva(0x284acb0,0x2992170)||
    !readField(c.rcx+0x108,target.handle)||!readField(c.rcx+0x110,target.generation)||
    target!=playerIdentity(p)||resolveNativeIdentity(target,[](uintptr_t at,auto& value){return readField(at,value);})!=p.player)return;
 const auto weapon=activeControllerWeapon(p);uintptr_t mesh{};
 if(readField(weapon+0x198,mesh)&&
    ownedScopeMesh(image(),playerIdentity(p),p.player,weapon,c.rcx,mesh,
      [](uintptr_t at,auto& value){return readField(at,value);},weaponHand(p.body),lostLegacy())&&nativeScope(weapon)){
  watchedMesh.store(mesh,std::memory_order_release);
  watchedOwnerGeneration.store(p.generation,std::memory_order_release);
  watchedOwnerHandle.store(p.handle,std::memory_order_release);
  // Visibility can already have been latched before this Prepare, including
  // the first aim frame or a restored save. Repair both native draw exclusions
  // here, before rendering, and intercept subsequent hide requests above.
  showMesh(mesh,0);showMesh(mesh,1);
  uintptr_t bodyMesh{};if(readField(p.player+0x198,bodyMesh)&&bodyMesh){showMesh(bodyMesh,0);showMesh(bodyMesh,1);}
 }
 unsigned char extra{};
 if(!readField(c.rcx+gameRva(0x60a4,0x6164),extra)||!extra)return;
 // Verified native virtual+2d0 reset method, also used when leaving scope.
 reinterpret_cast<void(*)(uintptr_t)>(image()+gameRva(0x7471a0,0x794690))(c.rcx);
}
bool signature(uintptr_t at,const char* expected,size_t count){
 std::array<unsigned char,24> bytes{};
 return count<=bytes.size()&&readMemory(image()+at,bytes.data(),count)&&!memcmp(bytes.data(),expected,count);
}
}
void installSniperScope(){
 if(cinemaGame()||!alphaEnabled()||alphaFlatTestEnabled())return;
 static std::once_flag once;std::call_once(once,[]{
  // 143b410 = optional scope support (config+273 / upgrade7+0).
  // 143b4e0 = scope on normal aim (config+274 / upgrade7+1).
  // Both feed native scoped aiming, DOF and breathing branches.
  if(!signature(gameRva(0x143b410,0x15076d0),lostLegacy()?"\x40\x53\x48\x83\xec\x20\x8b\x99\x60\x08\x00\x00\x48\x8d\x91\x66\x08\x00\x00":"\x40\x53\x48\x83\xec\x20\x8b\x99\x20\x08\x00\x00\x48\x8d\x91\x26\x08\x00\x00",19)||
     !signature(gameRva(0x143b4e0,0x15077a0),lostLegacy()?"\x40\x53\x48\x83\xec\x20\x8b\x99\x60\x08\x00\x00\x48\x8d\x91\x66\x08\x00\x00":"\x40\x53\x48\x83\xec\x20\x8b\x99\x20\x08\x00\x00\x48\x8d\x91\x26\x08\x00\x00",19)||
     !signature(gameRva(0x74a5d0,0x797c40),lostLegacy()?"\x40\x53\x41\x55\x41\x56\x41\x57\x48\x81\xec\x98\x03\x00\x00":"\x40\x53\x41\x55\x41\x56\x41\x57\x48\x81\xec\x48\x03\x00\x00",15)||
     !signature(gameRva(0x7471a0,0x794690),lostLegacy()?"\xc6\x81\x64\x61\x00\x00\x00\xc3":"\xc6\x81\xa4\x60\x00\x00\x00\xc3",8)||
     !signature(gameRva(0x1660490,0x1754340),"\x83\x49\x18\x01\x45\x33\xc0\x4c\x8b\xc9\x44\x39\x41\x14\x76\x4c",16)||
     !signature(gameRva(0x16604f0,0x17543a0),"\x45\x33\xc0\x4c\x8b\xc9\x44\x39\x41\x14\x76\x53",12)||
     !signature(gameRva(0x1660970,0x1754820),"\x83\x61\x18\xfe\x45\x33\xc0\x4c\x8b\xc9\x44\x39\x41\x14\x76\x4c",16)||
     !signature(gameRva(0x16609d0,0x1754880),"\x45\x33\xc0\x4c\x8b\xc9\x44\x39\x41\x14\x76\x53",12)||
     !signature(gameRva(0x1660a12,0x17548c2),"\x81\x61\x18\x7f\xff\xff\xff",7)){
   logf("ALPHA sniper fallback refused: native scope signatures mismatch");return;
  }
  predicates[0]=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0x143b410,0x15076d0)),(void*)scopePredicate<0>,safetyhook::InlineHook::StartDisabled));
  predicates[1]=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0x143b4e0,0x15077a0)),(void*)scopePredicate<1>,safetyhook::InlineHook::StartDisabled));
  hideHooks[0]=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0x1660490,0x1754340)),(void*)hideMesh<0>,safetyhook::InlineHook::StartDisabled));
  hideHooks[1]=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0x16604f0,0x17543a0)),(void*)hideMesh<1>,safetyhook::InlineHook::StartDisabled));
  auto* prepare=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+gameRva(0x74a5d0,0x797c40)),prepareZoom,safetyhook::MidHook::StartDisabled));
  bool ok=*predicates[0]&&*predicates[1]&&*hideHooks[0]&&*hideHooks[1]&&*prepare;
  if(ok)ok=bool(predicates[0]->enable())&&bool(predicates[1]->enable())&&bool(hideHooks[0]->enable())&&bool(hideHooks[1]->enable())&&bool(prepare->enable());
  if(!ok){for(auto* p:predicates)(void)p->disable();for(auto* h:hideHooks)(void)h->disable();(void)prepare->disable();}
  installed.store(ok,std::memory_order_release);
  logf("ALPHA sniper scope fallback installed=%d; Full VR owned right-hand weapon visibility repaired before Prepare and retained across hide requests; native aim/fire, two-hand laser and Cinema Game retained; no magnified scope texture",ok);
 });
}
}

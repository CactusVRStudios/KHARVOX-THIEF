#include "manual_reload.hpp"
#include "camera_hook.hpp"
#include "manual_cocking.hpp"
#include "native_hand_action.hpp"
#include "combat_control.hpp"
#include "arm_ik.hpp"
#include "laser_sight.hpp"
#include "first_person.hpp"
#include "grenade_control.hpp"
#include "turret_control.hpp"
#include "free_cover.hpp"
#include "free_cover_policy.hpp"
#include "gun_accuracy.hpp"
#include "sniper_scope.hpp"
#include "weapon_idle_guard.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <array>
#include <cmath>
#include <mutex>

namespace thief {
namespace {
uintptr_t image(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
uintptr_t pointer(uintptr_t address){uintptr_t value{};readField(address,value);return value;}
uintptr_t resolve(uintptr_t address){
 uint32_t generation{},check{};const auto node=pointer(address),object=pointer(node+8);
 return node&&object&&readField(address+8,generation)&&generation&&readField(object+0xbc,check)&&generation==check?object:0;
}
bool combatOwner(uintptr_t controller,NativePlayerSample& player){
 if((!alphaSettings().independentAim&&!alphaFlatTestEnabled())||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 player=observeNativePlayer(scene.manager);
 if(!controllerWeaponState(player.body,player.state)){
  if(!alphaSettings().gestureTraversal||!ledgeWeaponContext(player.state)||
     controllerWeaponSlot(player,activeControllerWeapon(player))!=0)return false;
 }
 return player.player&&pointer(controller+0x108)==player.player;
}
bool ownedWeapon(uintptr_t weapon,const NativePlayerSample& player){
 // An NPC's ProcessWeapon uses the same vtable. Resolve BOTH owned handles,
 // including generation, rather than matching the weapon class alone.
 if(!player.player||!player.weapon||!weapon)return false;
 const auto vtable=pointer(weapon);
 if(lostLegacy()){
  if((vtable!=image()+0x2a9bf48&&vtable!=image()+0x2a97eb0)||pointer(player.weapon)!=image()+0x2a47f90||
     pointer(player.weapon+0x108)!=player.player||resolve(weapon+0x4e0)!=player.player)return false;
  if(resolve(player.weapon+0x148)==weapon||resolve(player.weapon+0x158)==weapon)return true;
  if(!heavyWeaponState(player.state))return false;
  const auto anim=pointer(player.player+0x1df0);
  return pointer(anim)==image()+0x2a46778&&pointer(anim+0x10)==player.player&&resolve(anim+0x30)==weapon;
 }
 if(!inventoryWeaponClass(image(),vtable))return false;
 if(resolve(player.weapon+0x148)==weapon||resolve(player.weapon+0x158)==weapon)return true;
 // Carried heavy weapons are attached directly and occupy neither inventory slot.
 if(vtable!=image()+0x294a9e8||!heavyWeaponState(player.state))return false;
 const auto anim=pointer(player.player+0x1b90);
 return anim&&pointer(anim)==image()+0x28f90f0&&pointer(anim+0x10)==player.player&&
  resolve(anim+0x30)==weapon&&resolve(weapon+0x4c0)==player.player;
}
uint32_t weaponAttachment(const NativePlayerSample& p,uintptr_t weapon){
 if(!ownedWeapon(weapon,p)||resolve(weapon+gameRva(0x4c0,0x4e0))!=p.player)return 0;
 const auto locators=pointer(p.player+0x1e0),entries=pointer(locators+8);
 unsigned count{},hash{};unsigned char index{};
 if(!locators||!entries||!readField(locators+4,count)||count>1024||
    !readField(weapon+gameRva(0x678,0x688),index)||index>=count||!readField(entries+size_t(index)*48+32,hash))return 0;
 return hash;
}
void selectWeaponAttachment(safetyhook::Context& c){
 // Pickup/restore can bind the prop directly without a WeaponControl hand
 // request. Correct only an opposite-hand locator, never holsters or props.
 if(uint32_t(c.rdx)!=handLocator(supportHand())||alphaFlatTestEnabled()||!alphaSettings().controllers||
    !alphaSettings().armIK||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 auto p=observeNativePlayer(scene.manager);
 if(!combatOwner(p.weapon,p))return;
 if(!ownedWeapon(c.rcx,p)||resolve(c.rcx+gameRva(0x4c0,0x4e0))!=p.player||(!lostLegacy()&&nativeHandAction(p)))return;
 unsigned mode{};if(!readField(p.weapon+0x134,mode)||(mode!=1&&mode!=2&&mode!=4&&mode!=7))return;
 c.rdx=handLocator(weaponHand());
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1)<24)logf("ALPHA weapon attachment corrected to weapon hand weapon=%p state=%s mode=%u; native locator setter",(void*)c.rcx,p.state,mode);
}
template<uintptr_t Entry> void selectWeaponHand(safetyhook::Context& c){
 if(alphaFlatTestEnabled()||!alphaSettings().controllers||!alphaSettings().armIK||!alphaSettings().independentAim||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 const auto player=observeNativePlayer(scene.manager);
 if(!player.player||c.rcx!=player.weapon||pointer(c.rcx)!=image()+gameRva(0x28fa708,0x2a47f90)||
    pointer(c.rcx+0x108)!=player.player||!controllerWeaponState(player.body,player.state)||(!lostLegacy()&&nativeHandAction(player)))return;
 const unsigned requested=unsigned(c.rdx);if(requested>1)return;
 // 0=left, 1=right. Cover also uses 1021360/1020a20: these store
 // +384 AND enqueue PlayerSwitchWeaponHandAction (28fa5e8), whose +48
 // selects the later attachment at1011c60. Guard BEFORE comparison and
 // enqueue, so side-dependent animation, fingers and attachment all see
 // the same selected hand, instead of repairing only the weapon mesh.
 // The initial draw may not have published its animation weapon handle yet.
 // Ownership is sufficient: native code stores the side even without a gun.
 // Handedness is a policy, not an IK solve: a transient unreachable target
 // or missing tracking sample must not enqueue a left-hand switch for later.
 // Native reload/holster/action work and all non-player controllers remain.
 c.rdx=weaponHand();
 static std::atomic<unsigned> reports{};
 if(requested!=weaponHand()&&reports.fetch_add(1)<24)
  logf("ALPHA weapon hand request corrected entry=%llx owner=%p state=%s; native side/queued action kept consistent",Entry,(void*)player.player,player.state);
}
safetyhook::InlineHook* autoAimHook{};
bool autoAim(uintptr_t controller,void* point,void* target){
 NativePlayerSample player;
 circlevr::Pose muzzle;
 if(combatOwner(controller,player)&&controller==player.aim&&!nativeHandAction(player)&&
    (!lostLegacy()||nativeControllerMuzzle(muzzle))){
  // Native failure at c345bb/c345cf clears the 16-byte TargetableHandle,
  // leaves Point untouched and returns false. Caller c31441 then follows
  // the original non-assisted path. Never return a fake success/target.
  std::array<unsigned char,16> empty{};
  SIZE_T done{};
  if(target&&WriteProcessMemory(GetCurrentProcess(),target,empty.data(),empty.size(),&done)&&done==empty.size()){
   static std::atomic<unsigned> suppressed{};
   if(suppressed.fetch_add(1)<3)logf("ALPHA combat native AutoAimPoint suppressed owner=%p; unassisted fallback",(void*)player.player);
   return false;
  }
 }
 return autoAimHook->call<bool>(controller,point,target);
}
bool diagnostic(){static const bool value=alphaFlag("THIEF_COMBAT_AUDIT",false);return value;}
FreeCrouchAim crouchAimState;
std::mutex crouchAimMutex;
bool signature(uintptr_t,const unsigned char*,size_t);
bool crouchAimStorage(const NativePlayerSample& p){
 // Start/StopAiming write the animation graph's authored aim parameter.
 // Validate that graph handle before calling either native routine.
 const auto anim=pointer(p.player+0x1a0),handle=pointer(anim+0x58),graph=pointer(handle);
 unsigned parameter{};
 return anim&&handle&&graph&&readField(graph+gameRva(0x1d4,0x1d8),parameter);
}
std::atomic<bool> handSetterReady{},locatorSetterReady{};
void updateFreeCrouchAim(const NativePlayerSample& p);
void crouchAim(safetyhook::Context& c){
 if(alphaFlatTestEnabled()||!alphaSettings().controllers||!alphaSettings().armIK||!firstPersonActive()||
    pointer(c.rcx)!=image()+0x28fa708)return;
 NativePlayerSample p;if(!combatOwner(c.rcx,p)||p.weapon!=c.rcx)return;
 if(processControllerWeaponChoice(p))return;
 // A saved/picked-up left-hand binding can disagree with the controller's
 // side. Reconcile both through its native immediate hand setter after draw.
 // Never interrupt reload, equip, holster or an authored contact animation.
 const auto startup=controllerWeaponStartup(p);
 const auto attachment=startup.equipped()?weaponAttachment(p,activeControllerWeapon(p)):0;
 if(handSetterReady.load()&&repairWeaponHand(startup,attachment)&&!nativeHandAction(p)){
  const auto held=activeControllerWeapon(p);
  reinterpret_cast<void(*)(uintptr_t,unsigned)>(image()+0x1020cd0)(p.weapon,weaponHand());
  // A heavy pickup is outside the normal slots. Check the actual prop after
  // the side switch before repairing a surviving left-hand attachment.
  if(heavyWeaponState(p.state)&&locatorSetterReady.load()&&held&&activeControllerWeapon(p)==held&&
     controllerWeaponIdentity(p,held)==startup.weapon.handle&&weaponAttachment(p,held)==handLocator(supportHand()))
   reinterpret_cast<void(*)(uintptr_t,unsigned)>(image()+0x1da90a0)(held,handLocator(weaponHand()));
  logf("ALPHA restored weapon handedness reconciled owner=%p mode=%u side=%u attachment=%08x; native immediate hand setter",(void*)p.player,startup.mode,startup.side,attachment);
  return;
 }
 processManualCocking(p);
 if(processManualReload(p))return;
 updateFreeCrouchAim(p);
}
void updateFreeCrouchAim(const NativePlayerSample& p){
 if(!freeCoverCrouchOwned(p))return;
 unsigned mode{};unsigned char aiming{};
 if(!readField(p.weapon+0x134,mode)||!readField(p.weapon+0x13d,aiming)||!crouchAimStorage(p))return;
 const auto input=hands::latest();
 const bool want=twoHandAim(p,input);
 const bool ready=activeControllerWeapon(p)!=0;
 FreeCrouchAimCommand command;
 {std::lock_guard lock(crouchAimMutex);command=crouchAimState.update(p.handle,p.generation,p.weapon,true,ready,want,mode,aiming!=0);}
 if(command==FreeCrouchAimCommand::None)return;
 // Crouch has no GunMove::Enter/Exit producer for this weapon action. Use
 // its normal Start/StopAiming methods on the simulation thread, before the
 // full component update; do not fake mode4 at the later animation capture.
 if(command==FreeCrouchAimCommand::Start)reinterpret_cast<void(*)(uintptr_t,bool)>(image()+gameRva(0x1023660,0x10af210))(p.weapon,true);
 else reinterpret_cast<void(*)(uintptr_t)>(image()+gameRva(0x1023d80,0x10af930))(p.weapon);
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1)<32)logf("ALPHA crouch native aim %s owner=%p mode=%u; native weapon animation, free crouch retained",
  command==FreeCrouchAimCommand::Start?"start":"stop",(void*)p.player,mode);
}
void crouchAimExit(safetyhook::Context& c){
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 // Exit needs the current owned weapon component too. The minimal observer
 // omits it, which otherwise prevents release of our own aim request.
 const auto p=observeNativePlayer(scene.manager);
 if(!p.player||pointer(c.rcx)!=image()+gameRva(0x28cbdc8,0x2a19460)||pointer(c.rcx+8)!=p.player||
    pointer(p.weapon)!=image()+gameRva(0x28fa708,0x2a47f90))return;
 unsigned mode{};unsigned char aiming{};
 if(!readField(p.weapon+0x134,mode)||!readField(p.weapon+0x13d,aiming)||!crouchAimStorage(p))return;
 bool stop;
 {std::lock_guard lock(crouchAimMutex);stop=crouchAimState.exit(p.handle,p.generation,p.weapon,aiming!=0,mode);}
 if(stop)reinterpret_cast<void(*)(uintptr_t)>(image()+gameRva(0x1023d80,0x10af930))(p.weapon);
}
void crouchFire(safetyhook::Context& c){
 // Native Crouch::Update has neither Move's hipfire action nor GunMove's
 // accepted-trigger enqueue. Fill ONLY that missing queue producer, directly
 // before the existing FireController dispatcher in the simulation update.
 // Its input acceptance, cooldown, ammo, reload and collision checks remain.
 if(alphaFlatTestEnabled()||!alphaSettings().controllers||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return;
 unsigned char accepted{};int queued{};
 if(pointer(c.rdi)!=image()+gameRva(0x28d5e68,0x2a23568)||!readField(c.rdi+0x1b8,accepted)||
    !readField(c.rdi+0x1e0,queued))return;
 NativePlayerSample p;if(!combatOwner(c.rdi,p)||p.fire!=c.rdi)return;
 const bool hanging=alphaSettings().gestureTraversal&&!strcmp(p.state,".?AVEdge@Player@@");
 if(!hanging&&!freeCoverCrouchOwned(p))return;
 const auto input=hands::latest();const auto now=GetTickCount64();
 if(!input.focused||!input.tick||now<input.tick||now-input.tick>100||!input.hands[weaponHand(p.body)].tracked)return;
 const auto weapon=activeControllerWeapon(p);const auto weaponHandle=controllerWeaponIdentity(p,weapon);uint64_t ticket{};uint32_t gen{},mode{};
 if(hanging&&(controllerWeaponSlot(p,weapon)!=0||input.hands[weaponHand(p.body)].trigger<=.25f))return;
 if(!weaponHandle||!readField(weapon+0xbc,gen)||!readField(p.fire+0x150,ticket)||!readField(p.weapon+0x134,mode))return;
 static FreeCrouchShot shot;static std::mutex shotMutex;
 bool enqueue=false;
 {std::lock_guard lock(shotMutex);enqueue=shot.take(p.handle,p.generation,weaponHandle,gen,ticket,accepted!=0,queued);}
 if(enqueue){
  // The native wrapper obtains the corrected reticle and calls the normal
  // ammo-checked, capacity-one queue. Do not call dispatch a second time.
  reinterpret_cast<void(*)(uintptr_t)>(image()+gameRva(0xd9c8c0,0xe2a460))(p.fire);
 }
 static std::atomic<uint64_t> next{};auto due=next.load();
 if((enqueue||now>=due)&&next.compare_exchange_strong(due,now+2000)){
  int after{};float trigger{},cooldown{};readField(p.fire+0x1e0,after);readField(p.fire+0x1e4,trigger);readField(p.fire+0x160,cooldown);
  logf("ALPHA crouch fire accepted=%u queued=%d->%d enqueue=%d trigger=%.3f cooldown=%.3f mode=%u ticket=%llu; native dispatcher follows",accepted,queued,after,enqueue,trigger,cooldown,mode,ticket);
 }
}
void hipfireAnimationGate(safetyhook::Context& c){
 // c4d04d: the native VCOMISS has compared animation progress with 0.9/1.0.
 // Change ONLY this conditional jump. XMM6/XMM8 are used again by the native
 // animation cleanup at c4d23c, so changing the threshold register is unsafe.
 if(!(c.rflags&1)||!(c.rsi&0xff))return; // wait branch + native CanFire()
 const float progress=c.xmm6.f32[0],threshold=c.xmm8.f32[0];
 // 1da6ab0 returns -1 for an invalid animation handle. Keep that failure path.
 if(!std::isfinite(progress)||progress<0||progress>=threshold||
    (threshold!=.9f&&threshold!=1.f))return;
 NativePlayerSample player;
 const auto fire=pointer(c.r13+gameRva(0x1b38,0x1d98));
 if(!combatOwner(fire,player)||player.fire!=fire||player.player!=c.r13||
    pointer(c.r12)!=player.player||strcmp(player.state,".?AVMove@Player@@"))return;
 int pending{};
 if(!readField(c.r12+0x20,pending)||pending!=0)return;
 // The existing enqueue, active-byte clear, queue/cooldown/ammo checks and
 // later animation event cleanup still execute once in the simulation path.
 c.rflags&=~uintptr_t(1); // CF=0 makes JB fall through to native readiness test
 static std::atomic<unsigned> samples{};
 if(diagnostic()&&samples.fetch_add(1)<16)
  logf("combat hipfire animation-wait bypass tick=%llu progress=%.5f threshold=%.2f owner=%p; native readiness and enqueue preserved",GetTickCount64(),progress,threshold,(void*)player.player);
}
std::atomic<unsigned> dispatchSamples{},shotSamples{},gateSamples{};
std::atomic<unsigned> queueSamples{},acceptedSamples{};
void enqueue(safetyhook::Context& c){
 if(!diagnostic()||queueSamples.load()>=16)return;
 NativePlayerSample player;if(!combatOwner(c.rcx,player)||c.rcx!=player.fire)return;
 const auto caller=pointer(c.rsp);if(caller<image()||caller>=image()+0x2490000)return;
 float point[4]{};if(!readMemory(c.rdx,point,sizeof(point)))return;
 const auto n=queueSamples.fetch_add(1)+1;
 logf("combat enqueue n=%u tick=%llu callerRva=%llx point=(%.5f %.5f %.5f)",n,GetTickCount64(),caller-image(),point[0],point[1],point[2]);
}
void acceptedTrigger(safetyhook::Context& c){
 if(!diagnostic()||acceptedSamples.load()>=16)return;
 NativePlayerSample player;if(!combatOwner(c.rbx,player)||c.rbx!=player.fire)return;
 float timer{};uint32_t state{};readField(c.rbx+0x160,timer);readField(player.weapon+0x134,state);
 const auto n=acceptedSamples.fetch_add(1)+1;
 logf("combat accepted-trigger n=%u tick=%llu cooldown=%.5f weaponState=%u",n,GetTickCount64(),timer,state);
}
// Read at the native call boundary, once per simulation shot. No firing from
// Present, XR or either eye render, and no changes to ammo/cadence/collision.
void dispatch(safetyhook::Context& c){
 if(!diagnostic()||dispatchSamples.load()>=24)return;
 NativePlayerSample player;if(!combatOwner(c.rcx,player)||c.rcx!=player.fire||!ownedWeapon(c.r8,player))return;
 float target[4]{},direction[4]{},pose[8]{};unsigned char flags{};
 if(!readMemory(c.rdx,target,sizeof(target))||!readMemory(c.rdx+0x10,direction,sizeof(direction))||!readMemory(c.rdx+0x60,pose,sizeof(pose))||!readField(c.rdx+0x58,flags))return;
 const auto n=dispatchSamples.fetch_add(1)+1;
 logf("combat dispatch n=%u tick=%llu owner=%p weapon=%p flags=%02x point=(%.5f %.5f %.5f) direction=(%.5f %.5f %.5f) pose60=(%.5f %.5f %.5f; %.5f %.5f %.5f %.5f)",n,GetTickCount64(),(void*)player.player,(void*)c.r8,flags,target[0],target[1],target[2],direction[0],direction[1],direction[2],pose[0],pose[1],pose[2],pose[4],pose[5],pose[6],pose[7]);
}
// TLL builds the effect pose before calling the projectile emitter. The copy
// in R9 at the inner call is the outer function's rsp+60 emission origin.
struct NativeShotView {
 uintptr_t weapon{},args{},originSlot{};
 circlevr::Pose muzzle{};
 uint64_t tick{},renderFrame{};
 LaserSightRay dot{};
 NativeObjectIdentity actor{},equipped{};
 uint32_t type{};
 bool supported{};
 uint64_t candidateSerial{},candidateAge{};
};
thread_local NativeShotView firingView;
std::atomic<uint64_t> observedShotTick{};
void legacyMuzzleAttachment(safetyhook::Context& c){
 // The weapon update converts this world pose into the parent-relative
 // binding used by its live muzzle emitters. The projectile hit is separate.
 const auto view=recentWeaponFireView();
 if(!view.weapon.valid()||resolveNativeIdentity(view.weapon,[](uintptr_t a,auto& v){return readField(a,v);})!=c.rsi)return;
 const auto player=observeNativePlayer();
 if(!lostLegacyFirstPersonActive()||!controllerWeaponState(player.body,player.state)||activeControllerWeapon(player)!=c.rsi)return;
 circlevr::Pose muzzle;
 if(!nativeControllerMuzzle(muzzle,c.rsi))return;
 if(!currentWeaponFireView(view,playerInputIdentity(player,firstPersonRecenterSerial()),view.weapon,GetTickCount64(),muzzle.position,alphaSettings().scale))return;
 // Use the current simulation pose when moving. Both poses refer to the same
 // calibrated model. Reusing a frame-old position here introduces drag.
 twoHandSolvedMuzzle(player,hands::latest(),muzzle);
 const auto slot=c.rbp-0x70;
 circlevr::Vec3 original{};
 if(!readField(slot,original))return;
 memcpy(reinterpret_cast<void*>(slot),&muzzle.position,sizeof(muzzle.position));
 memcpy(reinterpret_cast<void*>(slot+16),&muzzle.orientation,sizeof(muzzle.orientation));
 static std::atomic<uint64_t> report{};const auto now=GetTickCount64();auto last=report.load();
 if(legacyShotSamplingEnabled()&&now>=last+1000&&now-observedShotTick.load()<150&&report.compare_exchange_strong(last,now))
  logf("TLL muzzle emitter attachment frame=%llu nativeToMeshMm=%.2f at=(%.3f %.3f %.3f)",view.frame,
   1000.f*circlevr::length(original-muzzle.position)/alphaSettings().scale,muzzle.position.x,muzzle.position.y,muzzle.position.z);
}
void legacyFireEffects(safetyhook::Context& c){
 firingView={};
 circlevr::Pose muzzle;
 if(!nativeControllerMuzzle(muzzle,c.r15))return;
 const auto player=observeNativePlayer();
 if(!ownedWeapon(c.r15,player)||activeControllerWeapon(player)!=c.r15)return;
 uint32_t generation{};if(!readField(c.r15+0xbc,generation))return;
 const auto now=GetTickCount64();
 const auto view=recentWeaponFireView();
 const bool visible=currentWeaponFireView(view,playerInputIdentity(player,firstPersonRecenterSerial()),
  {controllerWeaponIdentity(player,c.r15),generation},now,muzzle.position,alphaSettings().scale);
 if(visible)muzzle=view.muzzle;
 const bool supported=twoHandSolvedMuzzle(player,hands::latest(),muzzle);
 firingView={c.r15,c.r13,c.rsp+0x60,muzzle,now,visible?view.frame:0};
 firingView.supported=supported;
 firingView.actor=playerIdentity(player);
 firingView.equipped={controllerWeaponIdentity(player,c.r15),generation};
 readField(c.r15+0x860,firingView.type);
 if(supported){
  const auto dot=presentedWeaponLaser(firstPersonRecenterSerial());circlevr::Vec3 toward;
  firingView.candidateSerial=dot.serial;
  firingView.candidateAge=dot.sampledAt&&now>=dot.sampledAt?now-dot.sampledAt:0;
  if(aimAtLaserContact(dot,firingView.actor,firingView.equipped,muzzle.position,now,alphaSettings().scale,toward))
   firingView.dot=dot;
 }
 c.xmm11.f32[0]=muzzle.position.x;c.xmm11.f32[1]=muzzle.position.y;c.xmm11.f32[2]=muzzle.position.z;
 memcpy(c.xmm0.f32,&muzzle.orientation,4*sizeof(float));
}
bool sameShot(uintptr_t weapon,uintptr_t originSlot){
 return lostLegacy()&&firingView.weapon==weapon&&firingView.originSlot==originSlot&&
  firingView.tick&&GetTickCount64()-firingView.tick<=100;
}
void shotDirection(safetyhook::Context& c){
 const auto player=observeNativePlayer();NativePlayerSample checked;
 if(!combatOwner(player.fire,checked)||!ownedWeapon(c.rsi,checked))return;
 manualCockingNativeShot(c.rsi);
 circlevr::Pose muzzlePose;
 const bool captured=sameShot(c.rsi,c.r14);
 if(captured)muzzlePose=firingView.muzzle;
 const bool tracked=captured||nativeControllerMuzzle(muzzlePose,c.rsi);
 if(tracked){
  // Final native boundary AFTER camera/target corrections. The ray follows
  // the actual visible barrel. Keep normalization and projectile
  // collision/cooldown/ammo in the native path; never emit a second shot.
  auto f=circlevr::rotate(muzzlePose.orientation,{0,0,1});
  if(captured&&firingView.dot.valid){
   f=circlevr::normalize(firingView.dot.to-muzzlePose.position);
   // Some TLL projectile types re-read the world point after the cone helper.
   memcpy(reinterpret_cast<void*>(c.rdi),&firingView.dot.to,3*sizeof(float));
  }
  const float direction[4]{f.x,f.y,f.z,0};
  memcpy(reinterpret_cast<void*>(c.rdi+0x10),direction,sizeof(direction));
 }
 if(shotSamples.load()>=24||(!diagnostic()&&!tracked))return;
 // 144cdaa: target-point mode has been resolved to a direction. The next
 // instructions normalize it; 144ce44 applies native weapon spread.
 float point[4]{},direction[4]{},muzzle[4]{};unsigned char flags{};
 if(!readMemory(c.rdi,point,sizeof(point))||!readMemory(c.rdi+0x10,direction,sizeof(direction))||!readMemory(c.r14,muzzle,sizeof(muzzle))||!readField(c.rdi+0x58,flags))return;
 const auto n=shotSamples.fetch_add(1)+1;
 if(tracked){circlevr::Pose aim;if(lostLegacy()?lostLegacyHand(checked,weaponHand(checked.body),true,aim):firstPersonHand(weaponHand(),true,aim)){
  const auto barrel=circlevr::rotate(muzzlePose.orientation,{0,0,1}),wanted=circlevr::rotate(aim.orientation,{0,0,1});
  const float dot=std::clamp(circlevr::dot(barrel,wanted),-1.f,1.f);
  logf("combat tracked barrel n=%u aimErrorDegrees=%.3f origin=(%.5f %.5f %.5f) forward=(%.5f %.5f %.5f); originalGunAccuracy=%d",n,std::acos(dot)*57.2957795f,muzzlePose.position.x,muzzlePose.position.y,muzzlePose.position.z,barrel.x,barrel.y,barrel.z,alphaSettings().originalGunAccuracy);
 }}
 logf("combat prespread n=%u tick=%llu weapon=%p flags=%02x point=(%.5f %.5f %.5f) direction=(%.5f %.5f %.5f) originCandidate=(%.5f %.5f %.5f)",n,GetTickCount64(),(void*)c.rsi,flags,point[0],point[1],point[2],direction[0],direction[1],direction[2],muzzle[0],muzzle[1],muzzle[2]);
}
bool preciseGunOwner(NativePlayerSample& player){
 if(alphaSettings().originalGunAccuracy||alphaFlatTestEnabled()||!alphaSettings().controllers)return false;
 const auto candidate=observeNativePlayer();
 return combatOwner(candidate.fire,player)&&player.fire==candidate.fire&&!nativeHandAction(player);
}
void gunSpread(safetyhook::Context& c){
 // ProcessWeapon::ProjectileEmission, immediately before its cone helper.
 // RCX/RDX are local output/input vectors; XMM2/3 are min/max cone angles.
 // Affect this shot alone, after the existing tracked barrel normalization.
 if(c.rcx!=c.rsp+0x50||c.rdx!=c.rsp+0x60)return;
 NativePlayerSample player;circlevr::Pose muzzle;
 if(!preciseGunOwner(player)||!ownedWeapon(c.rsi,player)||!nativeControllerMuzzle(muzzle,c.rsi))return;
 const float minimum=c.xmm2.f32[0],maximum=c.xmm3.f32[0];
 preciseGunCone(false,true,c.xmm2.f32[0],c.xmm3.f32[0]);
 static std::atomic<unsigned> reports{};if(reports.fetch_add(1)<16)
  logf("ALPHA precise gun shot weapon=%p cone=(%.6f %.6f)->0; native barrel ray, collision/ammo/cadence retained",(void*)c.rsi,minimum,maximum);
}
bool precisePelletOwner(uintptr_t args){
 NativePlayerSample player;
 // MultiBulletArgs begins with its shooter's generation-checked handle.
 // Work can be queued: use that identity, never the current weapon address
 // or a cached flag from an earlier shot. Keep the spawn-time direction.
 return preciseGunOwner(player)&&resolve(args)==player.player;
}
void pelletSpread(safetyhook::Context& c){
 if(c.rcx!=c.rsp+0x40||c.rdx!=c.rsp+0x80||!precisePelletOwner(c.rdi))return;
 preciseGunCone(false,true,c.xmm2.f32[0],c.xmm3.f32[0]);
 static std::atomic<unsigned> reports{};if(reports.fetch_add(1)<8)
  logf("ALPHA precise gun pellet cone=0; owned MultiBulletArgs, original pellet count/damage and spawn direction");
}
void pelletAssistance(safetyhook::Context& c){
 // The multi-projectile path may pre-fill some rays with assisted targets
 // before generating the remaining pellets. Reject those returned rays so
 // every pellet uses the same zero-cone path, not a camera/target correction.
 // Native temporary allocation, cleanup and collision setup still execute.
 if(precisePelletOwner(c.rdi))c.rax=0;
}
void recordLegacyShotVisual(circlevr::Vec3 origin,circlevr::Vec3 forward,float distance,float scale){
 // Native model IDs from the campaign weapon definitions. Special weapons
 // and suppressed variants retain their authored effects.
 const auto model=equippedLegacyGunModel(firingView.weapon);
 if(model&&!model->addFlash)return;
 if(!model)switch(firingView.type){
 case 0x9a07e17f:case 0x7dc0ca9c:case 0x23c8b0ad:case 0x6ba624ee:case 0x27617d0d:case 0xc14cb0b7:
 case 0xb6b0dd17:case 0x3482e606:case 0x133894e3:break;
 default:return;
 }
 LaserSightRay shot{};shot.from=origin;shot.to=origin+forward*std::min(distance,40.f*scale);
 shot.owner=firingView.actor;shot.weapon=firingView.equipped;shot.sampledAt=firingView.tick;shot.serial=firingView.tick;shot.valid=true;
 publishShotVisual(shot);
}
void sampleLegacyShot(safetyhook::Context& c){
 // After the original cone helper returns, R14 still points to the emission
 // origin and rsp+50 holds its actual output. Observe each posture separately.
 static std::atomic<unsigned> counts[2]{};
 observeMountedEmission(c.rsi,c.rdi,c.r14,c.rsp+0x50);
 const auto p=observeNativePlayer();
 if(!p.fire||!lostLegacyFirstPersonActive()||activeControllerWeapon(p)!=c.rsi)return;
 const bool crouched=freeCoverCrouchOwned(p);
 circlevr::Vec3 origin{},direction{};
 if(!readField(c.r14,origin)||!readField(c.rsp+0x50,direction))return;
 static std::atomic<uint64_t> lastReport{};
 auto previous=lastReport.load();
 const auto now=GetTickCount64();
 observedShotTick.store(now,std::memory_order_relaxed);
 if(sameShot(c.rsi,c.r14)){
  const float scale=alphaSettings().scale;
  recordLegacyShotVisual(origin,direction,firingView.dot.valid?circlevr::length(firingView.dot.to-origin):40.f*scale,scale);
 }
 if(sameShot(c.rsi,c.r14)&&(now-previous>=500)&&lastReport.compare_exchange_strong(previous,now)){
  const auto forward=circlevr::rotate(firingView.muzzle.orientation,{0,0,1});
  logf("TLL fire pose frame=%llu mesh=%d state=%s muzzleDeltaMm=%.3f postSpreadDeg=%.4f",
   firingView.renderFrame,firingView.renderFrame!=0,p.state,
   1000.f*circlevr::length(origin-firingView.muzzle.position)/alphaSettings().scale,
   std::acos(std::clamp(circlevr::dot(forward,direction),-1.f,1.f))*57.2957795f);
 }
 if(!legacyShotSamplingEnabled()||counts[crouched]>=16)return;
 uint32_t generation{};
 if(!readField(c.rsi+0xbc,generation))return;
 const auto ray=recentWeaponMeshRay(playerIdentity(p),{controllerWeaponIdentity(p,c.rsi),generation});
 if(counts[crouched].fetch_add(1)>=16)return;
 const float norm=circlevr::length(direction);
 if(ray.hit&&std::isfinite(norm)&&norm>.99f&&norm<1.01f){
  const float denominator=circlevr::dot(direction,ray.hitNormal);
  if(denominator<-.02f){
   const float t=circlevr::dot(ray.to-origin,ray.hitNormal)/denominator;
   if(t>=0&&t<=100.f*alphaSettings().scale){
    const float miss=circlevr::length(origin+direction*t-ray.to)/alphaSettings().scale;
    logf("TLL shot state=%s crouched=%d laserSerial=%llu sampleAgeMs=%llu distanceM=%.3f rayToDotOnPlaneMm=%.2f",p.state,crouched,ray.serial,GetTickCount64()-ray.sampledAt,t/alphaSettings().scale,miss*1000.f);
    return;
   }
  }
 }
 logf("TLL shot state=%s crouched=%d origin=(%.4f %.4f %.4f) direction=(%.5f %.5f %.5f) no comparable laser surface",p.state,crouched,origin.x,origin.y,origin.z,direction.x,direction.y,direction.z);
}
void legacyProjectileArgs(safetyhook::Context& c){
 alignMountedProjectile(c.rsi,c.rdi,c.r14,c.rax);
 if(!sameShot(c.rsi,c.r14))return;
 const auto args=c.rax;
 NativeObjectIdentity shooter{};circlevr::Vec3 origin{},forward{};
 if(!args||!readField(args,shooter.handle)||!readField(args+8,shooter.generation)||shooter!=firingView.actor||
    !readField(args+0x20,origin)||!readField(args+0x30,forward))return;
 const float scale=alphaSettings().scale;
 const float norm=circlevr::length(forward);
 if(!(norm>.98f&&norm<1.02f))return;
 const auto gunModel=equippedLegacyGunModel(c.rsi);
 if(!firingView.supported&&gunModel&&gunModel->firesBullets()&&legacyRetractedOrigin(origin,firingView.muzzle.position,forward)){
  circlevr::Vec3 initial{},stackOrigin{};
  if(readField(args+0x70,initial)&&readField(c.r14,stackOrigin)&&
     !memcmp(&origin,&initial,sizeof(origin))&&!memcmp(&origin,&stackOrigin,sizeof(origin))){
   origin=firingView.muzzle.position;
   for(auto slot:{args+0x20,args+0x70,c.r14})memcpy(reinterpret_cast<void*>(slot),&origin,sizeof(origin));
  }
 }
 const float spawnDelta=circlevr::length(origin-firingView.muzzle.position);
 if(!(spawnDelta<.5f*scale)){
  static std::atomic<uint64_t> nextRejected{};auto next=nextRejected.load();const auto now=GetTickCount64();
  if(now>=next&&nextRejected.compare_exchange_strong(next,now+500))
   logf("TLL projectile origin outside muzzle gate type=%08x spawnToShotMuzzleMm=%.2f",firingView.type,spawnDelta*1000.f/scale);
  return;
 }
 const auto now=GetTickCount64();auto& dot=firingView.dot;
 if(dot.valid&&!alphaSettings().originalGunAccuracy){
  forward=circlevr::normalize(dot.to-origin);
  // The native builder initializes current and initial direction separately.
  memcpy(reinterpret_cast<void*>(args+0x30),&forward,sizeof(forward));
  memcpy(reinterpret_cast<void*>(args+0x40),&forward,sizeof(forward));
 }
 const auto distance=dot.valid?circlevr::length(dot.to-origin):40.f*scale;
 static std::atomic<uint64_t> nextReport{};auto next=nextReport.load();
 if(now>=next&&nextReport.compare_exchange_strong(next,now+500)){
  const auto error=dot.valid?circlevr::length(origin+forward*distance-dot.to)*1000.f/scale:-1.f;
  const auto spawnDistance=spawnDelta*1000.f/scale;
  logf("TLL projectile args type=%08x dotSerial=%llu distanceM=%.2f rayToPresentedDotMm=%.2f support=%d candidate=%llu ageMs=%llu spawnToShotMuzzleMm=%.2f model=%s",
   firingView.type,dot.serial,distance/scale,error,firingView.supported,firingView.candidateSerial,firingView.candidateAge,spawnDistance,gunModel?gunModel->name:"native-locator");
 }
 recordLegacyShotVisual(origin,forward,distance,scale);
}
void installGunAccuracy(){
 if(alphaSettings().originalGunAccuracy){logf("ALPHA gun accuracy=original; native cone and pellet spread retained");return;}
 struct Site {uintptr_t rva;const char* bytes;size_t size;void(*callback)(safetyhook::Context&);};
 const Site sites[]{
  {gameRva(0x144ce44,0x1519f01),lostLegacy()?"\xe8\xda\xff\xfd\xff\x48\x8b\x86\xe0\x04\x00\x00":"\xe8\x07\x0e\xfe\xff\x48\x8b\x86\xc0\x04\x00\x00",12,gunSpread},
  {gameRva(0x14264f5,0x14f2015),lostLegacy()?"\xe8\xc6\x7e\x00\x00\xc5\xfa\x10\x4f\x5c":"\xe8\x56\x77\x00\x00\xc5\xfa\x10\x4f\x5c",10,pelletSpread},
  {gameRva(0x142645f,0x14f1f7f),"\x85\xc0\x74\x3e\x33\xc9\x8b\xf0",8,pelletAssistance}};
 // Validate the helper's zero-cone branch too. Install all three or none;
 // a partial install would leave shotgun-assisted/random rays inconsistent.
 if(!signature(gameRva(0x142dc7e,0x14f9f0e),(const unsigned char*)"\xc4\xc1\x78\x2f\xdd\xc5\xf8\x28\xfb\xc5\x78\x28\xc2\x0f\x86\x30\x04\x00\x00",19)||
    !signature(gameRva(0x142e0c1,0x14fa351),(const unsigned char*)"\xc5\xf8\x11\x09\x4c\x8d\x9c\x24\xb0\x00\x00\x00",12)){
  logf("ALPHA precise gun accuracy refused: native cone signature mismatch");return;
 }
 for(const auto& site:sites)if(!signature(site.rva,(const unsigned char*)site.bytes,site.size)){
  logf("ALPHA precise gun accuracy refused: call-site signature mismatch rva=%llx",site.rva);return;
 }
 std::array<safetyhook::MidHook*,3> hooks{};bool installed=true;
 for(size_t i=0;i<hooks.size();++i){hooks[i]=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+sites[i].rva),sites[i].callback,safetyhook::MidHook::StartDisabled));installed=bool(*hooks[i])&&installed;}
 if(installed)for(auto* hook:hooks)if(!hook->enable()){installed=false;break;}
 if(!installed)for(auto* hook:hooks)if(hook)(void)hook->disable();
 logf("ALPHA precise gun accuracy installed=%d; owned VR firearms and pellets, zero cone, assisted pellet rays rejected; laser unchanged",installed);
}
void finalShotOrigin(safetyhook::Context& c){
 circlevr::Pose muzzle;
 if(sameShot(c.r15,c.rsp+0x60)&&firingView.args==c.r13)muzzle=firingView.muzzle;
 else if(!nativeControllerMuzzle(muzzle,c.r15))return;
 // 144c758: XMM6 is the origin handed to 144cc70 (R9); native ADS can
 // previously shift it toward the head camera. XMM10 is the second native
 // origin argument. Keep both at the actual barrel, before native spread.
 auto& origin=lostLegacy()?c.xmm7:c.xmm6;
 auto& alternateOrigin=lostLegacy()?c.xmm11:c.xmm10;
 for(auto* v:{&origin,&alternateOrigin}){v->f32[0]=muzzle.position.x;v->f32[1]=muzzle.position.y;v->f32[2]=muzzle.position.z;v->f32[3]=1;}
}
void reticleTarget(safetyhook::Context& c){
 const auto controller=lostLegacy()?c.r14:c.rdi;
 NativePlayerSample p;if(!combatOwner(controller,p)||p.aim!=controller)return;
 if(grenadeAiming(p))return; // Keep the centered head ray's native collision result.
 circlevr::Pose muzzle;if(!nativeControllerMuzzle(muzzle))return;
 auto point=muzzle.position+circlevr::rotate(muzzle.orientation,{0,0,1})*200.f;
 c.xmm0.f32[0]=point.x;c.xmm0.f32[1]=point.y;c.xmm0.f32[2]=point.z;c.xmm0.f32[3]=1;
 // No targetable handle from the old camera query may steer the shot.
 const std::array<unsigned char,16> empty{};
 memcpy(reinterpret_cast<void*>(lostLegacy()?c.rsi:c.r14),empty.data(),empty.size());
 static std::atomic<unsigned> n{};if(n++<3)logf("ALPHA combat primary reticle uses native tracked barrel; target snapping excluded");
}
void fireGate(safetyhook::Context& c){
 if(!diagnostic()||gateSamples.load()>=96)return;
 NativePlayerSample player;if(!combatOwner(c.rcx,player)||c.rcx!=player.fire)return;
 int queued{};float timer{};uint32_t state{};
 if(!readField(c.rcx+0x1e0,queued)||!readField(c.rcx+0x160,timer)||!readField(player.weapon+0x134,state))return;
 DWORD foreground{};GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
 const bool press=foreground==GetCurrentProcessId()&&(GetAsyncKeyState(VK_LBUTTON)&0x8000);
 // Simulation callbacks move between worker threads. A thread-local previous
 // sample would spend the capture budget re-logging unchanged state.
 static std::mutex gateMutex;std::lock_guard lock(gateMutex);
 static uintptr_t lastOwner{};static bool lastPress{};static int lastQueued{};static uint32_t lastState{};
 if(lastOwner!=player.player||press!=lastPress||queued!=lastQueued||state!=lastState){
  lastOwner=player.player;lastPress=press;lastQueued=queued;lastState=state;
  const auto n=gateSamples.fetch_add(1)+1;
  logf("combat fire-gate n=%u tick=%llu mouse=%d queued=%d cooldown=%.5f weaponState=%u owner=%p",n,GetTickCount64(),press,queued,timer,state,(void*)player.player);
 }
}
bool signature(uintptr_t rva,const unsigned char* bytes,size_t count){
 unsigned char actual[24]{};return count<=sizeof(actual)&&readMemory(image()+rva,actual,count)&&!memcmp(actual,bytes,count);
}
}
uintptr_t activeControllerWeapon(const NativePlayerSample& p){
 if(!p.player||!p.weapon)return 0;
 const auto control=pointer(p.player+gameRva(0x1b90,0x1df0));
 if(lostLegacy()&&(!control||pointer(control)!=image()+0x2a46778||pointer(control+0x10)!=p.player))return 0;
 const auto weapon=resolve(control+0x30);
 return ownedWeapon(weapon,p)?weapon:0;
}
bool controllerWeaponPrimaryAttached(const NativePlayerSample& p,uintptr_t weapon){return weaponAttachment(p,weapon)==handLocator(weaponHand(p.body));}
bool controllerWeaponHandAttached(const NativePlayerSample& p,uintptr_t weapon){const auto attachment=weaponAttachment(p,weapon);return attachment==0x61a48e01||attachment==0xe446a2ce;}
WeaponStartupSample controllerWeaponStartup(const NativePlayerSample& p){
 WeaponStartupSample out;out.desiredSide=weaponHand(p.body);const auto controller=pointer(p.player+gameRva(0x1b28,0x1d88));
 if(!p.player||!controller||pointer(controller)!=image()+gameRva(0x28fa708,0x2a47f90)||pointer(controller+0x108)!=p.player||
    !readField(controller+0x134,out.mode)||!readField(controller+gameRva(0x384,0x444),out.side)||out.side>1)return out;
 const auto unchanged=[&]{unsigned mode{},generation{};
  return p.handle&&pointer(p.handle+8)==p.player&&readField(p.player+0xbc,generation)&&generation==p.generation&&
   pointer(p.player+gameRva(0x1b28,0x1d88))==controller&&readField(controller+0x134,mode)&&mode==out.mode;
 };
 if(out.mode==0||weaponTransitionMode(out.mode)){out.known=unchanged();return out;}
 // This also serves the lightweight Cover exit observer, whose p.weapon is
 // deliberately empty. Resolve from the owned actor, never a cached object.
 auto full=p;full.weapon=controller;
 const auto animControl=pointer(p.player+gameRva(0x1b90,0x1df0));uintptr_t node{};uint32_t generation{};
 if(!animControl||pointer(animControl)!=image()+gameRva(0x28f90f0,0x2a46778)||pointer(animControl+0x10)!=p.player||!readField(animControl+0x30,node)||
    !readField(animControl+0x38,generation))return out;
 if(node){
  const auto weapon=activeControllerWeapon(full);
  if(!weapon||!generation||controllerWeaponIdentity(full,weapon)!=node)return out;
  out.weapon={node,generation};out.attached=resolve(weapon+gameRva(0x4c0,0x4e0))==p.player;
 }
 uint32_t check{};
 out.known=unchanged()&&pointer(p.player+gameRva(0x1b90,0x1df0))==animControl&&pointer(animControl+0x30)==node&&
  readField(animControl+0x38,check)&&check==generation;return out;
}
uintptr_t controllerWeaponIdentity(const NativePlayerSample& p,uintptr_t weapon){
 if(!ownedWeapon(weapon,p))return 0;
 const auto control=pointer(p.player+gameRva(0x1b90,0x1df0)),node=pointer(control+0x30);
 return node&&resolve(control+0x30)==weapon&&pointer(control+0x30)==node?node:0;
}
int controllerWeaponSlot(const NativePlayerSample& p,uintptr_t weapon){
 // Native select-pistol/select-longgun use slot 0/1 (105859b/1058467).
 // The resolver1016df0 indexes generation-checked handles at148+16*slot.
 // Use actual ownership rather than weapon names or grip-distance guesses.
 if(!ownedWeapon(weapon,p))return -1;
 for(int slot=0;slot<2;++slot)if(resolve(p.weapon+0x148+slot*16)==weapon)return slot;
 return -1;
}
void auditControllerWeaponHand(const NativePlayerSample& p){
 const auto weapon=activeControllerWeapon(p);if(!weapon)return;
 const auto parent=resolve(weapon+0x4c0);if(parent!=p.player)return;
 const auto locators=pointer(parent+0x1e0),entries=pointer(locators+8);
 unsigned side{},count{},hash{};unsigned char index{};int16_t bone{};
 if(!locators||!entries||!readField(p.weapon+0x384,side)||
    !readField(locators+4,count)||count>1024||!readField(weapon+0x678,index)||index>=count||
    !readField(entries+size_t(index)*48+32,hash)||!readField(entries+size_t(index)*48+36,bone))return;
 logf("ALPHA weapon hand applied owner=%p weapon=%p body=%s side=%u attachment=%08x bone=%d selected=%d",
  (void*)p.player,(void*)weapon,bodyContextName(p.body),side,hash,int(bone),side==weaponHand()&&hash==handLocator(side));
}
uint64_t lastLegacyShotTick(){return observedShotTick.load(std::memory_order_relaxed);}
bool nativeControllerMuzzle(circlevr::Pose& out,uintptr_t expected){
 if(!alphaSettings().independentAim||alphaFlatTestEnabled()||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return false;
 const auto p=observeNativePlayer();
 const bool ledge=alphaSettings().gestureTraversal&&ledgeWeaponContext(p.state);
 if(!ledge&&!controllerWeaponState(p.body,p.state))return false;
 circlevr::Pose tracking;if(!(lostLegacy()?lostLegacyHand(p,weaponHand(p.body),true,tracking):firstPersonHand(weaponHand(),true,tracking)))return false;
 const auto weapon=activeControllerWeapon(p);if(!weapon||(expected&&expected!=weapon))return false;
 if(ledge&&controllerWeaponSlot(p,weapon)!=0)return false;
 if(lostLegacy()||ledge){out=tracking;return readRenderedWeaponMuzzle(weapon,out);}
 // Native 144c1f9..144c216 consumes this same cached world muzzle. The
 // asset muzzle getter/attachment update owns it; no arbitrary grip offset.
 float pose[8]{};if(!readMemory(weapon+0x930,pose,sizeof(pose)))return false;
 for(float f:pose)if(!std::isfinite(f))return false;
 circlevr::Quat q{pose[4],pose[5],pose[6],pose[7]};float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
 if(n<.98f||n>1.02f||circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-tracking.position)>1.5f)return false;
 out={q,{pose[0],pose[1],pose[2]}};return true;
}
namespace {
void installShotControl(){
  constexpr unsigned char entry[]{0x48,0x8b,0xc4,0x55,0x53,0x56,0x41,0x54,0x41,0x55,0x41,0x57};
  constexpr unsigned char caller[]{0xe8,0x7f,0x2d,0x00,0x00,0x84,0xc0,0x74,0x08};
  constexpr unsigned char legacyCaller[]{0xe8,0x74,0x2e,0,0,0x84,0xc0,0x74,0x08};
  constexpr unsigned char failure[]{0xc5,0xf8,0x11,0x06,0x32,0xc0};
  if(signature(gameRva(0xc341c0,0xcb4920),entry,sizeof(entry))&&signature(gameRva(0xc3143c,0xcb1aa7),lostLegacy()?legacyCaller:caller,sizeof(caller))&&signature(gameRva(0xc345cb,0xcb4d2b),failure,sizeof(failure))){
   autoAimHook=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0xc341c0,0xcb4920)),(void*)autoAim,safetyhook::InlineHook::StartDisabled));
   const bool enabled=*autoAimHook&&bool(autoAimHook->enable());
   logf("ALPHA combat AutoAimPoint guard=%d; own FP on-foot/gun/cover, native failure ABI; other aim-correction paths still under audit",enabled);
  }else logf("ALPHA combat AutoAimPoint guard refused: executable signature mismatch");
  constexpr unsigned char animationGate[]{0xc4,0xc1,0x78,0x2f,0xc0,0xc5,0xf8,0x28,0xf0,0x72,0x6d,0x40,0x84,0xf6,0x74,0x68};
  constexpr unsigned char cleanup[]{0xc4,0xc1,0x78,0x2f,0xf0,0x72,0x19,0x41,0xc6,0x44,0x24,0x08,0x00};
  if(signature(gameRva(0xc4d044,0xccf3c4),animationGate,sizeof(animationGate))&&signature(gameRva(0xc4d23c,0xccf5bc),cleanup,sizeof(cleanup))){
   auto hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+gameRva(0xc4d04d,0xccf3cd)),hipfireAnimationGate));
   logf("ALPHA combat direct hipfire installed=%d; own FP Move only, animation wait bypass, native cadence/reload unchanged",bool(*hook));
  }else logf("ALPHA combat direct hipfire refused: executable signature mismatch");
  constexpr unsigned char crouchDispatch[]{0x48,0x8b,0xcf,0xc5,0xf8,0x77,0xe8,0xdb,0x27,0,0};
  constexpr unsigned char legacyDispatch[]{0x48,0x8b,0xcf,0xc5,0xf8,0x77,0xe8,0x6b,0x28,0,0};
  constexpr unsigned char nativeEnqueue[]{0x40,0x53,0x48,0x83,0xec,0x70};
  constexpr unsigned char acceptedRead[]{0x0f,0xb6,0x81,0xb8,0x01,0,0,0xc3};
  if(signature(gameRva(0xd9b92a,0xe2945a),lostLegacy()?legacyDispatch:crouchDispatch,sizeof(crouchDispatch))&&signature(gameRva(0xd9c8c0,0xe2a460),nativeEnqueue,sizeof(nativeEnqueue))&&signature(gameRva(0xd9d1f0,0xe2ad90),acceptedRead,sizeof(acceptedRead))){
   auto hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+gameRva(0xd9b92a,0xe2945a)),crouchFire));
   logf("ALPHA crouch fire bridge installed=%d; owned free crouch, native accepted-trigger ticket and original queue/dispatcher",bool(*hook));
  }else logf("ALPHA crouch fire bridge refused: native dispatch/enqueue signature mismatch");
  // Validate the consumers too: the two titles pass different XMM origins
  // into the same native emission operation.
  const bool origins=lostLegacy()
   ? signature(0x1519731,(const unsigned char*)"\xc5\x78\x11\x5d\x80\xc5\xf8\x11\x7c\x24\x60",11)
   : signature(0x144c769,(const unsigned char*)"\xc5\x78\x11\x54\x24\x70\xc5\xf8\x11\x74\x24\x60",12);
  struct Steering {uintptr_t rva;const char* bytes;size_t size;void(*fn)(safetyhook::Context&);const char* name;};
  const Steering steering[]{
   {gameRva(0xc31472,0xcb1adb),lostLegacy()?"\x48\x8b\xc7\xc5\xf8\x11\x07":"\x48\x8b\xc6\xc5\xf8\x11\x06",7,reticleTarget,"primary-reticle"},
   {gameRva(0x144c758,0x1519720),"\x41\x0f\xb6\x5d\x58\x49\x8b\xcf",8,finalShotOrigin,"muzzle-origin"},
   {gameRva(0x144cdaa,0x1519e67),"\xc5\xf8\x10\x77\x10\xc5\x78\x10\x35",9,shotDirection,"barrel-prespread"}};
  std::array<safetyhook::MidHook,3> hooks;
  bool installed=origins;
  for(const auto& site:steering)installed=installed&&signature(site.rva,(const unsigned char*)site.bytes,site.size);
  if(installed){
   for(size_t i=0;i<hooks.size();++i){
    const auto& site=steering[i];
    hooks[i]=safetyhook::create_mid((void*)(image()+site.rva),site.fn,safetyhook::MidHook::StartDisabled);
    if(!hooks[i]){installed=false;break;}
   }
  }
  if(installed)for(auto& hook:hooks)if(!hook.enable()){installed=false;break;}
  if(!installed){logf("ALPHA weapon trajectory refused: native instruction or hook mismatch");return;}
  // Keep the hooks alive for the life of the injected module.
  static const auto activeHooks=new std::array<safetyhook::MidHook,3>(std::move(hooks));
  logf("ALPHA weapon trajectory active: owned reticle, both muzzle origins and final barrel direction");
  if(lostLegacy()&&signature(0x1519124,(const unsigned char*)"\xc4\x41\x78\x10\x9f\x70\x09\x00\x00\xc4\xc1\x78\x10\x87\x80\x09\x00\x00",18)&&
     signature(0x1519136,(const unsigned char*)"\xc4\xc1\x78\x10\xfb\xc5\x78\x11\x5d\x80\xc5\xf8\x11\x45\x90",15)){
   auto* effect=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+0x1519136),legacyFireEffects));
   logf("TLL native weapon effect pose installed=%d",bool(*effect));
  }
  if(lostLegacy()&&signature(0x1515a1d,(const unsigned char*)"\xc5\xfc\x10\x45\x90\xc5\xfc\x11\x86\x70\x09\x00\x00",13)&&
     signature(0x1515cb2,(const unsigned char*)"\xe8\xf9\xcd\x6c\x00\x41\xb5\x01",8)){
   auto* hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+0x1515a1d),legacyMuzzleAttachment));
   logf("TLL native muzzle particle attachment installed=%d",bool(*hook));
  }
  installGunAccuracy();
  if(lostLegacy()&&signature(0x152076b,(const unsigned char*)"\xc4\xc1\x78\x10\x00\xc5\xf8\x11\x41\x20",10)){
   constexpr uintptr_t calls[]{0x151a00e,0x151b72b,0x151bc3e};
   bool ready=true;
   for(auto call:calls){int32_t relative{};ready=ready&&signature(call,(const unsigned char*)"\xe8",1)&&readField(image()+call+1,relative)&&call+5+relative==0x1520750;}
   if(ready)for(auto call:calls){
    auto* hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+call+5),legacyProjectileArgs));
    logf("TLL projectile arguments site=%llx installed=%d",call,bool(*hook));
   }
  }
  if(lostLegacy()&&signature(0x1519f0d,(const unsigned char*)"\x33\xdb\x8b\xd3\x48\x85\xc0\x74\x22",9)){
   auto* sample=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+0x1519f0d),sampleLegacyShot));
   logf("TLL final shot sample installed=%d",bool(*sample));
  }
}
}
void installCombatControl(){
 WeaponIdleGuard::install();
 if(lostLegacy()){
  installLaserSight();
  installSniperScope();
  if(!alphaEnabled()||cinemaGame()||!alphaSettings().independentAim)return;
  static std::once_flag legacyReload;
  std::call_once(legacyReload,[]{
   installShotControl();
   struct HandSite {uintptr_t rva;const char* code;size_t length;void(*callback)(safetyhook::Context&);};
   const HandSite sites[]{
    {0x1ed0580,"\x40\x56\x48\x83\xec\x20\x44\x8b\xca\x48\x8b\xf1",12,selectWeaponAttachment},
    {0x10acb40,"\x40\x53\x48\x83\xec\x20\x39\x91\x44\x04\x00\x00",12,selectWeaponHand<0x10acb40>},
    {0x10ac270,"\x48\x8b\xc4\x55\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57",14,selectWeaponHand<0x10ac270>},
    {0x10ac900,"\x48\x89\x5c\x24\x20\x55\x48\x81\xec\x50\x04\x00\x00",13,selectWeaponHand<0x10ac900>},
    {0x10abfc0,"\x48\x89\x5c\x24\x18\x48\x89\x6c\x24\x20\x56",11,selectWeaponHand<0x10abfc0>}};
   bool handSites=true;
   for(const auto& s:sites)handSites=handSites&&signature(s.rva,reinterpret_cast<const unsigned char*>(s.code),s.length);
   if(handSites)for(const auto& s:sites){
    auto* h=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(image()+s.rva),s.callback));
    if(s.rva==0x10ac270)handSetterReady=bool(*h);
    if(s.rva==0x1ed0580)locatorSetterReady=bool(*h);
   }
   const auto update=image()+0x10ad410;
   const unsigned char prologue[]{0x4c,0x8b,0xdc,0x55,0x49,0x8d,0xab,0x68,0xf8,0xff,0xff};
   if(pointer(image()+0x2a47f90+0x358)!=update||!signature(0x10ad410,prologue,sizeof(prologue)))return;
   static const bool crouchAimReady=[]{
    constexpr unsigned char exit[]{0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0x41,0x08};
    constexpr unsigned char start[]{0x40,0x55,0x56,0x41,0x57,0x48,0x81,0xec,0x60,0x04,0,0};
    constexpr unsigned char stop[]{0x40,0x55,0x56,0x41,0x57,0x48,0x81,0xec,0x50,0x04,0,0};
    if(!signature(0xd73630,exit,sizeof(exit))||!signature(0x10af210,start,sizeof(start))||
       !signature(0x10af930,stop,sizeof(stop)))return false;
    auto* exitHook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+0xd73630),crouchAimExit));
    return bool(*exitHook);
   }();
   auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(update),+[](safetyhook::Context& ctx){
    if(!lostLegacyFirstPersonActive())return;
    const auto p=observeNativePlayer();
    if(!p.weapon||ctx.rcx!=p.weapon||pointer(p.weapon+0x108)!=p.player||!controllerWeaponState(p.body,p.state))return;
    if(processControllerWeaponChoice(p))return;
    const auto held=activeControllerWeapon(p);
    if(held&&handSetterReady){
     const auto startup=controllerWeaponStartup(p);
     const auto locator=weaponAttachment(p,held);
     const bool leftPistol=startup.equipped()&&startup.desiredSide==0&&controllerWeaponSlot(p,held)==0&&
      (startup.mode==4||(startup.mode==2&&startup.side==0))&&!nativeHandAction(p)&&
      holsteringWeaponForPlayer(p)!=startup.weapon;
     const bool restore=repairWeaponHand(startup,locator)||(leftPistol&&startup.side!=0);
     if(restore)reinterpret_cast<void(*)(uintptr_t,unsigned)>(image()+0x10ac270)(p.weapon,weaponHand(p.body));
     if(leftPistol&&locatorSetterReady&&activeControllerWeapon(p)==held&&
        controllerWeaponStartup(p).weapon==startup.weapon&&weaponAttachment(p,held)!=handLocator(0)){
      reinterpret_cast<void(*)(uintptr_t,unsigned)>(image()+0x1ed0580)(held,handLocator(0));
     }
     if(restore)return;
    }
    if(processManualReload(p))return;
    processManualCocking(p);
    if(crouchAimReady&&alphaSettings().controllers&&alphaSettings().armIK)updateFreeCrouchAim(p);
   }));
   if(*hook){installManualReload();installManualCocking();}
   logf("ALPHA Lost Legacy crouch aim bridge installed=%d",bool(*hook)&&crouchAimReady);
  });
  return;
 }
 installLaserSight();
 installSniperScope();
 if(!alphaEnabled()||flatGameplayProbeEnabled()||(!alphaSettings().independentAim&&!alphaFlatTestEnabled()))return;
 static std::once_flag once;std::call_once(once,[]{
  installShotControl();
  // Player::component update calls WeaponControl virtual+358 every tick.
  // 101fe40 is only its mode2 queue drain: hooking there stops our own
  // aim release, choice and handedness processing as soon as mode4 starts.
  constexpr unsigned char weaponUpdate[]{0x48,0x8b,0x01,0xff,0x90,0x58,0x03,0x00,0x00};
  constexpr unsigned char crouchExit[]{0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0x41,0x08};
  constexpr unsigned char aimStart[]{0x40,0x55,0x56,0x41,0x57,0x48,0x81,0xec,0x60,0x04,0,0};
  constexpr unsigned char aimStop[]{0x40,0x55,0x56,0x41,0x57,0x48,0x81,0xec,0x50,0x04,0,0};
  if(signature(0xc1f337,weaponUpdate,sizeof(weaponUpdate))&&pointer(image()+0x28fa708+0x358)==image()+0x1021e70&&signature(0xcee660,crouchExit,sizeof(crouchExit))&&
     signature(0x1023660,aimStart,sizeof(aimStart))&&signature(0x1023d80,aimStop,sizeof(aimStop))){
   auto exitHook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+0xcee660),crouchAimExit));
   safetyhook::MidHook* updateHook=nullptr;
   if(*exitHook)updateHook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+0xc1f337),crouchAim));
   if(updateHook&&*updateHook){installManualReload();installManualCocking();}
   logf("ALPHA crouch aim bridge installed=%d exit=%d atc1f337; all weapon modes before component update, native start/stop",updateHook&&bool(*updateHook),bool(*exitHook));
  }else logf("ALPHA crouch aim bridge refused: native start/stop/update/exit signature mismatch");
  // Both reticle overloads and the final fire boundary must agree with the
  // visible weapon, including hipfire and native precision/ADS mode.
  struct Steering {uintptr_t rva;const char* bytes;size_t size;void(*fn)(safetyhook::Context&);const char* name;};
  const Steering steering[]{
   {0x1da90a0,"\x40\x56\x48\x83\xec\x20\x44\x8b\xca\x48\x8b\xf1",12,selectWeaponAttachment,"weapon-hand-pickup-locator"},
   {0x10215a0,"\x40\x53\x48\x83\xec\x20\x39\x91\x84\x03\x00\x00",12,selectWeaponHand<0x10215a0>,"weapon-hand-request"},
   {0x1020cd0,"\x48\x8b\xc4\x55\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57",14,selectWeaponHand<0x1020cd0>,"weapon-hand-attachment"},
   {0x1021360,"\x48\x89\x5c\x24\x20\x55\x48\x81\xec\x50\x04\x00\x00",13,selectWeaponHand<0x1021360>,"weapon-hand-animated-request"},
   {0x1020a20,"\x48\x89\x5c\x24\x18\x48\x89\x6c\x24\x20\x56",11,selectWeaponHand<0x1020a20>,"weapon-hand-animated-switch"}};
  for(const auto& p:steering){
   if(!signature(p.rva,(const unsigned char*)p.bytes,p.size)){logf("combat steering %s refused: signature mismatch",p.name);continue;}
   auto hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+p.rva),p.fn));
   if(p.rva==0x1020cd0)handSetterReady.store(bool(*hook));
   if(p.rva==0x1da90a0)locatorSetterReady.store(bool(*hook));
   logf("combat steering %s installed=%d; owned tracked on-foot weapon only",p.name,bool(*hook));
  }
  if(!diagnostic())return;
  struct Probe{uintptr_t rva;const char* bytes;size_t size;void(*fn)(safetyhook::Context&);const char* name;};
  const Probe probes[]{
   {0xd9c850,"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10",10,enqueue,"enqueue"},
   {0xd9b777,"\xc6\x83\xb8\x01\x00\x00\x01",7,acceptedTrigger,"accepted-trigger"},
   {0xd9e110,"\x48\x8b\xc4\x57\x41\x54\x41\x55",8,fireGate,"fire-gate"},
   {0xd9ed70,"\x40\x55\x56\x57\x41\x54\x41\x55",8,dispatch,"dispatch"}};
  for(const auto& p:probes){
   if(!signature(p.rva,(const unsigned char*)p.bytes,p.size)){logf("combat audit %s refused: signature mismatch",p.name);continue;}
   auto hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+p.rva),p.fn));
   logf("combat audit %s installed=%d; read-only bounded capture",p.name,bool(*hook));
  }
 });
}
}

#include "manual_cocking.hpp"
#include "camera_hook.hpp"
#include "manual_reload_policy.hpp"
#include "manual_reload_gate.hpp"
#include "native_reload_part.hpp"
#include "cocking_grip.hpp"
#include "alpha_settings.hpp"
#include "first_person.hpp"
#include "combat_control.hpp"
#include "native_hand_action.hpp"
#include "shoulder_grab.hpp"
#include "reload_audio.hpp"
#include "manual_cocking_ejection.hpp"
#include "manual_sniper.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>
#include <deque>
namespace thief {namespace {
using namespace circlevr;
std::mutex mutex;
std::atomic<bool> installed{},renderReady{};
ManualReloadKey key;ReloadPartProfile part;CockingButtons buttons;CockingStroke stroke;
CockingReach reach;
bool ready{},needChamber{},spentCase{},posePending{},boltRifle{};CockingClosure closure;uint64_t prepared{},retry{},serial{},poseTick{};
bool sideTabStroke{};
float strokeLength{.04f},handLength{.065f},startPull{},proposed{};
Pose desiredModel,desiredHand,attachedGrip;Vec3 axis{0,0,-1};
std::mutex shellMutex;CockingShellTicket shellTicket;NativeObjectIdentity shellRifle;
struct Ticket {unsigned events;uint64_t tick,serial;};std::deque<Ticket> tickets;
uintptr_t image(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
uintptr_t ptr(uintptr_t p){uintptr_t v{};readField(p,v);return v;}
bool enabled();
void singleManualShell(safetyhook::Context& c){
 NativeObjectIdentity weapon{ptr(c.rsi+0xa8),0};readField(c.rsi+0xbc,weapon.generation);
 std::lock_guard lock(shellMutex);
 if(shellTicket.take(weapon,GetTickCount64())){
  const auto nativeCount=c.rcx;c.rcx=1;
  logf("ALPHA manual cocking shell count=%llu->1; one request consumed",static_cast<unsigned long long>(nativeCount));
 }else if(enabled()&&weapon.valid()&&weapon==shellRifle){
  // Use the native zero-count branch, before this loop saves XMM11-13/15.
  // Setting ECX=0 here would instead underflow its do/while shell loop.
  c.rip=image()+gameRva(0x1445f5f,0x1512f3d);
 }
}
bool inputEnabled(){const auto& s=alphaSettings();return s.controllers&&s.armIK&&s.independentAim&&!cinemaGame()&&!alphaFlatTestEnabled();}
bool enabled(){return installed&&renderReady&&inputEnabled();}
bool cockingView(){return lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive();}
bool context(const NativePlayerSample& p){const auto w=controllerWeaponStartup(p);return p.player&&p.weapon&&cockingView()&&
 shoulderGrabContext(p.state)&&!nativeHandAction(p)&&!firstPersonRopePullActive(p)&&w.equipped()&&
 (w.settled()||(w.mode==3&&w.side==w.desiredSide&&manualBoltRifle(activeControllerWeapon(p))))&&
 ptr(p.weapon)==image()+gameRva(0x28fa708,0x2a47f90)&&ptr(p.weapon+0x108)==p.player;}
ManualReloadKey keyFor(const NativePlayerSample& p,const hands::Snapshot& input){const auto w=activeControllerWeapon(p);uint32_t gen{};if(w)readField(w+0xbc,gen);
 return {playerInputIdentity(p,firstPersonRecenterSerial()),{controllerWeaponIdentity(p,w),gen},input.session,input.bindingsEpoch};}
bool fresh(const hands::Snapshot& s,uint64_t now){return s.focused&&s.headTracked&&s.hands[0].tracked&&s.hands[1].tracked&&
 !s.hands[0].menu&&!s.hands[1].menu&&s.tick&&now>=s.tick&&now-s.tick<=100&&!vrInputSuspended();}
void cancelPose(){sideTabStroke=false;buttons.cancel();stroke={};tickets.clear();posePending=false;poseTick=0;++serial;clearReloadPart(ReloadPartChannel::Cocking);}
void suspendPose(bool keepRequest=false){if(!keepRequest)sideTabStroke=false;buttons.suspendAttachment(keepRequest);stroke={};tickets.clear();posePending=false;poseTick=0;++serial;clearReloadPart(ReloadPartChannel::Cocking);}
void reset(){cancelPose();part={};reach={};ready=false;needChamber=spentCase=false;boltRifle=false;closure={};prepared=retry=0;
 std::lock_guard shellLock(shellMutex);shellRifle={};shellTicket={};}
void settle(uintptr_t weapon){
 short clip{};if(closure.pending&&readField(weapon+gameRva(0x8c0,0x900),clip)&&clip>=0){
  // The verified native clip setter with the CURRENT count updates ready
  // flags without adding ammunition or transferring anything from reserve.
  reinterpret_cast<bool(*)(uintptr_t,int)>(image()+gameRva(0x144adb0,0x1517cf0))(weapon,clip);closure.finish(clip>0);
  logf("ALPHA manual cocking closed clip=%d; loaded rest pose=%d, next native shot releases it",clip,closure.closed);
 }
}
void queue(unsigned events,uint64_t now){if(events){if(tickets.size()<12)tickets.push_back({events,now,serial});else cancelPose();}}
}
void manualCockingRendererReady(bool value){renderReady=value;}
void cancelManualCocking(){std::lock_guard lock(mutex);reset();key={};}
CockingButtons::Result manualCockingControls(const NativePlayerSample& p,const hands::Snapshot& input,bool valid,bool right,bool shoulder,uint64_t now,bool support){
 if(!inputEnabled())return {};
 const auto next=keyFor(p,input);const bool occupied=manualReloadReserved(p);
 support=support&&!manualReloadBlocksSupport(p);
 valid=valid&&cockingView()&&fresh(input,now)&&(next.weapon.valid()||(shoulder&&right))&&
  shoulderGrabContext(p.state)&&!firstPersonRopePullActive(p)&&(!nativeHandAction(p)||shoulder);
 std::lock_guard lock(mutex);
 if(next!=key){reset();key=next;}
 if(!valid){cancelPose();return {};}
 const bool liveContext=context(p);
 const bool available=enabled()&&!occupied&&liveContext&&ready&&prepared&&now>=prepared&&now-prepared<=250;
 const auto pose=[](const auto& p)->Pose{return {{p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w},{p.position.x,p.position.y,p.position.z}};};
 float distance=1000;
 // A brief native rig relocation cannot turn a known nearby trigger into
 // rope. The last validated binding lives at most 100 ms and is reprojected
 // with this input sample; actual grabbing still waits for current geometry.
 if(enabled()&&liveContext&&part.weapon==next.weapon&&reach.fresh(now))distance=reach.contact(part,pose(input.hands[0].grip),pose(input.hands[1].grip),alphaSettings().scale,handLength).distance/alphaSettings().scale;
 const bool nearby=!input.hands[0].upper&&std::isfinite(distance)&&distance<=cockingCaptureMetres;
 // After an empty reload the physical support grip can still be squeezed.
 // A new trigger press at the actual F90 tab can take ownership for one
 // stroke, including its return after the chamber has been marked loaded.
 sideTabStroke=sideTabOwnsStroke(sideTabStroke,available&&part.sideChargingTabs,
  needChamber&&nearby,buttons.leftArmed,input.hands[0].trigger,input.hands[1].trigger,distance);
 if(sideTabStroke)support=false;
 const auto previousRoute=buttons.route;
 auto result=buttons.update(valid,nearby,right,input.hands[0].trigger,input.hands[1].trigger>.1f,now,shoulder,support||occupied,available&&!input.hands[0].upper);
 if(previousRoute!=buttons.route&&buttons.route!=CockingButtons::TriggerRoute::None)
  logf("ALPHA cocking trigger route=%u distance=%.4f ready=%d support=%d; fresh controller-to-surface proximity, right grip not required",unsigned(buttons.route),distance,available,support);
 static unsigned previous{};const unsigned flags=(right?1:0)|(input.hands[0].trigger>=.1f?2:0)|(available?4:0)|(buttons.capture?8:0)|(buttons.held?16:0);
 if(flags!=previous&&((flags|previous)&26))logf("ALPHA cocking input right=%d LT=%.3f ready=%d capture=%d held=%d ropeBlocked=%d; proximity owns trigger route",right,input.hands[0].trigger,available,buttons.capture,buttons.held,result.suppressLeft);
 previous=flags;
 if(!available){clearReloadPart(ReloadPartChannel::Cocking);return result;}
 result.suppressFire=result.suppressFire||needChamber;
 return result;
}
bool manualCockingReserved(const NativePlayerSample& p){if(!enabled())return false;std::lock_guard lock(mutex);return key.player.actor==playerIdentity(p)&&buttons.reserved();}
void manualCockingReach(const NativePlayerSample& p,const hands::Snapshot& input,const Pose (&grips)[2],const Pose& right,const Pose& rightToWeapon,const Pose& freeLeft,bool valid){
 if(!enabled())return;const auto now=GetTickCount64();const auto next=keyFor(p,input);
 const bool live=valid&&context(p)&&fresh(input,now);std::lock_guard lock(mutex);
 if(!live||next!=key){reach={};return;}uintptr_t weapon{};
 if(!ready||!currentReloadPart(part,weapon))return;
 reach.record(grips[0],grips[1],compose(compose(right,rightToWeapon),part.bind),freeLeft,now);
}
bool manualCockingHeld(const NativePlayerSample& p){if(!enabled())return false;std::lock_guard lock(mutex);return key.player.actor==playerIdentity(p)&&buttons.held;}
void manualCockingYieldToSupport(const NativePlayerSample& p){if(!enabled())return;std::lock_guard lock(mutex);if(key.player.actor==playerIdentity(p)&&!sideTabStroke)buttons.yieldToSupport();}
void manualCockingNativeShot(uintptr_t weapon){
 if(!enabled())return;NativeObjectIdentity id{ptr(weapon+0xa8),0};readField(weapon+0xbc,id.generation);
 std::lock_guard lock(mutex);if(key.weapon!=id)return;
 if(ready&&boltRifle){needChamber=spentCase=true;}
 closure.nativeShot();if(!buttons.animating()){posePending=false;
  if(boltRifle&&ready)publishRigidCockingPart(part,part.bind,serial,GetTickCount64());
  else clearReloadPart(ReloadPartChannel::Cocking);}
}
bool manualCockingOwnsActor(uintptr_t actor){
 if(!enabled()||!actor)return false;
 NativeObjectIdentity id{ptr(actor+0xa8),0};readField(actor+0xbc,id.generation);
 std::lock_guard lock(mutex);
 return ready&&boltRifle&&id.valid()&&(id==key.player.actor||id==key.weapon);
}
bool manualCockingNeedsChamber(const NativePlayerSample& p){if(!enabled()||!context(p))return false;std::lock_guard lock(mutex);return ready&&key.weapon==controllerWeaponStartup(p).weapon&&needChamber;}
void manualCockingReloaded(const NativePlayerSample& p,bool empty){if(!enabled())return;std::lock_guard lock(mutex);if(ready&&key.weapon==controllerWeaponStartup(p).weapon){needChamber=empty||(boltRifle&&needChamber);closure={};suspendPose();}}
bool manualCockingTarget(const NativePlayerSample& p,const Pose& right,const Pose& rightToWeapon,Pose& left,bool valid){
 if(!enabled())return false;const auto now=GetTickCount64();const auto input=hands::latest();const auto next=keyFor(p,input);
 const bool live=context(p)&&fresh(input,now);const bool magazine=manualReloadReserved(p);
 std::lock_guard lock(mutex);posePending=false;
 if(!live){suspendPose(fresh(input,now));return false;}
 // Animation callbacks may precede the simulation-side rig refresh. They
 // must not reset input edges merely because a raw rig address relocated or
 // today's IK target is not yet usable. Never publish an unvalidated pose.
 uintptr_t weapon{};
 if(!valid||next!=key||!ready||!currentReloadPart(part,weapon)){clearReloadPart(ReloadPartChannel::Cocking);return false;}
 if(magazine){clearReloadPart(ReloadPartChannel::Cocking);return false;}
 if(!buttons.animating()){
  // Instant insertion skips the game's authored empty-reload animation, so
  // its last open-slide pose can survive the ammo/ready update. Keep our
  // completed loaded stroke at rest without owning the hand. The actual
  // native shot boundary clears this before recoil or last-round lock-back.
  if(boltRifle||(closure.closed&&!needChamber)){desiredModel=part.bind;proposed=0;posePending=true;}
  else clearReloadPart(ReloadPartChannel::Cocking);
  return false;
 }
 const auto weaponWorld=compose(right,rightToWeapon),rest=compose(weaponWorld,part.bind);
 // Native barrel is +Z; project against the solved weapon frame so moving
 // both hands, turning, locomotion or recentering cannot cock the weapon.
 const auto local=transformPoint(inverse(weaponWorld),left.position);
 const float pull=dot(local,axis);
 Pose grip=attachedGrip;
 if(buttons.capture){
  const auto contact=cockingContact(part,rest,left,handLength);
  const float distance=contact.distance;
  if(distance>cockingCaptureMetres*alphaSettings().scale||input.hands[weaponHand()].trigger>.1f){
   static uint64_t report{};if(now>=report){report=now+500;logf("ALPHA cocking awaiting surface handDistance=%.4f firing=%.3f; held LT may approach, rope reserved",distance,input.hands[1].trigger);}return false;}
  buttons.capture=false;
  const auto approach=compose(inverse(rest),left).orientation;
  grip=attachedGrip=cockingHandAtSurface(handLength,contact.surface,approach);
  buttons.held=true;startPull=pull;stroke={};++serial;poseTick=now;
  logf("ALPHA cocking grip acquired distance=%.4f joint=%u",distance,part.joint);
  hands::requestHaptic(supportHand(),.25f,25);
 }
 proposed=stroke.travel;
 if(buttons.held){
  proposed=std::clamp((pull-startPull)/strokeLength,0.f,1.f);
  // A hand tracking jump or deliberately moving away releases the part.
  auto movingPart=rest;
  movingPart.position=movingPart.position+rotate(weaponWorld.orientation,axis)*(proposed*strokeLength);
  if(cockingContact(part,movingPart,left,handLength).distance>cockingCaptureMetres*alphaSettings().scale){
   buttons.held=false;buttons.returning=true;buttons.attempted=false;buttons.route=CockingButtons::TriggerRoute::Approach;
  }
 }
 if(buttons.returning){const float dt=poseTick&&now>=poseTick?std::min(.04f,float(now-poseTick)*.001f):.011f;proposed=std::max(0.f,stroke.travel-dt*12.f);}
 poseTick=now;auto moved=part.bind;moved.position=moved.position+axis*(proposed*strokeLength);
 desiredModel=moved;desiredHand=compose(compose(weaponWorld,moved),grip);posePending=true;
 if(buttons.held){left=desiredHand;return true;}
 return false;
}
void manualCockingPose(const NativePlayerSample& p,const Pose& left,bool valid){
 if(!enabled())return;const auto now=GetTickCount64();std::lock_guard lock(mutex);
 if(!posePending||key.player.actor!=playerIdentity(p))return;
 posePending=false;
 if(!valid||(buttons.held&&length(left.position-desiredHand.position)>.002f)){suspendPose();return;}
 queue(stroke.commit(proposed),now);
 if(boltRifle)publishRigidCockingPart(part,desiredModel,serial,now);
 else publishCockingPart(part,desiredModel,serial,now);
 if(buttons.returning&&stroke.travel<=.02f)buttons.returning=false;
}
void processManualCocking(const NativePlayerSample& p){
 if(!enabled())return;const auto now=GetTickCount64();const auto input=hands::latest();const auto next=keyFor(p,input);
 const bool valid=context(p)&&fresh(input,now);const bool occupied=manualReloadReserved(p);
 const bool shellReload=manualReloadUsesShells(p);
 std::lock_guard lock(mutex);
 if(shellReload){reset();key=next;return;} // Shell-bundle insertion leaves the shotgun ready; no manual pump/slide stage.
 if(next!=key){reset();key=next;}
 if(!valid||occupied){suspendPose(!occupied&&fresh(input,now));return;}
 const auto weapon=activeControllerWeapon(p);uintptr_t current{};
 if(ready&&!currentReloadPart(part,current)){ready=false;retry=0;clearReloadPart(ReloadPartChannel::Cocking);}
 if(!ready&&next.weapon.valid()&&now>=retry){
  // A known streamed rig can relocate during a read. Retry that short gap
  // promptly; only genuinely unsupported/new profiles use the slow retry.
  retry=now+(part.weapon==next.weapon&&part.total?50:3000);
  uint32_t type{};if(!readManualReloadType(weapon,lostLegacy(),type,readField<uint32_t>))return;
  ReloadPartProfile refreshed;
  boltRifle=manualBoltRifle(weapon);
  bool moving=loadWeaponMovingPart(weapon,playerIdentity(p),boltRifle?0x45513bb7:0x3e0d0961,refreshed);
  if(!moving&&boltRifle&&lostLegacy()&&type==0x10ea501e)
   moving=loadWeaponMovingPart(weapon,playerIdentity(p),0x39f475e2,refreshed); // RPA weights the handle, joint 5.
  ready=moving&&(boltRifle||reload_audio::supportsCocking(p));
  if(ready){
   {std::lock_guard shellLock(shellMutex);shellRifle=boltRifle?key.weapon:NativeObjectIdentity{};}
   if(buttons.held&&(part.joint!=refreshed.joint||length(part.grasp-refreshed.grasp)>.001f||length(part.bind.position-refreshed.bind.position)>.001f))cancelPose();
   part=std::move(refreshed);
  }
  if(ready){
   // Conservative travel fitted to the original moving mesh. This is not a
   // sampled native animation curve; individual weapon travel can be tuned.
   const bool pistol=controllerWeaponSlot(p,weapon)==0;
   strokeLength=boltRifle?.085f:std::clamp((part.high.z-part.low.z)*(pistol?.18f:.30f),.035f,pistol?.05f:.085f);
   handLength=.065f;
   const auto anim=ptr(p.player+0x1a8),skel=ptr(anim+0x18),names=ptr(skel+0x58),locals=ptr(anim+0x100);unsigned count{};
   if(readField(skel+0x38,count)&&count<1024)for(unsigned i=0;i<count;++i){uint32_t hash{};Vec3 v{};
    if(readField(names+i*16,hash)&&hash==(supportHand()?0xb42df599u:0x81dc7b7eu)&&readField(locals+i*48+32,v)){const float n=length(v);if(std::isfinite(n)&&n>.025f&&n<.12f)handLength=n;break;}}
   logf("ALPHA manual cocking ready weapon=%p joint=%u travel=%.4f; original weighted geometry and charge sounds",(void*)weapon,part.joint,strokeLength);
  }
 }
 prepared=ready?now:0;
 if(ready&&closure.equipPending&&!buttons.animating()&&controllerWeaponSlot(p,weapon)==0){
  short clip{};unsigned char nativeReady{},nativeEmpty{};
  if(readField(weapon+gameRva(0x8c0,0x900),clip)&&readField(weapon+gameRva(0x8c8,0x908),nativeReady)&&readField(weapon+gameRva(0x8c9,0x909),nativeEmpty))
   closure.adoptEquipped(clip,nativeReady==1&&nativeEmpty==0,needChamber);
 }
 while(!tickets.empty()){
  const auto t=tickets.front();tickets.pop_front();
  if(!ready||t.serial!=serial||now<t.tick||now-t.tick>250)continue;
  if(t.events&CockingStroke::Back)reload_audio::play(p,reload_audio::Event::ChargeBack);
  if(t.events&CockingStroke::Eject){
   closure.rear();
   if(needChamber){
    // A fired bolt rifle already consumed its round. Never discard another
    // cartridge during the mandatory empty-case stroke.
    if(!boltRifle)needChamber=false;
    if(boltRifle&&spentCase){
     const uint32_t event=0xe9b9a992;
     {std::lock_guard shellLock(shellMutex);shellTicket.request(key.weapon,now);}
     reinterpret_cast<void(*)(uintptr_t,const uint32_t*)>(image()+gameRva(0x14446e0,0x15116c0))(weapon,&event);
     spentCase=false;
    }
    logf("ALPHA manual cocking chamber stroke; no additional round discarded");
   }
   else {short before{},after{};
    if(ptr(weapon)==image()+gameRva(0x294a9e8,0x2a9bf48)&&readField(weapon+gameRva(0x8c0,0x900),before)&&before>0){
     // Native ammo consumption only: no Fire/trace/projectile/damage call.
     // Retains the game's infinite-ammo and per-weapon chamber rules.
     unsigned char infinite{},noReload{};readField(image()+gameRva(0x2effd65,0x3eceaa5),infinite);readField(image()+gameRva(0x2effd68,0x3eceaa8),noReload);
     if(!infinite&&!noReload)reinterpret_cast<void(*)(uintptr_t)>(image()+gameRva(0x1451940,0x151e740))(weapon);
     readField(weapon+gameRva(0x8c0,0x900),after);
     // Exact native HandleMessage case: e9b9a992 only sets the shell request.
     // The normal weapon update owns shell creation and its world transform.
     const uint32_t event=0xe9b9a992;
     {std::lock_guard shellLock(shellMutex);shellTicket.request(key.weapon,now);}
     reinterpret_cast<void(*)(uintptr_t,const uint32_t*)>(image()+gameRva(0x14446e0,0x15116c0))(weapon,&event);
     logf("ALPHA manual cocking eject clip=%d->%d; native casing effect, no shot",before,after);
    }
   }
   hands::requestHaptic(supportHand(),.4f,35);
  }
  if(t.events&CockingStroke::Close){
   if(boltRifle&&closure.pending){needChamber=false;}
   settle(weapon);reload_audio::play(p,reload_audio::Event::ChargeRelease);
  }
 }
 // Tracking/menu interruption after consumption must not leave native ready
 // flags stuck. Resolve only once this same weapon is safely equipped again.
 if(ready&&!buttons.animating()&&!(boltRifle&&needChamber))settle(weapon);
}
void installManualCocking(){
 if(!alphaEnabled()||alphaFlatTestEnabled()||cinemaGame())return;
 auto signature=[](uintptr_t at,const char* bytes,size_t n){unsigned char got[32]{};return n<=sizeof(got)&&readMemory(image()+at,got,n)&&!memcmp(got,bytes,n);};
 installed=signature(gameRva(0x1451940,0x151e740),"\x40\x53\x57\x48\x81\xec\x48\x04\x00\x00",10)&&
  signature(gameRva(0x1451d13,0x151eb13),lostLegacy()?"\x66\xff\x8f\x00\x09\x00\x00":"\x66\xff\x8f\xc0\x08\x00\x00",7)&&
  signature(gameRva(0x144adb0,0x1517cf0),"\x48\x89\x5c\x24\x08\x57\x48\x83\xec\x20",10)&&
  signature(gameRva(0x144ae17,0x1517d57),lostLegacy()?"\x66\x44\x89\x87\x00\x09\x00\x00":"\x66\x44\x89\x87\xc0\x08\x00\x00",8)&&
  signature(gameRva(0x14446e0,0x15116c0),"\x48\x89\x5c\x24\x18\x48\x89\x74\x24\x20",10)&&
  signature(gameRva(0x1445678,0x1512658),"\x3d\x92\xa9\xb9\xe9\x0f\x84\x99\x01\x00\x00",11)&&
  signature(gameRva(0x144581c,0x15127fc),lostLegacy()?"\x80\x89\xf0\x0a\x00\x00\x80":"\x80\x89\xb0\x0a\x00\x00\x80",7)&&
  signature(gameRva(0x14459d6,0x15129b6),"\x8b\x48\x0c\x41\x38\x7f\x29",7)&&
  signature(gameRva(0x14459ee,0x15129ce),lostLegacy()?"\xc5\x78\x29\x9c\x24\x60\x06\x00\x00":"\xc5\x78\x29\x9c\x24\x50\x06\x00\x00",9)&&
  signature(gameRva(0x1445f5f,0x1512f3d),lostLegacy()?"\x0f\xb6\x86\xf0\x0a\x00\x00":"\x0f\xb6\x86\xb0\x0a\x00\x00",7);
 if(installed){
  // ECX is the metadata-defined batch size, RSI the current weapon. Only
  // the next shell request belonging to our manual stroke becomes one shell.
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(image()+gameRva(0x14459ee,0x15129ce)),singleManualShell));
  installed=bool(*hook);if(!installed)delete hook;
 }
 if(installed)reload_audio::install();
 logf("ALPHA manual cocking installed=%d; left trigger at slide, native slide/sound/ammo/eject contracts",bool(installed));
}
}

#include "manual_reload.hpp"
#include "camera_hook.hpp"
#include "manual_cocking.hpp"
#include "manual_reload_policy.hpp"
#include "top_feed_magazine.hpp"
#include "manual_reload_gate.hpp"
#include "alpha_settings.hpp"
#include "first_person.hpp"
#include "combat_control.hpp"
#include "native_hand_action.hpp"
#include "shoulder_grab.hpp"
#include "native_reload_part.hpp"
#include "shotgun_reload.hpp"
#include "manual_magazine_visibility.hpp"
#include "reload_audio.hpp"
#include "legacy_gun_models.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>
#include <intrin.h>
namespace thief {namespace {
std::mutex mutex;ManualReloadPolicy policy;ManualReloadVisual visual;
circlevr::Pose scopePose;uint64_t scopeTick{};bool scopeValid{};uint32_t scopeType{};
ReloadPartProfile part;ManualReloadKey partKey;bool partReady{},partFailureReported{};uint64_t nextPartAttempt{};float handLength{.065f};
uint64_t preparationEpoch{};
ShotgunReloadParts shotgun;ManualReloadItem reloadItem{ManualReloadItem::Magazine};
bool shellsPublished{};
void clearCarriedShells(){if(shellsPublished){clearShotgunParts();shellsPublished=false;}}
void clearReloadVisual(){clearReloadPart();clearCarriedShells();}
struct Ammo {ManualReloadKey key;uint64_t tick{};bool eligible{},empty{};};Ammo ammo;
std::atomic<bool> installed{},renderReady{};safetyhook::InlineHook* reloadHook{},*completeHook{},*shellReloadHook{};
std::atomic<bool> rpgInstalled{};
safetyhook::InlineHook rpgCompleteHook,rpgRoundHook;
thread_local bool delivering{};thread_local ManualReloadPermit permit;
struct Capability {NativeObjectIdentity owner,weapon;uint32_t type{};bool supported{};uint64_t tick{};};
std::mutex capabilityMutex;std::vector<Capability> capabilities;
uintptr_t image(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
uintptr_t pointer(uintptr_t address){uintptr_t value{};readField(address,value);return value;}
bool enabled(){const auto& settings=alphaSettings();return settings.manualReload&&settings.firstPerson&&settings.armIK&&settings.controllers&&settings.independentAim&&installed&&renderReady&&!cinemaGame()&&!alphaFlatTestEnabled();}
bool context(const NativePlayerSample& p){return p.player&&p.weapon&&(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive())&&
 shoulderGrabContext(p.state)&&(lostLegacy()||(!nativeHandAction(p)&&!firstPersonRopePullActive(p)))&&
 pointer(p.weapon)==image()+gameRva(0x28fa708,0x2a47f90)&&pointer(p.weapon+0x108)==p.player;}
ManualReloadKey keyFor(const NativePlayerSample& p,const hands::Snapshot& input){
 ManualReloadKey key{playerInputIdentity(p,firstPersonRecenterSerial()),{},input.session,input.bindingsEpoch};
 const auto weapon=activeControllerWeapon(p);uint32_t type{},generation{};
 if(readManualReloadType(weapon,lostLegacy(),type,readField<uint32_t>)&&readField(weapon+0xbc,generation))
  key.weapon={controllerWeaponIdentity(p,weapon),generation};
 return key;
}
bool fresh(const hands::Snapshot& input,uint64_t now){return input.focused&&input.headTracked&&input.hands[0].tracked&&input.hands[1].tracked&&input.tick&&now>=input.tick&&now-input.tick<=100;}
bool leftReleased(const hands::Snapshot& input){
 const auto& hand=input.hands[supportHand()];const bool index=hand.profile==hands::Profile::Index;
 const float threshold=index?alphaNumber("THIEF_INDEX_GRIP_FORCE",.2f,.05f,.8f):alphaNumber("THIEF_GRIP_THRESHOLD",.65f,.3f,.95f);
 return (index?hand.squeezeForce:hand.squeeze)<threshold*.5f;
}
// Called only by processManualReload on the owned weapon's simulation update,
// never from controller/IK callbacks. Native messages also invalidate the
// game's cached visual state, which a private skin-matrix edit alone cannot.
ManualMagazineVisibility nativeMagazine;
void syncNativeMagazine(NativeObjectIdentity weapon={},NativeObjectIdentity owner={},bool hide=false){
 nativeMagazine.update(weapon,owner,hide,[](auto id,auto actor,unsigned char& flags){
  const auto w=resolveNativeIdentity(id,[](uintptr_t a,auto& v){return readField(a,v);});
  const auto inventory=inventoryReloadOwner(image(),w,[](uintptr_t a,auto& v){return readField(a,v);},-1,lostLegacy());
  return inventory.valid()&&inventory.weapon==id&&inventory.player==actor&&readField(w+gameRva(0xab0,0xaf0),flags);
 },[](auto id,uint32_t event){
  const auto w=resolveNativeIdentity(id,[](uintptr_t a,auto& v){return readField(a,v);});if(!w)return false;
  reinterpret_cast<void(*)(uintptr_t,const uint32_t*)>(image()+gameRva(0x14446e0,0x15116c0))(w,&event);return true;
 },[](NativeObjectIdentity id){
  const auto obj=pointer(id.handle+8);uint32_t generation{};
  return obj&&readField(obj+0xbc,generation)&&generation&&generation!=id.generation&&pointer(id.handle+8)==obj;
 });
}
// Called under the reload mutex. A fresh carried magazine owns this channel
// while in hand; otherwise an empty clip leaves the original receiver bare.
void idleMagazine(const ManualReloadKey& key,uint64_t now){
 clearCarriedShells();
 // Hiding an empty magazine needs no controller pose or successful arm IK.
 // The upload independently revalidates current ownership and clip==0.
 const bool current=partReady&&part.rigid&&partKey==key&&ammo.key==key&&ammo.tick&&now>=ammo.tick&&now-ammo.tick<=250&&!policy.visible();
 if(current&&reloadItem==ManualReloadItem::Rocket)publishIdleRocket(part,policy.serial,now);
 else if(current&&reloadItem==ManualReloadItem::Magazine&&ammo.empty)publishHiddenReloadPart(part,policy.serial,now);
 else clearReloadPart();
}
bool prepareManualPart(uintptr_t weapon,NativeObjectIdentity owner,ReloadPartProfile& partOut,
                       ShotgunReloadParts& bundle,ManualReloadItem& item,bool inventory=false){
 uint32_t type{},category{};if(!readManualReloadType(weapon,lostLegacy(),type,readField<uint32_t>))return false;
 const auto vtable=pointer(weapon);
 if(vtable==image()+gameRva(rpgWeaponVtableRva,0x2a97eb0)){
  item=ManualReloadItem::Rocket;
  return rpgInstalled&&manualReloadRpg(image(),vtable,type,lostLegacy())&&loadRocketReloadPart(weapon,owner,partOut,inventory);
 }
 const auto table=reinterpret_cast<uintptr_t(*)()>(image()+gameRva(0x142e0f0,0x14fa380))();if(!table)return false;
 const auto definition=reinterpret_cast<uintptr_t(*)(uintptr_t,uint32_t)>(image()+gameRva(0x1529cd0,0x1614e40))(table,type);
 char name[96]{};const auto text=pointer(definition+0x18);
 if(!definition||!readField(definition+0x10,category)||!text||!readMemory(text,name,sizeof(name))||!memchr(name,0,sizeof(name)))return false;
 const bool isShotgun=category==2||std::string_view(name).find("shotgun")!=std::string_view::npos;
 item=ManualReloadItem::Magazine;
 const auto reload=pointer(definition+0xb8);uint8_t loop{};
 const bool knownFeed=reload&&readField(reload+4,loop);
 if(isShotgun){
  bool shells{};
  if(!prepareShotgunReload(weapon,owner,knownFeed&&!loop,partOut,bundle,shells,inventory,lostLegacy()?type:0))return false;
  if(shells)item=lostLegacy()&&type==0xad18784e?ManualReloadItem::LauncherRound:ManualReloadItem::ShotgunShells;
  return true;
 }
 if(!manualReloadCategory(category,name))return false;
 if(category!=1)return lostLegacy()?loadRifleMagazine(weapon,owner,partOut,inventory):loadWeaponMovingPart(weapon,owner,0,partOut,inventory);
 if(!knownFeed)return false;
 item=rifleReloadItem(name,loop!=0);
 if(item==ManualReloadItem::RifleRound)return loadRifleRoundSeat(weapon,owner,partOut,inventory);
 return loadRifleMagazine(weapon,owner,partOut,inventory);
}
void rememberCapability(const InventoryReloadOwner& owner,uint32_t type,bool supported,uint64_t now){
 if(!owner.valid())return;std::lock_guard lock(capabilityMutex);
 for(auto& c:capabilities)if(c.owner==owner.player&&c.weapon==owner.weapon&&c.type==type){
  c.supported=supported;c.tick=now;return;
 }
 if(capabilities.size()>=16)capabilities.erase(capabilities.begin());
 capabilities.push_back({owner.player,owner.weapon,type,supported,now});
}
bool supportsManual(uintptr_t weapon,const InventoryReloadOwner& owner){
 uint32_t type{};if(!readManualReloadType(weapon,lostLegacy(),type,readField<uint32_t>))return false;
 NativePlayerSample player{};player.player=owner.actor;player.weapon=owner.control;
 player.handle=owner.player.handle;player.generation=owner.player.generation;
 const auto loadout=controllerWeaponStartup(player);
 if(!loadout.known)return false;
 if(weaponOutMode(loadout.mode)&&activeControllerWeapon(player)==weapon){
  if(!loadout.equipped()||loadout.weapon!=owner.weapon)return false;
  {
   std::lock_guard lock(mutex);uintptr_t live{};
   if(manualEquippedReloadGate(owner,part.owner,part.weapon,partReady&&currentReloadPart(part,live)&&live==weapon))return true;
  }
  // A draw or checkpoint restore can request an automatic RPG reload before
  // the first equipped pose. Verify the inventory asset during that gap too.
  if(!rpgInstalled||pointer(weapon)!=image()+gameRva(rpgWeaponVtableRva,0x2a97eb0))return false;
 }
 const auto now=GetTickCount64();
 {std::lock_guard lock(capabilityMutex);for(const auto& c:capabilities)
  if(c.owner==owner.player&&c.weapon==owner.weapon&&c.type==type&&(c.supported||(now>=c.tick&&now-c.tick<1000)))return c.supported;
 }
 ReloadPartProfile candidate;
 ManualReloadItem item{};ShotgunReloadParts shellParts;
 const bool supported=prepareManualPart(weapon,owner.player,candidate,shellParts,item,true);
 rememberCapability(owner,type,supported,now);return supported;
}
bool blockReload(uintptr_t weapon,int index,uintptr_t control,const char* source,uintptr_t caller){
 if(!enabled())return false;
 const auto read=[](uintptr_t a,auto& v){return readField(a,v);};
 const auto owner=inventoryReloadOwner(image(),weapon,read,index,lostLegacy());
 if(!owner.valid()||(control&&owner.control!=control)||permit.allows(owner)||!supportsManual(weapon,owner))return false;
 const auto scene=observeScene();
 if(scene.kind==NativeScene::GameplayCandidate){
  const auto player=observeNativePlayer(scene.manager);
  if(owner.player==playerIdentity(player)&&ledgeWeaponContext(player.state)&&controllerWeaponSlot(player,weapon)==0)
   return false;
 }
 const auto again=inventoryReloadOwner(image(),weapon,read,owner.index,lostLegacy());
 if(!again.valid()||again.player!=owner.player||again.weapon!=owner.weapon||again.control!=owner.control)return false;
 static std::atomic<unsigned> reports{};
 if(reports.fetch_add(1)<64){short clip{},reserve{};readField(weapon+gameRva(0x8c0,0x900),clip);readField(weapon+gameRva(0x8c2,0x902),reserve);
  logf("ALPHA manual reload blocked native %s weapon=%p clip=%d reserve=%d caller=%llx; inventory-owned, explicit insertion only",source,(void*)weapon,clip,reserve,static_cast<unsigned long long>(caller-image()));}
 return true;
}
bool requestReload(uintptr_t control,uintptr_t weapon){
 if(blockReload(weapon,-1,control,"request",reinterpret_cast<uintptr_t>(_ReturnAddress())))return false;
 return reloadHook->call<bool>(control,weapon);
}
void completeReload(uintptr_t weapon,int index){
 if(!blockReload(weapon,index,0,"completion",reinterpret_cast<uintptr_t>(_ReturnAddress())))completeHook->call<void>(weapon,index);
}
void reloadOneShell(uintptr_t weapon,int index){
 if(!blockReload(weapon,index,0,"single-round",reinterpret_cast<uintptr_t>(_ReturnAddress())))shellReloadHook->call<void>(weapon,index);
}
void completeRpg(uintptr_t weapon,int index){
 if(!blockReload(weapon,index,0,"RPG completion",reinterpret_cast<uintptr_t>(_ReturnAddress())))rpgCompleteHook.call<void>(weapon,index);
}
void completeRpgRound(uintptr_t weapon,int index){
 if(!blockReload(weapon,index,0,"RPG single-round",reinterpret_cast<uintptr_t>(_ReturnAddress())))rpgRoundHook.call<void>(weapon,index);
}
}
void manualReloadRendererReady(bool){} // R049's procedural eye-overlay is no longer used.
void manualReloadNativeRendererReady(bool value){renderReady=value;}
void cancelManualReloadForWeaponSwitch(const NativePlayerSample& p){
 cancelManualCocking();
 std::lock_guard lock(mutex);
 if(policy.key.player.actor!=playerIdentity(p)&&partKey.player.actor!=playerIdentity(p))return;
 ++preparationEpoch;policy.cancel();visual={};ammo={};part={};partKey={};partReady=partFailureReported=false;nextPartAttempt=0;
 reloadItem=ManualReloadItem::Magazine;shotgun={};clearReloadVisual();
}
void manualReloadControls(const NativePlayerSample& p,const hands::Snapshot& input,bool valid,bool down,bool shoulder,uint64_t now){
 if(!enabled())return;
 const auto key=keyFor(p,input);
 const auto loadout=controllerWeaponStartup(p);
 const bool cocking=manualCockingReserved(p);
 valid=valid&&context(p)&&fresh(input,now)&&key.weapon.valid()&&loadout.equipped()&&loadout.side==loadout.desiredSide&&!vrInputSuspended();
 bool picked{};
 {std::lock_guard lock(mutex);
  const bool eligible=!cocking&&ammo.key==key&&ammo.tick&&now>=ammo.tick&&now-ammo.tick<=250&&ammo.eligible;
  picked=policy.controls(key,valid,down,shoulder,eligible,now);
  if(!policy.visible()){visual={};idleMagazine(key,now);}
 }
 if(picked){hands::requestHaptic(supportHand(),.3f,40);logf("ALPHA manual reload ammo acquired; owned weapon, native capacity/reserve, no ammo mutation");}
}
bool manualReloadReserved(const NativePlayerSample& p){
 if(!enabled())return false;
 std::lock_guard lock(mutex);return policy.key.player.actor==playerIdentity(p)&&policy.reserved();
}
bool manualReloadBlocksSupport(const NativePlayerSample& p){
 if(!enabled())return false;
 const auto key=keyFor(p,hands::latest());
 std::lock_guard lock(mutex);return policy.key==key&&policy.blocksSupport();
}
bool manualReloadCarrying(const NativePlayerSample& p){
 if(!enabled())return false;
 std::lock_guard lock(mutex);return policy.key.player.actor==playerIdentity(p)&&policy.visible();
}
bool manualReloadUsesShells(const NativePlayerSample& p){
 if(!enabled())return false;
 const auto weapon=controllerWeaponStartup(p).weapon;
 std::lock_guard lock(mutex);return partReady&&carriedShells(reloadItem)&&part.owner==playerIdentity(p)&&partKey.weapon==weapon;
}
float manualReloadGripCurl(const NativePlayerSample& p){std::lock_guard lock(mutex);return partReady&&part.owner==playerIdentity(p)?part.curl:.8f;}
void manualReloadPose(const NativePlayerSample& p,const circlevr::Pose& left,const circlevr::Pose& right,const circlevr::Pose& rightToWeapon,bool valid,float weaponContactDistance){
 if(!enabled())return;
 const auto input=hands::visualLatest();const auto now=GetTickCount64();const auto key=keyFor(p,input);
 valid=valid&&context(p)&&fresh(input,now);
 std::lock_guard lock(mutex);visual={};
 if(!policy.visible()){idleMagazine(key,now);return;}
 if(!valid||leftReleased(input)||policy.key!=key||!partReady||partKey!=key){clearReloadVisual();return;}
 uintptr_t weapon{};if(!currentReloadPart(part,weapon)){clearReloadVisual();return;}
 if(carriedShells(reloadItem)){
  clearReloadPart();
  shellsPublished=true;for(unsigned i=0;i<shotgun.count;++i)publishCarriedRigidPart(shotgun.shells[i],circlevr::compose(left,shotgunShellInHand(shotgun.shells[i],i,handLength,shotgun.count)),policy.serial,now,shotgunChannel(i));
  const auto gun=circlevr::compose(right,rightToWeapon);
  const auto palm=circlevr::transformPoint(left,{0,-handLength*.25f,handLength+.012f});
  policy.contact(shotgunInsertionContact(palm,circlevr::transformPoint(gun,part.bind.position),circlevr::transformPoint(gun,shotgun.muzzle),alphaSettings().scale),now);
  return;
 }
 // The native weapon rig retains its own magazine geometry/material. Place
 // its original part in the solved hand; compare its connector to the stable
 // weapon-space rest connector, not to either controller/wrist position.
 const float scale=alphaSettings().scale;
 const auto receiver=circlevr::compose(circlevr::compose(right,rightToWeapon),part.bind);
 if(reloadItem==ManualReloadItem::RifleRound){
  clearReloadPart();
  visual.pose={left.orientation,circlevr::transformPoint(left,{0,-handLength*.25f,handLength+.012f})};
  visual.serial=policy.serial;visual.tick=now;visual.valid=true;
  policy.contact(magazineInsertionContact(circlevr::length(visual.pose.position-receiver.position)/scale,false),now);
  return;
 }
 const auto carried=circlevr::compose(left,part.handToPart(handLength));
 if(reloadItem==ManualReloadItem::Rocket){
  publishCarriedRigidPart(part,carried,policy.serial,now,ReloadPartChannel::Magazine);
  // Use the same tracked interaction volume that accepts the support hand.
  // On Quest the hand reached this volume while the wrists stayed far apart.
  policy.contact(rocketInventoryContact(weaponContactDistance/scale),now);
  return;
 }
 publishReloadPart(part,carried,policy.serial,now);
 if(part.topFeed){policy.contact(topFeedInsertion(carried,receiver,part.low,part.high,scale),now);return;}
 const float distance=circlevr::length(carried.position-receiver.position)/scale;
 policy.contact(magazineInsertionContact(distance,controllerWeaponSlot(p,activeControllerWeapon(p))==0),now);
}
ManualReloadVisual manualReloadWorldVisual(){
 std::lock_guard lock(mutex);auto result=visual;result.scopePose=scopePose;result.scopeTick=scopeTick;result.scopeValid=scopeValid;result.scopeType=scopeType;result.legacyScope=lostLegacy();return result;
}
void updateSniperVisual(const NativePlayerSample& p,const circlevr::Pose& gun,bool valid){
 uint32_t type{};const auto weapon=activeControllerWeapon(p);if(weapon)readField(weapon+gameRva(0x820,0x860),type);
 if(weapon&&lostLegacy())type=equippedLegacyAttachmentType(weapon,type);
 const auto* optics=scopeProfile(type,lostLegacy());
 const bool show=valid&&(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive())&&!cinemaGame()&&optics;
 std::lock_guard lock(mutex);scopeValid=show;scopeTick=GetTickCount64();scopeType=show?type:0;
 if(show)scopePose=circlevr::compose(gun,circlevr::Pose{{0,0,0,1},optics->ocular});
}
bool processManualReload(const NativePlayerSample& p){
 if(delivering)return true;
 if(!enabled())return false;
 if(!context(p)){syncNativeMagazine();return false;}
 const auto input=hands::latest();const auto now=GetTickCount64();const auto key=keyFor(p,input);
 const auto weapon=activeControllerWeapon(p);const auto loadout=controllerWeaponStartup(p);
 {
  std::unique_lock lock(mutex);uintptr_t current{};
  if(partKey!=key||(partReady&&!currentReloadPart(part,current))){++preparationEpoch;partKey=key;partReady=false;partFailureReported=false;part={};reloadItem=ManualReloadItem::Magazine;shotgun={};nextPartAttempt=0;clearReloadVisual();}
  if(!partReady&&key.weapon.valid()&&loadout.equipped()&&now>=nextPartAttempt){
   nextPartAttempt=now+1000;const auto ticket=++preparationEpoch;lock.unlock();
   ManualReloadItem item{};ReloadPartProfile candidate;ShotgunReloadParts bundle;
   const bool loaded=prepareManualPart(weapon,playerIdentity(p),candidate,bundle,item);
   lock.lock();
   if(ticket!=preparationEpoch||partKey!=key)return false;
   partReady=loaded&&currentReloadPart(candidate,current)&&current==weapon;
   if(partReady){part=std::move(candidate);reloadItem=item;shotgun=std::move(bundle);}
   uint32_t type{};if(readField(weapon+gameRva(0x820,0x860),type))rememberCapability(inventoryReloadOwner(image(),weapon,[](uintptr_t a,auto& v){return readField(a,v);},-1,lostLegacy()),type,partReady,now);
   if(!partReady&&!partFailureReported){partFailureReported=true;logf("ALPHA manual reload original part unavailable weapon=%p; ordinary reload retained, no proxy model; retry after streaming",(void*)weapon);}
   if(partReady){handLength=.065f;
    logf("ALPHA manual reload type=%08x item=%s joint=%u",type,item==ManualReloadItem::Rocket?"rocket":item==ManualReloadItem::RifleRound?"single rifle round":item==ManualReloadItem::LauncherRound?"launcher round":item==ManualReloadItem::ShotgunShells?"shotgun shells":"magazine",part.joint);
    const auto anim=pointer(p.player+0x1a8),skel=pointer(anim+0x18),names=pointer(skel+0x58),locals=pointer(anim+0x100);unsigned count{};
    if(readField(skel+0x38,count)&&count<1024)for(unsigned i=0;i<count;++i){uint32_t hash{};
     if(readField(names+i*16,hash)&&hash==(supportHand()?0xb42df599u:0x81dc7b7eu)){circlevr::Vec3 v{};if(readField(locals+i*48+32,v)){
      const float n=circlevr::length(v);if(std::isfinite(n)&&n>.025f&&n<.12f)handLength=n;}break;}}
    }
  }
 }
 bool eligible=false,empty=false;short clip{},reserve{};unsigned char infiniteReserve{},infiniteAmmo{};
 if(weapon&&key.weapon.valid()&&loadout.equipped()&&
    inventoryWeaponClass(image(),pointer(weapon),lostLegacy())&&readField(weapon+gameRva(0x8c0,0x900),clip)&&readField(weapon+gameRva(0x8c2,0x902),reserve)){
  // Verified common ProcessWeapon virtual capacity getter, on simulation
  // thread only. Preserves native per-weapon capacities and modifiers.
  const int capacity=reinterpret_cast<int(*)(uintptr_t)>(image()+gameRva(0x144ae80,0x1517dc0))(weapon);
  readField(image()+gameRva(0x2effd66,0x3eceaa6),infiniteReserve);
  readField(image()+gameRva(0x2effd65,0x3eceaa5),infiniteAmmo);
  const auto availability=manualAmmoAvailability(loadout,capacity,clip,reserve,infiniteReserve!=0||infiniteAmmo!=0);
  empty=availability.empty;eligible=availability.eligible;
 }
 uint64_t serial{};bool dispatch=false,hide=false,loadedRocket=false;ManualReloadItem dispatchedItem{};
 {std::lock_guard lock(mutex);eligible=eligible&&partReady&&partKey==key;
  if((ammo.key!=key||ammo.empty!=empty)&&partReady&&reloadItem==ManualReloadItem::Magazine&&part.rigid)logf("ALPHA original magazine empty=%d clip=%d; carried replacement and slide remain independent",empty,clip);
  ammo={key,now,eligible,empty};
  if(policy.key==key&&fresh(input,now)&&!vrInputSuspended()){
   if(leftReleased(input)){policy.controls(key,true,false,false,false,now);visual={};}
   else dispatch=policy.dispatch(now,input.hands[weaponHand()].trigger>.1f,eligible);
  }
  if(!policy.visible())idleMagazine(key,now);
  hide=partReady&&partKey==key&&part.rigid&&reloadItem==ManualReloadItem::Magazine&&empty&&!policy.visible();
  loadedRocket=partReady&&partKey==key&&reloadItem==ManualReloadItem::Rocket&&clip>0&&!policy.visible();
  dispatchedItem=reloadItem;
  serial=policy.serial;
 }
 syncNativeMagazine(key.weapon,key.player.actor,hide);
 if(loadedRocket){
  // Checkpoint restore can leave the game's magazine visibility bit set.
  // Send the same model event as RPG completion, without calling an ammo transfer.
  unsigned char flags{};
  if(readField(weapon+gameRva(0xab0,0xaf0),flags)&&(flags&2)&&activeControllerWeapon(p)==weapon){
   reinterpret_cast<void(*)(uintptr_t,const uint32_t*)>(image()+gameRva(0x14446e0,0x15116c0))(weapon,&showMagazineEvent);
  }
 }
 if(!dispatch)return false;
 // Verified native completion, NOT WeaponControl's animation/action factory.
 // Resolve the registered local player rather than guessing from weapon slot
 // or retaining an actor address across a native heap relocation.
 int playerIndex=-1;
 for(int i=0;i<4;++i){const auto entry=image()+gameRva(0x3d4c4e0,0x3eebe80)+i*16;uint32_t generation{};readField(entry+8,generation);
  const NativeObjectIdentity registered{pointer(entry),generation};
  if(registered==playerIdentity(p)&&resolveNativeIdentity(registered,[](uintptr_t a,auto& v){return readField(a,v);})==p.player){playerIndex=i;break;}}
 const bool allowed=playerIndex>=0&&reinterpret_cast<bool(*)(uintptr_t,uintptr_t)>(image()+gameRva(0x1026860,0x10b2720))(p.weapon,weapon);
 short after=clip;
 if(allowed){
  const auto previous=permit;const bool previousDelivery=delivering;permit={key.player.actor,key.weapon};delivering=true;
  reinterpret_cast<void(*)(uintptr_t,int)>(image()+manualReloadCompletionRva(dispatchedItem,lostLegacy()))(weapon,playerIndex);
  delivering=previousDelivery;permit=previous;readField(weapon+gameRva(0x8c0,0x900),after);
 }
 const bool accepted=after>clip;
 {std::lock_guard lock(mutex);if(policy.key==key&&policy.serial==serial){policy.accepted(accepted);if(accepted){ammo.empty=false;visual={};clearReloadVisual();}}}
 if(accepted){syncNativeMagazine();
  if(dispatchedItem!=ManualReloadItem::Rocket&&(dispatchedItem!=ManualReloadItem::RifleRound||clip==0))
   manualCockingReloaded(p,clip==0&&!carriedShells(dispatchedItem));
  hands::requestHaptic(supportHand(),.45f,55);reload_audio::play(p);}
 logf("ALPHA manual instant reload accepted=%d clip=%d->%d reserveBefore=%d mode=%u; native completion, no animation request",accepted,clip,after,reserve,loadout.mode);
 return true;
}
void installManualReload(){
 if(!alphaEnabled()||!alphaSettings().manualReload||cinemaGame()||alphaFlatTestEnabled())return;
 static std::once_flag once;std::call_once(once,[]{
  auto signature=[](uintptr_t rva,const char* bytes,size_t size){unsigned char got[24]{};return size<=sizeof(got)&&readMemory(image()+rva,got,size)&&!memcmp(got,bytes,size);};
  if(!signature(gameRva(0x1026a40,0x10b2920),"\x40\x56\x41\x56\x48\x81\xec\x58\x04\x00\x00",11)||
     !signature(gameRva(0x14446e0,0x15116c0),"\x48\x89\x5c\x24\x18\x48\x89\x74\x24\x20",10)||
     !signature(gameRva(0x1445445,0x1512425),"\x3d\x9b\xf9\x94\xca",5)||
     !signature(gameRva(0x1445683,0x1512663),"\x3d\x13\x91\x14\xea",5)||
     !signature(gameRva(0x144ae80,0x1517dc0),"\x40\x53\x55\x56\x57\x41\x55\x48\x81\xec\x50\x04\x00\x00",14)||
     !signature(gameRva(0x14512b0,0x151e0b0),"\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10",10)||
     !signature(gameRva(0x14514f0,0x151e2f0),"\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10",10)||
     !signature(gameRva(0x142e0f0,0x14fa380),"\x48\x8b\xc4\x41\x56\x48\x81\xec\x40\x04\x00\x00",12)||
     !signature(gameRva(0x1529cd0,0x1614e40),"\x48\x89\x5c\x24\x08\x44\x8b\xca\x4c\x8b\xd9\x48\x85\xc9\x74\x48",16)||
     !signature(gameRva(0x1026860,0x10b2720),"\x48\x89\x74\x24\x10\x57\x48\x83\xec\x20\x48\x8b\xf2",13)||
     pointer(image()+gameRva(0x28fa708,0x2a47f90)+0x2b0)!=image()+gameRva(0x1026860,0x10b2720)||
     pointer(image()+gameRva(0x294a9e8,0x2a9bf48)+gameRva(0x820,0x878))!=image()+gameRva(0x14512b0,0x151e0b0)||
     pointer(image()+gameRva(0x294a9e8,0x2a9bf48)+gameRva(0x828,0x880))!=image()+gameRva(0x14514f0,0x151e2f0)||
     pointer(image()+gameRva(0x28fa708,0x2a47f90)+0x2b8)!=image()+gameRva(0x1026a40,0x10b2920)||
     pointer(image()+gameRva(0x294a9e8,0x2a9bf48)+gameRva(0x7f8,0x850))!=image()+gameRva(0x144ae80,0x1517dc0)){logf("ALPHA manual reload refused: native contract mismatch; ordinary reload retained");return;}
  reload_audio::install();
  reloadHook=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0x1026a40,0x10b2920)),(void*)requestReload,safetyhook::InlineHook::StartDisabled));
  completeHook=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0x14512b0,0x151e0b0)),(void*)completeReload,safetyhook::InlineHook::StartDisabled));
  shellReloadHook=new safetyhook::InlineHook(safetyhook::create_inline((void*)(image()+gameRva(0x14514f0,0x151e2f0)),(void*)reloadOneShell,safetyhook::InlineHook::StartDisabled));
  const bool ok=*reloadHook&&*completeHook&&*shellReloadHook&&bool(reloadHook->enable())&&bool(completeHook->enable())&&bool(shellReloadHook->enable());
  if(!ok){const bool a=bool(reloadHook->disable()),b=bool(completeHook->disable()),c=bool(shellReloadHook->disable());
   logf("ALPHA manual reload hook rollback request=%d completion=%d round=%d; native forwarding retained",a,b,c);}
  installed=ok;
  // Both launcher overrides notify the model after the common ammo transfer.
  // Gate the complete override so a rejected reload cannot show a loaded rocket.
  const auto rpgTable=image()+gameRva(rpgWeaponVtableRva,0x2a97eb0);
  if(ok&&pointer(rpgTable+gameRva(0x7f8,0x850))==image()+gameRva(0x144ae80,0x1517dc0)&&
     pointer(rpgTable+gameRva(0x820,0x878))==image()+gameRva(rpgReloadRva,0x14f73e0)&&pointer(rpgTable+gameRva(0x828,0x880))==image()+gameRva(rpgSingleReloadRva,0x14f75f0)&&
     signature(gameRva(rpgReloadRva,0x14f73e0),"\x48\x89\x5c\x24\x18\x55\x56\x57",8)&&
     signature(gameRva(rpgSingleReloadRva,0x14f75f0),"\x48\x89\x5c\x24\x18\x55\x56\x57",8)){
   rpgCompleteHook=safetyhook::create_inline((void*)(image()+gameRva(rpgReloadRva,0x14f73e0)),(void*)completeRpg,safetyhook::InlineHook::StartDisabled);
   rpgRoundHook=safetyhook::create_inline((void*)(image()+gameRva(rpgSingleReloadRva,0x14f75f0)),(void*)completeRpgRound,safetyhook::InlineHook::StartDisabled);
   rpgInstalled=rpgCompleteHook&&rpgRoundHook&&bool(rpgCompleteHook.enable())&&bool(rpgRoundHook.enable());
   if(!rpgInstalled){(void)rpgCompleteHook.disable();(void)rpgRoundHook.disable();}
  }
  logf("ALPHA manual RPG reload installed=%d",bool(rpgInstalled));
  logf("ALPHA manual reload bridge installed=%d; inventory-owned request/completion gates, explicit insertion only, verified four-shell shotguns use instant bundle reload; unsupported rigs retain native reload",bool(installed));
 });
}
}

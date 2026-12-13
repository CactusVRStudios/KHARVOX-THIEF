#include "portrait_inspection.hpp"
#include "manual_reload.hpp"
#include "manual_cocking.hpp"
#include "manual_sniper.hpp"
#include "native_hand_action.hpp"
#include "first_person.hpp"
#include "camera_hook.hpp"
#include "alpha_settings.hpp"
#include "combat_control.hpp"
#include "weapon_choice_policy.hpp"
#include "fast_weapon_switch.hpp"
#include "finger_gesture.hpp"
#include "arm_ik.hpp"
#include "interaction_view.hpp"
#include "motion_mapping.hpp"
#include "retro_game.hpp"
#include "controller_prompts.hpp"
#include "combat_gestures.hpp"
#include "melee_pose.hpp"
#include "struggle_prompt.hpp"
#include "shoulder_grab.hpp"
#include "climb_input.hpp"
#include "piton_input.hpp"
#include "turret_control.hpp"
#include "grenade_control.hpp"
#include "rope_controls.hpp"
#include "cover_state.hpp"
#include "free_cover.hpp"
#include "boat_controls.hpp"
#include "left_hand_input.hpp"
#include "swim_control.hpp"
#include "ground_arm_jump.hpp"
#include "community_motion.hpp"
#include "grass_cover.hpp"
#include "physical_bar_swing.hpp"
#include "physical_rope_pull.hpp"
#include "physical_swimming.hpp"
#include "menu_pointer.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>
#include <array>
#include <cstring>
#include <intrin.h>

namespace thief {
namespace {
using GetState=DWORD(WINAPI*)(DWORD,XINPUT_STATE*);
using GetCaps=DWORD(WINAPI*)(DWORD,DWORD,XINPUT_CAPABILITIES*);
using SetState=DWORD(WINAPI*)(DWORD,XINPUT_VIBRATION*);
GetState originalState{};GetCaps originalCaps{};SetState originalRumble{};
decltype(&GetRawInputData) originalRaw{};decltype(&GetCursorPos) originalCursor{};
decltype(&SetCursorPos) originalSetCursor{};decltype(&ClipCursor) originalClipCursor{};
decltype(&GetKeyboardState) originalKeyboard{};
std::mutex inputMutex;std::atomic<bool> inputInstalled{};
std::atomic<uint64_t> virtualTouchpadUntil{};
void nativeTouchpad(safetyhook::Context& c){
 // Native journal-open and car-horn-hold bind bit22, unavailable in XInput.
 // Add that bit before the usual press/hold/release processing. Never mutate
 // the binding table, keyboard state or another controller's input.
 unsigned index{};const auto now=GetTickCount64();
 if(now<virtualTouchpadUntil.load(std::memory_order_relaxed)&&readField(c.rbx,index)&&index==0)c.rax|=0x400000;
}
void installNativeTouchpad(){
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 constexpr unsigned char expected[]{0x48,0x89,0x87,0x18,0x05,0,0};unsigned char bytes[sizeof(expected)]{};
 if(!readMemory(base+gameRva(0x199da8e,0x1a9a25e),bytes,sizeof(bytes))||memcmp(bytes,expected,sizeof(bytes))){logf("ALPHA journal/horn refused: native pad conversion signature");return;}
 auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x199da8e,0x1a9a25e)),nativeTouchpad));
 logf("ALPHA journal/horn installed=%d; native bit22, original input edges retained",bool(*hook));
}
std::mutex legacyJournalMutex;
LegacyJournalClick legacyJournalClick;
std::atomic<LegacyJournalIntent> legacyJournalIntent{};
int legacyJournalPad{-1};
bool legacyJournalInstalled{};
void legacyJournalMasks(safetyhook::Context& c){
 const auto action=uint32_t(c.rbx);
 if((action!=journalOpenAction&&action!=carHornAction)||legacyJournalIntent.load(std::memory_order_relaxed)==LegacyJournalIntent::None)return;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t caller{};uint32_t blockedMask{};
 if(!readField(c.rsp+0x48,caller)||caller!=base+0x1838208||!readField(c.rsp+0x50,blockedMask)||(blockedMask&0x400000))return;
 std::lock_guard lock(legacyJournalMutex);
 const auto intent=legacyJournalIntent.load(std::memory_order_relaxed);
 if(legacyJournalPad<0||c.rdi!=c.rax+0xdb0+uintptr_t(legacyJournalPad)*0xbf0||c.rcx>4*0x70)return;
 uint64_t frame{};unsigned char blocked{};
 if(!readField(c.rdi+0xbe0,blocked)||blocked||!readField(c.rax+c.rcx,frame)||
    !legacyJournalClick.supplies(intent,action,frame,GetTickCount64()))return;
 // Local, already filtered pad masks used by the game's binding evaluator.
 // Physical inputs, other actions, and the native script veto remain intact.
 if(action==journalOpenAction)c.r15|=0x400000;else c.rbp|=0x400000;
}
void installLegacyJournal(){
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 auto matches=[&](uintptr_t rva,const auto& expected){
  unsigned char actual[sizeof(expected)]{};
  return readMemory(base+rva,actual,sizeof(actual))&&!memcmp(actual,expected,sizeof(actual));
 };
 constexpr unsigned char caller[]{0x44,0x8b,0xc3,0x48,0x8b,0xd6,0x48,0x8b,0xcd,0xe8,0x88,0x0a,0,0,0x84,0xc0};
 constexpr unsigned char clock[]{0x48,0x6b,0xc8,0x70,0x48,0x8b,0x05,0x56,0x83,0x7a,0x02};
 constexpr unsigned char maskSite[]{0xc4,0xe1,0xfa,0x2a,0x04,0x01,0x49,0x8b,0x06,0xc5,0xfa,0x59};
 constexpr unsigned char press[]{0x4c,0x8b,0x03,0x41,0x8b,0xc7,0x49,0x85,0xc0};
 constexpr unsigned char held[]{0x4c,0x8b,0x03,0x8b,0xc5,0x49,0x85,0xc0};
 if(matches(0x18381fa,caller)&&matches(0x1838d27,clock)&&matches(0x1838d40,maskSite)&&
    matches(0x1838dff,press)&&matches(0x1838e59,held)){
  auto hook=safetyhook::create_mid(reinterpret_cast<void*>(base+0x1838d46),legacyJournalMasks);
  if(hook){new safetyhook::MidHook(std::move(hook));legacyJournalInstalled=true;}
 }
 logf("TLL journal/horn native action masks installed=%d",legacyJournalInstalled);
}
std::mutex flatCursorMutex;POINT flatCursor{};bool flatCursorKnown{};
std::atomic<int> flatMouseSource{}; // 0 unknown, 1 raw, 2 cursor; never double count.
safetyhook::InlineHook* ropeActionQuery{};
RopeSwingInput ropeSwingInput;std::mutex ropeSwingMutex;std::atomic<bool> ropeActionReady{};
GroundRopePullInput ropePullInput;
PitonGrip pitonGrip;std::mutex pitonMutex;
using ActionBlocked=bool(*)(uintptr_t,uint32_t);
ActionBlocked pitonActionBlocked{};
WeaponRopeInput weaponRopeInput;
safetyhook::InlineHook* boatAxisQuery{};
struct WeaponCycleRequest {NativeObjectIdentity owner;uint64_t session{},epoch{},tick{};int target{-1};bool pending{},sent{},shoulder{};WeaponChoiceDelivery delivery;};
std::mutex weaponCycleMutex;WeaponCycleRequest weaponCycle;
std::atomic<bool> nativeWeaponDrawReady{};
std::atomic<bool> shoulderHolsterReady{};
bool groundRopeAttached(const NativePlayerSample& p){
 // Read the native attachment predicate, not the always allocated drag
 // controller or a transient HUD prompt. No lazy native call / game write.
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t controller{},vt{},owner{},node{},target{},checkNode{};
 unsigned phase{},generation{},actual{},ownerGen{};unsigned char detached{};
 if(!p.player||!readField(p.player+gameRva(0x1bf8,0x1e58),controller)||!controller||
    !readField(controller,vt)||vt!=base+gameRva(0x28d4190,0x2a216c8)||
    !readField(controller+0x108,owner)||owner!=p.player||
    !readField(controller+gameRva(0x318,0x518),phase)||!readField(controller+gameRva(0x328,0x528),detached)||
    !groundRopePullContext(p.state,phase,detached!=0,true)||
    !readField(controller+gameRva(0x350,0x550),node)||!node||!readField(controller+gameRva(0x358,0x558),generation)||!generation||
    !readField(node+8,target)||!target||!readField(target+0xbc,actual)||actual!=generation)return false;
 return readField(controller+gameRva(0x350,0x550),checkNode)&&checkNode==node&&
  readField(controller+gameRva(0x358,0x558),actual)&&actual==generation&&
  readField(p.player+0xbc,ownerGen)&&ownerGen==p.generation;
}
int shoulderWeaponSlot(const NativePlayerSample&,int,bool,int);
bool applyCommunityTraversal(const NativePlayerSample& player,const SceneSample& scene,const hands::Snapshot& input,
 XINPUT_GAMEPAD& pad,bool gameplay,bool groundRope,const MotionMappingOptions& options){
 if(!alphaSettings().gestureTraversal)return false;
 static GroundArmJump jump;
 static PhysicalSwimming swim;
 static PhysicalBarSwing swing;
 static PhysicalRopePull rope;
 static HandRopeClimb climb;
 static MotionWheel wheel;
 static NativeInputIdentity owner{};
 static uint64_t session{},bindings{},last{},exitUntil{};
 static std::array<bool,2> held{};
 const auto now=GetTickCount64();
 const auto identity=playerInputIdentity(player,firstPersonRecenterSerial());
 const bool driving=!strcmp(player.state,".?AVDrive@Player@@");
 const auto& head=input.head.orientation;
 const float norm=head.x*head.x+head.y*head.y+head.z*head.z+head.w*head.w;
 bool valid=gameplay&&player.rootValid&&identity.actor.valid()&&!scene.document&&!scene.loading&&
  input.session&&input.focused&&input.headTracked&&input.tick&&now>=input.tick&&now-input.tick<=100&&
  std::isfinite(norm)&&std::abs(norm-1.f)<.04f;
 for(const auto& hand:input.hands){
  const auto& pos=hand.grip.position;
  if(!hand.tracked){if(!driving)valid=false;continue;}
  if(!std::isfinite(pos.x)||!std::isfinite(pos.y)||!std::isfinite(pos.z)||
     !std::isfinite(hand.profile==hands::Profile::Index?hand.squeezeForce:hand.squeeze))valid=false;
 }
 if(!valid||identity!=owner||session!=input.session||bindings!=input.bindingsEpoch||
    input.tick<last||input.tick-last>100){
  jump.clear();swim.clear();swing.clear();rope.clear();climb={};wheel={};held={};exitUntil=0;
  owner=identity;session=input.session;bindings=input.bindingsEpoch;
 }
 last=input.tick;
 grass::update(valid?identity:NativeInputIdentity{},player.player,now,
  !strcmp(player.state,".?AVCrouch@Player@@"),player.root);
 if(!valid){publishMotion({});resetManualClimb();return false;}
 for(unsigned i=0;i<2;++i){
  const auto& hand=input.hands[i];const bool index=hand.profile==hands::Profile::Index;
  held[i]=hand.tracked&&(index?hand.squeezeForce:hand.squeeze)>=(index?options.indexForce:options.gripPress)*(held[i]?.65f:1.f);
 }
 const unsigned main=weaponHand(player.body),off=1-main;
 const auto& left=input.hands[0].grip.position;const auto& right=input.hands[1].grip.position;
 const auto face=circlevr::rotate(circlevr::Quat{head.x,head.y,head.z,head.w},{0,0,-1});
 const std::array<float,2> forward{face.x*left.x+face.z*left.z,face.x*right.x+face.z*right.z};
 const bool moving=std::hypot(float(pad.sThumbLX),float(pad.sThumbLY))>7000.f;
 MotionFrame frame{identity,input.session,input.bindingsEpoch,input.tick};
 if(!driving)wheel={};
 if(!attachedRope(player.state))climb={};
 if(player.body!=BodyContext::Swimming){swim.clear();exitUntil=0;}
 if(!groundRope)rope.clear();
 if(strcmp(player.state,".?AVOverHeadSwing@Player@@"))swing.clear();
 if(strcmp(player.state,".?AVMove@Player@@")&&player.body!=BodyContext::Sliding)jump.clear();
 if(driving){
  frame.driving=true;
  const float axis=wheel.update(input,held,pad.sThumbLX/32767.f);
  if(!wheel.stick&&(wheel.grips[0].captured||wheel.grips[1].captured))
   pad.sThumbLX=SHORT(std::clamp(axis,-1.f,1.f)*32767.f);
  frame.stick=wheel.stick;frame.tilt=wheel.tilt;
  frame.onWheel={wheel.grips[0].captured,wheel.grips[1].captured};
 }else if(attachedRope(player.state)&&ropeActionReady){
  const int stroke=climb.update(input.tick,{left.y,right.y},held,moving);
  if(stroke){frame.climbingRope=true;pad.sThumbLX=0;pad.sThumbLY=SHORT(stroke*28000);}
 }
 publishMotion(frame);
 if(driving||attachedRope(player.state)){resetManualClimb();return true;}
 if(ledgeWeaponContext(player.state)&&shoulderWeaponSlot(player,0,false,0)==0){
  const auto aim=input.hands[off].trigger,fire=input.hands[main].trigger;
  if(std::isfinite(aim)&&aim>.40f)pad.bLeftTrigger=255;
  if(std::isfinite(fire)&&fire>.25f)pad.bRightTrigger=static_cast<BYTE>(std::clamp(fire,0.f,1.f)*255.f);
  if((std::isfinite(aim)&&aim>.40f)||(std::isfinite(fire)&&fire>.25f)){resetManualClimb();return true;}
 }
 if(!groundRope&&(!strcmp(player.state,".?AVMove@Player@@")||player.body==BodyContext::Sliding)){
  if(!held[0]&&!held[1]&&input.hands[0].trigger<.22f&&input.hands[1].trigger<.22f){
   if(jump.update(input.tick,{left.y,right.y},deliberateArmJump.load(),moving||player.body==BodyContext::Sliding))pad.wButtons|=XINPUT_GAMEPAD_A;
  }else jump.clear();
 }else jump.clear();
 if(player.body==BodyContext::Swimming){
  const bool surface=strstr(scene.name,"SurfaceSwim")!=nullptr;
  const bool reach=held[0]&&held[1]&&surface;
  const auto motion=swim.update(input.tick,{{{left.x,left.y,left.z},{right.x,right.y,right.z}}},reach);
  const bool manual=pad.wButtons&(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B);
  if(!surface)exitUntil=0;
  else if(reach&&motion==PhysicalSwimming::Motion::ReachForExit&&input.tick>=exitUntil)exitUntil=input.tick+430;
  if(!manual&&input.tick<exitUntil){
   if(!moving)pad.sThumbLY=32767;
   pad.wButtons|=XINPUT_GAMEPAD_A;
  }else if(!moving&&motion==PhysicalSwimming::Motion::Forward){
   pad.sThumbLX=0;pad.sThumbLY=28000;
   if(!manual&&face.y<-.30f)pad.wButtons|=XINPUT_GAMEPAD_B;
   if(!manual&&face.y>.30f&&strstr(scene.name,"Underwater"))pad.wButtons|=XINPUT_GAMEPAD_A;
  }
 }else swim.clear();
 if(!strcmp(player.state,".?AVOverHeadSwing@Player@@")){
  const auto action=swing.update(input.tick,(forward[0]+forward[1])*.5f,held[0]||held[1],!held[0]&&!held[1]);
  if(!moving&&action.axis>0)pad.sThumbLY=SHORT(action.axis*32767.f);
  if(!moving&&action.jump)pad.wButtons|=XINPUT_GAMEPAD_A;
  resetManualClimb();
  return true;
 }else swing.clear();
 if(groundRope){if(rope.update(input.tick,forward,held)&&!moving)pad.sThumbLY=-30200;}
 else rope.clear();
 return firstPersonManualClimb(player,input,held,pad);
}
int selectedWeaponSlot(const NativePlayerSample& p){
 uintptr_t vt{};int slot=-1;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 if(!p.weapon||!readField(p.weapon,vt)||vt!=base+gameRva(0x28fa708,0x2a47f90)||!readField(p.weapon+0x120,slot))return -1;
 if(slot==-2&&!readField(p.weapon+0x124,slot))return -1;
 return slot==0||slot==1?slot:controllerWeaponSlot(p,activeControllerWeapon(p));
}
int shoulderWeaponSlot(const NativePlayerSample& p,int current,bool firearm,int requested=-1){
 // Same generation-qualified native inventory as the firearm adapter. Do not
 // make shoulder drawing depend on owning a particular pistol/rifle class.
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uintptr_t vt{},owner{};
 if(!p.weapon||!readField(p.weapon,vt)||vt!=base+gameRva(0x28fa708,0x2a47f90)||!readField(p.weapon+0x108,owner)||owner!=p.player)return -1;
 const int preferred=requested>=0?requested:!firearm&&current>=0?current:(current==0?1:0);
 for(int slot:{preferred,1-preferred}){
  if(requested>=0&&slot!=requested)break;
  uintptr_t node{},object{},type{};uint32_t generation{},actual{};
  if(readField(p.weapon+0x148+16*slot,node)&&node&&readField(p.weapon+0x150+16*slot,generation)&&generation&&
     readField(node+8,object)&&object&&readField(object,type)&&inventoryWeaponClass(base,type,lostLegacy())&&
     readField(object+0xbc,actual)&&actual==generation)return slot;
 }
 return -1;
}
void queueWeaponChoice(const NativePlayerSample& player,const hands::Snapshot& sample,bool gameplay,bool nextWeapon,bool fromShoulder,uint64_t now,bool hip){
 std::lock_guard lock(weaponCycleMutex);
 if(!gameplay||!sample.focused||!sample.tick||now<sample.tick||now-sample.tick>100||!sample.hands[1].tracked){weaponCycle={};return;}
 if(!weaponCycle.owner.matches(player.handle,player.generation)||weaponCycle.session!=sample.session||weaponCycle.epoch!=sample.bindingsEpoch)weaponCycle={};
 if(player.body!=BodyContext::Vehicle&&player.body!=BodyContext::MountedWeapon&&(nextWeapon||fromShoulder)){
  const int slot=selectedWeaponSlot(player);
  // A second deliberate push reverses a pending request as a mouse-wheel
  // step would. Native inventory checks still decide whether it is available.
  const int from=weaponCycle.pending&&!weaponCycle.delivery.holstering()?weaponCycle.target:slot;
  const auto loadout=controllerWeaponStartup(player);
  const int requested=fromShoulder?(hip?0:1):-1;
  auto action=fromShoulder?shoulderWeaponAction(loadout):ShoulderWeaponAction::Draw;
  if(action==ShoulderWeaponAction::Holster&&slot>=0&&slot!=requested)action=ShoulderWeaponAction::Draw;
  const bool holster=action==ShoulderWeaponAction::Holster;
  const int target=action==ShoulderWeaponAction::Draw?shoulderWeaponSlot(player,fromShoulder?slot:from,
   !fromShoulder&&(loadout.equipped()||weaponCycle.pending),requested):-1;
  if((holster&&shoulderHolsterReady)||target>=0){
   weaponCycle={playerIdentity(player),sample.session,sample.bindingsEpoch,now,target,true,false,fromShoulder};
   if(holster)weaponCycle.delivery.holsterWeapon=loadout.weapon;
   logf("ALPHA weapon choice queued action=%s target=%d current=%d state=%s source=%s",holster?"holster":"draw",target,slot,player.state,fromShoulder?"weapon-shoulder":"turn-stick-up");
  }else logf("ALPHA weapon choice skipped: unavailable inventory, transitional loadout or unverified holster action");
 }
}
bool requestWeaponChoice(uintptr_t input,int target){
 WeaponCycleRequest request;{std::lock_guard lock(weaponCycleMutex);request=weaponCycle;}
 if(!request.pending||request.delivery.holstering()||alphaFlatTestEnabled()||request.target!=target)return false;
 const auto sample=hands::latest();const auto now=GetTickCount64();
 if(!sample.focused||!sample.hands[weaponHand()].tracked||sample.session!=request.session||sample.bindingsEpoch!=request.epoch||
    !sample.tick||now<sample.tick||now-sample.tick>100||now<request.tick||
    !firstPersonActive())return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 // Selection acknowledgement needs the owned weapon controller. The cheap
 // identity-only sample deliberately leaves player.weapon empty.
 const auto player=observeNativePlayer(scene.manager);
 if(!player.player||!request.owner.matches(player.handle,player.generation)||input!=player.player+0x3740)return false;
 // Fast stick requests are delivered once by the owned simulation update.
 // Never also feed the same press into the ordinary animation action query.
 if((!request.shoulder||request.target==1||selectedWeaponSlot(player)==1)&&fastWeaponSwitchEligible(player))return false;
 const int current=selectedWeaponSlot(player);
 const auto loadout=controllerWeaponStartup(player);
 {std::lock_guard lock(weaponCycleMutex);if(weaponCycle.owner!=request.owner||weaponCycle.target!=request.target||weaponCycle.tick!=request.tick||!weaponCycle.pending)return false;
  const auto step=weaponCycle.delivery.step(request.tick,now,target,current,loadout);
  const bool selected=step==WeaponChoiceStep::Complete;
  if(selected||step==WeaponChoiceStep::Expired||(request.shoulder&&!shoulderGrabContext(player.state))){weaponCycle.pending=false;
   logf("ALPHA weapon choice %s target=%d current=%d sent=%d; native controller selection",selected?"acknowledged":"expired",target,current,weaponCycle.sent);return false;
  }
  // Repeating select-current while Draw is in flight can toggle holster in
  // the native dispatcher. Wait for real attachment, never acknowledge just
  // the restored slot number or feed repeated select actions into Draw.
  if(step!=WeaponChoiceStep::Dispatch)return false;
  weaponCycle.delivery.lastAttempt=now;
  if(!weaponCycle.sent)logf("ALPHA weapon choice sent target=%d current=%d; direct native action, independent of grip",target,current);
  weaponCycle.sent=true;
 }
 return true;
}
safetyhook::InlineHook* weaponActionQuery{};
bool queryWeaponAction(uintptr_t input,uint32_t action,bool option){
 const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress())-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 const bool native=weaponActionQuery->call<bool>(input,action,option);
 if(!option&&freeCoverCrouchAction(input,caller))return true;
 if(lostLegacy())return native;
 // Hook the query FUNCTION, not its return instruction. The pistol return
 // is only four bytes before an independent jump target (1058591); a five-
 // byte mid-hook there overwrote that native target and caused c000001d.
 const int target=caller==0x105858d&&action==0xa9859855?0:
                  caller==0x1058445&&action==0x4a168439?1:-1;
 if(option||target<0)return native;
 return requestWeaponChoice(input,target)||native;
}
void installWeaponCycle(){
 if(alphaFlatTestEnabled()||!alphaSettings().controllers)return;
 installFastWeaponSwitch();
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 // Same native virtual draw/select method used by select-pistol/longgun.
 // Crouch does not call those gameplay action queries at all.
 constexpr unsigned char draw[]{0x48,0x89,0x5c,0x24,0x20,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57};
 const auto table=base+gameRva(0x28fa708,0x2a47f90);
 const auto drawMethod=base+gameRva(0x1016a70,0x10a1c10);
 const auto holsterMethod=base+gameRva(0x1017700,0x10a28a0);
 unsigned char actual[sizeof(draw)]{};uintptr_t method{};
 nativeWeaponDrawReady=readMemory(drawMethod,actual,sizeof(actual))&&!memcmp(actual,draw,sizeof(draw))&&
  readField(table+0x40,method)&&method==drawMethod;
 if(lostLegacy()){
  constexpr unsigned char nativeDraw[]{0x41,0xb0,0x01,0x8b,0xd3,0xff,0x50,0x40,0x84,0xc0};
  unsigned char args[sizeof(nativeDraw)]{};
  nativeWeaponDrawReady=nativeWeaponDrawReady&&readMemory(base+0x10e8135,args,sizeof(args))&&!memcmp(args,nativeDraw,sizeof(args));
 }
 logf("ALPHA native weapon draw/select ready=%d",bool(nativeWeaponDrawReady));
 // Native select-current dispatches method+48 with slot=-1 and three false
 // flags. It returns acceptance, keeps native restrictions, and may recurse
 // through WeaponControl::Update just like Draw. Never force mode/attachment.
 constexpr unsigned char holster[]{0x48,0x89,0x5c,0x24,0x18,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57};
 constexpr unsigned char nativeArgs[]{0xc6,0x44,0x24,0x20,0x00,0x45,0x33,0xc9,0x45,0x33,0xc0,0x41,0x8d,0x51,0xff,0xff,0x50,0x48};
 unsigned char holsterBytes[sizeof(holster)]{},argsBytes[sizeof(nativeArgs)]{};
 shoulderHolsterReady=readMemory(holsterMethod,holsterBytes,sizeof(holsterBytes))&&!memcmp(holsterBytes,holster,sizeof(holster))&&
  readMemory(base+gameRva(0x10585c9,0x10e80c0),argsBytes,sizeof(argsBytes))&&!memcmp(argsBytes,nativeArgs,sizeof(nativeArgs))&&
  readField(table+0x48,method)&&method==holsterMethod;
 logf("ALPHA shoulder holster bridge ready=%d; native slot=-1 action, no forced state",bool(shoulderHolsterReady));
 if(lostLegacy())return; // TLL dispatches through its owned WeaponControl update.
 const unsigned char expected[]{0xc5,0xfa,0x10,0x05,0x98,0xbd,0xd4,0x04};unsigned char bytes[sizeof(expected)]{};
 if(!readMemory(base+0x1d18ca0,bytes,sizeof(bytes))||memcmp(bytes,expected,sizeof(bytes))){logf("ALPHA weapon choice rejected: native query entry signature");return;}
 weaponActionQuery=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+0x1d18ca0),reinterpret_cast<void*>(queryWeaponAction),safetyhook::InlineHook::StartDisabled));
 const bool installed=*weaponActionQuery&&bool(weaponActionQuery->enable());
 logf("ALPHA weapon choice installed=%d at1d18ca0; native direct-action queries, branch targets untouched, no grip condition",installed);
}
struct BoatInput {uintptr_t owner{};uint32_t generation{};uint64_t tick{},session{},epoch{};float gas{},brake{};};
BoatInput boatInput;std::mutex boatInputMutex;
float queryBoatAxis(uintptr_t input,uint32_t action){
 const float native=boatAxisQuery->call<float>(input,action);
 if(action!=0xd4468ffc&&action!=0x8981e885)return native; // native accelerate/brake CRCs
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return native;
 const auto player=observeNativePlayer(scene.manager,false);
 if(!player.player||!boatDriver(player.state)||!firstPersonActive())return native;
 // The observed DriveableBoat update133bd57/133bd93 reads these two analog
 // actions. Override only the owned driver's input table, not vehicle physics.
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 int index{};uintptr_t system{};unsigned char blocked{};
 if(!readField(player.player+gameRva(0x3758,0x39b8),index)||index<0||index>3||!readField(base+gameRva(0x3e362a8,0x3fe1088),system)||!system||
    input!=system+0xdb0+uintptr_t(index)*0xbf0||!readField(input+0xbe0,blocked)||blocked)return native;
 BoatInput cached;{std::lock_guard lock(boatInputMutex);cached=boatInput;}
 const auto sample=hands::latest();const auto now=GetTickCount64();
 if(cached.owner!=player.handle||cached.generation!=player.generation)return native;
 const bool fresh=sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&
  cached.tick&&now>=cached.tick&&now-cached.tick<=100&&sample.session==cached.session&&sample.bindingsEpoch==cached.epoch;
 const float value=fresh?(action==0xd4468ffc?cached.gas:cached.brake):0;
 static std::atomic<uint64_t> next{};auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+2000))
  logf("ALPHA boat trigger action=%s native=%.3f mapped=%.3f fresh=%d caller=%llx",action==0xd4468ffc?"accelerate":"brake",native,value,fresh,reinterpret_cast<uintptr_t>(_ReturnAddress())-base);
 return value;
}
void installBoatActions(){
 if(alphaFlatTestEnabled()||!alphaSettings().controllers)return;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 constexpr unsigned char expected[]{0x40,0x53,0x57,0x48,0x81,0xec,0x28,0x01,0,0};unsigned char bytes[sizeof(expected)]{};
 if(!readMemory(base+gameRva(0x1744c70,0x18384d0),bytes,sizeof(bytes))||memcmp(bytes,expected,sizeof(bytes))){logf("ALPHA boat actions refused: analog-query signature mismatch");return;}
 boatAxisQuery=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+gameRva(0x1744c70,0x18384d0)),reinterpret_cast<void*>(queryBoatAxis),safetyhook::InlineHook::StartDisabled));
 const bool enabled=*boatAxisQuery&&bool(boatAxisQuery->enable());
 logf("ALPHA boat trigger actions installed=%d; owned BoatDriving accelerate=RT brake=LT, steering=left X",enabled);
}
PickContext pickContext(const NativePlayerSample& p,bool prepareTakeoff=false){
 const auto phase=pickPhase(p,prepareTakeoff);
 if(phase==PickPhase::None)return {};
 const auto context=readPickContext(p,phase,reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),
    [](uintptr_t at,auto& value){return readField(at,value);},lostLegacy());
 // An unarmed chapter can have no weapon controller at all.
 if(context.phase==PickPhase::None||controllerWeaponStartup(p).equipped()||manualReloadReserved(p)||manualCockingReserved(p))return {};
 return context;
}
WORD mapPickGrip(const NativePlayerSample& player,InputRoute route,const SceneSample& scene,bool groundRope,
 hands::Snapshot& sample,const MotionMappingOptions& options,NativeObjectIdentity owner,uint64_t now,PickContext& pick){
 WORD pickButton{};
 if(alphaSettings().controllers&&!cinemaGame()){
  const bool pickGameplay=(route==InputRoute::Gameplay||route==InputRoute::Combat)&&!scene.loading&&!scene.nativeMovieOverlay&&!vrInputSuspended();
  const auto& left=sample.hands[0];
  const bool squeezing=left.profile==hands::Profile::Index?left.squeezeForce>=options.indexForce*.65f:left.squeeze>=options.gripPress*.65f;
  if(pickGameplay&&squeezing&&!groundRope)pick=pickContext(player,true);
  std::lock_guard gripLock(pitonMutex);
  pitonGrip.update(sample,options,owner,pickGameplay,pick,now);
  pickButton=pitonGrip.padButton(now);
 }
 return pickButton;
}
bool queryPickGrip(uintptr_t input){
 {std::lock_guard lock(pitonMutex);if(!pitonGrip.pending(GetTickCount64()))return false;}
 const auto scene=observeScene();
 if(scene.kind!=NativeScene::GameplayCandidate||scene.document||vrInputSuspended())return false;
 const auto p=observeNativePlayer(scene.manager,false);
 const auto context=pickContext(p);
 if(context.phase!=PickPhase::Traversal)return false;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t system{};int index{};uint8_t blocked{};
 if(!readField(p.player+gameRva(0x3758,0x39b8),index)||index<0||index>3||!readField(base+gameRva(0x3e362a8,0x3fe1088),system)||!system||
    input!=system+0xdb0+uintptr_t(index)*0xbf0||!readField(input+0xbe0,blocked)||blocked)return false;
 auto sample=hands::latest();mapLeftHandInput(sample,alphaSettings().leftLayout);
 const auto now=GetTickCount64();
 {std::lock_guard lock(pitonMutex);if(!pitonGrip.requestsPlacement(sample,playerIdentity(p),now,context))return false;}
 // Same native action-rule veto that the ordinary button must pass.
 const bool allowed=!pitonActionBlocked(input,usePitonAction);
 static std::atomic<uint64_t> nextReport{};auto due=nextReport.load();
 if(now>=due&&nextReport.compare_exchange_strong(due,now+500))
  logf("ALPHA climbing pick queried state=%s planted=%d allowed=%d",p.state,context.planted,allowed);
 return allowed;
}
bool queryRopeAction(uintptr_t input,uint32_t action,bool option){
 const bool native=ropeActionQuery->call<bool>(input,action,option);
 if(action==usePitonAction&&!native&&!option&&pitonActionBlocked){
  // Native action-rule dependencies can call this same query again.
  static thread_local bool checkingPick{};
  if(checkingPick)return native;
  checkingPick=true;const bool grip=queryPickGrip(input);checkingPick=false;
  return grip;
 }
 if(!option&&(action==0xc8bdec24||action==0x839e861c)&&!alphaFlatTestEnabled()){
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
  if(!lostLegacy()&&(caller==0xcdd563||caller==0xcdd6a9)){
   static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
   if(now>=due&&next.compare_exchange_strong(due,now+500)){
    const auto scene=observeScene();const auto player=observeNativePlayer(scene.manager,false);
    CoverStateSample cover;uintptr_t system{};int index{};
    if(scene.kind==NativeScene::GameplayCandidate&&readCoverState(player,cover)&&
       readField(player.player+gameRva(0x3758,0x39b8),index)&&index>=0&&index<4&&readField(base+gameRva(0x3e362a8,0x3fe1088),system)&&system&&
       input==system+0xdb0+uintptr_t(index)*0xbf0){
     // Diagnostic only: option=true skips the native action-rule filter.
     // Never return this result or bypass a tutorial/script restriction.
     const bool raw=ropeActionQuery->call<bool>(input,action,true);
     unsigned mode{},count{};uintptr_t rules{};float axes[2]{},world[4]{};
     readField(player.player+gameRva(0x3088,0x32e8),mode);readMemory(player.player+gameRva(0x3768,0x39c8),axes,sizeof(axes));
     readMemory(player.player+gameRva(0x37d0,0x3a30),world,sizeof(world));
     if(readField(input+0x590,rules)&&rules)readField(rules+0x20,count);
     if(raw||native||std::hypot(axes[0],axes[1])>.2f)
      logf("ALPHA cover query action=%08x state=%08x side=%u mode=%u accepted=%d raw=%d rules=%u axes=(%.3f %.3f) world=(%.3f %.3f); diagnostics only",
       action,cover.id,cover.side,mode,native,raw,count,axes[0],axes[1],world[0],world[2]);
    }
   }
  }
 }
 // Stealth cover (player+3088 == 3) calls CoverController::cover-transfer
 // at cdd5b0 instead of cover-exit. Its binding has a different edge/hold
 // criterion; a normal VR A/B press can therefore reach the pad yet never
 // request an exit. Add the existing native cover-exit/jump PRESS actions
 // only at this exact owned selector. The selector runs AFTER a possible
 // jump/vault has been tried; B keeps that native attempt first. No state,
 // collision, cover capability or global gameplay lock is forced here.
 if(!native&&!option&&action==0x839e861c&&!alphaFlatTestEnabled()&&alphaSettings().controllers){
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
  if(caller==gameRva(0xcdd6a9,0xd624b9)){
   const auto scene=observeScene();const auto player=observeNativePlayer(scene.manager,false);
   const auto sample=hands::latest();const auto now=GetTickCount64();
   CoverStateSample cover;uintptr_t system{};int index{};unsigned mode{};unsigned char blocked{};
   if(scene.kind==NativeScene::GameplayCandidate&&readCoverState(player,cover)&&
      readField(player.player+gameRva(0x3088,0x32e8),mode)&&mode==3&&firstPersonSelfView(player)&&
      sample.focused&&sample.hands[alphaSettings().leftLayout==AlphaSettings::LeftLayout::Full?0:1].tracked&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&
      readField(player.player+gameRva(0x3758,0x39b8),index)&&index>=0&&index<4&&readField(base+gameRva(0x3e362a8,0x3fe1088),system)&&system&&
      input==system+0xdb0+uintptr_t(index)*0xbf0&&readField(input+0xbe0,blocked)&&!blocked){
    const bool exitPress=ropeActionQuery->call<bool>(input,0xc8bdec24,false);
    const bool jumpPress=ropeActionQuery->call<bool>(input,0xb420e516,false);
    if(exitPress||jumpPress){
     static uint64_t next{};if(now>=next){next=now+250;
      logf("ALPHA stealth cover action exit=%d jump=%d side=%u state=%08x; native cover-transfer supplemented, native exit selector retained",exitPress,jumpPress,cover.side,cover.id);
     }
     return true;
    }
   }
  }
 }
 if(native&&!option&&!alphaFlatTestEnabled()){
  constexpr uint32_t ids[]{0x1fd15fed,0xd338e42f,0x78c6d73b,0x196823b2,0x1ec3e426,0x45abce38,0x862fff31,0xa0c81788,0x34c6c9de,0xa399fa92,usePitonAction};
  constexpr const char* labels[]{"melee-press","melee-square","mark","journal-open","car-horn-hold","grenade-arc","grenade-release","reload","interact","look/L3","use-piton"};
  for(unsigned i=0;i<std::size(ids);++i)if(action==ids[i]){
   static std::array<std::atomic<uint64_t>,std::size(ids)> next{};const auto now=GetTickCount64();auto due=next[i].load();
   if(now>=due&&next[i].compare_exchange_strong(due,now+500)&&firstPersonActive()){
    const auto p=observeNativePlayer(observeScene().manager,false);uintptr_t system{};int index{};
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(p.player&&readField(p.player+gameRva(0x3758,0x39b8),index)&&index>=0&&index<4&&readField(base+gameRva(0x3e362a8,0x3fe1088),system)&&input==system+0xdb0+uintptr_t(index)*0xbf0)
     logf("ALPHA native control accepted=%s state=%s caller=%llx",labels[i],p.state,reinterpret_cast<uintptr_t>(_ReturnAddress())-base);
   }
   break;
  }
 }
 bool swimPressed{};if(swimAction(input,action,option,swimPressed))return swimPressed;
 // The native table CRC for "rope-climb" (table RVA2a913c0). Keep every
 // other action and query mode unchanged, including explicit jump/release.
 if(action!=0x9bdd794d||option||!alphaSettings().firstPerson)return native;
 if(alphaFlatTestEnabled()){
  DWORD foreground{};GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
  if(foreground!=GetCurrentProcessId())return native;
 }else{
  const auto sample=hands::latest();const auto now=GetTickCount64();
  if(!sample.focused||!sample.tick||now<sample.tick||now-sample.tick>100)return native;
 }
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return native;
 const auto player=observeNativePlayer(scene.manager,false);circlevr::Pose view;
 // Reject unrelated native callers before taking the rig lock (on-foot
 // posture queries can themselves run during camera construction).
 if(!player.player||!attachedRope(player.state)||!firstPersonView(player,view))return native;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 int index{};uintptr_t system{};float axes[2]{};
 if(!readField(player.player+gameRva(0x3758,0x39b8),index)||index<0||index>3||!readField(base+gameRva(0x3e362a8,0x3fe1088),system)||!system||
    input!=system+0xdb0+uintptr_t(index)*0xbf0||!readMemory(player.player+gameRva(0x3768,0x39c8),axes,sizeof(axes)))return native;
 const bool swing=firstPersonRopeSwingActive(player);
 const bool climb=ropeClimbAction(native,player.state,axes[0],axes[1],swing);
 // Flat keeps its accepted Q/W/S path. In VR either grip reserves the
 // native fore/aft swing axes for as long as held, even if LT is also held.
 static std::atomic<int> previous{-1};static std::atomic<unsigned> reports{};
 const int mode=swing?2:int(climb);
 if(previous.exchange(mode)!=mode&&reports.fetch_add(1)<96)
  logf("ALPHA rope mode=%s climb=%d native=%d state=%s axes=(%.3f %.3f) caller=%llx; either grip selects view-relative native swing",swing?"grip-swing":climb?"climb":"idle/side-swing",climb,native,player.state,axes[0],axes[1],reinterpret_cast<uintptr_t>(_ReturnAddress())-base);
 return climb;
}
void installRopeAction(){
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 constexpr unsigned char expected[]{0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x6c,0x24,0x18,0x56,0x57,0x41,0x56,0x48,0x81,0xec,0xf0,0,0,0};
 unsigned char bytes[sizeof(expected)]{};
 if(!readMemory(base+gameRva(0x1744470,0x1837cd0),bytes,sizeof(bytes))||memcmp(bytes,expected,sizeof(bytes))){logf("ALPHA rope action refused: native query signature mismatch");return;}
 // End of the native binding evaluator: call IsActionBlocked, then reject if true.
 constexpr unsigned char ruleCall[]{0xe8,0xa5,0x20,0x00,0x00,0x84,0xc0,0x75,0x36};
 unsigned char ruleBytes[sizeof(ruleCall)]{};
 if(alphaSettings().controllers&&!cinemaGame()&&!alphaFlatTestEnabled()&&
    readField(base+gameRva(0x1744ac6,0x1838326),ruleBytes)&&!memcmp(ruleBytes,ruleCall,sizeof(ruleCall)))
  pitonActionBlocked=reinterpret_cast<ActionBlocked>(base+gameRva(0x1746b70,0x183a3d0));
 ropeActionQuery=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+gameRva(0x1744470,0x1837cd0)),reinterpret_cast<void*>(queryRopeAction),safetyhook::InlineHook::StartDisabled));
 const bool enabled=*ropeActionQuery&&bool(ropeActionQuery->enable());
 ropeActionReady.store(enabled);
 logf("ALPHA climbing pick left-grip binding ready=%d",enabled&&pitonActionBlocked);
 logf("ALPHA rope action installed=%d: owned WallRope/FreeRope up/down climbs; either VR grip selects fore/aft swing, side swing retained",enabled);
}
bool flatMouseForeground(){DWORD pid{};GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId()&&firstPersonActive();}
bool mouseBlocked(){
 if(!alphaSettings().blockMouse)return false;
 if(lostLegacy()){
  const auto scene=observeScene();
  return (scene.lockpick.valid()&&alphaSettings().controllers)||lostLegacyGameplayInput(scene);
 }
 return firstPersonActive()&&observeScene().kind==NativeScene::GameplayCandidate;
}
decltype(&DispatchMessageA) originalDispatch{};
LRESULT WINAPI dispatchGameMessage(const MSG* message){
 if(message&&message->hwnd&&message->message>=WM_MOUSEFIRST&&message->message<=WM_MOUSELAST&&mouseBlocked())return 0;
 return originalDispatch(message);
}
UINT WINAPI rawInput(HRAWINPUT input,UINT command,LPVOID data,PUINT size,UINT headerSize){
 const auto result=originalRaw(input,command,data,size,headerSize);
 if(alphaFlatTestEnabled()&&command==RID_INPUT&&data&&result!=UINT(-1)&&result>=sizeof(RAWINPUTHEADER)+sizeof(RAWMOUSE)){
  const auto raw=static_cast<const RAWINPUT*>(data);
  if(raw->header.dwType==RIM_TYPEMOUSE&&!(raw->data.mouse.usFlags&MOUSE_MOVE_ABSOLUTE)&&
     (raw->data.mouse.lLastX||raw->data.mouse.lLastY)&&flatMouseForeground()){
   int unknown=0;flatMouseSource.compare_exchange_strong(unknown,1);
   if(flatMouseSource==1)firstPersonFlatMouseLook(raw->data.mouse.lLastX,raw->data.mouse.lLastY);
  }
 }
 if(command==RID_INPUT&&data&&result!=UINT(-1)&&result>=sizeof(RAWINPUTHEADER)+sizeof(RAWMOUSE)&&mouseBlocked()){
  auto raw=static_cast<RAWINPUT*>(data);if(raw->header.dwType==RIM_TYPEMOUSE){raw->data.mouse.lLastX=raw->data.mouse.lLastY=0;raw->data.mouse.ulButtons=0;raw->data.mouse.ulRawButtons=0;raw->data.mouse.usFlags=MOUSE_MOVE_RELATIVE;}
 }return result;
}
BOOL WINAPI cursorPosition(LPPOINT point){
 if(!alphaFlatTestEnabled()&&(!lostLegacy()||!mouseBlocked())&&menuCursorPosition(point))return TRUE;
 const auto result=originalCursor(point);if(!result||!point)return result;
 if(alphaFlatTestEnabled()){
  const bool active=flatMouseForeground();LONG dx{},dy{};
  {std::lock_guard lock(flatCursorMutex);
   if(active&&flatCursorKnown){dx=point->x-flatCursor.x;dy=point->y-flatCursor.y;}
   flatCursor=*point;flatCursorKnown=active;
  }
  if(active&&(dx||dy)){
   int unknown=0;if(flatMouseSource.compare_exchange_strong(unknown,2))logf("ALPHA flat mouse source=cursor; native recenter warps excluded");
   if(flatMouseSource==2)firstPersonFlatMouseLook(dx,dy);
  }
  return result;
 }
 if(!mouseBlocked())return result;
 // The game's polling path sees a fixed position. Never move the OS cursor.
 const auto window=GetForegroundWindow();DWORD pid{};GetWindowThreadProcessId(window,&pid);
 if(pid==GetCurrentProcessId()){RECT r{};if(GetClientRect(window,&r)){POINT center{(r.right-r.left)/2,(r.bottom-r.top)/2};if(ClientToScreen(window,&center))*point=center;}}
 return result;
}
BOOL WINAPI setCursorPosition(int x,int y){
 if(alphaFlatTestEnabled()){
  const auto result=originalSetCursor(x,y);
  if(result){std::lock_guard lock(flatCursorMutex);flatCursor={x,y};flatCursorKnown=true;}
  return result;
 }
 return mouseBlocked()||menuPointerOwnsCursor()?TRUE:originalSetCursor(x,y);
}
BOOL WINAPI clipCursor(const RECT* rect){return originalClipCursor(mouseBlocked()||menuPointerOwnsCursor()?nullptr:rect);}
BOOL WINAPI keyboardState(PBYTE keys){
 const auto result=originalKeyboard(keys);if(!result||!keys)return result;
 if(alphaFlatTestEnabled()){
  // Flat uses the same traversal intent as VR, through the game's existing
  // keyboard poll. Do not inject OS key events or activate a virtual gamepad.
  bool pullUp=false;
  if(flatMouseForeground()){
   const auto scene=observeScene();
   if(scene.kind==NativeScene::GameplayCandidate)pullUp=firstPersonPullUpButton(observeNativePlayer(scene.manager));
  }
  if(pullUp)keys[VK_SPACE]|=0x80;
  static bool previous{};if(pullUp&&!previous)logf("ALPHA climb pull-up reached native keyboard poll (Space)");previous=pullUp;
  return result;
 }
 if(mouseBlocked()){for(auto key:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2})keys[key]&=0x7f;}
 menuKeyboardState(keys);return result;
}
bool patchImport(uintptr_t rva,const wchar_t* library,const char* name,void* hook,void** original){
 auto module=GetModuleHandleW(library);if(!module)return false;auto expected=GetProcAddress(module,name);if(!expected)return false;
 auto slot=reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+inputImportRva(rva));
 void* current{};if(!readField(reinterpret_cast<uintptr_t>(slot),current)||current!=reinterpret_cast<void*>(expected)){logf("ALPHA input import refused %s: ownership mismatch",name);return false;}
 DWORD old{};if(!VirtualProtect(slot,sizeof(void*),PAGE_READWRITE,&old))return false;
 *original=current;InterlockedExchangePointer(slot,hook);DWORD ignored{};VirtualProtect(slot,sizeof(void*),old,&ignored);return true;
}
WORD gripBinding(bool left){static const WORD l=WORD(alphaNumber("THIEF_LEFT_GRIP_BUTTON",XINPUT_GAMEPAD_LEFT_SHOULDER,0,65535)),r=WORD(alphaNumber("THIEF_RIGHT_GRIP_BUTTON",XINPUT_GAMEPAD_RIGHT_SHOULDER,0,65535));return left?l:r;}
DWORD WINAPI capabilities(DWORD index,DWORD flags,XINPUT_CAPABILITIES* caps){
 const auto native=originalCaps(index,flags,caps);if(index!=0||!caps||native==ERROR_SUCCESS)return native;
 // Discovery must work before the XR session becomes focused. A disconnected
 // or stale headset then supplies a neutral pad, never held input.
 *caps={};caps->Type=XINPUT_DEVTYPE_GAMEPAD;caps->SubType=XINPUT_DEVSUBTYPE_GAMEPAD;
 caps->Gamepad.wButtons=0xf3ff;caps->Gamepad.bLeftTrigger=caps->Gamepad.bRightTrigger=255;
 caps->Gamepad.sThumbLX=caps->Gamepad.sThumbLY=caps->Gamepad.sThumbRX=caps->Gamepad.sThumbRY=32767;
 caps->Vibration.wLeftMotorSpeed=caps->Vibration.wRightMotorSpeed=65535;return ERROR_SUCCESS;
}
DWORD WINAPI rumble(DWORD index,XINPUT_VIBRATION* value){
 const auto native=originalRumble(index,value);
 if(index==0&&value){hands::requestGameRumble(value->wLeftMotorSpeed,value->wRightMotorSpeed);return ERROR_SUCCESS;}return native;
}
DWORD WINAPI getState(DWORD index,XINPUT_STATE* state){
 auto native=originalState(index,state);if(index!=0||!state)return native;
 if(alphaFlatTestEnabled()){
  firstPersonFlatStickLook(native==ERROR_SUCCESS?state->Gamepad.sThumbRX/32767.f:0,native==ERROR_SUCCESS?state->Gamepad.sThumbRY/32767.f:0);
  return native; // No virtual controller, button mapping or XR calls in flat.
 }
 if(native!=ERROR_SUCCESS)*state={};
 std::lock_guard lock(inputMutex);const auto physical=hands::latest();auto sample=physical;bool swapHands=false;
 static XINPUT_GAMEPAD previous{};static DWORD packet{};static int context=-1;
 static uint64_t lastSession{},lastEpoch{},centerSince{};static bool centered{};
 static MotionMapper mapper;
 static CombatSwing swing;static GameplayClicks clicks;static bool previousTouchpad{};
 static ShoulderGrabs shoulders;
 static CockingShoulderTransfer cockingShoulder;
 static BoatViewClick boatClick;
 const auto applyHandLayout=[&](InputRoute route,BodyContext body){
  swapHands=weaponHand()==0&&leftHandInputRoute(route,body);
  static bool previousSwap=false;
  if(swapHands!=previousSwap){
   mapper={};clicks={};shoulders={};swing={};cockingShoulder={};
   std::lock_guard cycleLock(weaponCycleMutex);weaponCycle={};
   previousSwap=swapHands;
  }
  if(swapHands)mapLeftHandInput(sample,alphaSettings().leftLayout);
 };
 static const MotionMappingOptions options{alphaNumber("THIEF_STICK_DEADZONE",.18f,.05f,.4f),alphaNumber("THIEF_GRIP_THRESHOLD",.65f,.3f,.95f),alphaNumber("THIEF_INDEX_GRIP_FORCE",.2f,.05f,.8f),gripBinding(true),gripBinding(false),alphaSettings().physicalMelee};
 static const bool showMeleeHints=options.physicalMelee&&alphaFlag("THIEF_HUD",true);
 auto updateRecenter=[&](bool eligible,const MappedMotion& mapped,XINPUT_GAMEPAD& xr){
  const auto now=GetTickCount64();
  if(eligible&&mapped.handsReady[0]&&mapped.handsReady[1]&&sample.hands[0].click&&sample.hands[1].click){
   if(!centerSince)centerSince=now;
   if(now-centerSince>1000&&!centered){recenterFirstPerson();centered=true;}
   xr.wButtons&=~(XINPUT_GAMEPAD_LEFT_THUMB|XINPUT_GAMEPAD_RIGHT_THUMB|XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_DPAD_DOWN|XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_RIGHT);
   xr.sThumbRX=xr.sThumbRY=0;
  }else{centerSince=0;centered=false;}
 };
 const auto applyFingerControls=[&](const NativePlayerSample& player,const MappedMotion& mapped,XINPUT_GAMEPAD& xr,bool gameplay,bool combat,bool eligible){
  auto ready=mapped.handsReady;
  if(swapHands)std::swap(ready[0],ready[1]);
  auto gestureReserved=updateFingerGesture(player,physical,ready,eligible,GetTickCount64());
  if(swapHands)std::swap(gestureReserved[0],gestureReserved[1]);
  // Consume only virtual controls participating in the cosmetic chord.
  // Circle's release tail prevents a held gesture trigger becoming a shot
  // when the thumb leaves its rest or an active weapon appears.
  if(gameplay){
   if(gestureReserved[0]){xr.wButtons&=~(options.leftGrip|XINPUT_GAMEPAD_LEFT_SHOULDER);if(combat)xr.wButtons&=~XINPUT_GAMEPAD_LEFT_THUMB;if(!combat||mapped.unarmedTrigger)xr.bLeftTrigger=0;}
   if(gestureReserved[1]){xr.bRightTrigger=0;if(combat){xr.bLeftTrigger=0;if(!mapped.contextInteract)xr.wButtons&=~XINPUT_GAMEPAD_Y;}else xr.wButtons&=~options.rightGrip;}
  }
 };
 const auto scene=observeScene();
 if(lostLegacy()){
  const auto actor=observeNativePlayer(scene.manager);
  const auto now=GetTickCount64();
  // Keep button ownership through a slow render frame. Pose-driven actions
  // still require a current tracked head/hand at their point of use.
  const bool phone=scene.document&&scene.journal&&std::string_view(actor.state)==".?AVJournal@Player@@";
  const bool vr=actor.rootValid&&!scene.document&&lostLegacyGameplayInput(scene);
  const bool playing=actor.rootValid&&(scene.kind==NativeScene::GameplayCandidate||vr);
  const bool driving=vr&&boatDriver(actor.state);
  const bool combat=vr&&combatInputState(actor.body,actor.state);
  const bool firearm=vr&&activeControllerWeapon(actor);
  const auto route=scene.lockpick.valid()?InputRoute::Lockpick:phone?InputRoute::Phone:scene.document?(scene.documentText?InputRoute::DocumentText:InputRoute::Document):cinematicPlayerActions(scene,actor)?InputRoute::CinematicActions:
   !playing?InputRoute::Cinema:!vr?InputRoute::ScreenGame:driving?InputRoute::Boat:combat?InputRoute::Combat:
   actor.body==BodyContext::Vehicle?InputRoute::Vehicle:InputRoute::Gameplay;
  applyHandLayout(route,actor.body);
  const bool interactive=route==InputRoute::CinematicActions&&!scene.loading;
  // Pause can retain the same one-shot tutorial widget when play resumes.
  const bool mapHint=scene.kind!=NativeScene::Paused&&legacyJournalTutorial(interactive?playerIdentity(actor):NativeObjectIdentity{},
   interactive?NativeObjectIdentity{scene.controllerHandle,scene.controllerGeneration}:NativeObjectIdentity{},sample.session,sample.bindingsEpoch);
  const bool groundRope=vr&&firstPersonActive()&&groundRopeAttached(actor);
  const auto handMode=vr&&!groundRope?nativeHandMode(actor):NativeHandMode::None;
  const bool nativeHands=handMode!=NativeHandMode::None;
  PickContext pick{};
  const WORD pickButton=mapPickGrip(actor,route,scene,groundRope,sample,options,playerIdentity(actor),now,pick);
  const bool empty=vr&&!groundRope&&!firearm&&!attachedRope(actor.state)&&(nativeHands||unarmedFingerGesture(actor))&&unarmedControllerHands(actor);
  const bool ledge=route==InputRoute::Gameplay&&!strcmp(actor.state,".?AVEdge@Player@@");
  const bool meleeHint=showMeleeHints&&combat&&!nativeHands&&
   groundMeleeHintState(actor.state)&&sample.hands[0].tracked&&sample.hands[1].tracked;
  const WORD face=publishControllerPromptContext(route,physical,now,attachedRope(actor.state)||groundRope,ledge,meleeHint,playerIdentity(actor),
   route==InputRoute::Gameplay&&!strcmp(actor.state,".?AVScript@Player@@"),false,swapHands);
  const bool cutscene=(route==InputRoute::Cinema||route==InputRoute::CinematicActions)&&scene.kind==NativeScene::Cutscene&&!scene.mainMenu&&!scene.loading&&!scene.document;
  const auto inputOwner=scene.lockpick.valid()?scene.lockpick:playerIdentity(actor);
  auto mapped=mapper.update(sample,route,options,now,firearm,attachedRope(actor.state),groundRope,empty,nativeHands,inputOwner,ledge,face,cutscene,combat&&heavyWeaponState(actor.state));
  auto& out=state->Gamepad;auto xr=mapped.pad;
  if(route==InputRoute::Cinema&&alphaSettings().menuPointer)xr.bRightTrigger=0;
  freeCoverControls(actor,sample,xr,vr);
  const bool shoulderContext=route==InputRoute::Combat&&!groundRope&&!nativeHands&&shoulderGrabContext(actor.state);
  const bool weaponGestures=shoulderContext&&nativeWeaponDrawReady&&shoulderHolsterReady;
  const auto shoulder=shoulders.update(sample,mapped,playerInputIdentity(actor,firstPersonRecenterSerial()),
   shoulderContext&&(firearm||weaponGestures),now,alphaSettings().manualReload,swapHands,true);
  if(weaponGestures&&shoulder.consumed[1]){
   mapper.consumeGripInteraction();
   if(!mapped.contextInteract)xr.wButtons&=~XINPUT_GAMEPAD_Y;
  }
  if(weaponGestures&&(shoulder.pressed&2u))hands::requestHaptic(weaponHand(),.3f,35);
  queueWeaponChoice(actor,sample,weaponGestures,mapped.nextWeapon,(shoulder.pressed&2u)!=0,now,shoulder.hip);
 const auto& cockingRight=sample.hands[1];
 const bool physicalRightGrip=cockingRight.profile==hands::Profile::Index?cockingRight.squeezeForce>=options.indexForce*.65f:cockingRight.squeeze>=options.gripPress*.65f;
 const bool shoulderDrawHeld=cockingShoulder.update(playerInputIdentity(actor,firstPersonRecenterSerial()),sample.session,sample.bindingsEpoch,
  vr&&firstPersonActive()&&sample.focused&&sample.headTracked&&cockingRight.tracked&&sample.tick&&now>=sample.tick&&now-sample.tick<=100,
  physicalRightGrip,(shoulder.pressed&2u)&&shoulderWeaponAction(controllerWeaponStartup(actor))==ShoulderWeaponAction::Draw);
  manualReloadControls(actor,physical,shoulderContext&&firearm,mapped.grips[0],(shoulder.pressed&1u)!=0,now);
  const auto cocking=manualCockingControls(actor,sample,vr&&!groundRope&&mapped.valid,mapped.grips[1]||shoulderDrawHeld,shoulder.consumed[1]||shoulderDrawHeld,now,mapped.grips[0]);
  if(cocking.suppressGrip){mapper.consumeGripInteraction();if(!mapped.contextInteract)xr.wButtons&=~XINPUT_GAMEPAD_Y;}
  if(cocking.interact&&!heavyWeaponState(actor.state))xr.wButtons|=XINPUT_GAMEPAD_Y;
  if(combat&&firearm){
   const bool rifleFireAim=xr.bRightTrigger>0&&(heavyWeaponState(actor.state)||manualBoltRifle(activeControllerWeapon(actor)));
   xr.bLeftTrigger=combatLeftTrigger(mapped,true,twoHandAim(actor,physical)||rifleFireAim);
  }
  applyFingerControls(actor,mapped,xr,vr,combat,vr&&!groundRope&&alphaSettings().armIK);
  if(mapped.focusDown)xr.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;
  if(boatClick.update(driving&&mapped.handsReady[1],sample.hands[1].click,sample.hands[0].click))toggleBoatView();
  if(driving)xr.wButtons&=~XINPUT_GAMEPAD_RIGHT_THUMB;
  const auto contextClick=(driving||route==InputRoute::Vehicle)?GameplayClickContext::Vehicle:
   actor.body==BodyContext::Swimming?GameplayClickContext::Swimming:GameplayClickContext::OnFoot;
  const auto click=clicks.update(vr&&!scene.document&&mapped.valid,mapped.handsReady[0],mapped.handsReady[1],
   sample.hands[0].click,sample.hands[1].click,contextClick,now);
  const auto journalMode=legacyJournalMode(route,actor.state,vr&&actor.body!=BodyContext::Swimming,mapHint);
  bool touchpad=click.journal;
  {
   std::lock_guard journalLock(legacyJournalMutex);
   const auto intent=legacyJournalClick.update(journalMode,playerIdentity(actor),sample.session,sample.bindingsEpoch,
    mapped.handsReady[0],sample.hands[0].click,sample.hands[1].click,now);
   // The map tutorial hands the actor from Drive to Script. Script reads
   // the ordinary touchpad edge, including through aggregate input queries.
   const bool split=legacyJournalInstalled&&(journalMode==LegacyJournalMode::Driver||
    (journalMode==LegacyJournalMode::Tutorial&&!strcmp(actor.state,".?AVDrive@Player@@")));
   if(journalMode==LegacyJournalMode::OnFoot||journalMode==LegacyJournalMode::Tutorial)touchpad=intent==LegacyJournalIntent::Open;
   if(split)touchpad=false;
   int pad=-1;
   if(split&&intent!=LegacyJournalIntent::None&&readField(actor.player+0x39b8,pad)&&pad>=0&&pad<4)legacyJournalPad=pad;
   else legacyJournalPad=-1;
   const auto offered=legacyJournalPad>=0?intent:LegacyJournalIntent::None;
   const auto previousIntent=legacyJournalIntent.exchange(offered,std::memory_order_relaxed);
   if((offered!=previousIntent&&offered!=LegacyJournalIntent::None)||(journalMode==LegacyJournalMode::Tutorial&&touchpad&&!previousTouchpad))
    logf("TLL journal gesture=%s route=%u state=%s",intent==LegacyJournalIntent::Open?"tap":"horn",unsigned(route),actor.state);
  }
  virtualTouchpadUntil.store(touchpad?now+100:0,std::memory_order_relaxed);
  if(click.nativeLeft)xr.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;
  const bool grenadeHeld=grenadeControls(actor,playerInputIdentity(actor,firstPersonRecenterSerial()),sample.session,sample.bindingsEpoch,
   combat&&mapped.valid&&sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100,
   mapped.handsReady[1],sample.hands[0].click,sample.hands[1].click,now);
  if(grenadeControlReady()?grenadeHeld:(click.grenade&&combat))xr.wButtons|=XINPUT_GAMEPAD_RIGHT_SHOULDER;
  {std::lock_guard lock(ropeSwingMutex);
   ropePullInput.update(groundRope,actor.handle,actor.generation,sample,mapped);
   ropeSwingInput.update(vr&&ropeActionReady&&attachedRope(actor.state)&&firstPersonActive(),actor.state,actor.handle,actor.generation,sample,mapped,options,xr,now);
  }
  updateRecenter(vr,mapped,xr);
  const bool firePriority=firearm&&(sample.hands[1].trigger>=.1f||out.bRightTrigger>25);
  const auto strike=swing.update(sample,playerInputIdentity(actor,firstPersonRecenterSerial()),(combat||route==InputRoute::CinematicActions)&&!groundRope&&!nativeHands&&!mapped.dpadLayer&&!(xr.wButtons&XINPUT_GAMEPAD_START)&&mapped.meleeArmed&&!shoulder.consumed[1]&&!manualCockingReserved(actor)&&!manualReloadReserved(actor)&&!sample.hands[0].click&&!sample.hands[1].click,now,firePriority);
  updatePhysicalMeleePose(actor,physical,combat&&!nativeHands&&!groundRope&&firstPersonActive()&&alphaSettings().armIK&&
   !nativeStrugglePromptActive(now)&&!(xr.wButtons&XINPUT_GAMEPAD_START),strike.fired!=0,now);
  if(strike.down){
   if(firearm){mapper.consumeGripInteraction();if(!mapped.contextInteract)xr.wButtons&=~XINPUT_GAMEPAD_Y;}
   xr.wButtons|=XINPUT_GAMEPAD_X;
  }
  for(unsigned h=0;h<2;++h)if(strike.fired&(1u<<h))hands::requestHaptic(swapHands?1-h:h,.45f,45);
  if(context!=int(route)){context=int(route);logf("TLL controller route=%d camera=%s actor=%p",context,scene.name,(void*)actor.player);}
  const bool realMove=std::hypot(float(out.sThumbLX),float(out.sThumbLY))>7000;
  if(!realMove){out.sThumbLX=xr.sThumbLX;out.sThumbLY=xr.sThumbLY;}
  if(std::abs(out.sThumbRX)<7000&&std::abs(out.sThumbRY)<7000){out.sThumbRX=xr.sThumbRX;out.sThumbRY=xr.sThumbRY;}
  const auto heldWeapon=activeControllerWeapon(actor);
  const bool ropeBlocked=weaponRopeInput.update(vr&&!nativeHands&&!groundRope&&!attachedRope(actor.state),
   heldWeapon&&controllerWeaponStartup(actor).equipped()&&controllerWeaponHandAttached(actor,heldWeapon),playerIdentity(actor),sample,options,now);
  out.wButtons|=xr.wButtons|pickButton;
  WeaponRopeInput::filter(out,ropeBlocked);
  out.bLeftTrigger=std::max(out.bLeftTrigger,xr.bLeftTrigger);out.bRightTrigger=std::max(out.bRightTrigger,xr.bRightTrigger);
  if(cocking.suppressLeft)out.wButtons&=~XINPUT_GAMEPAD_LEFT_SHOULDER;
  if(vr&&(cocking.suppressFire||manualCockingNeedsChamber(actor)))out.bRightTrigger=0;
  const bool inspecting=vr&&nativeHands&&firstPersonActive()&&out.bLeftTrigger>0&&!scene.nativeMovieOverlay&&
   !strcmp(scene.name,"CameraControlZoom")&&!strcmp(actor.state,".?AVGunMove@Player@@")&&
   u4PortraitInteraction(actor);
  const bool trackedMovement=vr&&sample.focused&&sample.headTracked&&mapped.valid;
  if(vr&&nativeHands&&firstPersonActive()){
   if(handMode==NativeHandMode::Reach)out.sThumbLX=out.sThumbLY=out.sThumbRX=out.sThumbRY=0;
   else if(!trackedMovement)out.sThumbRX=out.sThumbRY=0;
  }
  if(trackedMovement){
   firstPersonMovement(sample,out,realMove,&actor,handMode);
   if(handMode==NativeHandMode::Ladder)out.sThumbRX=out.sThumbRY=0; // Also during a stale rig handoff.
   if(!realMove&&!mapped.axesReady[0])out.sThumbLX=out.sThumbLY=0;
  }
  if(inspecting)out.sThumbRX=out.sThumbRY=0;
  portraitInspectionTick.store(inspecting&&mapped.valid&&sample.focused&&sample.headTracked?sample.tick:0,std::memory_order_relaxed);
  firstPersonCoverCornerControls(actor,sample,out,vr&&mapped.valid&&mapped.axesReady[0]&&mapped.handsReady[1]&&!realMove);
  {std::lock_guard lock(boatInputMutex);
   boatInput=driving?BoatInput{actor.handle,actor.generation,now,sample.session,sample.bindingsEpoch,out.bRightTrigger/255.f,out.bLeftTrigger/255.f}:BoatInput{};
  }
  const bool manualClimb=applyCommunityTraversal(actor,scene,physical,out,
   vr&&mapped.valid&&!nativeHands&&!mapped.dpadLayer&&route!=InputRoute::Lockpick,groundRope,options);
  if(!manualClimb&&trackedMovement&&firstPersonPullUpButton(actor))out.wButtons|=XINPUT_GAMEPAD_A;
  publishSwimButtons(actor,sample,out,vr&&mapped.valid);
  if(route==InputRoute::Lockpick){
   static NativeObjectIdentity reportedLock{};
   static uint64_t nextReport{};
   static bool wasMoving{};
   const bool moving=out.sThumbLX||out.sThumbLY||out.sThumbRX||out.sThumbRY;
   if(reportedLock!=inputOwner||wasMoving!=moving||(moving&&now>=nextReport)){
    reportedLock=inputOwner;wasMoving=moving;nextReport=now+750;
    logf("TLL lockpick input camera=%s generation=%u left=(%d,%d) right=(%d,%d)",scene.name,inputOwner.generation,
     int(out.sThumbLX),int(out.sThumbLY),int(out.sThumbRX),int(out.sThumbRY));
   }
  }
  if(handMode==NativeHandMode::Ladder){
   static uint64_t nextReport{};static int previousDirection{};
   const int direction=(out.sThumbLY>6500)-(out.sThumbLY<-6500);
   if(direction!=previousDirection||(direction&&now>=nextReport)){
    nextReport=now+1000;previousDirection=direction;
    logf("TLL ladder input left=(%d,%d) tracked=%d rootY=%.4f",int(out.sThumbLX),int(out.sThumbLY),trackedMovement,actor.root[1]);
   }
  }
  applyVrPresenceInput(out);
  if(memcmp(&previous,&out,sizeof(out))||touchpad!=previousTouchpad){++packet;previous=out;previousTouchpad=touchpad;}
  state->dwPacketNumber=packet;return ERROR_SUCCESS;
 }
 const auto player=observeNativePlayer(scene.manager);
 // F8 releases the camera/movement overrides, not the controller's gameplay
 // route. Treating that comparison as Cinema converted left-stick motion to
 // menu D-pad navigation and swapped A/B back, making cover escape impossible.
 const bool retro=retroGameScene(scene,player.state)&&
  readRetroGame(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),playerIdentity(player),player.player,scene.kind==NativeScene::Cutscene,
   [](uintptr_t address,auto& value){return readField(address,value);}).valid();
 // The wheel creates its R hint during entry, just before the Strafe camera takes over.
 static uint64_t consumedWheelPrompt{};
 static NativeObjectIdentity wheelOwner{};
 const auto wheelHint=wheelPromptTick(),wheelNow=GetTickCount64();
 const auto owner=playerIdentity(player);
 const bool wheelContext=scene.kind==NativeScene::GameplayCandidate&&!scene.loading&&!scene.document&&
  !scene.nativeMovieOverlay&&!strcmp(scene.name,"CameraControlStrafe")&&player.rootValid&&
  std::string_view(player.state)==".?AVScript@Player@@";
 const bool suspended=(scene.kind==NativeScene::Paused||scene.kind==NativeScene::Unknown)&&!scene.loading&&!scene.mainMenu;
 if(!suspended&&(!wheelContext||wheelOwner!=owner))wheelOwner={};
 if(wheelContext&&wheelHint!=consumedWheelPrompt&&wheelNow>=wheelHint&&wheelNow-wheelHint<2000){
  wheelOwner=owner;consumedWheelPrompt=wheelHint;
 }
 const bool wheel=wheelContext&&wheelOwner.valid()&&wheelOwner==owner;
 const bool gameplay=scene.kind==NativeScene::GameplayCandidate&&!retro&&!wheel;
 const bool puzzle=wheel||(scene.puzzle&&scene.kind==NativeScene::Cutscene&&!scene.nativeMovieOverlay);
 const bool cinematicActions=!retro&&!scene.document&&!puzzle&&cinematicPlayerActions(scene,player);
 // Aim and cover transitions are caused by held controls themselves. Only
 // a routing/profile boundary may require a neutral handoff.
 const bool driving=gameplay&&boatDriver(player.state);
 const bool combat=gameplay&&combatInputState(player.body,player.state);
 const int nextContext=puzzle?16:retro?15:gameplay?(driving?12:player.body==BodyContext::Vehicle?11:combat?13:10):cinematicActions?14:int(scene.kind);
 const auto now=GetTickCount64();
 const bool journalPages=scene.document&&scene.documentPages&&!scene.documentText&&!scene.documentTransition&&
  player.rootValid&&std::string_view(player.state)==".?AVJournal@Player@@";
 const auto route=puzzle?InputRoute::Puzzle:retro?InputRoute::RetroGame:scene.document?(scene.documentText?InputRoute::DocumentText:journalPages?InputRoute::JournalPages:InputRoute::Document):gameplay?(driving?InputRoute::Boat:player.body==BodyContext::Vehicle?InputRoute::Vehicle:combat?InputRoute::Combat:InputRoute::Gameplay):cinematicActions?InputRoute::CinematicActions:InputRoute::Cinema;
 applyHandLayout(route,player.body);
 const bool firearm=bool(activeControllerWeapon(player));
 const bool groundRope=gameplay&&firstPersonActive()&&groundRopeAttached(player);
 // Read the owned, generation-checked empty-hand state. A failed firearm
 // lookup alone must not turn a weapon swap/loading frame into native ADS.
 const bool nativeHands=gameplay&&!groundRope&&nativeHandAction(player);
 const bool freeTrigger=gameplay&&!firearm&&!groundRope&&!attachedRope(player.state);
 const bool portrait=freeTrigger&&u4PortraitInteraction(player);
 const bool keycard=freeTrigger&&u4KeycardInteraction(player);
 const bool unarmedLT=freeTrigger&&(portrait||keycard||nativeHands)&&unarmedControllerHands(player);
 const bool ledgeAction=route==InputRoute::Gameplay&&std::string_view(player.state)==".?AVEdge@Player@@";
 PickContext pick{};
 const WORD pickButton=mapPickGrip(player,route,scene,groundRope,sample,options,owner,now,pick);
 const bool meleeHint=showMeleeHints&&route==InputRoute::Combat&&!nativeHands&&!groundRope&&!scene.loading&&
  !scene.nativeMovieOverlay&&player.rootValid&&groundMeleeHintState(player.state)&&sample.hands[0].tracked&&sample.hands[1].tracked;
 const bool swordDuel=meleeButtonRoute(route)&&!scene.document&&!scene.loading&&equippedDuelSaber(player);
 const auto duelPhase=swordDuelPhase(owner,swordDuel,suspended);
 const WORD promptedFace=publishControllerPromptContext(route,physical,now,attachedRope(player.state)||groundRope,ledgeAction,meleeHint,owner,route==InputRoute::Gameplay&&std::string_view(player.state)==".?AVScript@Player@@",swordDuel,swapHands);
 const bool cutscene=(route==InputRoute::Cinema||route==InputRoute::CinematicActions)&&scene.kind==NativeScene::Cutscene&&!scene.mainMenu&&!scene.loading&&!scene.document;
 const bool carryingHeavy=combat&&heavyWeaponState(player.state);
 auto mapped=mapper.update(sample,route,options,now,firearm,attachedRope(player.state),groundRope,unarmedLT,nativeHands,owner,ledgeAction,promptedFace,cutscene,carryingHeavy,duelPhase,(keycard||portrait)&&unarmedLT);auto xr=mapped.pad;const bool valid=mapped.valid;
 static bool wheelActionArmed{},wheelActionHeld{};
 const int vertical=std::abs(int(xr.sThumbLY));
 if(!wheel||!valid||!mapped.axesReady[0]){
  wheelActionArmed=false;wheelActionHeld=false;
 }else if(vertical<9000){
  wheelActionArmed=true;wheelActionHeld=false;
 }else if(wheelActionArmed&&vertical>21000&&vertical>std::abs(int(xr.sThumbLX))){
  wheelActionHeld=true;wheelActionArmed=false;
 }
 if(wheelActionHeld)xr.wButtons|=XINPUT_GAMEPAD_X;
 if(wheel){xr.sThumbLY=0;xr.wButtons&=~XINPUT_GAMEPAD_RIGHT_THUMB;}
 const auto shoulder=shoulders.update(sample,mapped,playerInputIdentity(player,firstPersonRecenterSerial()),
  gameplay&&firstPersonActive()&&!nativeHands&&!groundRope&&shoulderGrabContext(player.state),now,alphaSettings().manualReload,swapHands,true);
 if(shoulder.consumed[1]){
  mapper.consumeGripInteraction();
  if(!mapped.contextInteract)xr.wButtons&=~XINPUT_GAMEPAD_Y;
 }
 if(shoulder.pressed&2u){hands::requestHaptic(weaponHand(),.3f,35);logf("ALPHA weapon shoulder grab: draw/holster requested; reload/melee reserved until grip release");}
 const auto& cockingRight=sample.hands[1];
 const bool physicalRightGrip=cockingRight.profile==hands::Profile::Index?cockingRight.squeezeForce>=options.indexForce*.65f:cockingRight.squeeze>=options.gripPress*.65f;
 const bool shoulderDrawHeld=cockingShoulder.update(playerInputIdentity(player,firstPersonRecenterSerial()),sample.session,sample.bindingsEpoch,
  gameplay&&firstPersonActive()&&sample.focused&&sample.headTracked&&cockingRight.tracked&&sample.tick&&now>=sample.tick&&now-sample.tick<=100,
  physicalRightGrip,(shoulder.pressed&2u)&&shoulderWeaponAction(controllerWeaponStartup(player))==ShoulderWeaponAction::Draw);
 manualReloadControls(player,sample,gameplay&&!nativeHands&&!groundRope&&valid,mapped.grips[0],bool(shoulder.pressed&1u),now);
 const auto cocking=manualCockingControls(player,sample,gameplay&&!groundRope&&valid,mapped.grips[1]||shoulderDrawHeld,shoulder.consumed[1]||shoulderDrawHeld,now,mapped.grips[0]);
 const auto heldWeapon=activeControllerWeapon(player);
 const bool ropeBlocked=weaponRopeInput.update(gameplay&&firstPersonActive()&&!cinemaGame()&&!alphaFlatTestEnabled()&&
  !nativeHands&&!groundRope&&!attachedRope(player.state),
  heldWeapon&&controllerWeaponStartup(player).equipped()&&controllerWeaponHandAttached(player,heldWeapon),
  playerIdentity(player),sample,options,now);
 if(cocking.suppressGrip){mapper.consumeGripInteraction();if(!mapped.contextInteract)xr.wButtons&=~XINPUT_GAMEPAD_Y;}
 if(cocking.interact&&!carryingHeavy)xr.wButtons|=XINPUT_GAMEPAD_Y;
 // Physical ducking depends on the HMD, not on a controller remaining visible.
 freeCoverControls(player,sample,xr,gameplay&&!nativeHands);
 const bool ropeControls=gameplay&&ropeActionReady.load()&&attachedRope(player.state)&&firstPersonActive();
 {std::lock_guard lock(ropeSwingMutex);
  ropeSwingInput.update(ropeControls,player.state,player.handle,player.generation,sample,mapped,options,xr,now);
  ropePullInput.update(groundRope,player.handle,player.generation,sample,mapped);
 }
 const bool vehicle=route==InputRoute::Boat||route==InputRoute::Vehicle;
 const auto clickContext=vehicle?GameplayClickContext::Vehicle:player.body==BodyContext::Swimming?GameplayClickContext::Swimming:GameplayClickContext::OnFoot;
 const auto click=clicks.update(gameplay&&!scene.document&&valid,mapped.handsReady[0],mapped.handsReady[1],sample.hands[0].click,sample.hands[1].click,clickContext,now);
 virtualTouchpadUntil.store(click.journal?now+100:0,std::memory_order_relaxed);
 if(click.nativeLeft)xr.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;
 static bool previousSwimClick{};static unsigned swimClickReports{};
 if(click.nativeLeft!=previousSwimClick&&swimClickReports<32){++swimClickReports;
  logf("ALPHA swim L3 held=%d journal=%d state=%s; original native left-stick click, Quest/Index",click.nativeLeft,click.journal,player.state);
 }
 previousSwimClick=click.nativeLeft;
 const bool grenadeHeld=grenadeControls(player,playerInputIdentity(player,firstPersonRecenterSerial()),sample.session,sample.bindingsEpoch,
  gameplay&&!scene.document&&valid&&combat&&sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100,
  mapped.handsReady[1],sample.hands[0].click,sample.hands[1].click,now);
 if(grenadeControlReady()?grenadeHeld:(click.grenade&&combat))xr.wButtons|=XINPUT_GAMEPAD_RIGHT_SHOULDER;
 queueWeaponChoice(player,sample,gameplay,mapped.nextWeapon,(shoulder.pressed&2u)!=0,now,shoulder.hip);
 const bool supportAim=combat&&firearm&&twoHandAim(player,physical);
 if(combat){
  // With a firearm only acquired support requests aim. Empty hands retain
  // original LT interactions; physical LT's independent rope LB stays intact.
  // This bolt rifle's native firing path needs aim even with a free offhand.
  // Request native aim from the shooting trigger without acquiring support
  // or changing which hand drives the weapon. Full-screen scope stays disabled.
  const bool rifleFireAim=firearm&&xr.bRightTrigger>0&&(heavyWeaponState(player.state)||manualBoltRifle(activeControllerWeapon(player)));
  xr.bLeftTrigger=combatLeftTrigger(mapped,firearm,supportAim||rifleFireAim);
 }
 applyFingerControls(player,mapped,xr,gameplay,combat,gameplay&&!groundRope&&firstPersonActive()&&alphaSettings().armIK);
 // Left-hand cosmetic fingers may consume the legacy Y+LT mark chord,
 // but cannot consume a focus action originating on the RIGHT stick.
 if(mapped.focusDown)xr.wButtons|=XINPUT_GAMEPAD_LEFT_THUMB;
 if(boatClick.update(driving&&mapped.handsReady[1],sample.hands[1].click,sample.hands[0].click))toggleBoatView();
 if(driving)xr.wButtons&=~XINPUT_GAMEPAD_RIGHT_THUMB;
 // The right trigger belongs to the laser in cinema. Native A/B and left
 // stick navigation stay available as a fallback; never also send RT.
 if(route==InputRoute::Cinema&&alphaSettings().menuPointer)xr.bRightTrigger=0;
 if(nextContext!=context||sample.session!=lastSession||sample.bindingsEpoch!=lastEpoch){context=nextContext;lastSession=sample.session;lastEpoch=sample.bindingsEpoch;centerSince=0;centered=false;
  logf("ALPHA controller route=%d combat=%d cinematicActions=%d state=%s; left lower=interact plus melee in combat/QTE; B=jump/A A=evade/B; left upper=QTE-X or gameplay hints; menus native",nextContext,combat,cinematicActions,player.state);
  if(retro)logf("ALPHA TV minigame input active: verified live CrashBandicoot; left stick=D-pad including diagonals, no modifier; right B=jump, left upper=spin; gameplay motor/weapon/rope inputs excluded");
  if(wheel)logf("ALPHA wheel puzzle: native sticks; left stick up/down -> native X");
  else if(puzzle)logf("ALPHA light puzzle: verified camera-obj-libra rear view; native sticks/triggers, QTE face order; no VR turn, crouch, roomscale or weapon gestures");
 }
 updateRecenter(!puzzle,mapped,xr);
 const bool meleeReady=!manualCockingReserved(player)&&!manualReloadReserved(player)&&!nativeHands&&!groundRope&&((gameplay&&combat)||cinematicActions)&&mapped.meleeArmed&&!shoulder.consumed[1]&&!mapped.dpadLayer&&!(xr.wButtons&XINPUT_GAMEPAD_START)&&
  !sample.hands[0].click&&!sample.hands[1].click;
 // Use physical RT too: a focus/gesture gate must not turn a held firing
 // intent into melee. A real gamepad shot has the same priority.
 const bool firePriority=firearm&&(sample.hands[1].trigger>=.1f||state->Gamepad.bRightTrigger>25);
 const auto strike=swing.update(sample,playerInputIdentity(player,firstPersonRecenterSerial()),meleeReady,now,firePriority);
 updatePhysicalMeleePose(player,physical,gameplay&&!swordDuel&&!nativeHands&&!cinematicActions&&!scene.document&&!groundRope&&
  firstPersonActive()&&alphaSettings().armIK&&!(xr.wButtons&XINPUT_GAMEPAD_START)&&!nativeStrugglePromptActive(now),strike.fired!=0,now);
 if(strike.down){
  if(firearm){
   mapper.consumeGripInteraction();
   if(!mapped.contextInteract)xr.wButtons&=~XINPUT_GAMEPAD_Y;
  }
  // No change to aim or the visual support latch. The native game decides
  // whether the requested attack can run (range/reload/state restrictions).
  xr.wButtons|=XINPUT_GAMEPAD_X;
 }
 static WORD previousDuelButtons{};
 const WORD duelButtons=swordDuel?xr.wButtons&(XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_B):0;
 if(swordDuel&&((duelButtons&~previousDuelButtons)||strike.fired))
  logf("ALPHA duel input phase=%u leftLower=%d leftUpper=%d rightLower=%d gesture=%u native=%04x state=%s",
   unsigned(duelPhase),sample.hands[0].lower,sample.hands[0].upper,sample.hands[1].lower,unsigned(strike.fired),duelButtons,player.state);
 previousDuelButtons=duelButtons;
 for(unsigned h=0;h<2;++h)if(strike.fired&(1u<<h)){
  hands::requestHaptic(swapHands?1-h:h,.45f,45);const auto& v=sample.hands[h].velocity;
  logf("ALPHA physical melee hand=%u speed=%.3f m/s state=%s armedWeapon=%d; both grips, native X pulse, Circle2m/s",h,std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z),player.state,bool(activeControllerWeapon(player)));
 }
 static WORD previousQteButtons{};static unsigned qteReports{};static bool wasCinematicActions{};
 if(cinematicActions&&!wasCinematicActions)qteReports=0;
 wasCinematicActions=cinematicActions;
 const WORD qteButtons=cinematicActions?xr.wButtons&(XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B|XINPUT_GAMEPAD_X):0;
 if(qteButtons!=previousQteButtons&&qteReports<96){++qteReports;
  logf("ALPHA cinematic action buttons native=%04x Xleft=%d Yleft=%d Aright=%d Bright=%d handReady=%d/%d state=%s; native edges, no auto-repeat",
   qteButtons,sample.hands[0].lower,sample.hands[0].upper,sample.hands[1].lower,sample.hands[1].upper,mapped.handsReady[0],mapped.handsReady[1],player.state);
 }
 previousQteButtons=qteButtons;
 auto& out=state->Gamepad;const bool realMove=std::hypot(float(out.sThumbLX),float(out.sThumbLY))>7000;
 if(!realMove){out.sThumbLX=xr.sThumbLX;out.sThumbLY=xr.sThumbLY;}
 if(std::abs(out.sThumbRX)<7000&&std::abs(out.sThumbRY)<7000){out.sThumbRX=xr.sThumbRX;out.sThumbRY=xr.sThumbRY;}
 out.wButtons|=xr.wButtons|pickButton;out.bLeftTrigger=std::max(out.bLeftTrigger,xr.bLeftTrigger);out.bRightTrigger=std::max(out.bRightTrigger,xr.bRightTrigger);
 if(cocking.suppressLeft)out.wButtons&=~XINPUT_GAMEPAD_LEFT_SHOULDER;
 // Apply after the physical/VR merge so no LB alias can restore the rope.
 WeaponRopeInput::filter(out,ropeBlocked);
 out.bLeftTrigger=cocking.leftTrigger(out.bLeftTrigger,supportAim?xr.bLeftTrigger:0);
 if(gameplay&&(cocking.suppressFire||manualCockingNeedsChamber(player)))out.bRightTrigger=0;
 {std::lock_guard lock(boatInputMutex);
  boatInput=driving?BoatInput{player.handle,player.generation,now,sample.session,sample.bindingsEpoch,out.bRightTrigger/255.f,out.bLeftTrigger/255.f}:BoatInput{};
 }
 firstPersonCoverCornerControls(player,sample,out,gameplay&&valid&&mapped.axesReady[0]&&mapped.handsReady[1]&&!realMove);
 // Also cover a real gamepad/stale controller sample at this merge boundary.
 // The authored reach owns translation; deliberate LT and cancel stay intact.
 const bool inspecting=gameplay&&nativeHands&&firstPersonActive()&&out.bLeftTrigger>0&&player.rootValid&&!scene.document&&!scene.nativeMovieOverlay&&
  !strcmp(scene.name,"CameraControlZoom")&&std::string_view(player.state)==".?AVGunMove@Player@@"&&
  portrait;
 const bool journal=scene.document&&scene.journal&&documentInputRoute(route);
 const SHORT journalX=journal&&!scene.documentTransition&&!scene.documentText?out.sThumbRX:0;
 const SHORT journalY=journal&&!scene.documentTransition&&!scene.documentText?out.sThumbRY:0;
 if(journal)out.sThumbRX=out.sThumbRY=0; // Horizontal selection belongs to the journal.
 if(gameplay&&nativeHands&&firstPersonActive())out.sThumbLX=out.sThumbLY=out.sThumbRX=out.sThumbRY=0;
 const SHORT documentPageX=out.sThumbLX;
 if(gameplay&&valid){firstPersonMovement(sample,out,realMove,&player);if(!mapped.axesReady[0]&&!realMove)out.sThumbLX=out.sThumbLY=0;}
 else if(gameplay){out.sThumbRX=out.sThumbRY=0;} // no authored look rotation in FP
 // JournalController consumes raw LX as page turning, not locomotion. Keep
 // its page animation/limits authoritative. Inspection and text keep their
 // separate axis restrictions; pause/loading cannot inherit page input.
 if(inspecting)out.sThumbRX=out.sThumbRY=0;
 portraitInspectionTick.store(inspecting&&valid&&sample.focused&&sample.headTracked?sample.tick:0,std::memory_order_relaxed);
 finishDocumentAxes(out,route,documentPageX,xr.sThumbLY,journalX,journalY);
 static bool lastGroundRope{},lastPull{};static uint64_t pullReport{};
 if(groundRope!=lastGroundRope||mapped.ropePull!=lastPull||(groundRope&&now-pullReport>5000)){
  lastGroundRope=groundRope;lastPull=mapped.ropePull;pullReport=now;
  logf("ALPHA ground rope pull context=%d held=%d grips=%d/%d stick=(%.3f %.3f) nativeLB=%d state=%s; native attachment, no synthetic jump",
   groundRope,mapped.ropePull,mapped.grips[0],mapped.grips[1],out.sThumbLX/32767.f,out.sThumbLY/32767.f,bool(out.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),player.state);
 }
 const bool manualClimb=applyCommunityTraversal(player,scene,physical,out,gameplay&&valid&&!nativeHands&&!mapped.dpadLayer,groundRope,options);
 publishSwimButtons(player,sample,out,gameplay&&valid);
 if(!manualClimb&&gameplay&&valid&&firstPersonPullUpButton(player))out.wButtons|=XINPUT_GAMEPAD_A;
 static bool previousFocusDown{};static unsigned focusReports{};
 if(mapped.focusDown!=previousFocusDown&&focusReports<48){++focusReports;
  logf("ALPHA focus stick down held=%d nativeL3=%d route=%u state=%s; C/look/mark, journal remains left click",
   mapped.focusDown,bool(out.wButtons&XINPUT_GAMEPAD_LEFT_THUMB),unsigned(route),player.state);
 }
 previousFocusDown=mapped.focusDown;
 static bool previousUnarmedTrigger{},previousNativeHands{};static unsigned unarmedTriggerReports{};
 const bool unarmedTrigger=mapped.unarmedTrigger&&xr.bLeftTrigger>0;
 if((unarmedTrigger!=previousUnarmedTrigger||nativeHands!=previousNativeHands)&&unarmedTriggerReports<48){++unarmedTriggerReports;
  logf("ALPHA unarmed physical LT held=%d nativeLT=%u state=%s nativeHands=%d portrait=%d keycard=%d",
   unarmedTrigger,unsigned(out.bLeftTrigger),player.state,nativeHands,portrait,keycard);
 }
 previousUnarmedTrigger=unarmedTrigger;previousNativeHands=nativeHands;
 static bool lastJumpButton{};static unsigned jumpReports{};
 const bool manualJump=gameplay&&sample.hands[1].tracked&&sample.hands[1].upper;
 if(manualJump&&!lastJumpButton&&jumpReports<32){++jumpReports;
  logf("ALPHA manual jump n=%u state=%s mapped=%d native=%d handReady=%d grip=%.3f; independent B release gate",
   jumpReports,player.state,bool(xr.wButtons&XINPUT_GAMEPAD_A),bool(out.wButtons&XINPUT_GAMEPAD_A),mapped.handsReady[1],sample.hands[1].squeeze);
 }
 lastJumpButton=manualJump;
 applyVrPresenceInput(out);
 static bool previousPickDown{};
 const bool pickDown=(out.wButtons&pickButton)!=0;
 if(pickDown!=previousPickDown){
  previousPickDown=pickDown;
  logf("ALPHA climbing pick pad X=%d state=%s planted=%d",pickDown,player.state,pick.phase==PickPhase::None?-1:pick.planted);
 }
 if(memcmp(&previous,&out,sizeof(out))||previousTouchpad!=click.journal){++packet;previous=out;previousTouchpad=click.journal;}state->dwPacketNumber=packet;return ERROR_SUCCESS;
}
void aimRay(safetyhook::Context& c){
 if(!alphaSettings().independentAim||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return;
 const auto s=observeNativePlayer();uintptr_t owner{};if(!s.player||!readField(c.rbp+0x108,owner)||owner!=s.player)return;
 circlevr::Pose hand;
 if(lostLegacy()){
  if(s.aim!=c.rbp||(!nativeControllerMuzzle(hand)&&!(activeControllerWeapon(s)&&lostLegacyHand(s,weaponHand(s.body),true,hand))))return;
 }else if(!nativeControllerMuzzle(hand))return;
 // c31536 follows the native reticle-direction query. RSP+20 is its world
 // direction; RBX is the origin argument. Keep native aim/occlusion consumers.
 alignas(32) static thread_local std::array<unsigned char,0x50> privateOrigin;
 if(!readMemory(c.rbx,privateOrigin.data(),privateOrigin.size()))return;
 auto forward=circlevr::rotate(hand.orientation,{0,0,1});float direction[4]{forward.x,forward.y,forward.z,0};
 memcpy(privateOrigin.data(),&hand.position,12);c.rbx=reinterpret_cast<uintptr_t>(privateOrigin.data());
 memcpy(reinterpret_cast<void*>(c.rsp+0x20),direction,sizeof(direction));
 static std::atomic<uint64_t> count{};if(++count==1)logf("ALPHA controller locator reticle uses native tracked barrel; origin and direction coherent");
}
}
NativeObjectIdentity holsteringWeaponForPlayer(const NativePlayerSample& p){
 std::lock_guard lock(weaponCycleMutex);
 const auto now=GetTickCount64();
 if(!weaponCycle.pending||!weaponCycle.owner.matches(p.handle,p.generation)||
    now<weaponCycle.tick||now-weaponCycle.tick>1800)return {};
 return weaponCycle.delivery.holsterWeapon;
}
bool processControllerWeaponChoice(const NativePlayerSample& p){
 // Native Draw may drain its action queue by calling WeaponControl::Update
 // recursively. Original code must still run, but never issue another mod
 // draw/aim/hand-switch from that nested call.
 static thread_local bool delivering{};
 if(delivering)return true;
 if(alphaFlatTestEnabled()||vrInputSuspended()||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return false;
 WeaponCycleRequest request;{std::lock_guard lock(weaponCycleMutex);request=weaponCycle;}
 if(!request.pending||!request.owner.matches(p.handle,p.generation))return false;
 const bool holster=request.delivery.holstering();
 const bool fast=!holster&&(!request.shoulder||request.target==1||selectedWeaponSlot(p)==1)&&fastWeaponSwitchEligible(p);
 if(holster?!shoulderHolsterReady:(!nativeWeaponDrawReady||(!lostLegacy()&&!fast&&!freeCoverCrouchOwned(p))))return false;
 // Holstering is delivered by the owned controller update in standing,
 // aiming, cover and crouch alike. Never carry it into contact traversal.
 if((request.shoulder||lostLegacy())&&(!shoulderGrabContext(p.state)||nativeHandAction(p))){
  std::lock_guard lock(weaponCycleMutex);
  if(weaponCycle.owner==request.owner&&weaponCycle.tick==request.tick&&weaponCycle.delivery.holsterWeapon==request.delivery.holsterWeapon)weaponCycle.pending=false;
  return false;
 }
 const auto input=hands::latest();const auto now=GetTickCount64();
 if(!input.focused||!input.hands[weaponHand()].tracked||input.session!=request.session||input.bindingsEpoch!=request.epoch||
    !input.tick||now<input.tick||now-input.tick>100)return false;
 const auto loadout=controllerWeaponStartup(p);const int current=selectedWeaponSlot(p);
 {std::lock_guard lock(weaponCycleMutex);
  if(!weaponCycle.pending||weaponCycle.owner!=request.owner||weaponCycle.tick!=request.tick||weaponCycle.target!=request.target||weaponCycle.delivery.holsterWeapon!=request.delivery.holsterWeapon)return false;
  const auto step=weaponCycle.delivery.step(request.tick,now,request.target,current,loadout);
  if(step==WeaponChoiceStep::Complete||step==WeaponChoiceStep::Expired){
   weaponCycle.pending=false;
   logf("ALPHA controller weapon %s %s target=%d current=%d mode=%u accepted=%d; native state acknowledgement",
    holster?"holster":"draw",step==WeaponChoiceStep::Complete?"acknowledged":"expired",request.target,current,loadout.mode,weaponCycle.delivery.accepted);
   return false;
  }
  if(step!=WeaponChoiceStep::Dispatch)return false;
  weaponCycle.delivery.lastAttempt=now;weaponCycle.sent=true;
 }
 // Never call the native method while holding the input ticket mutex. Native
 // inventory/profile/action restrictions are retained; no slot/mode writes.
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 delivering=true;
 const bool accepted=fast?dispatchFastWeaponSwitch(p,request.target):holster?
  reinterpret_cast<bool(*)(uintptr_t,int,bool,bool,bool)>(base+gameRva(0x1017700,0x10a28a0))(p.weapon,-1,false,false,false):
  reinterpret_cast<bool(*)(uintptr_t,int,bool)>(base+gameRva(0x1016a70,0x10a1c10))(p.weapon,request.target,true);
 delivering=false;
 {std::lock_guard lock(weaponCycleMutex);
  if(weaponCycle.pending&&weaponCycle.owner==request.owner&&weaponCycle.tick==request.tick&&weaponCycle.target==request.target&&weaponCycle.delivery.holsterWeapon==request.delivery.holsterWeapon)
   weaponCycle.delivery.accepted=accepted;
 }
 logf("ALPHA controller weapon %s dispatch target=%d current=%d mode=%u accepted=%d source=%s; native action, stance retained",
  holster?"holster":"draw",request.target,current,loadout.mode,accepted,request.shoulder?"weapon-shoulder":"turn-stick-up");
 return true;
}
bool firstPersonRopeSwingActive(const NativePlayerSample& p){
 if(alphaFlatTestEnabled()||!alphaSettings().firstPerson||!ropeActionReady.load()||!attachedRope(p.state))return false;
 const auto sample=hands::latest();const auto now=GetTickCount64();
 const auto frame=motionFrame(sample,now);
 if(frame.climbingRope&&frame.owner==playerInputIdentity(p,firstPersonRecenterSerial()))return false;
 std::lock_guard lock(ropeSwingMutex);
 return ropeSwingInput.active(p.handle,p.generation,sample,now);
}
bool firstPersonRopePullActive(const NativePlayerSample& p){
 if(alphaFlatTestEnabled()||!alphaSettings().firstPerson||!groundRopeAttached(p))return false;
 const auto sample=hands::latest();const auto now=GetTickCount64();
 std::lock_guard lock(ropeSwingMutex);
 return ropePullInput.active(p.handle,p.generation,sample,now);
}
void installAlphaInput(){
 if(cinemaGame())return; // Native gamepad/keyboard input, no VR remapping.
 installFreeCover();
 if(!alphaEnabled()||flatGameplayProbeEnabled())return;static std::once_flag once;
 installCombatControl();
 installInteractionView();
 std::call_once(once,[]{
  if(lostLegacy()&&!alphaSettings().forcedCover){
   const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
   const unsigned char entry[]{0xc5,0xfa,0x10,0x05,0x40,0x1b,0xd0,0x04};
   const unsigned char call[]{0xe8,0x64,0x42,0xfb,0x00,0x84,0xc0};
   unsigned char actual[sizeof(entry)]{};
   if(readMemory(base+0x1e39d50,actual,sizeof(entry))&&!memcmp(actual,entry,sizeof(entry))&&
      readMemory(base+0xe85ae7,actual,sizeof(call))&&!memcmp(actual,call,sizeof(call))){
    weaponActionQuery=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+0x1e39d50),reinterpret_cast<void*>(queryWeaponAction),safetyhook::InlineHook::StartDisabled));
    if(*weaponActionQuery)(void)weaponActionQuery->enable();
   }
  }
  grass::install();
  installSwimControl();
  installRopeAction();
  installBoatActions();
  installTurretControl();
  installGrenadeControl();
  installWeaponCycle();
  if(alphaFlatTestEnabled()){
   const bool raw=patchImport(0x2492a88,L"user32.dll","GetRawInputData",(void*)rawInput,(void**)&originalRaw);
   const bool cursor=patchImport(0x24929c0,L"user32.dll","GetCursorPos",(void*)cursorPosition,(void**)&originalCursor);
   const bool warp=patchImport(0x2492ab8,L"user32.dll","SetCursorPos",(void*)setCursorPosition,(void**)&originalSetCursor);
   const bool pad=patchImport(0x2492d60,L"XINPUT1_4.dll","XInputGetState",(void*)getState,(void**)&originalState);
   const bool keys=patchImport(0x24929c8,L"user32.dll","GetKeyboardState",(void*)keyboardState,(void**)&originalKeyboard);
   logf("ALPHA flat look input raw=%d cursor=%d warp=%d gamepad=%d climbKeys=%d; independent view, native buttons/cursor retained",raw,cursor,warp,pad,keys);return;
  }
  const bool keys=(alphaSettings().controllers||alphaSettings().blockMouse||alphaSettings().menuPointer)&&
   patchImport(0x24929c8,L"user32.dll","GetKeyboardState",(void*)keyboardState,(void**)&originalKeyboard);
  if(lostLegacy()&&alphaSettings().blockMouse){
   const bool messages=patchImport(0x24929d0,L"user32.dll","DispatchMessageA",(void*)dispatchGameMessage,(void**)&originalDispatch);
   logf("TLL gameplay mouse window messages gated=%d",messages);
  }
  if(alphaSettings().blockMouse||alphaSettings().menuPointer){const bool raw=patchImport(0x2492a88,L"user32.dll","GetRawInputData",(void*)rawInput,(void**)&originalRaw);
   const bool cursor=patchImport(0x24929c0,L"user32.dll","GetCursorPos",(void*)cursorPosition,(void**)&originalCursor);
   const bool warp=patchImport(0x2492ab8,L"user32.dll","SetCursorPos",(void*)setCursorPosition,(void**)&originalSetCursor);
   const bool clip=patchImport(0x24929a0,L"user32.dll","ClipCursor",(void*)clipCursor,(void**)&originalClipCursor);
   menuInputReady(cursor&&warp&&clip&&keys);
   logf("ALPHA mouse gate raw=%d cursor=%d warp=%d clip=%d keys=%d; menu pointer adapter=%d (unvalidated)",raw,cursor,warp,clip,keys,cursor&&warp&&clip&&keys);}
  if(alphaSettings().controllers){
   installNativeTouchpad();if(lostLegacy())installLegacyJournal();else installSwordDuelEvents();
   // Install discovery and haptics first; GetState activates only afterwards.
   const bool cap=patchImport(0x2492d68,L"XINPUT1_4.dll","XInputGetCapabilities",(void*)capabilities,(void**)&originalCaps);
   const bool rum=patchImport(0x2492d58,L"XINPUT1_4.dll","XInputSetState",(void*)rumble,(void**)&originalRumble);
   const bool state=cap&&patchImport(0x2492d60,L"XINPUT1_4.dll","XInputGetState",(void*)getState,(void**)&originalState);
   inputInstalled=state;logf("ALPHA native input state=%d caps=%d haptic=%d; collision-resolved roomscale adapter",state,cap,rum);
  }
  if(alphaSettings().independentAim){unsigned char bytes[6]{};auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
   constexpr unsigned char expected[]{0xc5,0xf8,0x10,0x7c,0x24,0x20};
   const auto site=base+gameRva(0xc31536,0xcb1b98);
   if(readMemory(site,bytes,sizeof(bytes))&&!memcmp(bytes,expected,sizeof(bytes))){
    auto hook=new safetyhook::MidHook(safetyhook::create_mid((void*)site,aimRay));logf("ALPHA controller aim hook=%d; native collision/hit path retained",bool(*hook));
   }else logf("ALPHA controller aim refused: signature mismatch");
  }
 });
}
}

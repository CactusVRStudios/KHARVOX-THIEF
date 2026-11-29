#include "manual_reload.hpp"
#include "manual_cocking.hpp"
#include "finger_gesture.hpp"
#include "native_hand_action.hpp"
#include "held_torch.hpp"
#include "combat_control.hpp"
#include "first_person.hpp"
#include "finger_pose_policy.hpp"
#include "arm_ik.hpp"
#include <mutex>

namespace thief {namespace {
std::mutex mutex;FingerGestureSample current;
std::array<ProceduralFingerPose,2> policy;
uint64_t session{},epoch{};NativeObjectIdentity owner;
std::array<bool,2> freeFingerHands(const NativePlayerSample& p,const circle::motor::hands::Snapshot& input){
 if(!proceduralFingerContext(p.body,p.state)||nativeHandOwnsPose(p))return {};
 const auto torch=leftHandTorch(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),p.player,playerIdentity(p),
  [](uintptr_t address,auto& value){return readField(address,value);},lostLegacy());
 if(unarmedControllerHands(p))return {!torch.valid(),true};
 const auto weapon=activeControllerWeapon(p);uint32_t mode{},side{};
 // A confirmed right-hand firearm leaves only its unattached support hand
 // free. Failed/stale weapon lookups and pickup/holster transitions do not.
 // Use the grab intent as well as solved IK: a provisional or temporarily
 // missed support solve must never turn an attached hand into a gesture.
 if(weapon&&readField(p.weapon+0x134,mode)&&(mode==2||mode==3||mode==4)&&
    readField(p.weapon+gameRva(0x384,0x444),side)&&side==weaponHand(p.body)&&controllerWeaponPrimaryAttached(p,weapon)&&!twoHandAim(p,input))return side?std::array<bool,2>{!torch.valid(),false}:std::array<bool,2>{false,true};
 return {};
}
}
bool unarmedFingerGesture(const NativePlayerSample& p){
 return proceduralFingerContext(p.body,p.state)&&!nativeHandOwnsPose(p)&&unarmedControllerHands(p);
}
std::array<bool,2> updateFingerGesture(const NativePlayerSample& p,const circle::motor::hands::Snapshot& input,
 const std::array<bool,2>& ready,bool eligible,uint64_t now){
 std::lock_guard lock(mutex);std::array<bool,2> reserved{};
 if(vrInputSuspended()&&owner==playerIdentity(p))return reserved;
 const bool fresh=input.focused&&input.tick&&now>=input.tick&&now-input.tick<=100;
 if(!fresh||input.session!=session||input.bindingsEpoch!=epoch||owner!=playerIdentity(p)){
  policy={};session=input.session;epoch=input.bindingsEpoch;owner=playerIdentity(p);
 }
 current={};current.owner=playerIdentity(p);current.tick=now;current.session=session;current.bindingsEpoch=epoch;
 if(!fresh)return reserved;
 const bool freeHands=eligible&&proceduralFingerContext(p.body,p.state)&&!nativeHandOwnsPose(p);
 auto available=freeFingerHands(p,input);
  if(manualReloadReserved(p)||manualCockingReserved(p))available[supportHand()]=false;
 for(unsigned h=0;h<2;++h){const auto& hand=input.hands[h];
  const auto result=policy[h].update(freeHands,available[h],ready[h],hand.tracked,
   hand.lower||hand.upper||hand.click||hand.menu,hand.thumbRest,hand.squeeze,hand.trigger);
  current.active[h]=result.active;current.curl[h]=result.curl;current.extension[h]=result.extension;
  reserved[h]=result.reserved;
 }
 return reserved;
}
FingerGestureSample fingerGesture(const NativePlayerSample& p){
 std::lock_guard lock(mutex);auto copy=current;const auto now=GetTickCount64();
 if(!p.player||!proceduralFingerContext(p.body,p.state)||nativeHandOwnsPose(p)||!copy.owner.matches(p.handle,p.generation)||!copy.tick||now<copy.tick||(!vrInputSuspended()&&now-copy.tick>100))return {};
 const auto input=hands::visualLatest();
 if(!input.focused||!input.tick||now<input.tick||now-input.tick>100||input.session!=session||input.bindingsEpoch!=epoch)return {};
 // Ownership can change after the input poll but before the native upload.
 const auto available=freeFingerHands(p,input);
 for(unsigned h=0;h<2;++h)copy.active[h]=copy.active[h]&&input.hands[h].tracked&&available[h];
 if(manualReloadReserved(p)){copy.active[supportHand()]=manualReloadCarrying(p)&&input.hands[supportHand()].tracked;copy.curl[supportHand()]=manualReloadGripCurl(p);copy.extension[supportHand()]=0;}
  if(manualCockingReserved(p)){copy.active[supportHand()]=manualCockingHeld(p)&&input.hands[supportHand()].tracked;copy.curl[supportHand()]=.7f;copy.extension[supportHand()]=0;}
 return copy;
}
}

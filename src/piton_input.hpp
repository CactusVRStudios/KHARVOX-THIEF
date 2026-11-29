#pragma once
#include "motion_mapping.hpp"
#include "gameplay_observer.hpp"
#include "traversal_view.hpp"

namespace thief {
inline constexpr uint32_t usePitonAction=0xb1424410;

inline bool pitonTraversal(const NativePlayerSample& p){
 return p.rootValid&&(p.body==BodyContext::Climbing||airborneCameraState(p.state)||
  std::string_view(p.state)==".?AVWallShimmy@Player@@");
}

enum class PickPhase { None, Takeoff, Traversal };
struct PickContext {
 PickPhase phase{};
 int planted{};
};

inline PickPhase pickPhase(const NativePlayerSample& p,bool prepareTakeoff){
 if(pitonTraversal(p))return PickPhase::Traversal;
 if(prepareTakeoff&&p.rootValid&&std::string_view(p.state)==".?AVMove@Player@@")return PickPhase::Takeoff;
 return PickPhase::None;
}

template<class Read> PickContext readPickContext(const NativePlayerSample& p,PickPhase phase,uintptr_t base,Read read,bool legacy=false){
 // PitonController exists before pickup as well. Its total at +0x10 counts
 // owned picks, including one already planted by the current climb.
 uintptr_t controller{},vt{},owner{};int total{},planted{};
 if(phase!=PickPhase::None&&p.player&&read(p.player+(legacy?0x1fc0:0x1d60),controller)&&controller&&read(controller,vt)&&
  vt==base+(legacy?0x2a34280:0x28e6d70)&&read(controller+8,owner)&&owner==p.player&&
  read(controller+0x10,total)&&total>0&&read(controller+0x14,planted)&&planted>=0&&planted<=total&&
  resolveNativeIdentity(playerIdentity(p),read)==p.player)return {phase,planted};
 return {};
}

class PitonGrip {
 NativeObjectIdentity owner{};
 uint64_t session{},epoch{},sampleTick{},takeoffAt{};
 int lastPlanted{};
 float releaseThreshold{};
 bool armed{},reserved{},request{},airborneOrClimbing{};
 void observePlacement(int planted){
  if(planted>lastPlanted)request=false;
  lastPlanted=planted;
 }
public:
 // Consume the left grip before shoulder pickup and ordinary grip mapping.
 // Arming depends only on grip release, even when a stick is already tilted.
 void update(hands::Snapshot& s,const MotionMappingOptions& o,NativeObjectIdentity actor,
             bool gameplay,PickContext context,uint64_t now){
  auto& hand=s.hands[0];
  const bool index=hand.profile==hands::Profile::Index;
  const float squeeze=index?hand.squeezeForce:hand.squeeze,threshold=index?o.indexForce:o.gripPress;
  if(owner!=actor||session!=s.session||epoch!=s.bindingsEpoch){
   *this={};owner=actor;session=s.session;epoch=s.bindingsEpoch;
  }
  if(!gameplay||!actor.valid()||!s.focused||!hand.tracked||!s.tick||now<s.tick||now-s.tick>100||!std::isfinite(squeeze)){
   sampleTick=0;armed=reserved=request=airborneOrClimbing=false;return;
  }
  sampleTick=s.tick;
  releaseThreshold=threshold*.65f;
  if(takeoffAt&&now-takeoffAt>250)request=false;
  if(context.phase==PickPhase::None||(airborneOrClimbing&&context.phase==PickPhase::Takeoff))request=false;
  if(request)observePlacement(context.planted);
  if(squeeze<releaseThreshold){armed=true;reserved=request=false;}
  else if(armed&&squeeze>=threshold){
   armed=false;request=context.phase!=PickPhase::None;
   reserved=context.phase==PickPhase::Traversal||
    (context.phase==PickPhase::Takeoff&&s.hands[1].tracked&&s.hands[1].upper);
   takeoffAt=context.phase==PickPhase::Takeoff?s.tick:0;
   lastPlanted=context.planted;
  }
  airborneOrClimbing=context.phase==PickPhase::Traversal;
  if(request&&airborneOrClimbing){reserved=true;takeoffAt=0;}
  // Keep the same squeeze out of the reload path even after landing.
  if(reserved){hand.squeeze=0;hand.squeezeForce=0;}
 }
 bool pending(uint64_t now)const{return request&&sampleTick&&now>=sampleTick&&now-sampleTick<=100;}
 // The game's default use-piton binding is native bit 0x40, converted
 // from XINPUT_GAMEPAD_X. Supply its normal down/hold/up at the pad poll.
 WORD padButton(uint64_t now)const{
  return airborneOrClimbing&&pending(now)?XINPUT_GAMEPAD_X:0;
 }
 bool requestsPlacement(const hands::Snapshot& s,NativeObjectIdentity actor,uint64_t now,PickContext context){
  if(!pending(now)||(takeoffAt&&now-takeoffAt>250)||owner!=actor||session!=s.session||epoch!=s.bindingsEpoch||
     context.phase!=PickPhase::Traversal||!s.focused||!s.hands[0].tracked||!s.tick||now<s.tick||now-s.tick>100)return false;
  const auto& left=s.hands[0];
  const float squeeze=left.profile==hands::Profile::Index?left.squeezeForce:left.squeeze;
  if(!std::isfinite(squeeze)||squeeze<releaseThreshold)return false;
  observePlacement(context.planted);
  if(request){reserved=true;airborneOrClimbing=true;takeoffAt=0;}
  return request;
 }
};
}

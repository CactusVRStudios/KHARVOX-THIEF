#include "native_hand_action.hpp"
#include "direct_walk.hpp"
#include "camera_hook.hpp"
#include "first_person.hpp"
#include "climb_input.hpp"
#include "rope_controls.hpp"
#include "cover_state.hpp"
#include "free_cover.hpp"
#include "ground_move_mode.hpp"
#include "alpha_settings.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <intrin.h>

namespace thief {namespace {
// Three normal PlayerGroundMoveUpdateForMove::UpdateMovement velocity sites.
// A separate locomotion component (ea68c0) republishes its animation-derived
// velocity at ea7dac after input is zero: proven by the bounded setter audit.
struct VelocitySite {uintptr_t rva;uint32_t stackOffset;};
constexpr std::array<VelocitySite,3> sites{{{0xe96306,0x3a0},{0xe96f94,0x3a0},{0xe9720e,0x3a0}}};
std::array<safetyhook::MidHook,3>* hooks{};
safetyhook::MidHook* releaseStop{};
safetyhook::InlineHook* animationDeltaStop{};
std::atomic<bool> aimedSpeedReady{};
std::atomic<bool> ready{};
safetyhook::InlineHook* inputVectors{};
safetyhook::MidHook* bodyHeading{};
safetyhook::MidHook* boxingHeading{};
safetyhook::MidHook* footHistory{};
std::atomic<bool> headingReady{};
safetyhook::MidHook* climbSelectionHook{};
std::atomic<bool> climbSelectionReady{};
void selectClimbLateral(safetyhook::Context& c){
 if(!climbSelectionReady||!headingReady||!alphaSettings().firstPerson||alphaFlatTestEnabled())return;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 const auto p=observeNativePlayer(scene.manager,false);
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t edge{},owner{},vt{};float input[4]{},before[4]{},magnitude{};circlevr::Vec3 direction;
 if(!p.player||(strcmp(p.state,".?AVEdge@Player@@")&&strcmp(p.state,".?AVOverHeadSwing@Player@@"))||
    !readField(p.player+gameRva(0x1b40,0x1da0),edge)||edge!=c.rbx||!readField(edge,vt)||vt!=base+gameRva(0x2924980,0x2a73b90)||
    !readField(edge+0x108,owner)||owner!=p.player||!readMemory(edge+0x640,input,sizeof(input))||
    !readField(edge+0x700,magnitude)||!readMemory(edge+0x690,before,sizeof(before))||
    !firstPersonClimbLateralSelection(p,{input[0],input[1],input[2]},magnitude,direction))return;
 // 125c2e3: all camera-dependent direction selectors have finished, but the
 // native magnitude scaling, angle caches, contact search and collision have
 // not run yet. R023's live lateral ray was correct at+640 while+690 was zero
 // until the old orbit's remapped Y reached ~0.8. Preserve the VR lateral ray
 // here; never force an attachment, animation, position or successful jump.
 const float selected[4]{direction.x,direction.y,direction.z,0};
 memcpy(reinterpret_cast<void*>(edge+0x690),selected,sizeof(selected));
 // 129d310 independently reconstructs a second ray using the authored camera
 // (without 129d3e0's Y dead zone). XMM7 later feeds the native angle cache.
 // Both rays must agree on the VR lateral intent; all subsequent rotations,
 // normalisation and contact tests still run in the original function.
 memcpy(&c.xmm7,selected,sizeof(selected));
 static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+500))
  logf("ALPHA climb lateral selector state=%s native=(%.3f %.3f %.3f) selected=(%.3f %.3f %.3f) magnitude=%.3f handle=%p generation=%u; native contact/collision follows",p.state,before[0],before[1],before[2],direction.x,direction.y,direction.z,magnitude,(void*)p.handle,p.generation);
}
void installClimbSelector(uintptr_t base){
  const unsigned char climbBytes[]{0xc5,0xfc,0x10,0x83,0x80,0x06,0x00,0x00,0xc5,0xfc,0x11,0x83,0xe0,0x06,0x00,0x00};
  unsigned char actualClimb[sizeof(climbBytes)]{};
  if(readMemory(base+gameRva(0x125c2e3,0x1303603),actualClimb,sizeof(actualClimb))&&!memcmp(actualClimb,climbBytes,sizeof(climbBytes))){
   climbSelectionHook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x125c2e3,0x1303603)),selectClimbLateral,safetyhook::MidHook::StartDisabled));
   if(*climbSelectionHook&&climbSelectionHook->enable())climbSelectionReady=true;
  }
  logf("ALPHA climb lateral selector installed=%d; owned fresh VR lateral only, forward/jumps/native contacts retained",climbSelectionReady.load());
}
std::array<safetyhook::MidHook,2>* ropeFacingHooks{};
std::atomic<bool> ropeFacingReady{};
bool ropeMotorOwner(uintptr_t controller,NativePlayerSample& p,circlevr::Quat& view){
 if(!ropeFacingReady)return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 p=observeNativePlayer(scene.manager,false);
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t owned{},owner{},vt{},pendulumVt{},targetHandle{},target{};uint32_t generation{},targetGeneration{};
 return p.player&&readField(p.player+gameRva(0x1b00,0x1d60),owned)&&owned==controller&&
  readField(controller,vt)&&vt==base+gameRva(0x28d8960,0x2a268c0)&&readField(controller+0x108,owner)&&owner==p.player&&
  readField(controller+0x1b0,pendulumVt)&&pendulumVt==base+gameRva(0x28d9718,0x2a26cb0)&&
  readField(controller+0x120,targetHandle)&&targetHandle&&readField(controller+0x128,generation)&&generation&&
  readField(targetHandle+8,target)&&target&&readField(target+0xbc,targetGeneration)&&targetGeneration==generation&&
  firstPersonRopeOrientation(p,view);
}
void ropeMotorCamera(safetyhook::Context& c){
 NativePlayerSample p;circlevr::Quat view;
 if(!ropeMotorOwner(lostLegacy()?c.rdi:c.rbx,p,view))return;
 // dd3951 just read the authored camera quaternion. dd3900 independently
 // reconstructs rope steering from it and RAW stick axes, ignoring +37d0.
 // Replace the local value only; native rope-plane projection stays intact.
 memcpy(&c.xmm0,&view,sizeof(view));
}
void ropeMotorFacing(safetyhook::Context& c){
 NativePlayerSample p;circlevr::Quat view;
 if(c.rbx<0x1b0||!ropeMotorOwner(c.rbx-0x1b0,p,view)||p.player!=c.rsi)return;
 const auto f=circlevr::rotate(view,{0,0,1});alignas(16) const float forward[4]{f.x,0,f.z,0};
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 // After BOTH native facing writes in FreeRopePendulum::Update. This setter
 // converts a world direction into the pendulum's current parent space.
 // GetLocator still projects it onto the rope plane and retains tilt/contact,
 // velocity, position, collision, rope length and all native animation jobs.
 reinterpret_cast<void(*)(uintptr_t,const float*)>(base+gameRva(0xdb5b30,0xe43fe0))(c.rbx,forward);
 static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+2000)){
  alignas(16) float actual[4]{};
  reinterpret_cast<void*(*)(uintptr_t,float*)>(base+gameRva(0xdb5a00,0xe43eb0))(c.rbx,actual);
  logf("ALPHA rope facing native target=(%.4f %.4f) readback=(%.4f %.4f %.4f); HMD/stick facing without movement or grip, native pendulum retained",f.x,f.z,actual[0],actual[1],actual[2]);
 }
}
safetyhook::InlineHook* velocityAudit{};
std::array<safetyhook::MidHook,2>* cornerAudit{};
std::atomic<unsigned> stopAuditReports{};
void auditCorner(safetyhook::Context& c,unsigned stage){
 static std::array<std::atomic<uint64_t>,2> next{};
 const auto now=GetTickCount64();auto due=next[stage].load();
 if(now<due||!next[stage].compare_exchange_strong(due,now+200))return;
 const auto p=observeNativePlayer();CoverStateSample cover;circlevr::Vec3 forward;
 if(!readCoverState(p,cover)||cover.state!=c.rsi||!firstPersonCoverCornerInput(p,forward))return;
 float world[3]{};unsigned char cached{},available{};
 readMemory(p.player+0x37d0,world,sizeof(world));
 readField(cover.controller+0x6f0,cached);readField(cover.controller+0x671,available);
 logf("ALPHA cover corner stage=%s nativeResult=%u side=%u forwardDot=%.3f cached=%u available=%u; observation only",
  stage?"prepare-around":"can-exit-around",unsigned(c.rax&0xff),cover.side,world[0]*forward.x+world[2]*forward.z,cached,available);
}
void auditCornerExit(safetyhook::Context& c){auditCorner(c,0);}
void auditCornerPrepare(safetyhook::Context& c){auditCorner(c,1);}
void auditSetVelocity(uintptr_t collision,const float* requested){
 const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
 // Read-only observer, opt-in and bounded. Keep the native setter untouched.
 float value[4]{};memcpy(value,requested,sizeof(value));
 velocityAudit->call<void>(collision,requested);
 if(stopAuditReports.load()>=120||!firstPersonActive()||std::hypot(value[0],value[2])<.03f)return;
 const auto p=observeNativePlayer();uintptr_t owned{};float magnitude{};
 if(!p.player||strcmp(p.state,".?AVMove@Player@@")||!readField(p.player+0x3978,owned)||owned!=collision||
    !readField(p.player+0x37bc,magnitude)||magnitude>=.001f)return;
 float rootDelta[4]{};readMemory(collision+0x180,rootDelta,sizeof(rootDelta));
 const auto n=stopAuditReports.fetch_add(1);if(n>=120)return;
 logf("ALPHA stop audit setter n=%u caller=%llx input=%.4f velocity=(%.4f %.4f %.4f) animDelta=(%.5f %.5f %.5f) player=%p",
  n,caller-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),magnitude,value[0],value[1],value[2],rootDelta[0],rootDelta[1],rootDelta[2],(void*)p.player);
}

bool ordinaryMode(uintptr_t player,uintptr_t base){
 return freeGroundMoveMode(groundMoveModeRva(player));
}
enum class WalkHeadingUse { Motor, Stick };
bool headingOwner(uintptr_t player,NativePlayerSample& p,circlevr::Quat& heading,WalkHeadingUse use=WalkHeadingUse::Motor){
 if(!headingReady||!alphaSettings().firstPerson)return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 p=observeNativePlayer(scene.manager,false);
 const bool gun=!strcmp(p.state,".?AVGunMove@Player@@");
 const bool boxing=!strcmp(p.state,".?AVStrafeMelee@Player@@");
 const bool crouch=freeCoverCrouchOwned(p);
 if(!p.player||p.player!=player||(!freeGroundPlayerState(p.state)&&!crouch)||nativeHandAction(p))return false;
 if(use==WalkHeadingUse::Motor&&freeCoverNativePassage(p))return false;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t state{},vt{},owner{};unsigned char hurt{};
 if(!ordinaryMode(player,base)||!readField(player+gameRva(0x4740,0x4a70),state)||!readField(state,vt)||
    vt!=base+(crouch?gameRva(0x28cbdc8,0x2a19460):boxing?gameRva(0x28f1bd0,0x2a3f6b0):gun?gameRva(0x28da3f8,0x2a27780):gameRva(0x28e3368,0x2a30780))||
    !readField(state+8,owner)||owner!=player||(!gun&&!boxing&&!crouch&&(!readField(state+0x1c5,hurt)||hurt)))return false;
 return firstPersonGroundOrientation(p.handle,p.generation,heading);
}
void setVelocityFromAnimationDelta(uintptr_t collision,const float* delta){
 const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
 const auto callerRva=caller-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 alignas(16) float filtered[4]{};
 bool stopped=false,clampedHeight=false,aimedSpeed=false;NativePlayerSample p{};
 float aimMagnitude{},aimBefore{},aimRequested{};
 const bool legacy=lostLegacy();
 const bool active=legacy?lostLegacyFirstPersonActive():firstPersonActive();
 const auto groundOwner=[&](const NativePlayerSample& candidate,circlevr::Quat& heading,bool aim){
  if(!legacy)return headingOwner(candidate.player,p,heading)&&(firstPersonStandingWalkOrientation(p,heading)||
   (aim?firstPersonRoomscaleMotorActive(p):stealthGroundMove(p)));
  circlevr::Pose view;
  if(!firstPersonWalkOwner(candidate.handle,candidate.generation)||strcmp(candidate.state,aim?".?AVGunMove@Player@@":".?AVMove@Player@@")||
     !freeGroundMoveMode(groundMoveModeRva(candidate.player))||freeCoverNativePassage(candidate)||!lostLegacyView(candidate,view))return false;
  p=candidate;return true;
 };
 if(ready.load(std::memory_order_relaxed)&&active&&(!legacy||callerRva==0xc41375)){
  // SetVelocityFromDelta writes collision+170 directly, bypassing SetVelocity.
  // Only suppress a verified copy of this actor's animation root delta in
  // neutral, ordinary standing Move. Displacements from collision/platform
  // corrections, active roomscale and authored states retain their arguments.
  const auto candidate=observeNativePlayer();circlevr::Quat heading{};
  uintptr_t owned{};float magnitude{},animation[4]{};
  if(candidate.player&&readField(candidate.player+gameRva(0x3978,0x3bd8),owned)&&owned==collision&&
     groundOwner(candidate,heading,false)&&
     readField(p.player+gameRva(0x37bc,0x3a1c),magnitude)&&std::isfinite(magnitude)&&magnitude>=0&&magnitude<.001f&&
     readMemory(reinterpret_cast<uintptr_t>(delta),filtered,sizeof(filtered))&&
     readMemory(collision+0x180,animation,sizeof(animation))){
   // Runtime-proven caller bc7795 first clamps positive animation Y to zero
   // (bc7743..bc775c). On slopes even tiny positive Y otherwise rejected our
   // root-delta match and allowed the entire horizontal stop step through.
   // Accept only that exact, signature-checked transform at that callsite;
   // X/Z/W still have to match. Preserve the supplied Y, including descent.
   clampedHeight=callerRva==gameRva(0xbc7795,0xc41375)&&animation[1]>0;
   bool matches=true;
   for(unsigned i=0;i<4;++i){
    const float expected=(i==1&&callerRva==gameRva(0xbc7795,0xc41375))?std::min(animation[i],0.f):animation[i];
    matches=matches&&std::isfinite(filtered[i])&&std::isfinite(animation[i])&&std::abs(filtered[i]-expected)<=.000001f;
   }
   const float length=std::hypot(filtered[0],filtered[2]);
   if(matches&&length>0&&length<.25f){filtered[0]=filtered[2]=0;stopped=true;}
  }
 }
 // GunMove publishes its final horizontal velocity as delta=velocity*dt at
 // f7054c. Reuse the ordinary walking command and already head/offhand-mapped
 // world input here, before native collision integration. Restrict this to
 // that proven caller and owned standing GunMove; cover, low posture and
 // traversal keep their native movement constraints. Never edit root motion.
 if(aimedSpeedReady.load(std::memory_order_relaxed)&&callerRva==gameRva(0xf70551,0xff7fe8)&&active){
  const auto candidate=observeNativePlayer();circlevr::Quat heading{};
  uintptr_t owned{};float direction[4]{},aimDelta[4]{};
  if(candidate.player&&!strcmp(candidate.state,".?AVGunMove@Player@@")&&
     readField(candidate.player+gameRva(0x3978,0x3bd8),owned)&&owned==collision&&
     groundOwner(candidate,heading,true)&&
     readField(p.player+gameRva(0x37bc,0x3a1c),aimMagnitude)&&
     readMemory(p.player+gameRva(0x37d0,0x3a30),direction,sizeof(direction))&&
     readMemory(reinterpret_cast<uintptr_t>(delta),aimDelta,sizeof(aimDelta))){
   const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
   const float dt=reinterpret_cast<float(*)()>(base+gameRva(0x17a0390,0x1897030))();
   if(std::isfinite(dt)&&dt>.00001f&&dt<=.1f){
    float velocity[4]{};for(unsigned i=0;i<4;++i)velocity[i]=aimDelta[i]/dt;
    aimBefore=std::hypot(velocity[0],velocity[2]);
    if(directWalkVelocity(velocity,direction,aimMagnitude,alphaSettings().scale,alphaSettings().directWalkSpeed)){
     memcpy(filtered,aimDelta,sizeof(filtered));
     filtered[0]=velocity[0]*dt;filtered[2]=velocity[2]*dt;
     aimRequested=std::hypot(velocity[0],velocity[2]);aimedSpeed=true;stopped=false;
    }
   }
  }
 }
 // Cover also reaches this common animation-delta setter. Suppress only
 // residual motion along the wall, not its normal attachment correction or
 // vertical collision response. Entry, exit, corner and vault states bypass.
 if(!stopped&&!aimedSpeed&&ready.load(std::memory_order_relaxed)&&firstPersonActive()){
  const auto scene=observeScene();
  if(scene.kind==NativeScene::GameplayCandidate){
   const auto coverPlayer=observeNativePlayer(scene.manager,false);CoverStateSample cover;
   uintptr_t owned{};circlevr::Pose view;circlevr::Vec3 tangent;
   float magnitude{},animation[4]{},direction[4]{};
   if(readCoverState(coverPlayer,cover)&&cover.settled&&
      readField(coverPlayer.player+gameRva(0x3978,0x3bd8),owned)&&owned==collision&&firstPersonView(coverPlayer,view)&&
      readField(coverPlayer.player+gameRva(0x37bc,0x3a1c),magnitude)&&std::isfinite(magnitude)&&magnitude>=0&&magnitude<=1.01f&&
      readMemory(reinterpret_cast<uintptr_t>(delta),filtered,sizeof(filtered))&&
      readMemory(collision+0x180,animation,sizeof(animation))&&coverTangent(cover,tangent)){
    bool matches=true;
    for(unsigned i=0;i<4;++i){
     const float expected=(i==1&&callerRva==gameRva(0xbc7795,0xc41375))?std::min(animation[i],0.f):animation[i];
     matches=matches&&std::isfinite(filtered[i])&&std::isfinite(expected)&&std::abs(filtered[i]-expected)<=.000001f;
    }
    const float along=filtered[0]*tangent.x+filtered[2]*tangent.z;
    if(matches&&std::hypot(filtered[0],filtered[2])<.25f){
     float wanted=along;
     if(magnitude<.001f)wanted=0;
     else if(cover.moving&&readMemory(coverPlayer.player+gameRva(0x37d0,0x3a30),direction,sizeof(direction))){
      // Keep native speed/clearance limits. A reversing command must not
      // continue the last animation step in the opposite direction. Starting
      // movement and movement around corners still use the native selector.
      const float request=direction[0]*tangent.x+direction[2]*tangent.z;
      if(std::isfinite(request)&&request*along<0)wanted=0;
     }
     if(wanted!=along){
      filtered[0]+=(wanted-along)*tangent.x;filtered[2]+=(wanted-along)*tangent.z;
      stopped=true;p=coverPlayer;
     }
    }
    static uint64_t report{};const auto now=GetTickCount64();
    if(now-report>=1000){report=now;logf("ALPHA cover root delta caller=%llx state=%08x side=%u moving=%d input=%.3f match=%d along=%.5f filtered=%d; wall-normal/Y retained",
      callerRva,cover.id,cover.side,cover.moving,magnitude,matches,along,stopped);}
   }
  }
 }
 // The original performs its dt conversion/validation, with Y/W unchanged.
 // Caller memory and the skeletal animation delta itself are never edited.
 animationDeltaStop->call<void>(collision,(stopped||aimedSpeed)?filtered:delta);
 if(aimedSpeed&&!alphaFlatTestEnabled()&&alphaSettings().roomscale){
  circlevr::Quat heading{};
  if(firstPersonGroundOrientation(p.handle,p.generation,heading))
   reinterpret_cast<void(*)(uintptr_t,const circlevr::Quat*)>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+gameRva(0x1c90690,0x1daf010))(collision,&heading);
 }
 if(aimedSpeed){
  static std::atomic<uint64_t> nextReport{};const auto now=GetTickCount64();auto next=nextReport.load();
  if(now>=next&&nextReport.compare_exchange_strong(next,now+2000)){
   float actual[4]{};readMemory(collision+0x170,actual,sizeof(actual));
   logf("ALPHA aimed walk speed caller=f70551 input=%.3f nativeBefore=%.3f requested=%.3f actual=%.3f setting=%.2f; native Y/W and collision retained",
    aimMagnitude,aimBefore,aimRequested,std::hypot(actual[0],actual[2]),alphaSettings().directWalkSpeed);
  }
 }
 if(stopped){
  static std::atomic<uint64_t> nextReport{};const auto now=GetTickCount64();auto next=nextReport.load();
  if(now>=next&&nextReport.compare_exchange_strong(next,now+1000)){
   float actual[4]{};readMemory(collision+0x170,actual,sizeof(actual));
   logf("ALPHA post-animation filter caller=%llx body=%s actualVelocity=(%.5f %.5f %.5f) owner=%p nativeYClamp=%d; matched owned animation delta",
    callerRva,bodyContextName(p.body),actual[0],actual[1],actual[2],(void*)p.player,clampedHeight);
  }
 }
}
// The carried heavy gun has no ordinary Move motor. Submit the fresh stick
// command to the player's collision component, retaining vertical velocity.
void heavyWalk(const NativePlayerSample& p,uintptr_t joypad){
 uintptr_t collision{};alignas(16) float velocity[4]{};float direction[4]{},magnitude{};
 if(!readField(p.player+gameRva(0x3978,0x3bd8),collision)||!collision||
    !readMemory(collision+0x170,velocity,sizeof(velocity))||
    !readField(joypad+0x7c,magnitude)||!readMemory(joypad+0x90,direction,sizeof(direction))||
    !directWalkVelocity(velocity,direction,magnitude,alphaSettings().scale,alphaSettings().directWalkSpeed))return;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 reinterpret_cast<void(*)(uintptr_t,const float*)>(base+gameRva(0x1c90310,0x1daec90))(collision,velocity);
 static uint64_t last{};const auto now=GetTickCount64();
 if(magnitude>.01f&&now-last>=2000){last=now;logf("ALPHA carried heavy walk input=%.3f requestedXZ=(%.3f %.3f)",magnitude,velocity[0],velocity[2]);}
}
void calculateInput(uintptr_t joypad){
 const uintptr_t joypadOffset=gameRva(0x3740,0x39a0);
 const uintptr_t pollReturn=gameRva(0x1d1914a,0x1e3a1fa);
 // NdPlayerJoypad::CalculateStickDirections reads its camera quaternion at
 // +50 and writes world (+90), body-relative (+b0), and camera axes (+d0).
 // Supply ONE coherent level VR basis to that native conversion. Its cached
 // camera-cut reference is restored immediately, before any other consumer.
 NativePlayerSample p;circlevr::Quat heading{},saved{};
 bool heavyInput=false,coverInput=false,pushPullInput=false,flightInput=false;
 bool replace=joypad>=joypadOffset&&headingOwner(joypad-joypadOffset,p,heading,WalkHeadingUse::Stick)&&
  firstPersonMovementOrientation(p.handle,p.generation,heading)&&readField(joypad+0x50,saved);
 if(!replace&&headingReady&&joypad>=joypadOffset){
  const auto scene=observeScene();
  if(scene.kind==NativeScene::GameplayCandidate){
   const auto flyer=observeNativePlayer(scene.manager,false);
   if(flyer.player==joypad-joypadOffset&&firstPersonFlightInputOrientation(flyer,heading)&&readField(joypad+0x50,saved)){
    p=flyer;replace=flightInput=true;
   }
  }
 }
 if(!replace&&joypad>=joypadOffset&&alphaSettings().firstPerson){
  const auto scene=observeScene();
  if(scene.kind==NativeScene::GameplayCandidate){
   const auto swimmer=observeNativePlayer(scene.manager,false);circlevr::Pose view;
   if(swimmer.player==joypad-joypadOffset&&heavyWeaponState(swimmer.state)&&!alphaFlatTestEnabled()&&
      firstPersonView(swimmer,view,true)&&readField(joypad+0x50,saved)){
    const auto forward=circlevr::rotate(view.orientation,{0,0,1});
    if(std::hypot(forward.x,forward.z)>.01f){
     heading=circlevr::Quat::fromAxisAngle({0,1,0},std::atan2(forward.x,forward.z));
     replace=heavyInput=true;p=swimmer;
    }
   }
   if(swimmer.player==joypad-joypadOffset&&(swimmer.body==BodyContext::Swimming||swimmer.body==BodyContext::Cover)&&firstPersonView(swimmer,view,true)&&readField(joypad+0x50,saved)){
    heading=view.orientation;replace=true;
    if(swimmer.body==BodyContext::Cover){
     // Cover is constrained on the ground. Pitch must not reduce or flip
     // lateral input, and the attached body must never face the camera.
     const auto f=circlevr::rotate(heading,{0,0,1});
     if(std::hypot(f.x,f.z)>.01f){heading=circlevr::Quat::fromAxisAngle({0,1,0},std::atan2(f.x,f.z));coverInput=true;p=swimmer;}
     else replace=false;
    }
   }
  }
 }
 if(!replace&&joypad>=joypadOffset&&!alphaFlatTestEnabled()&&alphaSettings().firstPerson){
  const auto scene=observeScene();
  if(scene.kind==NativeScene::GameplayCandidate){
   const auto attached=observeNativePlayer(scene.manager,false);circlevr::Pose view;
   if(attached.player==joypad-joypadOffset&&attached.body==BodyContext::PushPull&&attached.rootRotationValid&&
      firstPersonView(attached,view)&&readField(joypad+0x50,saved)){
    const circlevr::Quat body{attached.rootRotation[0],attached.rootRotation[1],attached.rootRotation[2],attached.rootRotation[3]};
    const auto f=circlevr::rotate(body,{0,0,1});
    if(std::hypot(f.x,f.z)>.01f){
     heading=circlevr::Quat::fromAxisAngle({0,1,0},std::atan2(f.x,f.z));p=attached;replace=pushPullInput=true;
    }
   }
   if(!replace&&attached.player==joypad-joypadOffset&&firstPersonRopeOrientation(attached,heading)&&readField(joypad+0x50,saved)){
    // FreeRope has TWO consumers: cached world directions (including jump)
    // and dd3900's raw-stick calculation. Both now use this same level view;
    // keep raw axes unchanged so climb and swing cannot be rotated twice.
    p=attached;replace=true;
   }
  }
 }
 bool climbMapped=false,ropeMapped=false,ropePullMapped=false;float climbAxes[2]{},originalAxes[2]{};
 circlevr::Vec3 ropeRequested{};
 // Only the normal input poll (1d18f00 -> 1d19145) guarantees fresh axes.
 // Recalculating an existing cache must never rotate already mapped input.
 const auto inputCaller=reinterpret_cast<uintptr_t>(_ReturnAddress())-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 if(coverInput){
  // PeekAround compares RAW axes (+28) with its entry direction, but cover
  // exit/vault selectors use WORLD axes (+90). Replacing only camera +50
  // made these two tests disagree after looking away from the authored view.
  // Map the fresh stick into that original view instead, exactly once per
  // input poll. Let native code derive all its caches from the same input.
  replace=false;
  if(inputCaller==pollReturn){
   float raw[2]{},mapped[2]{};ClimbInputProjection projection;
   if(readMemory(joypad+0x28,raw,sizeof(raw))){
    const float magnitude=std::hypot(raw[0],raw[1]);
    auto direction=circlevr::rotate(heading,{-raw[0],0,-raw[1]});
    const bool cornerIntent=firstPersonCoverCornerInput(p,direction);
    // This is an explicit button action, not a walking-speed request. Native
    // corner selection requires a forward dot >.7 even on an analog stick.
    if((magnitude<.0001f&&!cornerIntent)||(projection.map(direction,saved,cornerIntent?1.f:std::min(magnitude,1.f),mapped))){
     memcpy(reinterpret_cast<void*>(joypad+0x28),mapped,sizeof(mapped));
     static uint64_t next{};const auto now=GetTickCount64();if(now>=next){next=now+1000;
      logf("ALPHA cover coherent input raw=(%.3f %.3f) mapped=(%.3f %.3f); native camera and exit/peek axes agree",raw[0],raw[1],mapped[0],mapped[1]);
     }
    }
   }
  }
 }
 if(replace&&!pushPullInput&&!flightInput&&inputCaller==pollReturn&&p.player&&p.rootValid&&!freeCoverNativePassage(p)){
  float axes[2]{};circlevr::Quat bodyYaw{};uintptr_t collision{};
  const auto scene=observeScene();
  if(readMemory(joypad+0x28,axes,sizeof(axes))&&scene.kind==NativeScene::GameplayCandidate&&
     firstPersonRoomscaleInput(p,axes,scene.dt)){
   // This normal poll has fresh user axes; preserve our effective axes until
   // the NEXT native poll, so direction, magnitude and state consumers agree.
   memcpy(reinterpret_cast<void*>(joypad+0x28),axes,sizeof(axes));
   // Move's end-of-motion hook is skipped while idle. GunMove has its own
   // update. Align the owned actor here too, before body-relative vectors/IK,
   // independently of whether a physical or thumbstick translation is active.
   if(firstPersonGroundOrientation(p.handle,p.generation,bodyYaw)&&readField(p.player+gameRva(0x3978,0x3bd8),collision)&&collision){
    reinterpret_cast<void(*)(uintptr_t,const circlevr::Quat*)>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+gameRva(0x1c90690,0x1daf010))(collision,&bodyYaw);
    static uint64_t next{};const auto now=GetTickCount64();if(!lostLegacy()&&now>=next){next=now+2000;
     circlevr::Quat actual{};
     reinterpret_cast<void*(*)(uintptr_t,circlevr::Quat*)>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+0x16dae0)(p.player+0x100,&actual);
     const auto want=circlevr::rotate(bodyYaw,{0,0,1}),got=circlevr::rotate(actual,{0,0,1});
     logf("ALPHA roomscale body state=%s wanted=(%.3f %.3f) actual=(%.3f %.3f); idle/aim native rotation, view yaw unchanged",p.state,want.x,want.z,got.x,got.z);
    }
   }
  }
 }
 if(!replace&&inputCaller==pollReturn&&joypad>=joypadOffset&&headingReady&&alphaSettings().firstPerson){
  const auto scene=observeScene();
  if(scene.kind==NativeScene::GameplayCandidate){
   const auto climber=observeNativePlayer(scene.manager,false);circlevr::Quat camera;circlevr::Vec3 requested;float magnitude{};
   if(climber.player==joypad-joypadOffset&&readMemory(joypad+0x28,originalAxes,sizeof(originalAxes))&&readField(joypad+0x50,camera)){
    circlevr::Pose view;
    const bool groundPull=firstPersonRopePullActive(climber);
    if((groundPull||firstPersonRopeSwingActive(climber))&&firstPersonView(climber,view)){
     // FreeRope::Update de4ba1 reads player+37d0 (this joypad+90).
     // Preserve authored rope constraints; change only the requested direction.
     if(ropeSwingAxes(originalAxes[0],originalAxes[1],view.orientation,camera,climbAxes,ropeRequested)){
      // Ground GunMoveGrapple likewise consumes the native camera's world
      // vector. Without this conversion its authored view can be facing the
      // other way: physical stick-forward pulled backwards at the window.
      memcpy(reinterpret_cast<void*>(joypad+0x28),climbAxes,sizeof(climbAxes));ropeMapped=true;ropePullMapped=groundPull;
     }
    }else if(firstPersonClimbInput(climber,originalAxes[0],originalAxes[1],requested,magnitude)){
     static ClimbInputProjection projection;static uintptr_t lastOwner{};static uint32_t lastGeneration{};
     if(lastOwner!=climber.handle||lastGeneration!=climber.generation){projection={};lastOwner=climber.handle;lastGeneration=climber.generation;}
     if(projection.map(requested,camera,magnitude,climbAxes)){
      memcpy(reinterpret_cast<void*>(joypad+0x28),climbAxes,sizeof(climbAxes));climbMapped=true;
     }
    }
   }
  }
 }
 if(replace)memcpy(reinterpret_cast<void*>(joypad+0x50),&heading,sizeof(heading));
 inputVectors->call<void>(joypad);
 if(flightInput&&inputCaller==pollReturn){
  // Bounded observation at the actual native conversion, not at XInput.
  // No velocity, collision, animation or attachment-selection writes.
  static unsigned reports{};static uint64_t next{};const auto now=GetTickCount64();
  if(reports<160&&now>=next){next=now+100;++reports;
   float axes[2]{},world[4]{};readMemory(joypad+0x28,axes,sizeof(axes));readMemory(joypad+0x90,world,sizeof(world));
   const auto f=circlevr::rotate(heading,{0,0,1});
   logf("ALPHA flight input state=%s axes=(%.4f %.4f) viewForward=(%.4f %.4f) nativeWorld=(%.4f %.4f %.4f) owner=%p generation=%u; single VR basis, native trajectory retained",
    p.state,axes[0],axes[1],f.x,f.z,world[0],world[1],world[2],(void*)p.handle,p.generation);
  }
 }
 if(ropeMapped&&std::hypot(originalAxes[0],originalAxes[1])>.2f){
  static uint64_t next{};static unsigned reports{};const auto now=GetTickCount64();
  if(now>=next&&reports<120){next=now+500;++reports;
   float world[4]{};if(readMemory(joypad+0x90,world,sizeof(world))){
    const float n=std::hypot(world[0],world[2]);
    logf("ALPHA rope view input kind=%s raw=(%.3f %.3f) mapped=(%.3f %.3f) requested=(%.3f %.3f) nativeWorld=(%.3f %.3f %.3f) agreement=%.5f; native rope physics retained",
     ropePullMapped?"ground-pull":"swing",originalAxes[0],originalAxes[1],climbAxes[0],climbAxes[1],ropeRequested.x,ropeRequested.z,world[0],world[1],world[2],n>.01f?(world[0]*ropeRequested.x+world[2]*ropeRequested.z)/n:0.f);
   }
  }
 }
 if(climbMapped){
  // Retain the remapped raw axes for Edge::Update too. The next native input
  // poll supplies fresh physical axes. Never mix remapped world vectors with
  // the original raw axes in the subsequent attachment selector.
  static uint64_t next{};const auto now=GetTickCount64();if(now>=next){next=now+1000;
   float world[4]{};readMemory(joypad+0x90,world,sizeof(world));
   logf("ALPHA climb native axes raw=(%.3f %.3f) mapped=(%.3f %.3f) nativeWorld=(%.3f %.3f %.3f); original camera/attachment selector retained",originalAxes[0],originalAxes[1],climbAxes[0],climbAxes[1],world[0],world[1],world[2]);
  }
 }
 if(replace){
  memcpy(reinterpret_cast<void*>(joypad+0x50),&saved,sizeof(saved));
  if(heavyInput&&inputCaller==pollReturn)heavyWalk(p,joypad);
  if(pushPullInput){
   static uint64_t next{};const auto now=GetTickCount64();if(now>=next){next=now+1000;
    float axes[4]{},world[8]{};readMemory(joypad+0x28,axes,sizeof(axes));readMemory(joypad+0x90,world,sizeof(world));
    logf("ALPHA push-pull native input left=(%.3f %.3f) right=(%.3f %.3f) worldMove=(%.3f %.3f) worldTurn=(%.3f %.3f); body-relative axes, native cart/collision retained",axes[0],axes[1],axes[2],axes[3],world[0],world[2],world[4],world[6]);
   }
  }
  static uint64_t next{};const auto now=GetTickCount64();if(now>=next){next=now+2000;
   float axes[2]{},direction[4]{};readMemory(joypad+0x28,axes,sizeof(axes));readMemory(joypad+0x90,direction,sizeof(direction));
   auto forward=circlevr::rotate(heading,{0,0,1});
   logf("ALPHA native walk basis body=%s mode=%s axes=(%.3f %.3f) moveForward=(%.3f %.3f) nativeWorld=(%.3f %.3f); authored camera restored",bodyContextName(p.body),alphaSettings().offhandMovement?"offhand":"head",axes[0],axes[1],forward.x,forward.z,direction[0],direction[2]);
  }
 }
}
void alignBody(safetyhook::Context& c){
 // Common return of PlayerGroundMoveUpdateForMove::UpdateMovement. The
 // owned Move actor is still RSI and its collision component is R14. Native
 // SetWorldRotation updates the locator AND publishes the actor transform.
 // No position, pose cache, animation state, or collision result is replaced.
 NativePlayerSample p;circlevr::Quat heading{};uintptr_t collision{};
 if(lostLegacy()){
  if(!ready||!lostLegacyFirstPersonActive())return;
  p=observeNativePlayer(observeScene().manager,false);
  circlevr::Pose view;
  if(p.player!=c.rsi||!firstPersonWalkOwner(p.handle,p.generation)||strcmp(p.state,".?AVMove@Player@@")||!ordinaryMode(p.player,0)||
     !readField(p.player+0x3bd8,collision)||collision!=c.r14||!lostLegacyView(p,view)||freeCoverNativePassage(p))return;
  const auto forward=circlevr::rotate(view.orientation,{0,0,1});
  if(std::hypot(forward.x,forward.z)<.05f)return;
  heading=circlevr::Quat::fromAxisAngle({0,1,0},std::atan2(forward.x,forward.z));
  reinterpret_cast<void(*)(uintptr_t,const circlevr::Quat*)>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+0x1daf010)(collision,&heading);
  return;
 }
 if(!headingOwner(c.rsi,p,heading)||!readField(p.player+0x3978,collision)||collision!=c.r14)return;
 if(velocityAudit&&stopAuditReports.load()<120){
  float magnitude{},v[4]{};
  if(readField(p.player+0x37bc,magnitude)&&magnitude<.001f&&readMemory(collision+0x170,v,sizeof(v))&&std::hypot(v[0],v[2])>.03f){
   const auto n=stopAuditReports.fetch_add(1);
   if(n<120)logf("ALPHA stop audit end n=%u input=%.4f velocity=(%.4f %.4f %.4f) blend=%.4f root=(%.4f %.4f %.4f)",n,magnitude,v[0],v[1],v[2],c.xmm13.f32[0],p.root[0],p.root[1],p.root[2]);
  }
 }
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 using SetRotation=void(*)(uintptr_t,const circlevr::Quat*);
 reinterpret_cast<SetRotation>(base+0x1c90690)(collision,&heading);
 static uint64_t next{};const auto now=GetTickCount64();if(now>=next){next=now+2000;
  circlevr::Quat actual{};using GetRotation=void*(*)(uintptr_t,circlevr::Quat*);
  reinterpret_cast<GetRotation>(base+0x16dae0)(p.player+0x100,&actual);
  const auto want=circlevr::rotate(heading,{0,0,1}),got=circlevr::rotate(actual,{0,0,1});
  logf("ALPHA native body heading requested=(%.3f %.3f) actual=(%.3f %.3f) owner=%p",want.x,want.z,got.x,got.z,(void*)p.player);
 }
}
void alignBoxingBody(safetyhook::Context& c){
 // Common return of Player::StrafeMelee::Update, verified RDI=player,
 // R15=state. Native target-facing can overwrite our earlier input heading.
 // Publish the same ground heading after that update, but never during the
 // paired Player::Melee action or after a native state transition.
 NativePlayerSample p;circlevr::Quat heading{};uintptr_t state{},collision{};
 if(!headingOwner(c.rdi,p,heading)||strcmp(p.state,".?AVStrafeMelee@Player@@")||
    !readField(p.player+gameRva(0x4740,0x4a70),state)||state!=c.r15||
    !readField(p.player+gameRva(0x3978,0x3bd8),collision)||!collision)return;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 reinterpret_cast<void(*)(uintptr_t,const circlevr::Quat*)>(base+gameRva(0x1c90690,0x1daf010))(collision,&heading);
 static uint64_t next{};const auto now=GetTickCount64();if(now>=next){next=now+2000;
  circlevr::Quat actual{};
  reinterpret_cast<void*(*)(uintptr_t,circlevr::Quat*)>(base+gameRva(0x16dae0,0x1781e0))(p.player+0x100,&actual);
  const auto want=circlevr::rotate(heading,{0,0,1}),got=circlevr::rotate(actual,{0,0,1});
  logf("ALPHA boxing body heading requested=(%.3f %.3f) actual=(%.3f %.3f) owner=%p; free stance only, native attack motion retained",want.x,want.z,got.x,got.z,(void*)p.player);
 }
}
void boundFootHistory(safetyhook::Context& c){
 // Crash observer: MoveLegIkNew::UpdateFeetPlanted ->1fecc10 copies N points
 // into a 32-point stack array and appends point N. N==32 overwrites its
 // security cookie. Keep the existing full hull for the owned player instead
 // of appending beyond capacity. No foot pose, collision or NPC data written.
 if(!firstPersonActive()||c.rcx!=c.rbx||c.rdi!=c.rbx+0x488)return;
 const auto p=observeNativePlayer();
 if(p.player!=c.r14||!firstPersonSelfView(p)||strcmp(p.state,".?AVMove@Player@@"))return;
 uint32_t count{};if(!readField(c.rcx+0x454,count)||count!=32)return;
 c.rip=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+gameRva(0x1fc5195,0x21025af);
 static std::atomic<unsigned> reports{};if(reports++<4)
  logf("ALPHA owned planted-foot hull full count=32; skipped overflowing append, native feet/leg poses retained");
}
void velocity(safetyhook::Context& c,bool animationStopOnly){
 if(!ready.load(std::memory_order_relaxed)||!alphaSettings().firstPerson||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return;
 uintptr_t player=c.rsi;
 if(animationStopOnly){
  // ea7dac: R15 is the locomotion component, +108 its actor, +2b0 its
  // pending velocity. RCX is that actor's collision, not R14 on this path.
  if(c.rdx!=c.r15+0x2b0||!readField(c.r15+0x108,player))return;
 }else if(c.rdx!=c.rsp+0x3a0||c.rcx!=c.r14)return;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 const auto p=observeNativePlayer(scene.manager,false);
 circlevr::Pose view;
 if(p.player!=player||!firstPersonWalkOwner(p.handle,p.generation)||(lostLegacy()&&!lostLegacyView(p,view))||strcmp(p.state,".?AVMove@Player@@")||freeCoverNativePassage(p))return;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 uintptr_t collision{},state{},vt{},stateOwner{};unsigned char hurt{};
 if(!readField(p.player+gameRva(0x3978,0x3bd8),collision)||collision!=c.rcx||!ordinaryMode(p.player,base))return;
 if(!readField(p.player+gameRva(0x4740,0x4a70),state)||!readField(state,vt)||vt!=base+gameRva(0x28e3368,0x2a30780)||!readField(state+8,stateOwner)||stateOwner!=p.player)return;
 if(!readField(state+0x1c5,hurt)||hurt)return;
 // PlayerJoypad at +3740. Native getters 1d18bd0/1d18c60 expose world
 // direction +90 and magnitude +7c, also used by Move::Update avoidance.
 float before[4]{},after[4]{},direction[4]{},magnitude{};
 if(!readMemory(c.rdx,before,sizeof(before))||!readMemory(p.player+gameRva(0x37d0,0x3a30),direction,sizeof(direction))||!readField(p.player+gameRva(0x37bc,0x3a1c),magnitude))return;
 memcpy(after,before,sizeof(after));
 circlevr::Quat heading{};
 const bool standing=lostLegacy()?freeGroundMoveMode(groundMoveModeRva(p.player)):firstPersonStandingWalkOrientation(p,heading);
 // The component's cached velocity can outlive released input. Do not replace
 // its active movement, low-posture or scripted transitions.
 // Use the game's effective input (including roomscale), not physical keys:
 // a legitimate body catch-up command must still be able to move the actor.
 if(animationStopOnly&&((!standing&&!stealthGroundMove(p))||!std::isfinite(magnitude)||magnitude>=.001f))return;
 // 4 native units/s matches the steady free-running speed measured in the
 // flat baseline. Read current input magnitude, never an animation delta or
 // last-frame speed: reversals and release must react in this same update.
 // Free stealth uses configured speed too; other low postures retain native
 // speed. Collision and vertical motion stay native in either case.
 const float commandSpeed=(standing||firstPersonRoomscaleMotorActive(p))?alphaSettings().directWalkSpeed:-1.f;
 if(!directWalkVelocity(after,direction,magnitude,alphaSettings().scale,commandSpeed))return;
 // The ordinary calls use a stack vector; the release call uses the owned
 // locomotion component's pending velocity. Clear that cache as well so its
 // downstream speed consumers see the stop. The native setter still runs;
 // vertical/fourth lane, input, animation pose, actor position and collision
 // integration are unchanged. No blanket SetVelocity hook or NPC writes.
 memcpy(reinterpret_cast<void*>(c.rdx),after,sizeof(after));
 if(animationStopOnly&&std::hypot(before[0],before[2])>.01f){
  static std::atomic<uint64_t> nextStopReport{};
  const auto now=GetTickCount64();auto next=nextStopReport.load();
  if(now>=next&&nextStopReport.compare_exchange_strong(next,now+1000))
   logf("ALPHA walk release stop site=ea7dac input=%.4f horizontalSpeed=%.4f->0 vertical=%.4f owner=%p; standing Move only, native setter/collision retained",magnitude,std::hypot(before[0],before[2]),after[1],(void*)p.player);
 }
 static std::atomic<uint64_t> nextReport{};
 const auto now=GetTickCount64();auto next=nextReport.load();
 if(now>=next&&nextReport.compare_exchange_strong(next,now+5000))
  logf("ALPHA direct walk applied input=%.3f dir=(%.3f %.3f) velocity=(%.3f %.3f)->(%.3f %.3f) vertical=%.3f immediate=%d speed=%.2f; native collision follows",magnitude,direction[0],direction[2],before[0],before[2],after[0],after[2],after[1],standing,commandSpeed);
}
void installRopeAndBoxing(uintptr_t base){
  struct Site {uintptr_t rva;const char* bytes;size_t size;};
  const Site ropeChecks[]{
   {gameRva(0xdd3951,0xe62812),lostLegacy()?"\xc5\xf8\x10\x40\x10\xc5\xf8\xc6\xf0\xff\xc5\x78\xc6\xc0\x55":"\xc5\xf8\x10\x40\x10\xc5\xf8\xc6\xf0\xff\xc5\x78\xc6\xc0\x55",15},
   {gameRva(0xdbb8eb,0xe4a336),lostLegacy()?"\xf8\x11\x5c\x24\x50\xe8\xa0\x9c\xff\xff\x48\x8b\x8e\x60\x1d\x00":"\xc5\xf8\x11\x5c\x24\x60\xe8\x3a\xa2\xff\xff\x48\x8b\x8e\x00\x1b",16},
   {gameRva(0xdbb8f6,0xe4a340),lostLegacy()?"\x48\x8b\x8e\x60\x1d\x00\x00\xc5\xfa\x10\xb3\xd8\x00\x00\x00":"\x48\x8b\x8e\x00\x1b\x00\x00\xc5\xfa\x10\xb3\xd8\x00\x00\x00",15},
   {gameRva(0xdb5b30,0xe43fe0),lostLegacy()?"\x48\x83\xec\x38\x8b\x41\x18\x4c\x8d\x05\x12\xbd\xa2\x02":"\x48\x83\xec\x38\x8b\x41\x18\x4c\x8d\x05\x42\xe5\x91\x02",14},
   {gameRva(0xdb5a00,0xe43eb0),lostLegacy()?"\x48\x83\xec\x38\x8b\x41\x18\x4c\x8d\x05\x42\xbe\xa2\x02":"\x48\x83\xec\x38\x8b\x41\x18\x4c\x8d\x05\x72\xe6\x91\x02",14}};
  bool ropeMatched=true;
  for(const auto& check:ropeChecks){unsigned char bytes[16]{};
   if(!readMemory(base+check.rva,bytes,check.size)||memcmp(bytes,check.bytes,check.size)){
    ropeMatched=false;logf("ALPHA rope facing refused: signature %llx",check.rva);
   }
  }
  if(ropeMatched){
   ropeFacingHooks=new std::array<safetyhook::MidHook,2>;
   (*ropeFacingHooks)[0]=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0xdd3956,0xe62817)),ropeMotorCamera,safetyhook::MidHook::StartDisabled);
   (*ropeFacingHooks)[1]=safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0xdbb8f6,0xe4a340)),ropeMotorFacing,safetyhook::MidHook::StartDisabled);
   if((*ropeFacingHooks)[0]&&(*ropeFacingHooks)[1]&&(*ropeFacingHooks)[0].enable()&&(*ropeFacingHooks)[1].enable()){
    ropeFacingReady=true;setFirstPersonRopeFacingReady(true);
    logf("ALPHA rope facing installed: native motor camera and pendulum direction; FreeRope HMD/stick idle follow, no camera feedback");
   }else logf("ALPHA rope facing unavailable; both adapters remain inactive");
  }
  const unsigned char boxingReturn[]{0x48,0x8b,0x8c,0x24,0x20,0x05,0,0,0x48,0x33,0xcc};
  unsigned char boxingBytes[sizeof(boxingReturn)]{};
  if(readMemory(base+gameRva(0xf7db31,0x1005b51),boxingBytes,sizeof(boxingBytes))&&!memcmp(boxingBytes,boxingReturn,sizeof(boxingBytes))){
   boxingHeading=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0xf7db31,0x1005b51)),alignBoxingBody));
   logf("ALPHA boxing heading installed=%d; owned StrafeMelee only",bool(*boxingHeading));
  }else logf("ALPHA boxing heading refused: native return signature");
}
void walkVelocity(safetyhook::Context& c){velocity(c,false);}
void animationStopVelocity(safetyhook::Context& c){velocity(c,true);}
}
void installAlphaDirectWalk(){
 if(!alphaEnabled()||!alphaSettings().directWalking)return;
 static std::once_flag once;std::call_once(once,[]{
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  if(lostLegacy()){
   const std::array<unsigned char,21> entry{0x48,0x8b,0xc4,0x48,0x89,0x58,0x18,0x55,0x56,0x57,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0xe0,0,0,0};
   const std::array<unsigned char,9> call{0xe8,0xc6,0xf5,0xff,0xff,0x48,0x63,0x43,0x18};
   decltype(entry)::value_type bytes[entry.size()]{};
   if(!readMemory(base+0x1e397c0,bytes,entry.size())||memcmp(bytes,entry.data(),entry.size())||
      !readMemory(base+0x1e3a1f5,bytes,call.size())||memcmp(bytes,call.data(),call.size()))return;
   inputVectors=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+0x1e397c0),reinterpret_cast<void*>(calculateInput),safetyhook::InlineHook::StartDisabled));
   if(!*inputVectors||!inputVectors->enable())return;
   constexpr std::array<uintptr_t,3> velocityCalls{0xf17146,0xf17dd4,0xf1804e};
   const unsigned char arguments[]{0x48,0x8d,0x94,0x24,0xa0,0x03,0,0,0x49,0x8b,0xce,0xe8};
   for(const auto call:velocityCalls){
    int32_t displacement{};
    if(!readMemory(base+call-11,bytes,sizeof(arguments))||memcmp(bytes,arguments,sizeof(arguments))||
       !readField(base+call+1,displacement)||call+5+displacement!=0x1daec90)return;
   }
   const unsigned char stop[]{0x49,0x8b,0x8f,0x08,0x01,0,0,0xe8,0x5a,0xea,0x28,0xff,0x48,0x8b,0xc8,0x49,0x8d,0x97,0xb0,0x02,0,0,0xe8,0x2b,0x5f,0xe8,0};
   unsigned char observed[sizeof(stop)]{};
   const unsigned char body[]{0x48,0x8b,0x8c,0x24,0x50,0x0c,0,0,0x48,0x33,0xcc};
   const unsigned char rotation[]{0x48,0x83,0xec,0x48,0x48,0x8b,0x41,0x10,0x45,0x33,0xdb};
   if(!readMemory(base+0xf28d4a,observed,sizeof(stop))||memcmp(observed,stop,sizeof(stop))||
      !readMemory(base+0xf18322,bytes,sizeof(body))||memcmp(bytes,body,sizeof(body))||
      !readMemory(base+0x1daf010,bytes,sizeof(rotation))||memcmp(bytes,rotation,sizeof(rotation)))return;
   hooks=new std::array<safetyhook::MidHook,3>;
   for(unsigned i=0;i<hooks->size();++i){
    (*hooks)[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+velocityCalls[i]),walkVelocity);
    if(!(*hooks)[i])return;
   }
   releaseStop=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0xf28d60),animationStopVelocity));
   bodyHeading=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0xf18322),alignBody));
   ready=bool(*bodyHeading)&&bool(*releaseStop);
   if(ready){
    const unsigned char hullCall[]{0x48,0x8b,0xcb,0xe8,0x11,0x92,0x2,0x0,0x48,0x81,0xc3,0xe0};
    unsigned char actualHull[sizeof(hullCall)]{};
    if(readField(base+0x21025a7,actualHull)&&!memcmp(actualHull,hullCall,sizeof(hullCall))){
     footHistory=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x21025aa),boundFootHistory));
    }
    logf("TLL planted-foot capacity guard installed=%d",footHistory&&bool(*footHistory));
    headingReady=true;setFirstPersonNativeWalkReady(true);setFirstPersonClimbInputReady(true);
    installClimbSelector(base);installRopeAndBoxing(base);
   }
   const unsigned char deltaEntry[]{0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x40,0x48,0x8b,0xfa,0x48,0x8b,0xd9};
   const unsigned char stopDelta[]{0xe8,0x5b,0xd7,0x16,0x01};
   const unsigned char aimDelta[]{0x48,0x8d,0x54,0x24,0x50,0x48,0x8b,0xcb,0xc5,0xf8,0x77,0xe8,0xe8,0x6a,0xdb,0x00};
   if(ready&&readMemory(base+0x1daead0,bytes,sizeof(deltaEntry))&&!memcmp(bytes,deltaEntry,sizeof(deltaEntry))&&
      readMemory(base+0xc41370,bytes,sizeof(stopDelta))&&!memcmp(bytes,stopDelta,sizeof(stopDelta))&&
      readMemory(base+0xff7fd8,bytes,sizeof(aimDelta))&&!memcmp(bytes,aimDelta,sizeof(aimDelta))){
    animationDeltaStop=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+0x1daead0),reinterpret_cast<void*>(setVelocityFromAnimationDelta),safetyhook::InlineHook::StartDisabled));
    aimedSpeedReady=*animationDeltaStop&&bool(animationDeltaStop->enable());
   }
   logf("TLL immediate ground velocity, release and owned body heading installed=%d aimedSpeed=%d",bool(ready),bool(aimedSpeedReady));
   return;
  }
  // Check complete argument setup AND each relative call target before hooking.
  for(auto site:sites){unsigned char setup[]{0x48,0x8d,0x94,0x24,0,0,0,0,0x49,0x8b,0xce};
   memcpy(setup+4,&site.stackOffset,4);unsigned char bytes[16]{};int32_t relative{};
   if(!readMemory(base+site.rva-11,bytes,sizeof(bytes))||memcmp(bytes,setup,sizeof(setup))||bytes[11]!=0xe8){logf("ALPHA direct walk refused: argument signature %llx",site.rva);return;}
   memcpy(&relative,bytes+12,4);
   if(int64_t(site.rva)+5+relative!=0x1c90310){logf("ALPHA direct walk refused: SetVelocity target %llx",site.rva);return;}
  }
  // Verify the actual audited call including owner lookup, collision getter,
  // component-relative argument and SetVelocity target. e9733a was a plausible
  // but unused branch in the failed first trial; it is no longer hooked.
  const unsigned char stopSetup[]{0x49,0x8b,0x8f,0x08,0x01,0x00,0x00,0xe8,0xbe,0x0e,0x30,0xff,
   0x48,0x8b,0xc8,0x49,0x8d,0x97,0xb0,0x02,0x00,0x00,0xe8,0x5f,0x85,0xde,0x00};
  unsigned char stopBytes[sizeof(stopSetup)]{};
  if(!readMemory(base+0xea7d96,stopBytes,sizeof(stopBytes))||memcmp(stopBytes,stopSetup,sizeof(stopSetup))){logf("ALPHA direct walk refused: release component signature ea7dac");return;}
  hooks=new std::array<safetyhook::MidHook,3>;
  for(unsigned i=0;i<sites.size();++i){(*hooks)[i]=safetyhook::create_mid(reinterpret_cast<void*>(base+sites[i].rva),walkVelocity);
   if(!(*hooks)[i]){logf("ALPHA direct walk incomplete; all callbacks remain disabled");return;}}
  releaseStop=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0xea7dac),animationStopVelocity));
  if(!*releaseStop){logf("ALPHA direct walk incomplete: release callback unavailable; callbacks remain disabled");return;}
  ready=true;logf("ALPHA direct walk installed: 3 walking sites + audited release site ea7dac; neutral standing Move only; F8 releases with FP");
  // Exact boundaries plus the native setter/getter entry points. Never enable
  // unrotated input until BOTH direction conversion and body adapter exist.
  struct Check {uintptr_t rva;const char* bytes;size_t size;};
  const Check checks[]{
   {0x1fc518a,"\x48\x8b\xd0\x48\x8b\xcb\xe8\x7b\x7a\x02\x00\x48\x83\xc6\x50",15},
   {0x1d18710,"\x48\x8b\xc4\x48\x89\x58\x18\x55\x56\x57",10},
   {0x1c90150,"\x48\x89\x5c\x24\x08\x57\x48\x83\xec\x40\x48\x8b\xfa\x48\x8b\xd9",16},
   {0xbc7743,"\xc5\xf0\xc6\xc1\x55\xc5\xe8\x57\xd2\xc5\xf8\x2e\xc2\x76\x0f",15},
   {0xbc7752,"\xc5\xe8\xc6\xc1\x05\xc5\xf8\xc6\xc9\xe2\xc5\xf8\x11\x4d\x90",15},
   {0xbc7785,"\x48\x8b\x8f\x78\x39\x00\x00\x48\x8d\x55\x90\xe8\xbb\x89\x0c\x01",16},
   {0xe974e2,"\x48\x8b\x8c\x24\x50\x0c\x00\x00\x48\x33\xcc",11},
   {0x1c90690,"\x48\x83\xec\x48\x48\x8b\x41\x10\x45\x33\xdb",11},
   {0x16dae0,"\x48\x83\xec\x28\x8b\x41\x08",7}};
  for(auto& check:checks){unsigned char bytes[16]{};if(!readMemory(base+check.rva,bytes,check.size)||memcmp(bytes,check.bytes,check.size)){ready=false;logf("ALPHA native heading refused: signature %llx",check.rva);return;}}
  footHistory=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0x1fc5190),boundFootHistory));
  if(!*footHistory){ready=false;logf("ALPHA direct walking refused: planted-foot capacity guard unavailable");return;}
  inputVectors=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+0x1d18710),reinterpret_cast<void*>(calculateInput),safetyhook::InlineHook::StartDisabled));
  bodyHeading=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+0xe974e2),alignBody));
  if(!*inputVectors||!*bodyHeading){logf("ALPHA native heading hook creation failed; original input route retained");return;}
  if(!inputVectors->enable()){logf("ALPHA native heading enable failed; original input route retained");return;}
  headingReady=true;setFirstPersonNativeWalkReady(true);setFirstPersonClimbInputReady(true);
  installClimbSelector(base);
  installRopeAndBoxing(base);
  // Read-only validation of the precise predicates controlling PeekAround.
  // The callbacks never change return values or force a state transition.
  const unsigned char cornerExit[]{0xff,0x90,0xe8,0x01,0,0,0x84,0xc0,0x74,0x22};
  const unsigned char cornerPrepare[]{0xe8,0xfa,0x07,0,0,0x84,0xc0,0x74,0x6a};
  unsigned char exitBytes[sizeof(cornerExit)]{},prepareBytes[sizeof(cornerPrepare)]{};
  if(readMemory(base+0xcb8a36,exitBytes,sizeof(exitBytes))&&!memcmp(exitBytes,cornerExit,sizeof(exitBytes))&&
     readMemory(base+0xcb90f1,prepareBytes,sizeof(prepareBytes))&&!memcmp(prepareBytes,cornerPrepare,sizeof(prepareBytes))){
   cornerAudit=new std::array<safetyhook::MidHook,2>;
   (*cornerAudit)[0]=safetyhook::create_mid(reinterpret_cast<void*>(base+0xcb8a3c),auditCornerExit);
   (*cornerAudit)[1]=safetyhook::create_mid(reinterpret_cast<void*>(base+0xcb90f6),auditCornerPrepare);
   logf("ALPHA cover corner stage audit installed=%d/%d; pending requests only",bool((*cornerAudit)[0]),bool((*cornerAudit)[1]));
  }
  logf("ALPHA climb native input adapter active: gaze/body mapped before CalculateStickDirections; lateral selection corrected before native contact search");
  animationDeltaStop=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+0x1c90150),reinterpret_cast<void*>(setVelocityFromAnimationDelta),safetyhook::InlineHook::StartDisabled));
  if(*animationDeltaStop&&animationDeltaStop->enable()){
   logf("ALPHA post-animation stop installed: SetVelocityFromDelta, owned neutral standing Move + matching animation delta only");
   const Check aimChecks[]{
    {0xf70524,"\xe8\x67\xfe\x82\x00\xc4\xe2\x79\x18\xc0\xc5\xc8\x59\xc0",14},
    {0xf70541,"\x48\x8d\x54\x24\x50\x48\x8b\xcb\xc5\xf8\x77\xe8\xff\xfb\xd1\x00",16},
    {0x1c90160,"\xe8\x2b\x02\xb1\xff",5},
    {0x1c90173,"\xe8\x18\x02\xb1\xff",5},
    {0x17a0390,"\x40\x53\x48\x83\xec\x30\x8b\x0d\x10\x9c\x6e\x01",12}};
   bool matched=true;
   for(const auto& check:aimChecks){unsigned char bytes[16]{};
    if(!readMemory(base+check.rva,bytes,check.size)||memcmp(bytes,check.bytes,check.size)){
     matched=false;logf("ALPHA aimed walk speed refused: signature %llx",check.rva);
    }
   }
   aimedSpeedReady=matched;
   if(matched)logf("ALPHA aimed walk speed installed: owned standing GunMove caller=f70551 uses Walking speed=%.2f",alphaSettings().directWalkSpeed);
  }
  else logf("ALPHA post-animation stop unavailable; previous movement behavior retained");
  if(alphaFlag("THIEF_WALK_STOP_AUDIT",false)){
   const unsigned char expected[]{0x40,0x53,0x48,0x83,0xec,0x40,0xc5,0xf8,0x10,0x22};unsigned char bytes[sizeof(expected)]{};
   if(readMemory(base+0x1c90310,bytes,sizeof(bytes))&&!memcmp(bytes,expected,sizeof(bytes))){
    velocityAudit=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+0x1c90310),reinterpret_cast<void*>(auditSetVelocity),safetyhook::InlineHook::StartDisabled));
    if(*velocityAudit&&velocityAudit->enable())logf("ALPHA stop audit installed: read-only native SetVelocity callers, max120 records");
   }
  }
  logf("ALPHA native heading installed: owned Move input basis + native body world rotation; view=%s immediate standing speed=%.2f",alphaFlatTestEnabled()?"flat mouse/stick":"HMD + stick turn",alphaSettings().directWalkSpeed);
 });
}
}

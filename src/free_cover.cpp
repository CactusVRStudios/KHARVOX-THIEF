#include "free_cover.hpp"
#include "camera_hook.hpp"
#include "free_cover_policy.hpp"
#include "ground_move_mode.hpp"
#include "native_hook_carry.hpp"
#include "cover_state.hpp"
#include "combat_control.hpp"
#include <safetyhook.hpp>
#include <mutex>
#include <atomic>
#include <array>
#include <intrin.h>
namespace thief {namespace {
std::atomic<bool> installed{};
std::atomic<bool> restoredCoverReady{};
std::mutex mutex;
struct Request {FreeCrouchSource source;uint64_t tick{};bool enabled{},want{};};
Request request;FreeCrouchIntent intent;
FreeCrouchActor crouchOwner;
CrouchHeadroom headroom;
LoadedCoverRecovery loadedCover;
LoadedLoadout loadedLoadout;
safetyhook::InlineHook *coverEntry{},*coverAlternate{},*enterCrouch{},*pressCrouch{},*leaveCrouch{},*getCrouch{},*tunnelProbe{};
safetyhook::MidHook* tunnelGround{};
safetyhook::MidHook* restoredCoverExit{};
uintptr_t base(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
bool controllerOwner(uintptr_t controller,uintptr_t offset,uintptr_t expected,NativePlayerSample& p){
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 p=observeNativePlayer(scene.manager,false);uintptr_t object{},owner{},vt{};
 return p.player&&readField(p.player+offset,object)&&object==controller&&readField(object,vt)&&vt==base()+expected&&
  readField(object+0x108,owner)&&owner==p.player;
}
bool freshRequest(const NativePlayerSample& p,Request& out){
 {std::lock_guard lock(mutex);out=request;}
 const auto now=GetTickCount64();
 return installed&&out.enabled&&p.player&&out.source.actor.matches(p.handle,p.generation)&&
  out.tick&&now>=out.tick&&now-out.tick<=150;
}
bool freeGround(const NativePlayerSample& p,NativeHookCarry hook){
 unsigned mode{};uintptr_t state{},vt{},owner{};
 if(!freeCoverGroundState(p.state)||!readField(p.player+gameRva(0x3088,0x32e8),mode)||mode!=0||
    !freeGroundMoveMode(groundMoveModeRva(p.player))||!readField(p.player+gameRva(0x4740,0x4a70),state)||
    !readField(state,vt)||!readField(state+8,owner)||owner!=p.player)return false;
 const auto wanted=!strcmp(p.state,".?AVMove@Player@@")?gameRva(0x28e3368,0x2a30780):
  !strcmp(p.state,".?AVGunMove@Player@@")?gameRva(0x28da3f8,0x2a27780):gameRva(0x28cbdc8,0x2a19460);
 if(vt!=base()+wanted||hook!=NativeHookCarry::None)return false;
 unsigned char hurt{};
 return wanted!=gameRva(0x28e3368,0x2a30780)||(readField(state+0x1c5,hurt)&&!hurt);
}
bool freeGround(const NativePlayerSample& p){
 return freeGround(p,nativeHookCarry(base(),p.player,[](uintptr_t a,auto& v){return readField(a,v);},lostLegacy()));
}
bool crouchEnvironment(uintptr_t,const NativePlayerSample&,FreeCrouchClearance&);
// Distinguish an unreadable/half-restored controller from a verified authored
// restriction. The former waits; the latter must never be auto-converted.
bool recoveryMode(const NativePlayerSample& p,bool& allowed){
 unsigned mode{},request{};uintptr_t crouch{},vt{},owner{};FreeCrouchClearance clearance;
 const auto move=groundMoveModeRva(p.player);
 if(!p.player||!move||!readField(p.player+gameRva(0x3088,0x32e8),mode)||
    !readField(p.player+gameRva(0x1d30,0x1f90),crouch)||!readField(crouch,vt)||vt!=base()+gameRva(0x28cbe80,0x2a19250)||
    !readField(crouch+0x108,owner)||owner!=p.player||!readField(crouch+0x120,request)||
    !crouchEnvironment(crouch,p,clearance))return false;
 const auto hook=nativeHookCarry(base(),p.player,[](uintptr_t a,auto& v){return readField(a,v);},lostLegacy());
 if(hook==NativeHookCarry::Unknown)return false;
 allowed=mode==0&&freeGroundMoveMode(move)&&request<=1&&!clearance.forced&&hook==NativeHookCarry::None;
 return true;
}
bool nativePassageLocked(const NativePlayerSample& p){
 return headroom.nativePassage&&headroom.owner.matches(p.handle,p.generation)&&freeCoverGroundState(p.state);
}
bool owned(const NativePlayerSample& p){
 std::lock_guard lock(mutex);
 return p.player&&crouchOwner.matches(p.handle,p.generation)&&!nativePassageLocked(p);
}
// These are the native crouch controller's clearance tests, excluding only
// the profile's lack of a manual crouch binding. No capsule/pose memory is
// patched. Crouch::Enter/Exit remain responsible for collision and animation.
bool crouchEnvironment(uintptr_t controller,const NativePlayerSample& p,FreeCrouchClearance& clearance){
 uint32_t profile{},flags{};uintptr_t collision{};unsigned char disabled{},profileFlags[2]{},probeFlags[2]{},collisionTest{};
 if(!readField(base()+gameRva(0x2f00255,0x3ecefb5),disabled)||disabled||!readField(p.player+gameRva(0x3db0,0x4010),profile)||profile>=128||
    !readField(base()+gameRva(0x2effb80,0x30732f0)+profile*192+gameRva(0x22,0x2a),profileFlags)||!readField(controller+0x5c0,probeFlags)||
    !readField(p.player+gameRva(0x3978,0x3bd8),collision)||
    !readField(collision+0x53d,collisionTest)||!readField(collision+0xd0,flags))return false;
 clearance={profileFlags[0]!=0,probeFlags[1]!=0,probeFlags[0]!=0,collisionTest!=0,flags,profileFlags[1]!=0};return true;
}
bool constrainedHeadroom(const NativePlayerSample& p,bool valid,const FreeCrouchClearance& clearance){
 std::lock_guard lock(mutex);
 const bool wasNative=headroom.nativePassage;
 const bool blocked=headroom.update(playerIdentity(p),p.state,valid,clearance);
 if(wasNative!=headroom.nativePassage){
  if(headroom.nativePassage)crouchOwner={};
  logf("ALPHA native crawl passage=%d state=%s profile=%d/%d sweep=%d/%d collisionLow=%d handle=%p generation=%u",
   headroom.nativePassage,p.state,clearance.forced,clearance.profileCrouchEnabled,clearance.probeComplete,clearance.probeBlocked,
   clearance.collisionLow(),(void*)p.handle,p.generation);
 }
 return blocked;
}
void claimCrouch(const NativePlayerSample& p,bool tunnel){
 std::lock_guard lock(mutex);if(nativePassageLocked(p)||crouchOwner.matches(p.handle,p.generation))return;
 crouchOwner={p.handle,p.generation};
 logf("ALPHA free cover native crouch requested player=%p handle=%p generation=%u tunnel=%d; native Enter/Exit own posture and collision",(void*)p.player,(void*)p.handle,p.generation,tunnel);
}
bool probeGroundOwner(uintptr_t controller,NativePlayerSample& p){
 Request r;uint32_t nativeRequest{};
 return installed&&controllerOwner(controller,gameRva(0x1d30,0x1f90),gameRva(0x28cbe80,0x2a19250),p)&&freshRequest(p,r)&&freeGround(p)&&
  readField(controller+0x120,nativeRequest)&&nativeRequest<=1;
}
void tunnelGroundState(safetyhook::Context& c){
 // Only the SUBMISSION gate at ced8ff: allow a fresh native ceiling sweep
 // in Move/GunMove so cinematic tunnel entry works without holding A.
 // Never override ced7f0, the separate result-consumption comparison: Move
 // must retain the native hit-height filter. Pretending Move is Crouch there
 // made a landing/ledge hit force crouch before the traversal could complete.
 if(uint32_t(c.rax)==uint32_t(c.rdx))return;
 NativePlayerSample p;if(probeGroundOwner(c.rsi,p))c.rax=uint32_t(c.rdx);
}
void updateTunnelProbe(uintptr_t controller){
 tunnelProbe->call<void>(controller);
 NativePlayerSample p;FreeCrouchClearance clearance;
 if(!probeGroundOwner(controller,p)||!crouchEnvironment(controller,p,clearance))return;
 const bool low=constrainedHeadroom(p,true,clearance);
 // An authored ordinary Crouch also needs the same VR heading/height path.
 // Requests 2/3 (native peek/scripted actions) are explicitly excluded above.
 if(low&&!strcmp(p.state,".?AVCrouch@Player@@"))claimCrouch(p,true);
 static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+2000))
  logf("ALPHA tunnel clearance state=%s complete=%d blocked=%d retained=%d profile=%d/%d collisionLow=%d handle=%p generation=%u; native ground probe",p.state,clearance.probeComplete,clearance.probeBlocked,low,clearance.forced,clearance.profileCrouchEnabled,clearance.collisionLow(),(void*)p.handle,p.generation);
}
bool wants(uintptr_t controller,NativePlayerSample& p){
 Request r;uint32_t nativeRequest{};FreeCrouchClearance clearance;
 if(!controllerOwner(controller,gameRva(0x1d30,0x1f90),gameRva(0x28cbe80,0x2a19250),p)||!freshRequest(p,r)||!freeGround(p)||
    !readField(controller+0x120,nativeRequest)||nativeRequest!=0||
    !crouchEnvironment(controller,p,clearance)||clearance.forced)return false;
 return constrainedHeadroom(p,true,clearance)||r.want;
}
bool queryEnterCrouch(uintptr_t controller){
 const bool native=enterCrouch->call<bool>(controller);NativePlayerSample p;
 if(!wants(controller,p))return native;
 claimCrouch(p,freeCoverCrouchBlocked(p));
 return true;
}
bool queryPressCrouch(uintptr_t controller){
 // GunMove normally asks a tunnel-entry query only after a crouch press.
 // Our held physical stance uses the ordinary crouch predicate instead.
 const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress())-base();NativePlayerSample p;
 if(caller==gameRva(0xdf53cd,0xe85afd)&&wants(controller,p))return queryEnterCrouch(controller);
 return pressCrouch->call<bool>(controller);
}
int queryCrouchRequest(uintptr_t controller){
 const int native=getCrouch->call<int>(controller);NativePlayerSample p;Request r;
 // This getter also dispatches native crouch locomotion, not only standing.
 // Keep request1 under a confirmed ceiling even with no manual input. Never
 // replace authored peek/scripted values2/3 or another actor's controller.
 if(native<0||native>1||!controllerOwner(controller,gameRva(0x1d30,0x1f90),gameRva(0x28cbe80,0x2a19250),p)||!owned(p)||
    strcmp(p.state,".?AVCrouch@Player@@")||!freeGround(p))return native;
 const bool manual=freshRequest(p,r)&&r.want,blocked=freeCoverCrouchBlocked(p);
 const int result=crouchLocomotionRequest(native,manual,blocked);
 if(blocked){
  static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
  if(now>=due&&next.compare_exchange_strong(due,now+2000)){
   float move{};readField(p.player+gameRva(0x37bc,0x3a1c),move);
   logf("ALPHA tunnel locomotion native=%d request=%d manual=%d blocked=1 move=%.3f handle=%p generation=%u; native crouch movement retained",native,result,manual,move,(void*)p.handle,p.generation);
  }
 }
 return result;
}
bool queryLeaveCrouch(uintptr_t controller){
 const bool native=leaveCrouch->call<bool>(controller);NativePlayerSample p;Request r;
 FreeCrouchClearance clearance;uint32_t nativeRequest{};
 if(!controllerOwner(controller,gameRva(0x1d30,0x1f90),gameRva(0x28cbe80,0x2a19250),p)||!owned(p)||strcmp(p.state,".?AVCrouch@Player@@")||
    !readField(controller+0x120,nativeRequest)||nativeRequest>1||
    !crouchEnvironment(controller,p,clearance))return native;
 // Keep native forced posture and overhead clearance. Release our intent on
 // focus loss; never force the actor upright through a low ceiling.
 // Live trace: +5c1 changes 0->1 while +5c0 remains0 on open ground.
 // Treating this completed, unblocked probe as an unconditional exit made
 // Move/Crouch cycle every ~75ms despite a continuously held A request.
 return !constrainedHeadroom(p,true,clearance)&&clearance.leave(freshRequest(p,r)&&r.want&&freeGround(p));
}
bool blockCover(uintptr_t controller){
 NativePlayerSample p;Request r;
 return controllerOwner(controller,gameRva(0x1b58,0x1db8),gameRva(0x28c9eb8,0x2a18550),p)&&freshRequest(p,r)&&freeGround(p)&&!freeCoverNativePassage(p);
}
bool queryCoverEntry(uintptr_t controller,uintptr_t params){
 if(blockCover(controller))return false;
 return coverEntry->call<bool>(controller,params);
}
bool queryCoverAlternate(uintptr_t controller,uintptr_t params,uintptr_t out){
 // This call is the free Move entry selector, not an attached-cover action.
 const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress())-base();
 if(caller==gameRva(0xe8557f,0xf05bdb)&&blockCover(controller))return false;
 return coverAlternate->call<bool>(controller,params,out);
}
void loadedCoverExit(safetyhook::Context& c){
 // The late CoverStateBase exit query has already run. Change only its
 // boolean result; the following native global exit lock and Exit transition
 // still run. Do not select directional vaults, synthesize jumps or write the
 // player/state/collision objects from an XInput or rendering thread.
 if(!restoredCoverReady||vrInputSuspended())return;
 {std::lock_guard lock(mutex);if(!loadedCover.exit(loadedCover.owner,GetTickCount64()))return;}
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate||scene.dt<=0)return;
 const auto p=observeNativePlayer(scene.manager,false);CoverStateSample cover;bool allowed{};uintptr_t queryPlayer{};
 if(!readCoverState(p,cover)||!cover.settled||cover.moving||cover.state!=c.rsi||
    !readField(c.r12,queryPlayer)||queryPlayer!=p.player||!recoveryMode(p,allowed)||!allowed||
    !controllerWeaponStartup(p).settled())return;
 std::lock_guard lock(mutex);
 if(!loadedCover.exit(playerIdentity(p),GetTickCount64()))return;
 c.rax=(c.rax&~uintptr_t(0xff))|1u;
}
}
bool freeCoverCrouchOwned(const NativePlayerSample& p){return installed&&!strcmp(p.state,".?AVCrouch@Player@@")&&owned(p);}
bool freeCoverNativePassage(const NativePlayerSample& p){
 if(!installed)return false;
 std::lock_guard lock(mutex);return nativePassageLocked(p);
}
bool freeCoverButtonCrouch(const NativePlayerSample& p){
 std::lock_guard lock(mutex);
 return p.player&&request.source.actor.matches(p.handle,p.generation)&&request.enabled&&(intent.button||intent.restored);
}
bool freeCoverCrouchBlocked(const NativePlayerSample& p){
 if(!installed)return false;
 uintptr_t controller{},vt{},owner{};FreeCrouchClearance clearance;
 const bool ground=p.player&&freeCoverGroundState(p.state);
 const bool valid=ground&&readField(p.player+gameRva(0x1d30,0x1f90),controller)&&controller&&
  readField(controller,vt)&&vt==base()+gameRva(0x28cbe80,0x2a19250)&&readField(controller+0x108,owner)&&owner==p.player&&
  crouchEnvironment(controller,p,clearance);
 return constrainedHeadroom(p,valid,clearance);
}
void freeCoverControls(const NativePlayerSample& p,const hands::Snapshot& s,XINPUT_GAMEPAD& pad,bool eligible){
 const auto now=GetTickCount64();const auto recenter=firstPersonRecenterSerial();float drop{};
 // Losing headset input must not stand the actor up during recovery.
 // Keep only this actor's existing posture request; simulation keeps running.
 if(vrInputSuspended()){
  std::lock_guard lock(mutex);
  if(intent.evade){intent.evade=false;intent.releaseRequired=true;}
  if(request.source.actor.matches(p.handle,p.generation))request.tick=now;
  else request={};
  loadedCover.observe(playerIdentity(p),p.state,p.body==BodyContext::Dead,false,false,false,false,false,now);
  return;
 }
 const bool available=installed&&!alphaSettings().forcedCover&&!alphaFlatTestEnabled()&&alphaSettings().firstPerson&&
  eligible&&s.focused&&s.tick&&now>=s.tick&&now-s.tick<100;
 const bool context=available&&firstPersonCrouchContext(p,drop);
 const auto hook=available&&p.player?nativeHookCarry(base(),p.player,[](uintptr_t a,auto& v){return readField(a,v);},lostLegacy()):NativeHookCarry::Unknown;
 const bool ground=context&&p.player&&freeGround(p,hook);
 bool enabled=available&&context&&ground;
 bool watchRestore{};
 {std::lock_guard lock(mutex);
  watchRestore=loadedCover.owner!=playerIdentity(p)||loadedCover.phase!=LoadedCoverRecovery::Phase::Complete;
 }
 bool recoveryAllowed{};CoverStateSample cover;
 const bool groundState=freeCoverGroundState(p.state);
 // The added native reads are only needed around load/respawn, not on every
 // normal input poll for the remainder of gameplay.
 const bool recoveryKnown=watchRestore&&restoredCoverReady&&available&&p.rootValid&&recoveryMode(p,recoveryAllowed);
 const bool recoveredGround=recoveryKnown&&recoveryAllowed&&groundState&&freeGround(p,hook);
 const bool coverKnown=watchRestore&&p.body==BodyContext::Cover&&readCoverState(p,cover);
 bool restoreReady=recoveryKnown&&(!recoveryAllowed||
  ((!groundState||recoveredGround)&&(p.body!=BodyContext::Cover||coverKnown)));
 // Let the engine finish restoring/drawing/reattaching the loadout in its
 // original locomotion state. Crouch can otherwise strand the initial Draw
 // animation, and calibration would learn an idle/transition wrist pair.
 const auto loadout=watchRestore&&available?controllerWeaponStartup(p):WeaponStartupSample{};
 bool loadoutReady=true;
 if(watchRestore){
  std::lock_guard lock(mutex);
  if(p.body==BodyContext::Dead||!strcmp(p.state,".?AVEntry@Player@@"))loadedLoadout={};
  loadoutReady=loadedLoadout.update(playerIdentity(p),loadout,now);
  if(recoveryAllowed){restoreReady=restoreReady&&loadoutReady;enabled=enabled&&loadoutReady;}
  static uint64_t nextReport{};
  if(recoveryAllowed&&!loadoutReady&&now>=nextReport){nextReport=now+2000;
   logf("ALPHA loaded cover waiting for loadout state=%s mode=%u known=%d side=%u attached=%d weaponHandle=%p generation=%u; native restore retained",p.state,loadout.mode,loadout.known,loadout.side,loadout.attached,(void*)loadout.weapon.handle,loadout.weapon.generation);
  }
 }
 // A digital hold is independent of pose visibility and the mapper's
 // unrelated grip/trigger neutral gate. Session/focus/context release gates
 // below still apply, including a fresh press after a traversal transition.
 const bool mappedHeld=(pad.wButtons&XINPUT_GAMEPAD_B)!=0;
 const bool held=s.hands[1].lowerActive?s.hands[1].lower:mappedHeld;
 const bool buttonValid=s.hands[1].lowerActive||mappedHeld;
 const bool jump=(pad.wButtons&XINPUT_GAMEPAD_A)!=0;
 const bool ourCrouch=freeCoverCrouchOwned(p);
 // Observed even during films: no held/toggled input is preserved, only the
 // last confirmed ceiling for this actor across Script -> Entry -> Move.
 const bool blocked=freeCoverCrouchBlocked(p);
 bool want{},routedJump=jump,manualControls{},evade{};
 {std::lock_guard lock(mutex);
  // Keep sampling clearance while the native passage owns both pad buttons.
  // This lets a completed clear sweep return controls on the very next poll.
  manualControls=enabled&&!nativePassageLocked(p);
  const FreeCrouchSource source{{p.handle,p.generation},s.session,s.bindingsEpoch,recenter};
  const bool sourceChanged=intent.bind(source,held||(!buttonValid&&intent.buttonWasDown));
  static NativeObjectIdentity hookOwner;static NativeHookCarry previousHook=NativeHookCarry::Unknown;
  if(available&&(hookOwner!=source.actor||previousHook!=hook)){
   hookOwner=source.actor;previousHook=hook;
   logf("ALPHA contextual A hookCarry=%u state=%s handle=%p generation=%u; 0=unknown 1=none 2=active, active hook retains native drop and movement",unsigned(hook),p.state,(void*)p.handle,p.generation);
  }
  const auto previousRecovery=loadedCover.phase;
  loadedCover.observe(playerIdentity(p),p.state,p.body==BodyContext::Dead||!strcmp(p.state,".?AVEntry@Player@@"),
   eligible,restoreReady,recoveryAllowed,recoveredGround,coverKnown&&cover.settled&&!cover.moving,now);
  if(previousRecovery!=loadedCover.phase)logf("ALPHA loaded cover recovery phase=%u state=%s handle=%p generation=%u modeAllowed=%d",unsigned(loadedCover.phase),p.state,(void*)p.handle,p.generation,recoveryAllowed);
  const bool adopted=loadedCover.adopt(playerIdentity(p),enabled&&loadoutReady);
  if(adopted){
   intent.restore(held);
   if(!strcmp(p.state,".?AVCrouch@Player@@"))crouchOwner=playerIdentity(p);
   logf("ALPHA restored cover adopted into free crouch handle=%p generation=%u state=%s; native Exit/Enter, no held A required",(void*)p.handle,p.generation,p.state);
  }
  // A pause or a temporarily incomplete ground/camera sample is not a
  // deliberate request to stand. Different actors/traversal still clear it.
  const bool wasEvading=intent.evade;
  const bool fullStick=FreeCrouchIntent::fullEvadeStick(pad.sThumbLX,pad.sThumbLY);
  want=intent.update(manualControls,held,jump,drop,now,alphaSettings().crouchToggle,buttonValid,blocked,
   groundState&&hook!=NativeHookCarry::Active&&(!recoveryKnown||recoveryAllowed),fullStick);
  evade=intent.evade;
  if(evade&&!wasEvading&&mappedHeld)logf("ALPHA directional evade: right A forwarded as native B, stick=(%d %d) state=%s",int(pad.sThumbLX),int(pad.sThumbLY),p.state);
  routedJump=intent.routeJump(manualControls,ourCrouch,jump,now,blocked);
  if(!crouchOwner.matches(p.handle,p.generation)||!freeCoverGroundState(p.state))crouchOwner={};
  if(want!=request.want)logf("ALPHA free cover crouch=%d physical=%d button=%d drop=%.3fm state=%s rawA=%d actionActive=%d mappedA=%d tracked=%d enabled=%d handle=%p generation=%u sourceChanged=%d context=%d ground=%d jump=%d releaseRequired=%d",want,intent.physical,intent.button,drop,p.state,s.hands[1].lower,s.hands[1].lowerActive,mappedHeld,s.hands[1].tracked,enabled,(void*)p.handle,p.generation,sourceChanged,context,ground,jump,intent.releaseRequired);
  request={source,now,enabled,want};
 }
 if(manualControls&&!evade)pad.wButtons&=~XINPUT_GAMEPAD_B;
 if(routedJump)pad.wButtons|=XINPUT_GAMEPAD_A;else pad.wButtons&=~XINPUT_GAMEPAD_A;
}
bool freeCoverCrouchAction(uintptr_t input,uintptr_t caller){
 if(caller!=gameRva(0xdf53bc,0xe85aec))return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 auto p=observeNativePlayer(scene.manager,false);uintptr_t controller{};
 return p.player&&input==p.player+gameRva(0x3740,0x39a0)&&readField(p.player+gameRva(0x1d30,0x1f90),controller)&&wants(controller,p);
}
void installFreeCover(){
 static std::once_flag once;
 std::call_once(once,[]{
 if(!alphaEnabled()||alphaFlatTestEnabled()||!alphaSettings().firstPerson||alphaSettings().forcedCover)return;
 struct Hook {uintptr_t rva;const char* bytes;size_t size;void* callback;safetyhook::InlineHook** destination;};
 const Hook hooks[]{
  {gameRva(0xccd050,0xd51510),"\x40\x55\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57",12,(void*)queryCoverEntry,&coverEntry},
  {gameRva(0xcccee0,0xd513a0),"\x48\x89\x5c\x24\x20\x55\x56\x57\x48\x81\xec\x30\x04\x00\x00",15,(void*)queryCoverAlternate,&coverAlternate},
  {gameRva(0xce9fa0,0xd6ee30),lostLegacy()?"\x80\x3d\x7e\x01\x16\x03\x00\x75\x6f\x4c\x8b\x81\x08\x01\x00\x00":"\x80\x3d\xae\x62\x21\x02\x00\x75\x6f\x4c\x8b\x81\x08\x01\x00\x00",16,(void*)queryEnterCrouch,&enterCrouch},
  {gameRva(0xcea020,0xd6eeb0),"\x48\x8b\xc4\x41\x54\x41\x56\x41\x57",9,(void*)queryPressCrouch,&pressCrouch},
  {gameRva(0xcec560,0xd71430),"\x4c\x8b\x81\x08\x01\x00\x00\x4c\x8d\x0d",10,(void*)queryLeaveCrouch,&leaveCrouch},
  {gameRva(0xced650,0xd72620),"\x4c\x8b\xdc\x56\x41\x54\x41\x55\x48\x81\xec\x90\x04\x00\x00",15,(void*)updateTunnelProbe,&tunnelProbe},
  {gameRva(0xce9e40,0xd6ecd0),"\x8b\x81\x20\x01\x00\x00\xc3",7,(void*)queryCrouchRequest,&getCrouch}
 };
 for(const auto& h:hooks){unsigned char bytes[24]{};if(!readMemory(base()+h.rva,bytes,h.size)||memcmp(bytes,h.bytes,h.size)){
   logf("ALPHA free cover refused: signature %llx; native controls retained",h.rva);return;
 }}
 const unsigned char probeBytes[]{0x3b,0xc2,0x0f,0x85,0xe5,0x01,0x00,0x00};
 unsigned char actualProbe[sizeof(probeBytes)]{};
 if(!readMemory(base()+gameRva(0xced8ff,0xd728cf),actualProbe,sizeof(actualProbe))||memcmp(actualProbe,probeBytes,sizeof(probeBytes))){
  logf("ALPHA free cover refused: tunnel submission signature; native controls retained");return;
 }
 tunnelGround=new safetyhook::MidHook(safetyhook::create_mid((void*)(base()+gameRva(0xced8ff,0xd728cf)),tunnelGroundState,safetyhook::MidHook::StartDisabled));
 if(!*tunnelGround||!tunnelGround->enable()){
  logf("ALPHA free cover refused: tunnel probe installation failed");return;
 }
 // Atomic feature activation: no A consumption or cover suppression until
 // every adapter exists. Failed installation rolls back all enabled hooks.
 for(const auto& h:hooks){
  *h.destination=new safetyhook::InlineHook(safetyhook::create_inline((void*)(base()+h.rva),h.callback,safetyhook::InlineHook::StartDisabled));
  if(!**h.destination||!(*h.destination)->enable()){
   if(*tunnelGround){const auto disabled=tunnelGround->disable();(void)disabled;}
   for(const auto& rollback:hooks)if(*rollback.destination){const auto disabled=(*rollback.destination)->disable();if(!disabled)logf("ALPHA free cover rollback warning at %llx",rollback.rva);}
   logf("ALPHA free cover installation failed at %llx; native controls retained",h.rva);return;
  }
 }
 installed=true;
 // Optional recovery adapter cannot disable the proven ordinary crouch path
 // if this additional native call site differs on another game build.
 const unsigned char exitBytes[]{0xe8,0x3f,0xea,0x03,0x00,0x84,0xc0,0x74,0x2a,0x44,0x38,0x2d,0x04,0xd4,0x25,0x02};
 const unsigned char legacyExit[]{0xe8,0x79,0xf5,0x03,0x00,0x84,0xc0,0x74,0x2a,0x80,0x3d,0xb3,0x7e,0x1a,0x03,0x00};
 unsigned char actualExit[sizeof(exitBytes)]{};
 if(readMemory(base()+gameRva(0xca2bdc,0xd26e92),actualExit,sizeof(actualExit))&&!memcmp(actualExit,lostLegacy()?legacyExit:exitBytes,sizeof(exitBytes))){
  restoredCoverExit=new safetyhook::MidHook(safetyhook::create_mid((void*)(base()+gameRva(0xca2be1,0xd26e97)),loadedCoverExit,safetyhook::MidHook::StartDisabled));
  restoredCoverReady=bool(*restoredCoverExit)&&bool(restoredCoverExit->enable());
 }
 logf("ALPHA loaded cover recovery installed=%d; native late Exit, default free-cover mode only, saved crouch handed to owned posture",restoredCoverReady.load());
 logf("ALPHA free cover installed=1; physical crouch22/12cm + %s right A, native ground tunnel submission and cinematic clearance handoff; native landing/ledge hit-height rejection retained; ceiling owns posture and locomotion independently of A",alphaSettings().crouchToggle?"toggle":"hold");
 });
}
}

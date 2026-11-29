#include "free_cover_policy.hpp"
#include "weapon_startup.hpp"
#include "native_hook_carry.hpp"
#include <unordered_map>
#include <cstdio>
#include <stdexcept>
#include <limits>
using namespace thief;
void require(bool b,const char* message){if(!b)throw std::runtime_error(message);}
int main(){try{
 for(bool toggle:{false,true}){
  FreeCrouchIntent intent;
  const FreeCrouchSource actor{{42,1},1,2,3};
  intent.bind(actor,false);
  uint64_t now=100;
  auto press=[&](bool down,int16_t x,int16_t y,bool blocked=false,bool ground=true){
   return intent.update(ground,down,false,0.f,++now,toggle,true,blocked,false,FreeCrouchIntent::fullEvadeStick(x,y));
  };
  press(false,0,0);
  require(!press(true,-2000,32767)&&intent.evade,"explosion: full forward and right A passes through without crouch");
  require(!press(true,0,0)&&intent.evade,"stick returning to centre during evade cannot start crouch");
  require(!press(false,0,0)&&!intent.evade,"release ends the evade press");
  require(press(true,0,0)&&!intent.evade,"fresh stationary A crouches");
  require(press(true,32767,0)&&!intent.evade,"starting to walk while holding crouch cannot start evade");
  press(false,0,0);
  require(!press(true,-22000,-22000)&&intent.evade,"a full diagonal can evade out of a toggled stance");
  press(false,0,0);
  require(press(true,10000,10000)&&!intent.evade,"partial tilt preserves moving crouch");
  press(false,0,0);
  require(!press(true,0,32767,true)&&!intent.evade,"low clearance reserves posture");
  require(!press(true,0,32767)&&!intent.evade,"clearing the ceiling cannot replay held A");
  press(false,0,0);press(true,-32768,0);
  require(intent.evade,"full sideways evade works on the signed axis boundary");
  press(true,0,32767,false,false);
  require(!press(true,0,32767)&&!intent.evade,"holding through evade, pause or traversal cannot replay the action");
  press(false,0,0);press(true,0,32767);
  auto reload=actor;++reload.actor.generation;intent.bind(reload,true);
  require(!press(true,0,32767)&&!intent.evade,"held A cannot transfer to a respawned actor");
 }
 {
  // Real controller layout and generational handles, with a movable process
  // object. A retained +210 hook after native Drop must not reserve A forever.
  std::unordered_map<uintptr_t,unsigned char> memory;
  const uintptr_t base=0x140000000,player=0x10000,control=0x20000,node=0x30000,hook=0x40000,moved=0x50000;
  auto put=[&](uintptr_t a,const auto& value){auto b=reinterpret_cast<const unsigned char*>(&value);for(size_t i=0;i<sizeof(value);++i)memory[a+i]=b[i];};
  auto read=[&](uintptr_t a,auto& value){auto b=reinterpret_cast<unsigned char*>(&value);for(size_t i=0;i<sizeof(value);++i){auto it=memory.find(a+i);if(it==memory.end())return false;b[i]=it->second;}return true;};
  auto sample=[&]{return nativeHookCarry(base,player,read);};
  auto empty=[&]{put(player+0x1b08,control);put(control,base+0x28daf98);put(control+0x108,player);put(control+0x120,NativeObjectIdentity{});put(control+0x130,NativeObjectIdentity{});};
  require(sample()==NativeHookCarry::Unknown,"missing controller cannot claim free crouch");
  empty();require(sample()==NativeHookCarry::None,"allocated but empty hook controller permits free crouch");
  const NativeObjectIdentity id{node,7};
  put(node+8,hook);put(hook+0xbc,uint32_t(7));put(hook,base+0x2874888);
  for(uintptr_t offset:{0x120u,0x130u}){empty();put(control+offset,id);require(sample()==NativeHookCarry::Active,"pending pickup and held winch both reserve native action");}
  put(control+0x210,id);put(control+0x130,NativeObjectIdentity{});
  require(sample()==NativeHookCarry::None,"remembered dropped hook does not block future crouch");
  put(control+0x130,id);put(node+8,moved);put(moved+0xbc,uint32_t(7));put(moved,base+0x2874888);
  require(sample()==NativeHookCarry::Active,"relocated hook is still held for same generation");
  put(moved+0xbc,uint32_t(8));require(sample()==NativeHookCarry::Unknown,"recycled hook cannot be accepted");
  put(moved+0xbc,uint32_t(7));put(moved,base+0x2874880);require(sample()==NativeHookCarry::Unknown,"foreign held type cannot be accepted");
  put(moved,base+0x2874888);put(control+0x108,player+8);require(sample()==NativeHookCarry::Unknown,"foreign controller owner cannot be accepted");
  empty();put(control,base+0x28daf90);require(sample()==NativeHookCarry::Unknown,"foreign controller type cannot be accepted");
  empty();put(control+0x130,id);
  unsigned reads{};auto racing=[&](uintptr_t a,auto& value){if(a==control+0x130&&++reads==2)put(control+0x130,NativeObjectIdentity{});return read(a,value);};
  require(nativeHookCarry(base,player,racing)==NativeHookCarry::Unknown,"changed possession during read cannot become stale reservation");
  for(bool toggle:{false,true}){
   FreeCrouchIntent intent;intent.restore(false);
   require(!intent.update(false,true,false,.5f,100,toggle,true,false,false)&&!intent.restored&&!intent.physical,"hook ownership releases restored/manual/physical VR crouch intent");
   require(!intent.update(true,true,false,0,110,toggle),"held drop A cannot become crouch after hook release");
   intent.update(true,false,false,0,120,toggle);
   require(intent.update(true,true,false,0,130,toggle),"fresh A crouches again after hook put down");
   FreeCrouchClearance low{false,true,true,false,0};
   require(!low.leave(false),"yielding to native hook never forces standing through a ceiling");
  }
 }
 const auto missing=std::numeric_limits<float>::quiet_NaN();
 {
  const NativeObjectIdentity actor{0x1234,7},gun{0x5678,9};
  LoadedLoadout loadout;LoadedCoverRecovery recovery;
  WeaponStartupSample sample{true,1,1,gun,true};
  auto tick=[&](const char* state,uint64_t now){
   const bool ready=loadout.update(actor,sample,now);
   recovery.observe(actor,state,false,true,ready,true,freeCoverGroundState(state),true,now);
   return ready;
  };
  // Replayed cold-start ordering: a restored slot/attachment already exists,
  // but native Draw is still running when Cover becomes available.
  for(uint64_t t=1000;t<5000;t+=20){
   require(!tick(".?AVCover@Player@@",t),"initial Draw cannot complete loadout readiness");
   require(!recovery.exit(actor,t)&&!sample.equipped(),"pending draw is neither exit-ready nor weapon-choice acknowledgement");
  }
  sample.mode=2;sample.side=0;
  for(uint64_t t=5000;t<5300;t+=20)require(!tick(".?AVCover@Player@@",t),"saved left attachment waits for native hand-switch completion");
  sample.side=1;require(!tick(".?AVCover@Player@@",5300),"first equipped frame cannot end restore");
  for(uint64_t t=5320;t<=5560;t+=20)tick(".?AVCover@Player@@",t);
  require(recovery.exit(actor,5560),"settled native right attachment releases cover without user tricks");
  tick(".?AVMove@Player@@",5580);
  require(recovery.adopt(actor,true),"native exit hands over to free crouch exactly once");
  sample.mode=3;require(sample.equipped()&&!sample.settled(),"reload acknowledges drawn weapon but cannot calibrate startup");
  for(unsigned mode:{1u,5u,6u,7u}){sample.mode=mode;require(weaponTransitionMode(mode)&&!sample.equipped()&&!sample.settled(),"draw/holster/switch are not ready or acknowledged");}
  sample={true,0,1,{},false};loadout={};
  for(uint64_t t=6000;t<=6260;t+=20)loadout.update(actor,sample,t);
  require(loadout.update(actor,sample,6280),"truly unarmed startup does not wait for a firearm");
  require(!loadout.update({actor.handle,8},sample,6300),"new generation cannot inherit readiness");
  sample={true,2,1,gun,true};loadout={};
  for(uint64_t t=7000;t<=7260;t+=20)loadout.update(actor,sample,t);
  require(loadout.update(actor,sample,7280),"settled equipped fixture");
  require(!loadout.update(actor,{},7300),"unreadable relocation frame revokes readiness");
  require(!loadout.update(actor,sample,7320),"restored data must settle again");
  require(!loadout.update(actor,sample,8000),"pause or tracking gap cannot spend wall-clock time as animation settling");
  require(!qualifiedSupportSpan(0,.5337f)&&!qualifiedSupportSpan(0,.8116f),"recorded cold pistol idle wrists cannot poison support profile");
  require(qualifiedSupportSpan(0,.1022f)&&qualifiedSupportSpan(0,.1545f)&&qualifiedSupportSpan(1,.3549f)&&qualifiedSupportSpan(1,.3744f),"recorded warm pistol and rifle grips remain qualified");
 }
 {
  const NativeObjectIdentity actor{0x1234,7};
  constexpr auto cover=".?AVCover@Player@@",move=".?AVMove@Player@@",crouch=".?AVCrouch@Player@@";
  LoadedCoverRecovery r;
  auto observe=[&](const char* state,uint64_t now,bool ready=true,bool free=true,bool settled=true){
   r.observe(actor,state,false,true,ready,free,freeCoverGroundState(state),settled,now);
  };
  observe(cover,1000,false);require(!r.exit(actor,1000),"loading/tracking gap cannot request native exit");
  observe(cover,1200,true,true,false);require(!r.exit(actor,1200),"native cover entry animation must settle first");
  observe(cover,1250);require(r.exit(actor,1251),"saved ordinary cover requests native Exit without stick/look/button");
  require(!r.exit({actor.handle,8},1251)&&!r.exit(actor,1501),"exit cannot cross generation or stale input");
  require(!r.adopt(actor,true),"crouch cannot be claimed while still attached to cover");
  observe(move,1300);require(!r.exit(actor,1300)&&!r.adopt(actor,false),"native exit completes before camera/ground readiness");
  observe(move,1320);require(r.adopt(actor,true)&&!r.adopt(actor,true),"handoff adopts crouch exactly once");
  observe(cover,1350);require(!r.exit(actor,1350),"later authored cover is not mistaken for the initial checkpoint");
  r.observe(actor,".?AVDead@Player@@",true,false,false,false,false,false,1400);
  observe(cover,1500);require(r.exit(actor,1500),"respawn can restore cover with the same actor handle/generation");
  r={};observe(move,2000);observe(cover,2400);require(r.exit(actor,2400),"brief initial Move before restored Cover is tolerated");
  r={};observe(move,3000);observe(move,4100);observe(cover,4200);require(!r.exit(actor,4200),"normal play consumes the startup window");
  r={};observe(cover,5000,true,false);observe(cover,5100);require(!r.exit(actor,5100),"scripted cover mode cannot leak a later exit request");
  r={};observe(crouch,6000);require(r.adopt(actor,true),"directly restored ordinary Crouch receives VR ownership too");
  r={};observe(cover,7000);observe(".?AVEdge@Player@@",7010);observe(move,7020);
  require(!r.adopt(actor,true),"climbing cancels a pending handoff instead of inheriting crouch");
  r={};observe(cover,8000);r.observe({},"",false,false,false,false,false,false,8010);
  require(!r.exit(actor,8020),"level teardown invalidates the queued exit");
 }
 for(bool toggle:{false,true}){
  FreeCrouchIntent restored;restored.restore(false);
  require(restored.update(true,false,false,0,1000,toggle),"restored crouch needs no held A");
  require(restored.update(true,false,false,0,5000,toggle),"walking/aiming without A cannot silently stand after restore");
  require(!restored.update(false,false,false,0,5001,toggle,true,false,true)&&restored.restored,"pause with same ground actor preserves restored posture but issues no input");
  require(restored.update(true,false,false,0,5002,toggle),"resuming restores crouch without a button press");
  const bool firstPress=restored.update(true,true,false,0,5010,toggle);
  require(firstPress==!toggle,"Toggle press stands, Hold press takes over existing crouch");
  require(!restored.update(true,false,false,0,5020,toggle),"deliberate Hold release or Toggle action releases restored posture");
  restored.restore(false);require(!restored.update(true,false,true,0,6000,toggle),"jump can leave restored crouch");
  restored.restore(false);restored.update(true,false,false,0,7000,toggle,true,true);
  require(!restored.restored,"confirmed tunnel clearance takes over restored manual stance");
  restored.restore(false);require(!restored.update(false,false,false,0,8000,toggle)&&!restored.restored,"traversal clears adopted free stance");
 }
 // Restored native stance survives input rebinding within the same life.
 for(bool toggle:{false,true}){
  FreeCrouchSource src{{0x10D6C05368ull,4010},1,27,3};FreeCrouchIntent intent;
  intent.bind(src,false);intent.restore(true);
  require(!intent.update(false,false,false,0,9000,toggle,true,false,true),"pause suppresses input while retaining restored crouch");
  for(unsigned boundary=0;boundary<3;++boundary){
   if(boundary==0)++src.epoch;if(boundary==1)++src.session;if(boundary==2)++src.recenter;
   intent.bind(src,false);
   require(intent.update(true,false,false,0,9100+boundary*10,toggle),"restored crouch survives same-life profile/session/recenter rebind");
  }
  ++src.epoch;intent.bind(src,true);
  require(intent.update(true,true,false,0,9150,toggle)&&intent.update(true,false,false,0,9160,toggle),"stale held button and its release cannot stand after profile rebind");
  ++src.actor.generation;intent.bind(src,false);
  require(!intent.update(true,false,false,0,9200,toggle),"restored stance cannot cross actor generations");
 }
 // Recorded actor-object relocation while A was continuously held. The
 // handle/generation remain the same; raw object addresses are not identity.
 for(bool toggle:{false,true}){
  FreeCrouchIntent state;FreeCrouchActor lease{0x10D6C08E50ull,15376};
  FreeCrouchSource source{lease,7,2,1};
  require(state.bind(source,false),"initial input source established");
  require(state.update(true,true,false,0,1000,toggle),"crouch acquired before object relocation");
  const uintptr_t objects[]{0x10D6F28500ull,0x10D6F27E80ull,0x10D6F27800ull};
  for(unsigned i=0;i<3;++i){
   require(!lease.matches(objects[i],15376),"moving object address is never actor ownership");
   require(lease.matches(source.actor.handle,source.actor.generation),"native crouch ownership survives object relocation");
   require(!state.bind(source,true),"unchanged handle/session cannot reset held intent");
   require(state.update(true,true,false,0,1010+i*20,toggle),"Hold/Toggle survives each recorded object relocation");
  }
  auto changed=source;++changed.actor.generation;
  require(state.bind(changed,true)&&!state.update(true,true,false,0,1100,toggle),"respawn/reused handle requires fresh release");
  state.update(true,false,false,0,1110,toggle);
  require(state.update(true,true,false,0,1120,toggle),"new actor accepts fresh crouch press");
  for(unsigned boundary=0;boundary<4;++boundary){
   if(boundary==0)++changed.actor.handle;
   if(boundary==1)++changed.session;
   if(boundary==2)++changed.epoch;
   if(boundary==3)++changed.recenter;
   require(state.bind(changed,true)&&!state.update(true,true,false,0,1200+boundary*40,toggle),"actor/session/profile/recenter boundary clears old crouch");
   state.update(true,false,false,0,1210+boundary*40,toggle);
   require(state.update(true,true,false,0,1220+boundary*40,toggle),"fresh press works after each real boundary");
  }
 }
 {
  FreeCrouchIntent held;
  require(held.update(true,true,false,0,1000),"held crouch acquired before temporary camera sample loss");
  require(held.update(true,true,false,std::numeric_limits<float>::quiet_NaN(),1010),"valid digital hold survives missing HMD height sample");
  require(held.update(true,true,false,missing,2000),"valid held button does not require HMD height at any duration");
  require(!held.update(true,false,false,missing,2010),"digital release still stands immediately without HMD height");
 }
 {
  FreeCrouchIntent physical;
  require(physical.update(true,false,false,.3f,1000),"physical crouch acquired");
  require(physical.update(true,false,false,missing,1200),"short missing height does not pulse standing");
  require(!physical.update(true,false,false,missing,1251),"lost physical height expires after bounded grace");
  require(physical.update(true,false,false,.3f,1300),"real crouched height recovers");
  require(!physical.update(true,false,false,.1f,1301),"real standing height is never delayed");
  require(physical.update(true,false,false,.3f,1400),"physical stance reacquired");
  require(!physical.update(false,false,false,missing,1401),"focus/traversal loss bypasses sample grace");
 }
 for(bool toggle:{false,true}){
  FreeCrouchIntent action;
  require(action.update(true,true,false,0,1000,toggle),"button acquired before action gap");
  require(action.update(true,false,false,0,1100,toggle,false),"inactive action is not a button release");
  require(action.update(true,true,false,0,1200,toggle),"held recovery has no extra Toggle edge");
  require(action.update(true,false,false,0,1449,toggle,false),"short action gap preserves button");
  require(!action.update(true,false,false,0,1451,toggle,false),"prolonged inactive action fails closed");
  require(!action.update(true,true,false,0,1500,toggle),"recovery after long gap requires real release");
  action.update(true,false,false,0,1510,toggle);
  require(action.update(true,true,false,0,1520,toggle),"new valid press after gap works");
  require(!action.update(true,false,true,0,1530,toggle,false),"jump wins even during a short action gap");
  require(!action.update(true,true,false,0,1800,toggle),"held recovery cannot undo jump release gate");
 }
 FreeCrouchAim aim;using Command=FreeCrouchAimCommand;
 require(aim.update(1,1,9,true,true,true,2,false)==Command::Start,"first support grip in crouch starts native weapon aim");
 require(aim.update(1,1,9,true,true,true,4,true)==Command::None,"held aim never restarts animation each frame");
 require(aim.update(1,1,9,true,true,true,3,false)==Command::None,"reload is not interrupted to start aim");
 require(aim.update(1,1,9,true,true,true,2,false)==Command::Start,"support aim resumes after native reload");
 require(aim.update(1,1,9,true,true,false,4,true)==Command::Stop,"release exits only the bridge's request");
 require(aim.update(1,1,9,true,true,false,4,true)==Command::None,"release is not queued twice");
 require(aim.update(1,1,9,false,true,true,2,false)==Command::None,"scripted crouch is not borrowed");
 require(aim.update(1,1,9,true,false,true,2,false)==Command::None,"no active weapon cannot start aim");
 require(aim.update(1,1,9,true,true,true,1,false)==Command::None,"equip animation is retained");
 require(aim.update(1,1,9,true,true,true,2,false)==Command::Start,"new valid grip starts");
 require(!aim.exit(1,2,9,true,4),"recycled actor cannot release an old request");
 require(aim.update(1,1,11,true,true,true,4,true)==Command::None,"relocated owned weapon component keeps initiated aim");
 require(aim.exit(1,1,12,true,4)&&!aim.exit(1,1,12,true,4),"crouch exit releases its aim exactly once using the current component");
 require(aim.update(1,1,9,true,true,true,2,false)==Command::Start,"request ready before respawn");
 require(aim.update(1,2,9,true,true,false,4,true)==Command::None,"respawn resets aim ownership");
 for(auto s:{".?AVMove@Player@@",".?AVGunMove@Player@@",".?AVCrouch@Player@@"})require(freeCoverGroundState(s),"free ground included");
 for(auto s:{".?AVEdge@Player@@",".?AVEdgeClimbUp@Player@@",".?AVJump@Player@@",".?AVFall@Player@@",".?AVOverHeadSwing@Player@@",".?AVFreeRope@Player@@",".?AVWallRope@Player@@",".?AVCover@Player@@",".?AVSwimming@Player@@",".?AVBoatDriving@Player@@",".?AVMelee@Player@@"})require(!freeCoverGroundState(s),"authored traversal/button context preserved");
 // Reproduce the measured failing sequence: crouch starts, the overhead
 // probe completes with no blockage, then is scheduled again. Intent stays on.
 FreeCrouchClearance clearance{false,false,false,true,1};
 for(unsigned frame=0;frame<600;++frame){
  clearance.probeComplete=frame%3!=0;
  require(!clearance.leave(true),"Clear overhead probe cannot stand a held/toggled crouch");
 }
 require(clearance.leave(false),"Released crouch stands when ceiling is clear");
 clearance.probeBlocked=true;
 require(!clearance.leave(false),"Blocked overhead probe preserves crouch after release");
 clearance.probeComplete=false;clearance.collisionFlags=1u<<15;clearance.profileCrouchEnabled=true;
 require(!clearance.leave(false),"Enabled native crouch profile honors its independent collision constraint");
 clearance.collisionProbe=false;
 require(clearance.leave(false),"Inactive collision probe cannot retain stale low-ceiling flag");
 clearance.forced=true;
 require(!clearance.leave(false),"Forced native low posture is never stood up");
 CrouchHeadroom ceiling;NativeObjectIdentity child{0x123,8};
 FreeCrouchClearance blocked{false,true,true,true,1},pending{false,false,false,true,1},clear{false,true,false,true,1};
 constexpr auto crouch=".?AVCrouch@Player@@",move=".?AVMove@Player@@",script=".?AVScript@Player@@",entry=".?AVEntry@Player@@";
 {
  // R223 Quest: forced crawl -> ordinary Move -> Crouch, with a clear sweep
  // but collision flags 0x8001 and no manual request for the entire stop.
  CrouchHeadroom roof;FreeCrouchIntent controls;
  const FreeCrouchClearance entrance{true,true,true,true,0x10008001,false};
  const FreeCrouchClearance exit{false,true,false,true,0x8001,false};
  auto pendingExit=exit;pendingExit.probeComplete=false;
  require(roof.update(child,move,true,entrance)&&roof.nativePassage,"native low entrance");
  require(roof.update(child,move,true,pendingExit),"await a completed overhead sweep when exiting");
  require(!roof.update(child,move,true,exit)&&!roof.nativePassage,"release crawl at the clear exit even with the old collision bit");
  for(const auto& sample:{pendingExit,exit,pendingExit,exit}){
   require(!roof.update(child,crouch,true,sample)&&sample.leave(false),"open space stays clear across probe resubmissions");
   require(crouchLocomotionRequest(1,false,roof.blocked)==0&& !sample.leave(true),"ordinary manual crouch still owns its press");
  }
  require(!controls.routeJump(true,true,true,1000,roof.blocked),"jump waits for the native stand transition");
  require(controls.routeJump(true,false,false,1100,roof.blocked),"fresh jump reaches Move after standing");
  auto enabled=exit;enabled.profileCrouchEnabled=true;
  require(roof.update(child,crouch,true,enabled)&&!enabled.leave(false),"enabled crouch profile still honors collision with a clear sweep");
  auto roofHit=exit;roofHit.probeBlocked=true;
  require(roof.update(child,crouch,true,roofHit)&&!roofHit.leave(false),"a real roof in an ordinary profile still blocks standing");
  require(roof.update(child,crouch,true,pendingExit),"a pending probe retains a real roof");
 }
 {
  // R167 at the entrance: Move, native posture 1, request 0, profile
  // bytes 1/0, both sweep bytes 1 and active collision flags 0x10008001.
  CrouchHeadroom roof;
  const FreeCrouchClearance entrance{true,true,true,true,0x10008001,false};
  auto next=entrance;
  next.collisionProbe=false;
  roof.update(child,move,true,next);
  require(!roof.nativePassage,"a wall hit without the second native clearance test cannot hand off controls");
  next=entrance;next.profileCrouchEnabled=true;
  roof.update(child,crouch,true,next);
  require(!roof.nativePassage,"authored crouch-enabled tunnels keep ordinary crouch locomotion");
  next=entrance;next.probeComplete=false;
  roof.update(child,move,true,next);
  require(!roof.nativePassage,"a pending sweep alone cannot start the handoff");
  roof.update(child,move,true,entrance);
  require(roof.nativePassage,"confirmed forced-low entrance yields native action and motor in Move");
  roof.update(child,crouch,true,next);
  roof.update(child,crouch,false,clear);
  require(roof.nativePassage,"async sweep and missing samples preserve native locomotion in the passage");
  FreeCrouchIntent controls;
  require(!controls.update(!roof.nativePassage,true,true,.3f,10000,true,true,true),"VR toggle cannot steal the passage action");
  require(controls.routeJump(!roof.nativePassage,true,true,10000,true),"native passage receives the original jump input");
  next=entrance;next.probeBlocked=false;next.collisionFlags=1;
  roof.update(child,move,true,next);
  require(!roof.nativePassage,"completed clear sweep releases native passage even in the same forced-low profile");
  require(roof.blocked,"the game's independent low-posture request is still honored");
  roof.update(child,move,true,clear);
  require(!controls.update(true,true,false,0,10100,true,true,roof.blocked),"held button at exit cannot create a toggle");
  controls.update(true,false,false,0,10110,true,true,roof.blocked);
  require(controls.update(true,true,false,0,10120,true,true,roof.blocked),"next fresh press operates ordinary VR crouch on open ground");
  for(auto state:{".?AVProne@Player@@",".?AVProne2@Player@@",script}){
   roof.update(child,move,true,entrance);
   roof.update(child,state,true,entrance);
   require(!roof.nativePassage&&!freeCoverGroundState(state),"native prone and script bypass all free-ground controls");
   roof.update(child,move,true,pending);
   require(!roof.nativePassage,"post-traversal Move needs a new confirmed entrance");
  }
  roof.update(child,move,true,entrance);
  roof.update({child.handle,child.generation+1},move,true,pending);
  require(!roof.nativePassage,"respawn cannot inherit the previous actor's passage");
 }
 require(ceiling.update(child,crouch,true,blocked),"measured blocked child crawl ceiling is retained");
 require(ceiling.update(child,crouch,true,pending),"new pending probe cannot temporarily release the ceiling");
 require(ceiling.update(child,crouch,false,clear),"failed read cannot claim free headroom");
 require(!ceiling.update(child,crouch,true,clear),"completed clear probe permits standing after exiting tunnel");
 ceiling.update(child,crouch,true,blocked);
 require(!ceiling.update({child.handle,9},crouch,true,pending),"new avatar never inherits prior ceiling");
 ceiling.update(child,crouch,true,blocked);
 require(!ceiling.update(child,".?AVJump@Player@@",true,pending),"leaving ground for a real jump releases headroom constraint");
 // Recorded second transition: Crouch/block -> Entry -> Script/probe reset
 // -> Move/probe reset. Neither the scene nor actor changes identity.
 ceiling.update(child,crouch,true,blocked);
 require(!ceiling.update(child,entry,true,clear),"Entry never forces the film camera");
 require(!ceiling.update(child,script,true,clear),"cinema probe reset is not a completed ground clearance");
 require(ceiling.update(child,move,true,pending),"known tunnel restores crouch on return to Move without a new button press");
 require(ceiling.update(child,crouch,true,pending),"re-entry pending job retains clearance");
 require(ceiling.update(child,crouch,true,blocked),"fresh native sweep confirms the ceiling");
 require(!ceiling.update(child,move,true,clear),"moving out to a clear ceiling releases the constraint");
 // First cinematic enters a tunnel from standing: no previous crouch exists.
 require(!ceiling.update(child,script,false,pending),"ordinary film has no guessed ceiling");
 require(!ceiling.update(child,move,true,pending),"first tunnel entry waits for an actual sweep");
 require(ceiling.update(child,move,true,blocked),"standing native sweep can discover the initial tunnel");
 require(!ceiling.update(child,".?AVFreeRope@Player@@",false,pending),"rope keeps its native posture");
 require(!ceiling.update(child,move,true,pending),"old tunnel does not constrain a traversal return");
 // R022 regression: leave was correctly blocked, but the getter returned0
 // without A, skipping native Crouch::Update's cef360 locomotion dispatch.
 // Reproduce cinematic reset, automatic entry, releases/toggles, async gaps
 // and exit using the same policy called by the production getter/input.
 for(bool toggle:{false,true}){
  CrouchHeadroom roof;FreeCrouchIntent input;
  input.bind({child,1,1,1},false);
  require(!roof.update(child,script,false,pending),"cinematic is not forced to use crouch locomotion");
  require(roof.update(child,move,true,blocked),"tunnel after cinematic requires no held A");
  for(unsigned frame=0;frame<400;++frame){
   const auto now=uint64_t(20000+frame*10);
   const bool held=frame>=50&&frame%80<40; // start without A, then arbitrary presses
   const bool valid=frame%40!=25;
   const bool low=roof.update(child,crouch,frame%23!=0,frame%3?blocked:pending);
   const bool manual=input.update(true,held,false,0,now,toggle,valid,low);
   require(low&&!manual&&!input.button,"forced tunnel ignores Hold/Toggle presses entirely");
   require(crouchLocomotionRequest(1,manual,low)==1,"no A still enables native forward/back/strafe dispatch");
   require(!blocked.leave(manual),"native low ceiling prevents standing without manual crouch");
   require(crouchLocomotionRequest(0,manual,low)==1,"ordinary request reset cannot disable retained tunnel movement");
   for(int scripted:{-1,2,3})require(crouchLocomotionRequest(scripted,manual,low)==scripted,"authored requests and invalid native values are never rewritten");
  }
  input.update(true,true,false,0,25000,toggle,true,true);
  require(!roof.update(child,crouch,true,clear),"completed clear exit releases environmental crouch");
  require(!input.update(true,true,false,0,25010,toggle,true,false),"held A from tunnel cannot create a latent manual crouch on exit");
  input.update(true,false,false,0,25020,toggle);
  require(input.update(true,true,false,0,25030,toggle),"new A press works again outside the tunnel");
  const bool released=input.update(true,false,false,0,25040,toggle);
  require(released==toggle,"ordinary Hold/Toggle semantics restored outside tunnel");
  require(crouchLocomotionRequest(1,released,false)==int(toggle),"unconstrained native request follows manual stance again");
 }
 {
  FreeCrouchIntent blockedJump;
  require(!blockedJump.routeJump(true,true,true,1000,true),"no jump while crouched under a ceiling");
  require(!blockedJump.queuedJumpUntil&&!blockedJump.jumpPulseUntil,"blocked jump cannot accumulate an exit ticket");
  require(!blockedJump.routeJump(true,false,true,1050,false),"held blocked jump cannot launch the actor when exiting");
  require(!blockedJump.routeJump(true,false,false,1060,false),"release after tunnel has no delayed jump");
  require(blockedJump.routeJump(true,false,true,1070,false),"new jump outside tunnel is accepted");
  blockedJump.routeJump(true,true,true,1200,true);
  require(blockedJump.routeJump(false,false,true,1210,true),"attached ledge/rope jump bypasses ground tunnel gate");
 }
 CrouchCeilingEye eye;
 require(eye.update(true,true,.82f)==.82f,"fitted crouch eye is remembered");
 require(eye.update(true,false,0.f)==.82f,"Move handoff cannot snap the eye to standing height");
 require(eye.update(true,true,.1f)==.82f,"re-enter animation cannot lift the eye through the ceiling");
 require(eye.update(true,true,.9f)==.9f,"lower native posture can still lower the eye");
 require(eye.update(false,false,0.f)==0&&eye.depth==0,"completed clear probe releases eye clamp");
 for(float reference:{.95f,1.65f})for(bool button:{false,true}){
  const float depth=reference*.45f;
  for(float physical:{0.f,.15f,.6f}){
   const auto h=crouchViewHeight(reference,physical,depth,button,true,.2f);
   require(std::abs(h.height-(reference-depth))<.00001f&&h.physical==0,"release/toggle-off/physical rise cannot put camera above blocked crouch");
  }
  const auto lower=crouchViewHeight(reference,-depth-.1f,depth,button,true,.2f);
  require(lower.height<lower.base,"further physical lowering remains possible under ceiling");
  require(crouchViewHeight(reference,0,0,false,false,.2f).height==reference,"open ground releases synthetic crouch height");
 }
 // Limits are physical metres regardless of avatar height/world scale.
 for(float scale:{.425f,1.f,2.f})for(float reference:{.95f,1.65f}){
  for(float depth:{0.f,.25f,.6f})for(bool button:{false,true})for(bool blocked:{false,true}){
   for(float offset:{-1.4f,-.4f,-.05f,0.f,.1f,.15f,.8f}){
    const auto h=crouchViewHeight(reference*scale,offset*scale,depth*scale,button,blocked,.2f*scale,scale);
    require(std::abs(h.base-(reference-depth)*scale)<.00001f,"neutral height follows native body posture for every avatar");
    require(h.physical>=-.05f*scale-.00001f&&h.physical<=.15f*scale+.00001f,"extra vertical travel bounded in real metres");
    require(!blocked||h.physical<=0,"ceiling prohibition takes priority over upward head allowance");
    require(std::abs(h.height-h.base-h.physical)<.00001f,"shared camera/hand contribution remains coherent");
   }
  }
  const auto physical=crouchViewHeight(reference*scale,-.4f*scale,.4f*scale,false,false,.2f*scale,scale);
  require(std::abs(physical.height-(reference-.4f)*scale)<.00001f,"physical crouch still lowers camera with body by40cm, not twice or only5cm");
 }
 FreeCrouchIntent p;
 require(!p.update(true,false,false,.10f,1000),"standing jitter ignored");
 require(p.update(true,false,false,.23f,1010),"physical duck enters");
 require(p.update(true,false,false,.15f,1020),"threshold hysteresis");
 require(!p.update(true,false,false,.11f,1030),"physical duck releases");
 require(p.update(true,true,false,0,1040),"A ducks without physical movement");
 require(!p.update(true,false,false,0,1050),"A release stands");
 require(!p.update(false,true,false,.4f,1060),"climbing cancels crouch intent");
 require(!p.update(true,true,false,0,1070),"held ledge-drop button cannot become crouch");
 p.update(true,false,false,0,1080);
 require(p.update(true,true,false,0,1090),"fresh press after traversal works");
 require(!p.update(true,true,true,.4f,1100),"jump wins over duck");
 require(!p.update(true,true,false,.4f,1200),"native jump handoff is protected");
 require(p.update(true,false,false,.4f,1400),"physical duck resumes after jump window");
 require(p.update(true,true,false,missing,1500),"valid button continues independently of missing height");
 p.reset();
 require(!p.update(true,false,true,.4f,2000),"crouched jump releases stance");
 require(!p.routeJump(true,true,true,2000),"jump edge waits for native stand transition");
 require(!p.update(true,false,false,.4f,2300),"tap remains queued beyond initial stand window");
 require(!p.routeJump(true,true,false,2300),"no duplicate crouch jump");
 require(p.routeJump(true,false,false,2400),"jump edge reaches Move after stand");
 require(!p.routeJump(true,false,false,2500),"buffer emits one short pulse");
 require(p.routeJump(false,false,true,2600),"native climbing jump passes through");
 // Multiple XInput polls during one held press must not toggle repeatedly.
 p.reset();
 for(uint64_t t=3000;t<13000;t+=5)require(p.update(true,true,false,0,t),"Hold stays crouched across ten seconds of polling");
 require(!p.update(true,false,false,0,13000),"Hold stands on release");
 p.reset();
 require(p.update(true,true,false,0,14000,true),"Toggle first press crouches");
 for(uint64_t t=14005;t<15000;t+=5)require(p.update(true,true,false,0,t,true),"Toggle held press never retriggers");
 require(p.update(true,false,false,0,15000,true),"Toggle survives release");
 require(!p.update(true,true,false,0,15010,true),"Toggle second press stands");
 require(!p.update(true,true,false,0,15020,true),"Toggle second held press stays standing");
 p.update(true,false,false,0,15030,true);
 require(p.update(true,true,false,0,15040,true),"Toggle re-enters");
 require(!p.update(false,true,false,0,15050,true),"Traversal or focus loss clears toggle");
 require(!p.update(true,true,false,0,15060,true),"Return with button held does not recrouch");
 p.update(true,false,false,0,15070,true);
 require(p.update(true,true,false,0,15080,true),"New press after context loss works");
 require(!p.update(true,true,true,0,15100,true),"Jump clears toggle");
 require(!p.update(true,true,false,0,15500,true),"Held A cannot restore toggle after jump");
 p.update(true,false,false,0,15510,true);
 require(p.update(true,true,false,.3f,15520,true),"Toggle and physical duck coexist");
 p.update(true,false,false,.3f,15530,true);
 require(p.update(true,true,false,.3f,15540,true)&&!p.button,"Clearing toggle cannot stand through physical duck");
 require(!p.update(true,false,false,.1f,15550,true),"Physical rise releases final crouch intent");
 p.reset(true);
 require(!p.update(true,true,false,0,16000,true),"Recenter with held button waits for release");
 std::puts("Free-cover stable actor lifetime, bounded sample gaps, clearance, Hold/Toggle, physical crouch, traversal and jump checks passed.");return 0;
 }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}

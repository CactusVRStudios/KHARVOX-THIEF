#include "manual_reload.hpp"
#include "manual_cocking.hpp"
#include "flashlight_pose.hpp"
#include "held_torch.hpp"
#include "native_hand_action.hpp"
#include "melee_pose.hpp"
#include "arm_ik.hpp"
#include "camera_hook.hpp"
#include "first_person.hpp"
#include "alpha_settings.hpp"
#include "upper_body.hpp"
#include "combat_control.hpp"
#include "weapon_grip.hpp"
#include "laser_sight.hpp"
#include "two_hand.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <mutex>

namespace thief { namespace {
using circlevr::Vec3;using circlevr::Quat;using circlevr::Pose;
// Existing CharacterHandIK owns two ArmIkChain instances. All native calls run
// in Player::PostAnimBlending_Async, after native wall/holster hand corrections.
// This reuses the game's solver, lazy joint evaluation and dirty propagation.
// Neither render eye runs another IK solve. The separate weapon grip adapter
// preserves fingers in the owned skinning preparation, once for both eyes.
struct alignas(16) JointPose { Vec3 position;float w;Quat rotation; };
struct alignas(16) ArmSolve {
 uintptr_t chain{};int arm{-1};uint32_t padding{};
 float target[4]{};float reached[4]{};float weight{1};bool rejectUnreachable{};
};
static_assert(offsetof(ArmSolve,target)==0x10&&offsetof(ArmSolve,weight)==0x30&&sizeof(ArmSolve)==0x40);
using Begin=void(*)(uintptr_t);
using End=void(*)(uintptr_t,bool);
using GetJoint=const JointPose*(*)(uintptr_t,int);
using Solve=bool(*)(ArmSolve*);
using RotateLocal=void(*)(uintptr_t,int,const Quat*,bool);
uintptr_t base{};std::atomic<bool> enabled{};
constexpr uint32_t jointHashes[2][3]={{0x756e4e81,0x56f87b24,0x57f325c7},{0x43cd3726,0x64819adf,0x658ac43c}};
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
bool valid(Quat q){const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;return std::isfinite(n)&&n>.9f&&n<1.1f;}
bool readJoint(uintptr_t chain,int index,JointPose& out){
 auto ptr=reinterpret_cast<GetJoint>(base+gameRva(0x172aa30,0x181da50))(chain,index);
 return readMemory(reinterpret_cast<uintptr_t>(ptr),&out,sizeof(out))&&finite(out.position)&&valid(out.rotation);
}
bool chainValid(uintptr_t chain,uintptr_t player,uintptr_t names,uint32_t count,unsigned hand){
 uintptr_t vt{},owner{},indices{},cache{};int16_t kind{},n{},joints[4]{};unsigned char fields[5]{};
 if(!readField(chain,vt)||vt!=base+gameRva(0x29bbc68,0x2b0ff58)||!readField(chain+8,owner)||owner!=player||
    !readField(chain+0x10,kind)||kind!=3||!readField(chain+0x12,n)||n!=4||
    !readField(chain+0x18,indices)||!readMemory(indices,joints,sizeof(joints))||
    !readField(chain+0x20,cache)||cache||!readMemory(chain+0x40,fields,sizeof(fields)))return false;
 if(fields[0]!=hand||fields[2]!=1||fields[3]!=2||fields[4]!=3)return false;
 for(unsigned i=0;i<4;++i){
  if(joints[i]<0||uint32_t(joints[i])>=count)return false;
  uint32_t hash{};if(i&&(!readField(names+uintptr_t(joints[i])*16,hash)||hash!=jointHashes[hand][i-1]))return false;
 }
 return true;
}
struct ChainScope {
 uintptr_t chain;
 explicit ChainScope(uintptr_t p):chain(p){reinterpret_cast<Begin>(base+gameRva(0x172b630,0x181e780))(chain);}
 // Discard uncommitted scratch on all rejected paths, using the same native
 // release as End. Never leave cache+20 live for the next animation update.
 ~ChainScope(){if(chain)reinterpret_cast<Begin>(base+gameRva(0x172c1e0,0x181f330))(chain);}
 void commit(){reinterpret_cast<End>(base+gameRva(0x172bb80,0x181ecd0))(chain,true);chain=0;}
};
struct NativeScratchScope {
 // CharacterHandIK::Update22bddf and WeaponIK::Apply17fa35c use this native
 // scope before BeginJointSet. It installs the current job fiber's allocator
 // at native FLS+38; calling Begin without it dereferences null at14ccb48.
 alignas(16) unsigned char state[32]{};
 NativeScratchScope(){
  using Enter=void(*)(void*,const char*,uint32_t,const char*);
  reinterpret_cast<Enter>(base+gameRva(0x14e4290,0x15b86a0))(state,"KHARVOX THIEF/arm_ik.cpp",1,"THIEF tracked native arms");
 }
 ~NativeScratchScope(){using Leave=void(*)(void*);reinterpret_cast<Leave>(base+gameRva(0x14e4890,0x15b8ca0))(state);}
 bool ready()const{
  DWORD slot{};uintptr_t allocator{},vt{};
  return readField(base+gameRva(0x2e89fac,0x2ffafd4),slot)&&readField(reinterpret_cast<uintptr_t>(FlsGetValue(slot))+0x38,allocator)&&
   allocator&&readField(allocator,vt)&&vt>base&&vt<base+0x3500000;
 }
};
bool weaponWrist(const NativePlayerSample& p,uintptr_t anim,uintptr_t names,unsigned count,Quat& desired,const Pose* binding=nullptr,Pose* nativeMuzzle=nullptr,Pose* currentBinding=nullptr){
 if(!alphaSettings().independentAim)return false;
 const auto weapon=activeControllerWeapon(p);if(!weapon)return false;
 const unsigned main=weaponHand(p.body);
 if(!main&&!controllerWeaponPrimaryAttached(p,weapon))return false;
 Pose aim;if(!(lostLegacy()?lostLegacyHand(p,main,true,aim):firstPersonHand(main,true,aim)))return false;
 uintptr_t loc{},entries{};unsigned locCount{};
 if(!readField(weapon+0x1e0,loc)||!readField(loc+4,locCount)||!locCount||locCount>128||!readField(loc+8,entries))return false;
 // Qualify a root-bone muzzle locator: the current pistol's native asset is
 // +Z forward, and muzzle orientation is identity. Keep the asset rotation
 // explicit so a non-identity root locator can be handled the same way.
 JointPose muzzle{};bool found=false;
 for(unsigned i=0;i<locCount;++i){uint32_t hash{};int16_t bone{};
  if(!readField(entries+i*48+32,hash)||hash!=0x38bcbb1f)continue; // muzzle
  if(!readField(entries+i*48+36,bone)||!readMemory(entries+i*48,&muzzle,sizeof(muzzle))||!valid(muzzle.rotation)||!finite(muzzle.position))return false;
  const auto gunModel=lostLegacy()?equippedLegacyGunModel(weapon):nullptr;
  if(lostLegacy()&&!gunModel&&bone==0){uint32_t type{};if(readField(weapon+0x860,type))alignLegacyMuzzleRim(type,bone,muzzle.position);}
  if(bone!=0){
   if(!lostLegacy()||bone< -1)return false;
   if(bone>0){
    uintptr_t weaponAnim{},world{};JointPose root{};
    if(!readField(loc+0x10,weaponAnim)||!readField(weaponAnim+0x108,world)||!readField(world,root)||!valid(root.rotation)||!finite(root.position))return false;
    const Pose gun{root.rotation,root.position};Pose resolved=gun;
    if(!readRenderedWeaponMuzzle(weapon,resolved))return false;
    const auto local=circlevr::compose(circlevr::inverse(gun),resolved);
    muzzle.position=local.position;muzzle.rotation=local.orientation;
   }
  }
  if(lostLegacy()&&bone<=0){
   Pose localPose{muzzle.rotation,muzzle.position};
   if(alignLegacyGunModel(gunModel,localPose))muzzle.position=localPose.position;
  }
  found=true;break;
 }
 if(!found)return false;
 if(nativeMuzzle)*nativeMuzzle={muzzle.rotation,muzzle.position};
 if(binding){desired=circlevr::normalize(aim.orientation*circlevr::conjugate(binding->orientation*muzzle.rotation));return valid(desired);}
 int wrist=-1,prop=-1;
 for(unsigned i=0;i<count;++i){uint32_t hash{};if(!readField(names+i*16,hash))return false;
  if(hash==jointHashes[main][2])wrist=int(i);
  if(hash==(main?0x05fc3888u:0xa7479ec2u))prop=int(i);
 }
 if(wrist<0||prop<0)return false;
 using Joint=const JointPose*(*)(uintptr_t,int);
 auto get=reinterpret_cast<Joint>(base+gameRva(0x159c550,0x1687c90));JointPose w{},a{};
 if(!readMemory(reinterpret_cast<uintptr_t>(get(anim+0x30,wrist)),&w,sizeof(w))||
    !readMemory(reinterpret_cast<uintptr_t>(get(anim+0x30,prop)),&a,sizeof(a))||!valid(w.rotation)||!valid(a.rotation)||
    !finite(w.position)||!finite(a.position)||circlevr::length(a.position-w.position)>.3f)return false;
 const auto wristToBarrel=circlevr::normalize(circlevr::conjugate(w.rotation)*a.rotation*muzzle.rotation);
 if(currentBinding)*currentBinding=circlevr::compose(circlevr::inverse(Pose{w.rotation,w.position}),Pose{a.rotation,a.position});
 desired=circlevr::normalize(aim.orientation*circlevr::conjugate(wristToBarrel));
 static std::atomic<unsigned> reports{};if(reports++<3)
  logf("ALPHA tracked weapon wrist qualified weapon=%p wrist=%d prop=%d; native attachment+muzzle basis -> controller aim",(void*)weapon,wrist,prop);
 return true;
}
Pose controllerWrist(unsigned hand,const Pose& grip,const Quat* weaponRotation){
 // Uncharted left wrist +Z points along the palm, right -Z. The native palm
 // offsets are mirrored in Y. Circle's grip->wrist principle applies, but its
 // idTech wrist axes do not: this is the Uncharted anatomical basis adapter.
 // Hand roll/offset is a first trial, to be checked visually on each character.
 auto basis=Quat::fromAxisAngle({0,0,1},-1.57079632679f);
 if(hand){
  basis=basis*Quat::fromAxisAngle({1,0,0},3.14159265359f);
  // Headset/screenshot comparison: right palm was rolled180 degrees.
  // Roll around the wrist's own longitudinal Z axis, preserving the
  // mirrored finger direction and grip position; left wrist unchanged.
  basis=basis*Quat::fromAxisAngle({0,0,1},3.14159265359f);
 }
 // Positive native local-X pitch lowers the fingers from forward+Z toward
 // -Y. Apply in grip space before the mirrored wrist bases, equally for both
 // hands, without undoing the headset-confirmed right-hand roll correction.
 const auto pitch=Quat::fromAxisAngle({1,0,0},alphaSettings().handPitchDegrees*.01745329252f);
 const auto desired=weaponRotation?*weaponRotation:circlevr::normalize(grip.orientation*pitch*basis);
 // Offset in native avatar units; XR metre scale already applied to grip.
 const auto target=grip.position+circlevr::rotate(grip.orientation,{hand?-.025f:.025f,0,-.08f});
 return {desired,target};
}
bool driveArm(uintptr_t chain,const Pose& wanted,float& residual,float& reach,Pose* solved=nullptr,bool attachContact=false){
 ChainScope scope(chain);JointPose shoulder{},elbow{},wrist{};
 if(!readJoint(chain,1,shoulder)||!readJoint(chain,2,elbow)||!readJoint(chain,3,wrist))return false;
 const float upper=circlevr::length(elbow.position-shoulder.position),lower=circlevr::length(wrist.position-elbow.position);
 if(!std::isfinite(upper)||!std::isfinite(lower)||upper<.05f||lower<.05f||upper>1.f||lower>1.f)return false;
 auto target=wanted.position;const auto desired=wanted.orientation;
 if(!valid(desired))return false;
 auto delta=target-shoulder.position;reach=circlevr::length(delta);
 if(!finite(target)||!std::isfinite(reach)||reach<.005f||reach>2.f)return false;
 const float bounded=std::clamp(reach,std::abs(upper-lower)+.005f,(upper+lower)*.995f);
 target=shoulder.position+delta*(bounded/reach);
 ArmSolve ik{};ik.chain=chain;ik.target[0]=target.x;ik.target[1]=target.y;ik.target[2]=target.z;ik.target[3]=1;
 if(!reinterpret_cast<Solve>(base+gameRva(0x17f9750,0x18f0b60))(&ik)||!readJoint(chain,3,wrist))return false;
 // Same local delta contract as WeaponIK::Apply at17fa763..17fa8f3:
 // local' = local * inverse(currentWorld) * targetWorld.
 const auto rotation=circlevr::normalize(circlevr::conjugate(wrist.rotation)*desired);
 reinterpret_cast<RotateLocal>(base+gameRva(0x172c5c0,0x181f710))(chain,3,&rotation,true);
 if(!readJoint(chain,3,wrist))return false;
 if(attachContact){
  // Free hands retain normal reach clamping. A latched support palm must
  // instead meet the solved weapon, not the unreachable raw controller.
  // Correct the remaining endpoint in the SAME native scratch chain before
  // commit; End propagates its descendants, including palm and fingers.
  const auto delta=wanted.position-wrist.position;const float error=circlevr::length(delta);
  if(!std::isfinite(error)||error>.45f)return false;
  if(error>.0005f){
   if(!readJoint(chain,2,elbow))return false;
   uintptr_t cache{},locals{};JointPose local{};
   if(!readField(chain+0x20,cache)||!cache||!readField(cache,locals)||!locals||
      !readMemory(locals+3*sizeof(JointPose),&local,sizeof(local))||!finite(local.position))return false;
   local.position=local.position+circlevr::rotate(circlevr::conjugate(elbow.rotation),delta);
   memcpy(reinterpret_cast<void*>(locals+3*sizeof(JointPose)),&local.position,sizeof(local.position));
   // CharacterHandIK chain vtable+48 =172d960; same local invalidation
   // contract as native RotateLocal172c5c0. Scratch writes are discarded
   // if the world-space contact does not validate, before any commit.
   reinterpret_cast<void(*)(uintptr_t,int)>(base+gameRva(0x172d960,0x1820aa0))(chain,3);
   if(!readJoint(chain,3,wrist)||circlevr::length(wrist.position-wanted.position)>.002f)return false;
  }
  target=wanted.position;
 }
 residual=circlevr::length(wrist.position-target);
 const float alignment=std::abs(wrist.rotation.x*desired.x+wrist.rotation.y*desired.y+wrist.rotation.z*desired.z+wrist.rotation.w*desired.w);
 if(!std::isfinite(residual)||residual>.04f||alignment<.98f)return false;
 if(solved)*solved={wrist.rotation,wrist.position};
 scope.commit();return true;
}
// Both hooks bracket a single native call in Player::PostAnimBlending_Async.
// Keep the poses for this invocation on its animation worker.
struct TorchArms {
 uintptr_t frame{},player{},component{},anim{},skeleton{},names{};uint32_t count{};
 NativeObjectIdentity owner{},torch{};
 std::array<Pose,2> wrists{};
 std::array<bool,2> applied{};
};
thread_local TorchArms pendingTorch;
bool torchPassInstalled{};
void finishTorchArms(safetyhook::Context& c){
 if(!pendingTorch.frame)return;
 const auto work=pendingTorch;pendingTorch={};
 if(work.frame!=c.rsp||work.player!=c.rdi)return;
 const auto read=[](uintptr_t a,auto& v){return readField(a,v);};
 uintptr_t component{},anim{},skeleton{},names{},owner{};uint32_t count{};
 if(resolveNativeIdentity(work.owner,read)!=work.player||leftHandTorch(base,work.player,work.owner,read,lostLegacy())!=work.torch||
    !readField(work.player+gameRva(0x1b68,0x1dc8),component)||component!=work.component||!readField(component+8,owner)||owner!=work.player||
    !readField(work.player+0x1a8,anim)||anim!=work.anim||!readField(anim+0x18,skeleton)||skeleton!=work.skeleton||
    !readField(skeleton+0x58,names)||names!=work.names||!readField(skeleton+0x38,count)||count!=work.count)return;
 float before[2]{},after[2]{};bool corrected[2]{};
 const auto get=reinterpret_cast<GetJoint>(base+gameRva(0x159c550,0x1687c90));
 for(unsigned h:{1u,0u}){
  if(!work.applied[h])continue;
  const auto chain=component+(h?0x60:0x10);
  if(!chainValid(chain,work.player,names,count,h))continue;
  uintptr_t ids{};int16_t index{};JointPose wrist{};
  if(!readField(chain+0x18,ids)||!readField(ids+6,index)||
     !readField(reinterpret_cast<uintptr_t>(get(anim+0x30,index)),wrist)||!finite(wrist.position)||!valid(wrist.rotation))continue;
  const auto& target=work.wrists[h];
  before[h]=after[h]=circlevr::length(wrist.position-target.position);
  const auto delta=circlevr::conjugate(wrist.rotation)*target.orientation;
  if(before[h]<=.001f&&std::abs(delta.w)>.99996f)continue;
  NativeScratchScope scratch;
  float residual{},reach{};
  if(!scratch.ready()||!driveArm(chain,target,residual,reach))continue;
  if(readField(reinterpret_cast<uintptr_t>(get(anim+0x30,index)),wrist)){
   after[h]=circlevr::length(wrist.position-target.position);corrected[h]=true;
  }
 }
 static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+500))
  logf("ALPHA held torch final wrists applied=%d/%d correction=%d/%d before=(%.5f %.5f) after=(%.5f %.5f)",
   work.applied[0],work.applied[1],corrected[0],corrected[1],before[0],before[1],after[0],after[1]);
}
struct SupportState {
 twohand::Grab grab;uintptr_t ownerHandle{},weaponHandle{};uint32_t generation{},weaponGeneration{};
 uint64_t session{},epoch{},recenter{},last{};bool applied{};
} support;
struct SupportInput {uintptr_t ownerHandle{},weaponHandle{};uint32_t generation{},weaponGeneration{};uint64_t session{},epoch{},recenter{},tick{};bool held{},applied{};Pose muzzle{};};
std::mutex supportInputMutex;SupportInput supportInput;
// Only a logical held grip crosses an explicit fast switch. Its geometry is
// always resolved from the new weapon by the normal animation job.
SupportInput supportTransfer;
void documentOrbit(safetyhook::Context& c){
 if(!firstPersonActive())return;
 const auto scene=observeScene();if(!scene.document||scene.documentText||scene.documentTransition)return;
 const auto p=observeNativePlayer(scene.manager,false);const auto doc=observeDocument(p);
 if(doc.active&&!doc.journal&&doc.controller==c.rcx)c.rdx&=~uintptr_t(0xff);
}
void update(safetyhook::Context& c){
 pendingTorch={};
 if(!enabled||!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive()))return;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 auto p=observeNativePlayer(scene.manager);
 if(!p.player||p.player!=c.rdi||!p.rootValid)return;
 clearWeaponGripFrame(p);
 if(scene.documentTransition||nativeHandOwnsPose(p))return;
 // In the paired duel attack the game's arm animation carries the visible
 // saber. Free stance still tracks the controllers between actions.
 if(!lostLegacy()&&p.body==BodyContext::Melee&&equippedDuelSaber(p)){
  static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
  if(now>=due&&next.compare_exchange_strong(due,now+2000))logf("ALPHA duel native saber animation owner=%p generation=%u",(void*)p.handle,p.generation);
  return;
 }
 const bool driving=alphaSettings().gestureTraversal&&!strcmp(p.state,".?AVDrive@Player@@");
 if(!driving&&!(alphaSettings().gestureTraversal&&ledgeWeaponContext(p.state))&&
    !trackedFirstPersonArms(p.body,p.state)){
  static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
  if(now>=due&&next.compare_exchange_strong(due,now+2000))logf("ALPHA native contact arms state=%s body=%s; controller IK bypassed, native holds retained",p.state,bodyContextName(p.body));
  return;
 }
 Pose targets[2]{},carriedHead{};bool tracked[2]{};
 const bool phone=lostLegacy()&&scene.document&&scene.journal&&!strcmp(p.state,".?AVJournal@Player@@");
 if(phone){
  for(unsigned hand=0;hand<2;++hand)tracked[hand]=lostLegacyHand(p,hand,false,targets[hand]);
  if((!tracked[0]&&!tracked[1])||!lostLegacyView(p,carriedHead))return;
 }else if(!firstPersonArmTargets(p,targets,tracked,&carriedHead))return;
 uintptr_t component{},vt{},owner{},anim{},skeleton{},names{};uint32_t count{};
 if(!readField(p.player+gameRva(0x1b68,0x1dc8),component)||!readField(component,vt)||vt!=base+gameRva(0x27abb30,0x28ed7b0)||
    !readField(component+8,owner)||owner!=p.player||!readField(p.player+0x1a8,anim)||
    !readField(anim+0x18,skeleton)||!readField(skeleton+0x38,count)||!count||count>1024||!readField(skeleton+0x58,names))return;
 const uintptr_t chains[]{component+0x10,component+0x60};
 bool applied[2]{};float residual[2]{},reach[2]{};
 NativeScratchScope scratch;
 if(!scratch.ready()){static std::atomic<unsigned> count{};if(count++<4)logf("ALPHA arm IK skipped: native scratch allocator unavailable");return;}
 const bool validChains[]{chainValid(chains[0],p.player,names,count,0),chainValid(chains[1],p.player,names,count,1)};
 if(phone||driving){
  // Solve free wrists only. The native animation owns the phone, map
  // and hands gripping the wheel. Do not reuse a previous prop binding.
  for(unsigned h=0;h<2;++h)if(tracked[h]&&validChains[h])
   applied[h]=driveArm(chains[h],controllerWrist(h,targets[h],nullptr),residual[h],reach[h],nullptr);
  static std::atomic<uint64_t> nextReport{};const auto now=GetTickCount64();auto due=nextReport.load();
  if(now>=due&&nextReport.compare_exchange_strong(due,now+5000))
   logf("TLL phone VR arms tracked=%d/%d applied=%d/%d",tracked[0],tracked[1],applied[0],applied[1]);
  return;
 }
 const auto weapon=activeControllerWeapon(p),weaponHandle=controllerWeaponIdentity(p,weapon);
 uint32_t weaponGen{};if(weapon)readField(weapon+0xbc,weaponGen);
 const unsigned main=weaponHand(p.body),off=1-main;
 WeaponGripScope weaponGrip(p,anim,skeleton,{tracked[0]&&validChains[0],tracked[1]&&validChains[1]},
  support.applied&&support.ownerHandle==p.handle&&support.generation==p.generation&&support.weaponHandle==weaponHandle&&support.weaponGeneration==weaponGen,main);
 StandingUpperBodyScope torso(p,anim,skeleton,names,count,tracked[0]&&tracked[1]&&validChains[0]&&validChains[1]);
 float crouchDepth{};CrouchEyeAdjustment crouchEye;
 if(torso.crouchDepth(crouchDepth))crouchEye=firstPersonCrouchTargets(p,crouchDepth,targets,carriedHead);
 Pose currentBinding{},nativeMuzzle{},relative{},primaryToWeapon{};bool nativeAim=false;
 const bool calibrated=weaponGrip.supportBinding(relative,primaryToWeapon,&nativeAim);
 const bool primaryBound=weaponGrip.primaryBinding(primaryToWeapon);
 // A learned attachment does not depend on today's animated prop position.
 // Cover/reload transitions can move that prop >30cm from the wrist. Testing
 // it FIRST used to discard a perfectly valid held binding every such frame.
 Quat weaponRotation{};const bool alignedWeapon=tracked[main]&&weaponWrist(p,anim,names,count,weaponRotation,(primaryBound||calibrated)?&primaryToWeapon:nullptr,&nativeMuzzle,&currentBinding);
 Pose wrists[2];
 for(unsigned h=0;h<2;++h)wrists[h]=controllerWrist(h,targets[h],h==main&&alignedWeapon?&weaponRotation:nullptr);
 const bool binding=calibrated&&alignedWeapon;
 if(!primaryBound&&!calibrated)primaryToWeapon=currentBinding;
 const auto input=hands::visualLatest();const auto nowInput=GetTickCount64();
 const auto recenter=firstPersonRecenterSerial();
 if(support.ownerHandle!=p.handle||support.generation!=p.generation||support.weaponHandle!=weaponHandle||support.weaponGeneration!=weaponGen||
    support.session!=input.session||support.epoch!=input.bindingsEpoch||support.recenter!=recenter){
  support={};support.ownerHandle=p.handle;support.generation=p.generation;support.weaponHandle=weaponHandle;support.weaponGeneration=weaponGen;
  support.session=input.session;support.epoch=input.bindingsEpoch;support.recenter=recenter;
 }
 support.last=nowInput;
 const auto& control=input.hands[off];const bool index=control.profile==hands::Profile::Index;
 const float squeeze=index?control.squeezeForce:control.squeeze;
 static const float gripThreshold=alphaNumber("THIEF_GRIP_THRESHOLD",.65f,.3f,.95f),indexThreshold=alphaNumber("THIEF_INDEX_GRIP_FORCE",.2f,.05f,.8f);
 const bool fresh=input.focused&&input.tick&&nowInput>=input.tick&&nowInput-input.tick<=100;
 const auto& firing=input.hands[main];
 const bool inputValid=weapon&&weaponHandle&&input.focused&&!control.menu&&!firing.menu;
 {
  std::lock_guard lock(supportInputMutex);
  if(supportTransfer.held){
   const auto& t=supportTransfer;
   if(inputValid&&fresh&&control.tracked&&firing.tracked&&t.ownerHandle==p.handle&&t.generation==p.generation&&
      t.weaponHandle==weaponHandle&&t.weaponGeneration==weaponGen&&t.session==input.session&&
      t.epoch==input.bindingsEpoch&&t.recenter==recenter&&nowInput>=t.tick&&nowInput-t.tick<=250&&
      squeeze>=(index?indexThreshold:gripThreshold)*.65f){support.grab.latched=true;support.grab.down=true;support.grab.armed=false;}
   supportTransfer={};
  }
 }
 const bool grabReady=alignedWeapon&&inputValid&&fresh&&control.tracked&&firing.tracked&&tracked[off]&&tracked[main]&&validChains[off]&&validChains[main]&&firing.aimTracked;
 // Right-grip interact/reload does not own the support attachment. Only
 // LEFT release ends the grab; native reload/cover transitions must not
 // make the still-latched support hand suddenly follow its free controller.
 const int slot=controllerWeaponSlot(p,weapon);
 const Pose primary{wrists[main].orientation,wrists[main].position};
 const auto predicted=circlevr::compose(primary,relative);
 const auto muzzle=circlevr::compose(circlevr::compose(primary,primaryToWeapon),nativeMuzzle);
 // A settled equip animation can still supply an off-weapon support locator.
 // Let a real grip near the model request native aim while awaiting its wrists.
 const bool usable=binding&&(slot!=1||nativeAim||
  twohand::segmentDistance(predicted.position,primary.position,muzzle.position)<=.18f*alphaSettings().scale);
 const bool eligible=usable&&grabReady;
 const float distance=twohand::grabDistance(wrists[off].position,primary.position,
  usable?predicted.position:primary.position,muzzle.position);
 const float span=circlevr::length(wrists[off].position-wrists[main].position);
 const float capture=twohand::gripReachMetres*alphaSettings().scale;
 const float releaseDistance=twohand::gripReleaseMetres*alphaSettings().scale;
 // A missed pose suspends IK, not the held button. Fresh release still ends
 // the grab immediately; focus/weapon/session changes explicitly reset it.
 // Contact is the currently equipped weapon's wrist-to-muzzle capsule,
 // even BEFORE its aimed support pose exists. Standing aim can provide the
 // native pair; cold Crouch instead uses a compatible rig-fitted reference.
 const float supportThreshold=index?indexThreshold:gripThreshold;
 const bool magazinePress=manualReloadBlocksSupport(p);
 if(!magazinePress&&grabReady&&std::isfinite(squeeze)&&squeeze>=(support.grab.down?supportThreshold*.65f:supportThreshold))manualCockingYieldToSupport(p);
 const bool ammoReserved=magazinePress||manualCockingReserved(p);
 if(fresh||!inputValid)support.grab.update(inputValid,squeeze,supportThreshold,grabReady&&distance<=capture,ammoReserved,grabReady&&distance>releaseDistance);
 const bool latched=support.grab.latched;
 // The provisional pistol locator can acquire aim, but must never pull the
 // left wrist into the known-wrong hip pose. Attach only with a qualified
 // native aimed pair or the fitted pistol reference, without another press.
 // Weapon handling has priority. The weapon grip requests reload/interaction;
 // it never releases or visually detaches the support hand for a punch.
 bool held=latched&&eligible&&(slot!=0||nativeAim);
 bool stock=false,localsHeld=false;
 if(held){
  held=localsHeld=weaponGrip.holdSupport();
  if(held){
   // Pistols (native slot0) ALWAYS follow the dominant controller. The
   // support hand only attaches and requests aim; it cannot yaw/roll them.
   stock=slot==1&&alphaSettings().virtualGunstock;
   wrists[main]=twohand::heldWrist(primary,relative.position,wrists[off].position,carriedHead,alphaSettings().scale,slot==1,stock,main);
  }
 }
 // Solve the firing arm first. The support hand follows the ACTUAL solved
 // weapon, including native reach clamping, never a separate controller model.
 Pose solved[2]{};
 auto& solvedWeapon=solved[main];auto& solvedSupport=solved[off];
 if(tracked[main]&&validChains[main])applied[main]=driveArm(chains[main],wrists[main],residual[main],reach[main],&solvedWeapon);
 // Reload parts are authored in the left support wrist's +Z palm convention.
 // The right support wrist points along -Z with the opposite palm offset.
 const auto supportToolPose=[&](Pose wrist){
  if(off==1)wrist.orientation=circlevr::normalize(wrist.orientation*Quat{1,0,0,0});
  return wrist;
 };
 const Pose toolGrips[]{targets[off],targets[main]};
 auto toolWrist=supportToolPose(wrists[off]);
 manualCockingReach(p,input,toolGrips,solvedWeapon,primaryToWeapon,toolWrist,alignedWeapon&&applied[main]&&tracked[off]&&validChains[off]);
 if(held&&applied[main])wrists[off]=circlevr::compose(solvedWeapon,relative);
 const bool cocking=manualCockingTarget(p,solvedWeapon,primaryToWeapon,toolWrist,alignedWeapon&&applied[main]&&tracked[off]&&validChains[off]);
 if(cocking)wrists[off]=supportToolPose(toolWrist);
 if(tracked[off]&&validChains[off])applied[off]=driveArm(chains[off],wrists[off],residual[off],reach[off],&solvedSupport,(held||cocking)&&applied[main]);
 bool upperBodyApplied=false;
 if(torso.active()){
  if(applied[off]&&applied[main]){torso.commit();commitFirstPersonCrouchEye(p,crouchEye);upperBodyApplied=true;}
  else {torso.rollback();applied[off]=applied[main]=false;}
 }
 if(torchPassInstalled&&(applied[off]||applied[main])&&freeGroundPlayerState(p.state)){
  const auto ownerId=playerIdentity(p);
  const auto torch=leftHandTorch(base,p.player,ownerId,[](uintptr_t a,auto& v){return readField(a,v);},lostLegacy());
  if(torch.valid())pendingTorch={c.rsp,p.player,component,anim,skeleton,names,count,ownerId,torch,
                                 {solved[0],solved[1]},{applied[0],applied[1]}};
 }
 weaponGrip.finish({applied[0],applied[1]});
 manualReloadPose(p,supportToolPose(solvedSupport),solvedWeapon,primaryToWeapon,alignedWeapon&&applied[off]&&applied[main],distance);
 if(!lostLegacy())updateSniperVisual(p,circlevr::compose(solvedWeapon,primaryToWeapon),alignedWeapon&&applied[main]);
 manualCockingPose(p,supportToolPose(solvedSupport),alignedWeapon&&applied[main]&&(!cocking||applied[off]));
 // A rejected transient solve must not spend the held grip press. Retry
 // the same attachment on the next valid pose; only release/invalid input
 // or an actual weapon/context change cancels the latch.
 if(held&&(!applied[off]||!applied[main]))held=false;
 if(held!=support.applied){support.applied=held;
  if(held)hands::requestHaptic(off,.22f,30);
  uint32_t mode{},side{};readField(p.weapon+0x134,mode);readField(p.weapon+gameRva(0x384,0x444),side);
  logf("ALPHA two-hand %s weapon=%p distance=%.4f span=%.4f stock=%d intent=%d binding=%d nativeAim=%d ready=%d locals=%d solved=%d/%d mode=%u side=%u; support grip owns attachment",held?"acquired":"released",(void*)weapon,distance,span,stock,latched,binding,nativeAim,grabReady,localsHeld,applied[off],applied[main],mode,side);
 }
 Pose solvedMuzzle{};
 if(held&&lostLegacy())solvedMuzzle=circlevr::compose(circlevr::compose(solvedWeapon,primaryToWeapon),nativeMuzzle);
 {std::lock_guard lock(supportInputMutex);supportInput={p.handle,weaponHandle,p.generation,weaponGen,input.session,input.bindingsEpoch,recenter,nowInput,latched,held,solvedMuzzle};}
 static uint64_t supportReport{};
 if(alignedWeapon&&nowInput>=supportReport){supportReport=nowInput+2000;
  logf("ALPHA two-hand ready=%d held=%d armed=%d input=%.3f distance=%.4f span=%.4f stock=%d applied=%d/%d slot=%d contactError=%.5f grabReady=%d intent=%d binding=%d nativeAim=%d primaryReachClamp=%.5f",eligible,held,support.grab.armed,squeeze,distance,span,stock,applied[off],applied[main],slot,held?circlevr::length(solvedSupport.position-wrists[off].position):-1.f,grabReady,latched,binding,nativeAim,applied[main]?circlevr::length(solvedWeapon.position-wrists[main].position):-1.f);
 }
 static std::atomic<uint64_t> next{};auto n=next.load();const auto now=GetTickCount64();
 if(now>=n&&next.compare_exchange_strong(n,now+2000)){
  auditControllerWeaponHand(p);
  if(scene.document)logf("ALPHA document arms state=%s tracked=%d/%d applied=%d/%d; native palm/finger/prop locals retained, document orbit disabled",p.state,tracked[0],tracked[1],applied[0],applied[1]);
  logf("ALPHA native arm IK owner=%p generation=%u body=%s state=%s mode=%s tracked=%d/%d applied=%d/%d stableUpper=%d weaponBasis=%d handPitchDown=%.1f wristError=(%.5f %.5f) reach=(%.3f %.3f) targetsL=(%.3f %.3f %.3f) R=(%.3f %.3f %.3f)",
   (void*)p.player,p.generation,bodyContextName(p.body),p.state,p.moveMode,tracked[0],tracked[1],applied[0],applied[1],upperBodyApplied,alignedWeapon,alphaSettings().handPitchDegrees,residual[0],residual[1],reach[0],reach[1],
   targets[0].position.x,targets[0].position.y,targets[0].position.z,targets[1].position.x,targets[1].position.y,targets[1].position.z);
 }
}
}
static bool heldSupport(const NativePlayerSample& p,const hands::Snapshot& input,bool requireApplied,Pose* muzzle=nullptr){
 SupportInput s;{std::lock_guard lock(supportInputMutex);s=supportInput;}
 const auto now=GetTickCount64();const auto& left=input.hands[supportHand()];const auto& right=input.hands[weaponHand()];
 const float threshold=left.profile==hands::Profile::Index?alphaNumber("THIEF_INDEX_GRIP_FORCE",.2f,.05f,.8f):alphaNumber("THIEF_GRIP_THRESHOLD",.65f,.3f,.95f);
 const float value=left.profile==hands::Profile::Index?left.squeezeForce:left.squeeze;
 if(!s.held||(requireApplied&&!s.applied)||!input.focused||!input.tick||now<input.tick||now-input.tick>100||!s.tick||now<s.tick||now-s.tick>100||
    s.ownerHandle!=p.handle||s.generation!=p.generation||s.session!=input.session||s.epoch!=input.bindingsEpoch||s.recenter!=firstPersonRecenterSerial()||
    !left.tracked||!right.tracked||!std::isfinite(value)||value<threshold*.65f||
    left.menu||right.menu)return false;
 const auto weapon=activeControllerWeapon(p);uint32_t generation{};
 if(!weapon||controllerWeaponIdentity(p,weapon)!=s.weaponHandle||!readField(weapon+0xbc,generation)||generation!=s.weaponGeneration)return false;
 if(muzzle)*muzzle=s.muzzle;
 return true;
}
bool twoHandAim(const NativePlayerSample& p,const hands::Snapshot& input){return !manualReloadBlocksSupport(p)&&heldSupport(p,input,false);}
bool twoHandSupportHeld(const NativePlayerSample& p,const hands::Snapshot& input){return !manualReloadBlocksSupport(p)&&heldSupport(p,input,true);}
bool twoHandSolvedMuzzle(const NativePlayerSample& p,const hands::Snapshot& input,Pose& muzzle){
 return lostLegacy()&&!manualReloadBlocksSupport(p)&&heldSupport(p,input,true,&muzzle);
}
void transferTwoHandWeaponSupport(const NativePlayerSample& p,NativeObjectIdentity from,NativeObjectIdentity to,const hands::Snapshot& input){
 std::lock_guard lock(supportInputMutex);const auto& s=supportInput;
 if(!from.valid()||!to.valid()||!s.held||s.ownerHandle!=p.handle||s.generation!=p.generation||
    s.weaponHandle!=from.handle||s.weaponGeneration!=from.generation||s.session!=input.session||s.epoch!=input.bindingsEpoch)return;
 supportTransfer=s;supportTransfer.weaponHandle=to.handle;supportTransfer.weaponGeneration=to.generation;
 supportTransfer.tick=GetTickCount64();supportTransfer.applied=false;supportInput=supportTransfer;
}
void installAlphaArmIK(){
 const auto& s=alphaSettings();if(!alphaEnabled()||alphaFlatTestEnabled()||!s.firstPerson||!s.controllers||!s.armIK)return;
 static std::once_flag once;std::call_once(once,[]{
  base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  struct Check {uintptr_t rva;const char* bytes;size_t size;};
  const Check checks[]{
   {gameRva(0x105b846,0x10ebad6),lostLegacy()?"\x48\x8b\x8f\xf0\x1d\x00\x00\x48\x85\xc9\x74\x09\x48\x8b\x01\xff\x90\x40\x01\x00\x00":"\x48\x8b\x8f\x90\x1b\x00\x00\x48\x85\xc9\x74\x09\x48\x8b\x01\xff\x90\x40\x01\x00\x00",21},
   {gameRva(0x105b85b,0x10ebaeb),lostLegacy()?"\x48\x8b\xcf\xe8\x2d\x07\xdb\x00":"\x48\x8b\xcf\xe8\x0d\xac\xd1\x00",8},
   {gameRva(0x172b630,0x181e780),"\x48\x8b\xc4\x53\x48\x81\xec\xb0\x00\x00\x00",11},
   {gameRva(0x172bb80,0x181ecd0),"\x40\x53\x48\x81\xec\xc0\x00\x00\x00",9},
   {gameRva(0x172c1e0,0x181f330),"\x40\x57\x48\x83\xec\x30",6},
   {gameRva(0x14e4290,0x15b86a0),"\x40\x53\x56\x57\x41\x54\x41\x55",8},
   {gameRva(0x14e4890,0x15b8ca0),"\x48\x8b\xc4\x57\x41\x56\x41\x57",8},
   {gameRva(0x172aa30,0x181da50),"\x48\x89\x5c\x24\x08",5},
   {gameRva(0x17f9750,0x18f0b60),lostLegacy()?"\x40\x55\x56\x48\x8d\xac\x24\x38\xff\xff\xff":"\x40\x55\x56\x48\x8d\xac\x24\x48\xff\xff\xff",11},
   {gameRva(0x172c5c0,0x181f710),"\x48\x83\xec\x48\x48\x8b\x41\x20",8},
   {gameRva(0x172d960,0x1820aa0),"\x8b\x41\x38\x3b\xd0\x0f\x4c\xc2\x89\x41\x38\xc3",12}};
  for(const auto& check:checks){unsigned char bytes[32]{};if(!readMemory(base+check.rva,bytes,check.size)||memcmp(bytes,check.bytes,check.size)){logf("ALPHA arm IK refused: signature %llx",check.rva);return;}}
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x105b85b,0x10ebaeb)),update));
  enabled=bool(*hook);logf("ALPHA native arm IK installed=%d; after native pose corrections, validated player chains",bool(*hook));
  constexpr unsigned char orbitBytes[]{0xe8,0x1b,0x26,0,0};unsigned char actual[sizeof(orbitBytes)]{};
  const unsigned char tllOrbit[]{0xe8,0x3b,0x26,0,0};
  if(enabled&&readMemory(base+gameRva(0xe10780,0xea0d00),actual,sizeof(actual))&&!memcmp(actual,lostLegacy()?tllOrbit:orbitBytes,sizeof(actual))){
   auto* orbit=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0xe10780,0xea0d00)),documentOrbit));
   logf("ALPHA document orbit input hook=%d; owned Investigate only, native flip/read/exit retained",bool(*orbit));
  }else logf("ALPHA document orbit input hook refused: signature/IK unavailable");
  if(enabled)logf("ALPHA two-hand support enabled; support grip drives aim, weapon grip interacts/reloads, per-native-weapon binding, virtualGunstock=%d",alphaSettings().virtualGunstock);
  if(enabled)installWeaponGrip();
  if(enabled){
   flashlight::install();
   constexpr unsigned char afterUpdate[]{0x80,0x3d,0xa6,0x43,0x4b,0x02,0x00,0x74,0x10};
   constexpr unsigned char afterLegacy[]{0x80,0x3d,0x82,0x74,0x59,0x02,0x00,0x74,0x10};
   unsigned char observed[sizeof(afterUpdate)]{};
   if(readMemory(base+gameRva(0x105b863,0x10ebaf3),observed,sizeof(observed))&&!memcmp(observed,lostLegacy()?afterLegacy:afterUpdate,sizeof(afterUpdate))){
    auto* late=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x105b863,0x10ebaf3)),finishTorchArms));
    torchPassInstalled=bool(*late);
   }
   logf("ALPHA held torch final arm tracking installed=%d",torchPassInstalled);
  }
 });
}
}

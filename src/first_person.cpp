#include "portrait_inspection.hpp"
#include "native_hand_action.hpp"
#include "first_person.hpp"
#include "alpha_settings.hpp"
#include "stereo_bridge.hpp"
#include "locomotion/locomotion_policy.hpp"
#include "roomscale_follow.hpp"
#include "traversal_view.hpp"
#include "climb_input.hpp"
#include "manual_climb_gesture.hpp"
#include "community_motion.hpp"
#include "grass_cover.hpp"
#include "piton_input.hpp"
#include "boat_controls.hpp"
#include "turret_control.hpp"
#include "cover_state.hpp"
#include "combat_control.hpp"
#include "free_cover.hpp"
#include "free_cover_policy.hpp"
#include "ground_move_mode.hpp"
#include "stereo_timing.hpp"
#include "melee_pose.hpp"
#include <mutex>
#include <atomic>
#include <cstring>
#include <limits>

namespace thief {
namespace {
namespace policy=circle::motor::locomotion;
using circlevr::Vec3;using circlevr::Quat;using circlevr::Pose;
struct Rig {
 bool initialized{},active{},wasActive{},heightKnown{},walking{},airborne{},weaponHands{};uintptr_t owner{};uint32_t generation{};
 uint64_t at{},inputSequence{},inputSession{},turnAt{};BodyContext body{};
 Vec3 offhandForward{};uint64_t offhandAt{};bool offhandTracked{};
 float baseYaw{},nativeYaw{},referenceYaw{},standingJointHeight{};
 uintptr_t referenceAsset{},referenceSkeleton{};uint64_t referenceAttempt{};float referenceHeight{},referenceRootHeight{};
 Vec3 root{},cameraPosition{},headZero{};Pose head{};Quat cameraRotation{};
 policy::GroundFrame frame{},nativeFrame{};GroundRoomscaleFollow follow;policy::RoomscaleView view;
 policy::BodyYawFollow turn;policy::Settings turnSettings;
 bool roomscaleSubmitted{},roomscaleManual{};uint64_t roomscaleInputAt{};float roomscaleTravel{};
 policy::StairHeight roomscaleHeight;
 struct {bool prepared{};Vec3 floor{},offset{};float heightOffset{};uint64_t at{};} groundFloor;
 Vec3 cameraFloorOffset{};
 NativeParentSample cameraParent{},roomscaleParent;bool roomscaleParentKnown{};
 TraversalViewYaw traversal;
 TraversalInputYaw climbInputYaw;
 SwimViewYaw swimYaw,coverYaw;
 unsigned coverPose{};uint64_t coverFollowUntil{},coverPreparedAt{};Vec3 coverShift{};
 CoverCornerRequest coverRequest;uint64_t coverActionAt{};NativeObjectIdentity coverActionOwner;unsigned coverActionSide{};
 struct {bool pending{},ready{},crouch{};Vec3 nextOffset{},nextFloor{},floor{},anchor{},root{},head{};float physicalY{},crouchBase{};uint64_t at{};} coverCarrier;
 float physicalY{};
 float crouchBase{};
 struct {float depth{};uint64_t at{};} crouchEye;
 CrouchCeilingEye ceilingEye;
 struct {uint64_t airborne{},stood{};bool low{};} communityHead;
 TraversalEyeAnchor traversalEye;float traversalEyeYaw{};bool traversalContactEye{};
 MantleHandoff mantle;
 ActionViewTransition actionView;
 TraversalContactAnchor traversalContact;
 TraversalGripGate traversalGrip;
 uintptr_t skeleton{};int headIndex{-1},wristIndex[2]{-1,-1};
 float flatPitch{},flatStickX{},flatStickY{};uint64_t flatLookAt{},flatStickAt{};
 float armYaw{};uint64_t armAt{},armSequence{};bool armPending{};
 uint64_t climbTurnAt{};bool edgeInput{},ledgeJump{};
 ClimbPullUpIntent pullUp;
 ClimbLateralIntent lateralClimb;
 ClimbLateralSelection lateralSelection;
 bool boat{},boatFirst{};float boatYaw{};BoatEyeAnchor boatEye;
 bool pushing{};float pushYaw{};
 struct {NativeObjectIdentity gun;float pitch{},bodyYaw{};
  struct {float axis{};uint64_t tick{},session{};} command;
  bool input{},view{},release{};} turret;
 TraversalEyeAnchor swimEye,postureEye;unsigned swimPosture{},groundPosture{};
 TraversalEyeAnchor nativeHandEye;bool nativeHands{},nativeHandTurnRelease{};
 NativeHandMode handMode{};
 Pose upperFrame{};bool upperFrameValid{},upperHeadAnchored{};uint64_t upperPostureEpoch{};
 bool genericEyeKnown{},genericEyeLocal{};Vec3 genericEye{};uintptr_t genericSkeleton{};
 uint64_t genericAt{};char genericState[80]{};
};
Rig rig;std::mutex rigMutex;std::atomic<uint64_t> recenterSerial{1};
void mountedInput(bool active){
 if(active==rig.turret.input)return;
 rig.turret.input=active;rig.turn.suspend();rig.turret.command={};
 if(active)rig.turret.release=false;
 else{rig.turret.gun={};rig.turret.release=true;}
}
std::atomic<bool> boatFirstPerson{true};
std::atomic<bool> nativeWalkReady{};
std::atomic<bool> nativeClimbReady{};
std::atomic<bool> nativeRopeFacingReady{};
policy::Vec v(Vec3 p){return {p.x,p.y,p.z};}Vec3 v(policy::Vec p){return {p.x,p.y,p.z};}
Quat yaw(float degrees){return Quat::fromAxisAngle({0,1,0},degrees*policy::radians);}
float heading(Quat q,float fallback=0){auto f=circlevr::rotate(q,{0,0,1});return std::hypot(f.x,f.z)>.01f?std::atan2(f.x,f.z)/policy::radians:fallback;}
policy::GroundFrame frame(float degrees){auto q=yaw(degrees);return {v(circlevr::rotate(q,{0,0,1})),v(circlevr::rotate(q,{-1,0,0})),{0,1,0},alphaSettings().scale,true};}
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
float avatarHeight(const NativePlayerSample& player,uint64_t now){
 const float configured=alphaSettings().avatarEyeHeight;
 uintptr_t asset{},sk{};
 if(!readField(player.anim+0xf8,asset)||!asset||!readField(player.anim+0x18,sk)||!sk)return configured;
 if(asset!=rig.referenceAsset||sk!=rig.referenceSkeleton){
  rig.referenceAsset=asset;rig.referenceSkeleton=sk;rig.referenceHeight=0;rig.referenceRootHeight=0;rig.referenceAttempt=0;
 }
 if(rig.referenceHeight>0)return std::min(configured,rig.referenceHeight);
 if(rig.referenceAttempt&&now-rig.referenceAttempt<1000)return configured;
 rig.referenceAttempt=now;
 // Same validated native reference-pose/tree layout as the upper-body adapter.
 // Use the character's unanimated height, not a crouch/landing animation or
 // a hard-coded young-Nathan name. Do not rescale meshes, IPD or controllers.
 struct Local {float scale[4];Quat rotation;Vec3 position;float padding;};
 static_assert(sizeof(Local)==48);
 uintptr_t names{};uint32_t count{},poses{},section{},tree{},definition{};uint16_t primary{},total{};
 if(!readField(sk+0x38,count)||count<32||count>512||!readField(sk+0x58,names)||!names||
    !readField(asset+0x20,poses)||!poses||poses>0x1000000||
    !readField(asset+0x3c,section)||!section||section>0x1000000||
    !readField(asset+section+0x14,tree)||!tree||tree>0x1000000||
    !readField(asset+0x2c,definition)||!definition||definition>0x1000000||
    !readField(asset+definition+0x12,primary)||primary<32||primary>count||
    !readField(asset+0x10,total)||total<count||total>4096)return configured;
 int headIndex=-1;uint32_t rootName{};
 if(!readField(names,rootName)||rootName!=0x19d64d2a)return configured;
 for(unsigned i=0;i<primary;++i){uint32_t hash{};if(!readField(names+i*16,hash))return configured;
  if(hash==0x1f67b8a5)headIndex=int(i);if(hash==0x12249e7c){headIndex=int(i);break;}}
 if(headIndex<0)return configured;
 Vec3 head{};int j=headIndex;
 for(unsigned depth=0;depth<primary;++depth){
  if(j<0||j>=primary)return configured;
  Local local;int parent{};
  if(!readMemory(asset+poses+j*48,&local,sizeof(local))||!readField(asset+section+tree+j*16+4,parent))return configured;
  const auto q=local.rotation;const float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
  if(!finite(local.position)||circlevr::length(local.position)>4||!std::isfinite(norm)||std::abs(norm-1)>.01f)return configured;
  for(unsigned axis=0;axis<3;++axis)if(!std::isfinite(local.scale[axis])||std::abs(local.scale[axis]-1)>.001f)return configured;
  head=local.position+circlevr::rotate(q,head);
  if(parent==-1){
   if(j!=0||!finite(head)||head.y<.5f||head.y>2.5f)return configured;
   rig.referenceHeight=head.y;rig.referenceRootHeight=local.position.y;
   logf("ALPHA avatar reference head=%.4f configured=%.4f cameraBase=%.4f joints=%u; character height cap plus8cm clearance, world scale unchanged",head.y,configured,std::min(configured,head.y),count);
   return std::min(configured,head.y);
  }
  if(parent==j)return configured;j=parent;
 }
 return configured;
}
bool cachedJointPosition(const NativePlayerSample& player,int index,Vec3& out){
 if(index<0)return false;
 uintptr_t poses{},aux{};uint64_t bits{};
 if(!readField(player.anim+0x110,aux)||!readField(player.anim+0x70+(index/64)*8,bits))return false;
 if(aux&&!(bits&(uint64_t(1)<<(index%64))))return false;
 if(!readField(player.anim+0x108,poses)||!readMemory(poses+index*32,&out,12)||!finite(out))return false;
 return circlevr::length(out-Vec3{player.root[0],player.root[1],player.root[2]})<std::max(3.f,alphaSettings().avatarEyeHeight*1.8f);
}
bool evaluatedRootHeight(const NativePlayerSample& player,float& height){
 // Joint0's lazy WORLD-cache bit need not be set even when the head/wrists
 // have been evaluated. Read the existing local root pose instead. The
 // reference-tree validation in avatarHeight proved joint0 has no parent.
 // No native evaluator call and no dependence on the upper-body override.
 uintptr_t locals{};Vec3 position{};
 if(!player.rootRotationValid||!readField(player.anim+0x100,locals)||!locals||
    !readMemory(locals+32,&position,sizeof(position))||!finite(position)||circlevr::length(position)>4)return false;
 const Quat carrier{player.rootRotation[0],player.rootRotation[1],player.rootRotation[2],player.rootRotation[3]};
 height=circlevr::rotate(carrier,position).y;
 return std::isfinite(height)&&height>.1f&&height<2.5f;
}
bool jointPosition(const NativePlayerSample& player,Vec3& out){
 uintptr_t sk{},names{};uint32_t count{};
 if(!readField(player.anim+0x18,sk)||!sk)return false;
 if(sk!=rig.skeleton){
  rig.skeleton=sk;rig.headIndex=rig.wristIndex[0]=rig.wristIndex[1]=-1;rig.heightKnown=false;
  if(!readField(sk+0x38,count)||!count||count>1024||!readField(sk+0x58,names))return false;
  for(unsigned i=0;i<count;++i){uint32_t hash{};if(!readField(names+i*16,hash))return false;
   if(hash==0x1f67b8a5&&rig.headIndex<0)rig.headIndex=int(i);if(hash==0x12249e7c)rig.headIndex=int(i);
   if(hash==0x57f325c7)rig.wristIndex[0]=int(i);if(hash==0x658ac43c)rig.wristIndex[1]=int(i);}
 }
 return cachedJointPosition(player,rig.headIndex,out);
}
Vec3 nativeHandPosition(const NativePlayerSample& player,float fallbackHeight,bool record,uint64_t now){
 const Vec3 root{player.root[0],player.root[1],player.root[2]};Vec3 joint{};
 const bool hasJoint=jointPosition(player,joint);
 const Quat body{player.rootRotation[0],player.rootRotation[1],player.rootRotation[2],player.rootRotation[3]};
 const float norm=body.x*body.x+body.y*body.y+body.z*body.z+body.w*body.w;
 const bool validBody=player.rootRotationValid&&std::isfinite(norm)&&norm>.9f&&norm<1.1f;
 // This is real reach/lean motion, not idle locomotion bob. Never freeze X/Z
 // or ease the camera behind the animated head. Query consumers use the same
 // evaluated joint without invoking native lazy animation from this hook.
 if(record){
  uint64_t attachment{};readField(player.player+0x108,attachment);
  const auto local=validBody?circlevr::rotate(circlevr::conjugate(body),joint-root):Vec3{};
  rig.nativeHandEye.update(local,hasJoint&&validBody,false,attachment,rig.skeleton,now,true);
 }
 if(hasJoint)return joint;
 // A missing pose-cache bit must not snap back to a standing root anchor.
 // Carry the last valid offset with the CURRENT actor, never freeze in world.
 if(validBody&&rig.nativeHandEye.initialized&&rig.nativeHandEye.skeleton==rig.skeleton)
  return root+circlevr::rotate(body,rig.nativeHandEye.position);
 return root+Vec3{0,fallbackHeight,0};
}
bool fresh(){return rig.active&&rig.at&&(GetTickCount64()-rig.at<150||(retainVrPresentation()&&vrInputSuspended()));}
bool flightInputOwner(const NativePlayerSample& p){
 // The live simulation state can change before the next camera commit. In
 // particular Jump -> Move must not spend one input poll in the old XInput
 // orbit mapper while the native joypad already uses the VR view.
 return nativeWalkReady&&alphaSettings().firstPerson&&!alphaFlatTestEnabled()&&fresh()&&
  p.handle&&rig.owner==p.handle&&rig.generation==p.generation&&!nativeHandAction(p)&&
  (airborneCameraState(p.state)||(rig.airborne&&freeGroundPlayerState(p.state)));
}
bool constrainedTracking(BodyContext body){
 return body==BodyContext::Swimming||body==BodyContext::Climbing||body==BodyContext::Rope||body==BodyContext::Cover||body==BodyContext::PushPull||body==BodyContext::MountedWeapon||body==BodyContext::Vehicle;
}
bool groundRoomscaleView(){
 return rig.view.tick&&alphaSettings().roomscale&&!alphaFlatTestEnabled()&&!rig.nativeHands&&
  !constrainedTracking(rig.body)&&!rig.mantle.active()&&(rig.walking||rig.body==BodyContext::Melee);
}
Vec3 roomscaleOffset(Vec3 head){
 if(!rig.view.tick||rig.nativeHands||constrainedTracking(rig.body)||rig.mantle.active())return {};
 auto residual=v(head)-rig.view.trackingOrigin;
 if(groundRoomscaleView())residual=groundEyeLead(residual,rig.frame.unitsPerMeter);
 return v(rig.frame.trackingToWorld(residual,rig.referenceYaw));
}
struct RoomscaleOffsets {Vec3 camera,arms;};
RoomscaleOffsets currentRoomscaleOffsets(){
 return {roomscaleOffset(rig.head.position),rig.coverCarrier.ready?roomscaleOffset(rig.coverCarrier.head):Vec3{}};
}
void correctRoomscaleCarrier(RoomscaleOffsets before){
 const auto after=currentRoomscaleOffsets();
 const auto correction=after.camera-before.camera;
 rig.cameraPosition=rig.cameraPosition+correction;
 if(rig.coverCarrier.pending)rig.coverCarrier.nextOffset=rig.coverCarrier.nextOffset+correction;
 // IK may already have prepared this frame. Camera::Commit reuses that
 // anchor in crouch/on platforms; it must receive the same cancellation.
 if(rig.coverCarrier.ready)rig.coverCarrier.anchor=rig.coverCarrier.anchor+(after.arms-before.arms);
}
bool validPoseStep(const NativePlayerSample& player,Vec3 worldStep){
 if(!finite(worldStep))return false;
 const auto& before=rig.cameraParent;const auto& after=player.parent;
 if(rig.walking&&before.valid&&after.valid&&before.binding&&before.binding==after.binding){
  const Vec3 localStep{after.local[0]-before.local[0],after.local[1]-before.local[1],after.local[2]-before.local[2]};
  return finite(localStep)&&circlevr::length(localStep)<=.5f;
 }
 return circlevr::length(worldStep)<=.5f;
}
void rebaseRoomscaleParent(const NativePlayerSample& player){
 // Collision feedback is actor travel RELATIVE TO its attachment. Rebase
 // only previous physics points, never the tracking origin or actual actor.
 // Otherwise a rolling/translating boat can satisfy a pending physical step.
 const auto& current=player.parent;const auto& previous=rig.roomscaleParent;
 const bool changed=rig.roomscaleParentKnown&&(current.valid!=previous.valid||
  (current.valid&&current.binding!=previous.binding));
 if(changed){
  rig.follow={};rig.view={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;rig.roomscaleHeight={};rig.groundFloor={};
 }
 if(!changed&&rig.roomscaleParentKnown&&current.valid&&previous.valid&&
    (memcmp(current.position,previous.position,12)||memcmp(current.rotation,previous.rotation,16))){
  const Vec3 before{previous.position[0],previous.position[1],previous.position[2]};
  const Vec3 after{current.position[0],current.position[1],current.position[2]};
  const Quat q0{previous.rotation[0],previous.rotation[1],previous.rotation[2],previous.rotation[3]};
  const Quat q1{current.rotation[0],current.rotation[1],current.rotation[2],current.rotation[3]};
  const auto rotation=circlevr::normalize(q1*circlevr::conjugate(q0));
  auto carry=[&](policy::Vec p){return v(after+circlevr::rotate(rotation,v(p)-before));};
  if(rig.follow.valid)rig.follow.previousPhysics=carry(rig.follow.previousPhysics);
  if(rig.view.tick){rig.view.previousPhysics=carry(rig.view.previousPhysics);rig.view.position=carry(rig.view.position);}
 }
 rig.roomscaleParent=current;rig.roomscaleParentKnown=true;
}
void settleRoomscale(const NativePlayerSample& player,const Pose& head,uint64_t now){
 if(rig.nativeHands||!rig.roomscaleSubmitted||!rig.follow.commanded||!rig.view.tick||!fresh()||
    rig.owner!=player.handle||rig.generation!=player.generation||!player.rootValid||
    (!freeGroundPlayerState(player.state)&&!freeCoverCrouchOwned(player)))return;
 const auto root=policy::Vec{player.root[0],player.root[1],player.root[2]};
 if(policy::length(root-rig.follow.previousPhysics)>.5f)return;
 // Camera commits can also precede collision. An unchanged root must never
 // retire the request, irrespective of which visual consumer reached us first.
 // Before arm IK / camera: using the next input poll instead produces one
 // visible frame of root motion, followed by its delayed cancellation.
 const auto oldOffset=currentRoomscaleOffsets();
 if(!rig.follow.acknowledge(root,v(head.position),rig.frame,true))return;
 rig.roomscaleTravel+=policy::length(rig.follow.acceptedStep);
 rig.view.update(rig.owner,rig.generation,v(head.position),root,rig.frame,rig.referenceYaw,true,now,rig.follow.acceptedStep);
 correctRoomscaleCarrier(oldOffset);
 static uint64_t next{};if(now>=next){next=now+1000;
  const auto correction=roomscaleOffset(rig.head.position)-oldOffset.camera;
  logf("ALPHA roomscale visual feedback state=%s ackM=%.4f correction=(%.4f %.4f) totalM=%.3f; before IK/camera, one consumption",
   player.state,policy::length(rig.follow.acceptedStep),correction.x,correction.z,rig.roomscaleTravel);
 }
}
bool retainNativePosture(const NativePlayerSample& p){
 // Evade keeps the upright root-relative view. The animated head travels
 // through the somersault; it must not lower or rotate the player's view.
 if(p.body==BodyContext::Evade||p.body==BodyContext::Melee||!strcmp(p.state,".?AVStrafeMelee@Player@@"))return false;
 if(strcmp(p.state,".?AVMove@Player@@")&&strcmp(p.state,".?AVGunMove@Player@@"))return true;
 // Native crouch predicate is false in the measured stealth profile even
 // though its head is 26cm below the reference pose. Preserve that posture.
 if(stealthGroundMove(p))return true;
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 // Read-only crouch predicate ce9d60 accounts for forced movement-profile
 // posture, tunnel/collision flags and request+120. Preserve native posture
 // if this contract is unavailable. No stance or animation state is written.
 const auto predicate=base+gameRva(0xce9d60,0xd6ebf0);
 static const bool signature=[&]{unsigned char b[15]{};unsigned char expected[]{0x4c,0x8b,0x81,0x08,0x01,0,0,0x41,0x8b,0x80,0xb0,0x3d,0,0,0x48};
  if(lostLegacy()){expected[10]=0x10;expected[11]=0x40;}
  return readMemory(predicate,b,sizeof(b))&&!memcmp(b,expected,sizeof(b));}();
 uintptr_t component{},vt{},owner{};uint32_t profile{};
 if(!signature||!readField(p.player+gameRva(0x1d30,0x1f90),component)||!readField(component,vt)||vt!=base+gameRva(0x28cbe80,0x2a19250)||
    !readField(component+0x108,owner)||owner!=p.player||!readField(p.player+gameRva(0x3db0,0x4010),profile)||profile>=128)return true;
 const bool retain=reinterpret_cast<bool(*)(uintptr_t)>(predicate)(component);
 static std::atomic<int> previous{-1};if(previous.exchange(int(retain))!=int(retain))
  logf("ALPHA camera posture nativeLow=%d; ordinary standing walk ignores animated head bob, physical HMD height retained",retain);
 return retain;
}
bool groundFloorEligible(const NativePlayerSample& p,uint64_t now){
 const auto& s=alphaSettings();
 return !rig.nativeHands&&s.firstPerson&&s.roomscale&&!alphaFlatTestEnabled()&&(freeGroundPlayerState(p.state)||freeCoverCrouchOwned(p))&&
  (!retainNativePosture(p)||stealthGroundMove(p)||freeCoverCrouchOwned(p))&&!rig.mantle.active()&&!rig.ledgeJump&&
  rig.roomscaleInputAt&&now>=rig.roomscaleInputAt&&now-rig.roomscaleInputAt<100;
}
Vec3 sampleGroundFloor(const NativePlayerSample& p,uint64_t now,bool beforeAnimation){
 if(!groundFloorEligible(p,now)){rig.roomscaleHeight={};rig.groundFloor={};return {};}
 const auto& parent=p.parent;
 const Vec3 floor=parent.valid?Vec3{parent.local[0],parent.local[1],parent.local[2]}:Vec3{p.root[0],p.root[1],p.root[2]};
 // IK precedes Camera::Commit. Calculate one floor sample BEFORE IK and
 // reuse it at commit, rather than filtering only the eye after solving hands.
 const bool reuse=rig.groundFloor.prepared&&now>=rig.groundFloor.at&&now-rig.groundFloor.at<=100&&
  circlevr::length(floor-rig.groundFloor.floor)<.00001f;
 if(!reuse){
  // QPC avoids GetTickCount64's ~15.6ms quantisation at 45/90Hz.
  const auto clockMs=uint64_t(performanceMs(performanceTick()));
  rig.groundFloor.heightOffset=rig.roomscaleHeight.update(rig.owner,rig.generation,{floor.x,floor.z,floor.y},0,true,true,clockMs);
  rig.groundFloor.floor=floor;rig.groundFloor.at=now;
 }
 const Quat rotation=parent.valid?Quat{parent.rotation[0],parent.rotation[1],parent.rotation[2],parent.rotation[3]}:Quat::identity();
 rig.groundFloor.offset=circlevr::rotate(rotation,{0,rig.groundFloor.heightOffset,0});
 rig.groundFloor.prepared=beforeAnimation;
 return rig.groundFloor.offset;
}
void updateFrame(){rig.frame=frame(rig.baseYaw+rig.turn.artificialYaw);rig.nativeFrame=frame(rig.nativeYaw);}
void turnViewAnchor(float delta){
 // Input/animation run BEFORE Camera::Commit. Hands must not combine the new
 // artificial heading with yesterday's eye-forward/roomscale anchor. Rotate
 // the cached view as one rigid transform about the accepted actor root.
 // The subsequent camera rebuild produces the same anchor for a fixed HMD.
 if(delta==0)return;
 const auto rotation=yaw(delta);
 // Attached views have no physical positional follow. Look changes only
 // orientation; rotating their cached head offset around the actor origin
 // made hands/camera orbit between input and Camera::Commit.
 if(rig.nativeHands||constrainedTracking(rig.body)||rig.ledgeJump||rig.mantle.active()){
  rig.cameraRotation=circlevr::normalize(rotation*rig.cameraRotation);return;
 }
 // Cover's head offset belongs to the actor, not the look yaw. Turning in
 // place rotates physical lean around that head, never through the torso.
 const auto pivot=rig.body==BodyContext::Cover&&rig.postureEye.initialized?
  rig.root+circlevr::rotate(rig.upperFrame.orientation,rig.postureEye.position):rig.root;
 rig.cameraPosition=pivot+circlevr::rotate(rotation,rig.cameraPosition-pivot);
 if(rig.coverCarrier.pending)rig.coverCarrier.nextOffset=pivot+circlevr::rotate(rotation,rig.root+rig.coverCarrier.nextOffset-pivot)-rig.root;
 rig.cameraRotation=circlevr::normalize(rotation*rig.cameraRotation);
}
void auditArmTurn(){
 if(!rig.armPending)return;rig.armPending=false;
 const float delta=std::abs(policy::wrap(rig.baseYaw+rig.turn.artificialYaw-rig.armYaw));
 struct Audit {unsigned samples{},mismatches{};float peak{};uint64_t at{};};static Audit audit;
 ++audit.samples;audit.mismatches+=delta>.01f;audit.peak=std::max(audit.peak,delta);
 const auto now=GetTickCount64();
 if(now-audit.at>=5000){
  logf("ALPHA turn phase audit samples=%u lateYawChanges=%u maxArmToCameraDegrees=%.4f lastInput=%llu armInput=%llu ageMs=%llu; cached view anchor rotates with artificial yaw",audit.samples,audit.mismatches,audit.peak,rig.inputSequence,rig.armSequence,now-rig.armAt);
  audit={};audit.at=now;
 }
}
void advanceCoverYaw(const NativePlayerSample& player,uint64_t now){
 const auto& settings=alphaSettings();
 if((!settings.forcedCover&&!alphaFlatTestEnabled())||!settings.forcedCoverCamera||!settings.firstPerson){rig.coverYaw.reset();rig.coverPose=0;rig.coverFollowUntil=0;return;}
 const Quat body{player.rootRotation[0],player.rootRotation[1],player.rootRotation[2],player.rootRotation[3]};
 const auto forward=circlevr::rotate(body,{0,0,1});
 const bool valid=player.rootRotationValid&&std::hypot(forward.x,forward.z)>.01f;
 CoverStateSample cover;const bool inCover=player.body==BodyContext::Cover&&readCoverState(player,cover);
 auto group=inCover?coverViewPosture(cover.vtable-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))):0;
 // Looking around the same corner is not an authored turn. Restarting the
 // follower here realigned the physical look to the body and invalidated
 // the direction needed for the offered corner action. Keep posture/eye
 // handling distinct elsewhere; genuine side changes still follow normally.
 if(group==6)group=1;
 const auto key=group?16u+cover.side+8u*group:0;
 if(player.body==BodyContext::Cover){
  rig.coverFollowUntil=now+300;
  if(key&&key!=rig.coverPose){rig.coverYaw.reset();rig.coverPose=key;
   logf("ALPHA cover view align posture=%u side=%u body=%.2f view=%.2f; shared pre-IK world-up easing",key,cover.side,heading(body),heading(rig.cameraRotation));
  }
 }else rig.coverPose=0;
 const bool enabled=player.body==BodyContext::Cover||(now<rig.coverFollowUntil&&(player.body==BodyContext::OnFoot||player.body==BodyContext::GunMove));
 const float turn=rig.coverYaw.update(enabled,valid,heading(body),heading(rig.cameraRotation),now,.10f,540.f);
 if(turn!=0){rig.baseYaw+=turn;turnViewAnchor(turn);updateFrame();}
}
Quat xrToNative(Quat q){return {-q.x,q.y,-q.z,q.w};}
float movementYaw(){
 if(alphaFlatTestEnabled())return heading(rig.cameraRotation,rig.nativeYaw);
 const auto q=yaw(rig.baseYaw+rig.turn.artificialYaw)*xrToNative(circlevr::conjugate(yaw(rig.referenceYaw))*rig.head.orientation);
 const float head=heading(q,rig.baseYaw+rig.turn.artificialYaw);
 const auto now=GetTickCount64();
 const bool tracked=rig.offhandTracked&&rig.offhandAt&&now>=rig.offhandAt&&now-rig.offhandAt<=100;
 // Reuse Argent's horizon projection and singularity/tracking fallback.
 // The native rig is +Z forward, OpenXR aim is -Z forward. This function
 // receives the raw XR ray; base/artificial yaw are applied exactly once.
 return kharvox::resolveMovementDirectionYaw(alphaSettings().offhandMovement?kharvox::MovementDirectionMode::OffHand:kharvox::MovementDirectionMode::Head,
  head,tracked,rig.offhandForward.x,rig.offhandForward.z,rig.referenceYaw,rig.baseYaw+rig.turn.artificialYaw).degrees;
}
bool handPose(const hands::Hand& hand,bool aim,Pose& result){
 if(!(aim?hand.aimTracked:hand.tracked))return false;
 const auto& xr=aim?hand.aim:hand.grip;Quat q{xr.orientation.x,xr.orientation.y,xr.orientation.z,xr.orientation.w};Vec3 pos{xr.position.x,xr.position.y,xr.position.z};
 const float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
 if(!finite(pos)||!std::isfinite(norm)||norm<.9f||norm>1.1f||circlevr::length(pos-rig.head.position)>1.8f)return false;
 const auto reference=circlevr::conjugate(yaw(rig.referenceYaw));
 auto p=circlevr::rotate(reference,pos-rig.head.position);p={-p.x,p.y,-p.z};
 result.position=rig.cameraPosition+circlevr::rotate(yaw(rig.baseYaw+rig.turn.artificialYaw),p*alphaSettings().scale);
 result.orientation=circlevr::normalize(yaw(rig.baseYaw+rig.turn.artificialYaw)*xrToNative(reference*q));return true;
}
}
uint64_t firstPersonRecenterSerial(){return recenterSerial.load();}
void recenterFirstPerson(){{std::lock_guard lock(rigMutex);rig.initialized=false;rig.active=false;rig.follow={};rig.view={};++recenterSerial;}clearStereoBridge();}
void suspendFirstPerson(){std::lock_guard lock(rigMutex);rig.active=false;rig.wasActive=false;rig.pushing=false;rig.turret.view=false;rig.turret.command={};rig.follow={};rig.view={};rig.inputSequence=0;rig.turn.suspend();rig.traversal.reset();rig.climbInputYaw.reset();rig.swimYaw.pause();rig.coverYaw.pause();rig.coverPreparedAt=0;rig.coverShift={};rig.coverCarrier={};rig.pullUp={};rig.lateralClimb={};}
bool firstPersonCrouchContext(const NativePlayerSample& p,float& drop){
 std::lock_guard lock(rigMutex);
 drop=std::numeric_limits<float>::quiet_NaN();
 if(!rig.active||!rig.at||!p.handle||rig.owner!=p.handle||rig.generation!=p.generation||rig.mantle.active()||rig.ledgeJump)return false;
 if(fresh())drop=std::clamp(rig.headZero.y-rig.head.position.y,0.f,1.4f);
 return true;
}
bool firstPersonActive(){std::lock_guard lock(rigMutex);return fresh();}
bool firstPersonNativeHandFocus(){std::lock_guard lock(rigMutex);return alphaSettings().firstPerson&&fresh()&&(rig.nativeHands||portraitInspectionFresh(portraitInspectionTick.load(std::memory_order_relaxed),GetTickCount64()));}
bool firstPersonSelfView(const NativePlayerSample& p){
 std::lock_guard lock(rigMutex);
 return alphaSettings().firstPerson&&fresh()&&rig.owner==p.handle&&rig.generation==p.generation&&
  firstPersonBody(p.body)&&!(rig.boat&&!rig.boatFirst);
}
void toggleBoatView(){
 std::lock_guard lock(rigMutex);
 if(!fresh()||!rig.boat||!alphaSettings().firstPerson)return;
 boatFirstPerson=!boatFirstPerson.load();
 logf("ALPHA boat view requested=%s; gameplay stereo stays active",boatFirstPerson.load()?"first-person":"third-person");
}
bool firstPersonView(const NativePlayerSample& player,Pose& view,bool movementBasis){
 std::lock_guard lock(rigMutex);
 if(!fresh()||rig.owner!=player.handle||rig.generation!=player.generation||
    !firstPersonBody(player.body)||!firstPersonBody(rig.body)||(rig.boat&&!rig.boatFirst))return false;
 view={rig.cameraRotation,rig.cameraPosition};
 if(alphaSettings().firstPerson&&nativeHandOwnsPose(player)){
  // Input/target queries can run before the next Camera::Commit. Use the
  // current evaluated head, not last frame's standing or pre-reach eye.
  const float height=rig.heightKnown?rig.standingJointHeight:alphaSettings().avatarEyeHeight;
  view.position=nativeHandPosition(player,height,false,GetTickCount64())+Vec3{0,neckClearanceMetres*alphaSettings().scale,0};
 }
 if(rig.body==player.body)
  view.position.y+=mountedEyeLift(lostLegacy()&&alphaSettings().firstPerson&&!alphaFlatTestEnabled()&&!cinemaGame(),player.body,alphaSettings().scale);
 if(movementBasis&&player.body==BodyContext::Swimming&&rig.body==BodyContext::Swimming){
  float axes[2]{};
  if(!readMemory(player.player+gameRva(0x3768,0x39c8),axes,sizeof(axes))||!std::isfinite(axes[0])||!std::isfinite(axes[1]))return false;
  const float correction=rig.swimYaw.inputCorrection(std::hypot(axes[0],axes[1]));
  view.orientation=circlevr::normalize(yaw(-correction)*view.orientation);
 }
 return true;
}
void setFirstPersonClimbInputReady(bool ready){nativeClimbReady=ready;}
void setFirstPersonRopeFacingReady(bool ready){nativeRopeFacingReady=ready;}
bool firstPersonRopeOrientation(const NativePlayerSample& p,Quat& orientation){
 if(!nativeRopeFacingReady||alphaFlatTestEnabled()||!alphaSettings().firstPerson||
    strcmp(p.state,".?AVFreeRope@Player@@"))return false;
 const auto sample=hands::latest();const auto now=GetTickCount64();
 if(!sample.focused||!sample.headTracked||!sample.tick||now<sample.tick||now-sample.tick>100)return false;
 std::lock_guard lock(rigMutex);
 if(!fresh()||rig.body!=BodyContext::Rope||p.body!=BodyContext::Rope||rig.owner!=p.handle||rig.generation!=p.generation||
    sample.session!=rig.inputSession)return false;
 // Same simulation head/reference and current stick turn as the ground motor.
 // Do not use an individual eye or a newer asynchronous render prediction.
 const auto q=yaw(rig.baseYaw+rig.turn.artificialYaw)*xrToNative(circlevr::conjugate(yaw(rig.referenceYaw))*rig.head.orientation);
 orientation=yaw(heading(q,heading(rig.cameraRotation,rig.baseYaw+rig.turn.artificialYaw)));
 return true;
}
void firstPersonCoverCornerControls(const NativePlayerSample& p,const hands::Snapshot& sample,XINPUT_GAMEPAD& pad,bool enabled){
 std::lock_guard lock(rigMutex);const auto now=GetTickCount64();CoverStateSample cover;
 enabled=enabled&&!alphaFlatTestEnabled()&&alphaSettings().firstPerson&&fresh()&&rig.owner==p.handle&&rig.generation==p.generation&&
  rig.body==BodyContext::Cover&&sample.focused&&sample.hands[0].tracked&&sample.hands[1].tracked&&
  sample.tick&&now>=sample.tick&&now-sample.tick<=100&&!(pad.wButtons&(XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_A));
 const bool eligible=enabled&&readCoverState(p,cover)&&offeredCoverCorner(p,cover);
 const bool wasPending=rig.coverRequest.pending;
 if(wasPending&&(!rig.coverActionOwner.matches(p.handle,p.generation)||cover.side!=rig.coverActionSide))enabled=false;
 const bool began=rig.coverRequest.update(enabled,eligible,(pad.wButtons&XINPUT_GAMEPAD_B)!=0,
  pad.sThumbLX/32767.f,pad.sThumbLY/32767.f,now);
 rig.coverActionAt=sample.tick;
 if(began){rig.coverActionOwner=playerIdentity(p);rig.coverActionSide=cover.side;
  logf("ALPHA cover corner queued state=%08x side=%u; forward+A buffered through native lean, max1200ms",cover.id,cover.side);
 }
 if(wasPending&&!rig.coverRequest.pending)
  logf("ALPHA cover corner released state=%08x side=%u eligible=%d; native transition, cancellation or deadline",cover.id,cover.side,eligible);
 if(rig.coverRequest.pending){
  // Keep the same native HOLD button alive after a short physical tap. It
  // still passes the game's tutorial/action filter, cooldown and clearance.
  // No press is replayed once the native corner/exit transition has started.
  pad.wButtons|=XINPUT_GAMEPAD_B;
  pad.sThumbLX=0;pad.sThumbLY=32767;
 }
}
bool firstPersonCoverCornerInput(const NativePlayerSample& p,Vec3& direction){
 std::lock_guard lock(rigMutex);
 const auto now=GetTickCount64();
 if(alphaFlatTestEnabled()||!alphaSettings().firstPerson||!fresh()||rig.owner!=p.handle||rig.generation!=p.generation||
    rig.body!=BodyContext::Cover||!rig.coverRequest.pending||now>=rig.coverRequest.until||
    !rig.coverActionAt||now<rig.coverActionAt||now-rig.coverActionAt>100)return false;
 CoverStateSample cover;unsigned mode{};
 if(!readCoverState(p,cover)||!readField(p.player+gameRva(0x3088,0x32e8),mode))return false;
 const auto rva=cover.vtable-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 // PeekAround is the native offered-corner state. Mode3 is the authored
 // round-corner tutorial, which can return to Base while its hint remains.
 // Do not reinterpret ordinary cover travel, aim, vault, or exit animations.
 if((rva!=gameRva(0x28c7470,0x2a15de8)&&!(mode==3&&cover.settled))||!rig.coverActionOwner.matches(p.handle,p.generation)||cover.side!=rig.coverActionSide)return false;
 Vec3 nativeForward;if(!coverModelForward(p,nativeForward))return false;direction=nativeForward;
 static uint64_t next{};if(now>=next){next=now+500;
  logf("ALPHA cover corner intent state=%08x side=%u mode=%u world=(%.3f %.3f); forward+cover uses native model, geometry and action rules retained",
   cover.id,cover.side,mode,direction.x,direction.z);
 }
 return true;
}
bool firstPersonClimbInput(const NativePlayerSample& p,float x,float y,Vec3& direction,float& magnitude){
 std::lock_guard lock(rigMutex);
 rig.lateralSelection={};
 if(!nativeClimbReady||!alphaSettings().firstPerson||!fresh()||rig.owner!=p.handle||rig.generation!=p.generation||
    !rig.edgeInput||(strcmp(p.state,".?AVEdge@Player@@")&&strcmp(p.state,".?AVOverHeadSwing@Player@@"))||
    !std::isfinite(x)||!std::isfinite(y)||std::abs(x)>1.01f||std::abs(y)>1.01f){rig.climbInputYaw.reset();return false;}
 const bool flat=alphaFlatTestEnabled();bool lateral{};
 // Edge::Update uses both the authored stick axes and its own contact ray.
 // A deliberate down-diagonal requests a lower hold. Let the original poll
 // calculate both from the same input before the player presses jump.
 if(!flat&&!strcmp(p.state,".?AVEdge@Player@@")&&std::abs(x)>=.35f&&y>=.35f){
  rig.climbInputYaw.reset();rig.lateralClimb.release();rig.pullUp={};
  static uint64_t nextReport{};const auto now=GetTickCount64();
  if(now>=nextReport){nextReport=now+2000;logf("ALPHA ledge down-diagonal: native stick=(%.3f %.3f), native contact selector",x,y);}
  return false;
 }
 if(flat){
  // Retain the previously accepted desktop pole controls. VR already has
  // right-stick look; consuming LEFT X here stole sideways climbing as yaw.
  const auto micros=uint64_t(performanceMs(performanceTick())*1000.0);
  const float dt=rig.climbTurnAt&&micros>=rig.climbTurnAt?std::min(float(micros-rig.climbTurnAt)*.000001f,.05f):0;
  rig.climbTurnAt=micros;
  const float turn=std::abs(x)>.18f?std::copysign((std::min(std::abs(x),1.f)-.18f)/.82f,x):0;
  const float delta=-turn*alphaSettings().smoothSpeed*dt;
  rig.baseYaw+=delta;turnViewAnchor(delta);updateFrame();
 }
 // The committed center view includes physical pitch/yaw exactly once.
 // Forward/backward retain this full gaze ray for vertical climb and jumps
 // to an opposite ledge. Lateral intent uses the current body frame below.
 // NdPlayerJoypad uses negative Y for forward (unlike XInput). This API
 // receives the native Edge arguments, not the pre-conversion XInput pad.
 const auto actualForward=circlevr::rotate(rig.cameraRotation,{0,0,1});
 // Lateral input uses the live body frame, so it must not accumulate steering
 // compensation for a later forward gesture made without crossing neutral.
 const float automaticTurn=flat?0.f:rig.climbInputYaw.correction(std::abs(y)>=std::abs(x)?std::hypot(x,y):0.f);
 const auto inputRotation=circlevr::normalize(yaw(-automaticTurn)*rig.cameraRotation);
 const auto forward=circlevr::rotate(inputRotation,{0,0,1});
 direction=forward*(y>0?-1.f:1.f);
 magnitude=std::abs(y)>.12f?std::min(std::abs(y),1.f):0;
 if(!flat){
  const float strength=std::hypot(x,y);
  magnitude=strength>.12f?std::min(strength,1.f):0;
  if(magnitude>0&&std::abs(x)>std::abs(y)){
   const Quat body{p.rootRotation[0],p.rootRotation[1],p.rootRotation[2],p.rootRotation[3]};
   // Use the generation-validated world locator, not an animated joint or
   // the destination attachment (which may already change during a jump).
   // Small Y noise cannot cancel lateral travel against the old wall, nor
   // inherit the vertical selector from a preceding look-up command.
   if(!p.rootRotationValid||!rig.lateralClimb.map(body,actualForward,x,direction)){
    rig.lateralClimb={};rig.pullUp={};return false;
   }
   lateral=true;
  }else{
   rig.lateralClimb.release();
   const auto right=circlevr::rotate(yaw(heading(inputRotation)),{-1,0,0});
   const auto movement=right*x-forward*y;const float length=circlevr::length(movement);
   if(length>.0001f)direction=movement*(1.f/length);
  }
 }
 if(!finite(direction)||std::abs(circlevr::length(direction)-1.f)>=.01f){rig.pullUp={};rig.lateralClimb={};return false;}
 const float gazeY=forward.y;
 if(rig.pullUp.update(flat||std::abs(y)>=std::abs(x)?-y:0,gazeY,GetTickCount64()))
  logf("ALPHA climb pull-up requested state=%s gazeY=%.3f; one native jump press, release forward to rearm",p.state,gazeY);
 // No simultaneous along-pole command when asking to pull up. The native
 // jump handler owns clearance, animation and the resulting traversal state.
 if(rig.pullUp.pressed(GetTickCount64())&&y<0)magnitude=0;
 rig.lateralSelection.record(playerInputIdentity(p,recenterSerial.load()),lateral,direction,magnitude,GetTickCount64());
 return true;
}
bool firstPersonClimbLateralSelection(const NativePlayerSample& p,Vec3 nativeInput,float magnitude,Vec3& direction){
 std::lock_guard lock(rigMutex);
 if(alphaFlatTestEnabled()||!nativeClimbReady||!alphaSettings().firstPerson||!fresh()||
    rig.owner!=p.handle||rig.generation!=p.generation||!rig.edgeInput||
    (strcmp(p.state,".?AVEdge@Player@@")&&strcmp(p.state,".?AVOverHeadSwing@Player@@")))return false;
 return rig.lateralSelection.select(playerInputIdentity(p,recenterSerial.load()),nativeInput,magnitude,GetTickCount64(),direction);
}
bool firstPersonPullUpButton(const NativePlayerSample& p){
 std::lock_guard lock(rigMutex);
 return nativeClimbReady&&alphaSettings().firstPerson&&fresh()&&rig.edgeInput&&
  rig.owner==p.handle&&rig.generation==p.generation&&
  (!strcmp(p.state,".?AVEdge@Player@@")||!strcmp(p.state,".?AVOverHeadSwing@Player@@"))&&
  rig.pullUp.pressed(GetTickCount64());
}
bool firstPersonWalkOwner(uintptr_t handle,uint32_t generation){std::lock_guard lock(rigMutex);return fresh()&&rig.walking&&!rig.mantle.active()&&rig.owner==handle&&rig.generation==generation;}
void setFirstPersonNativeWalkReady(bool ready){nativeWalkReady=ready;}
bool firstPersonGroundOrientation(uintptr_t handle,uint32_t generation,Quat& orientation){
 std::lock_guard lock(rigMutex);
 if(!nativeWalkReady||!fresh()||!rig.walking||rig.mantle.active()||rig.owner!=handle||rig.generation!=generation)return false;
 // Desktop calibration uses the same grounded movement/body adapter. Only
 // the view source differs: authored mouse/stick look instead of an XR pose.
 if(alphaFlatTestEnabled()){orientation=yaw(heading(rig.cameraRotation,rig.nativeYaw));return true;}
 auto q=yaw(rig.baseYaw+rig.turn.artificialYaw)*xrToNative(circlevr::conjugate(yaw(rig.referenceYaw))*rig.head.orientation);
 orientation=yaw(heading(q,rig.baseYaw+rig.turn.artificialYaw));return true;
}
bool firstPersonStandingWalkOrientation(const NativePlayerSample& p,Quat& orientation){
 // Stealth's lowered stance does not require animation-driven acceleration.
 // The exact native ground profile remains active, with its collision rules.
 return !nativeHandAction(p)&&firstPersonGroundOrientation(p.handle,p.generation,orientation)&&
  (!retainNativePosture(p)||stealthGroundMove(p)||freeCoverCrouchOwned(p));
}
bool firstPersonRoomscaleInput(const NativePlayerSample& p,float (&axes)[2],float dt){
 const auto sample=hands::latest();const auto now=GetTickCount64();
 // Low stealth posture is free ground movement, unlike cover or traversal.
 // This call is owned by the native simulation input poll, NOT XR/XInput polls.
 const bool freePosture=(!retainNativePosture(p)||stealthGroundMove(p)||freeCoverCrouchOwned(p))&&!nativeHandAction(p);
 std::lock_guard lock(rigMutex);const auto& s=alphaSettings();
 const bool eligible=s.firstPerson&&s.roomscale&&!alphaFlatTestEnabled()&&nativeWalkReady&&fresh()&&
  rig.owner==p.handle&&rig.generation==p.generation&&rig.walking&&!rig.mantle.active()&&
  (freeGroundPlayerState(p.state)||freeCoverCrouchOwned(p))&&freePosture&&p.rootValid&&
  sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&
  std::isfinite(dt)&&dt>.00001f&&dt<=.1f&&s.directWalkSpeed>.01f&&
  std::isfinite(axes[0])&&std::isfinite(axes[1])&&std::hypot(axes[0],axes[1])<=1.42f;
 if(!eligible){rig.follow={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;return false;}
 rebaseRoomscaleParent(p);
 const auto root=policy::Vec{p.root[0],p.root[1],p.root[2]};
 const auto oldOffset=currentRoomscaleOffsets();
 if(!rig.view.tick||!rig.roomscaleInputAt||now<rig.roomscaleInputAt||now-rig.roomscaleInputAt>100||
    policy::length(root-rig.view.previousPhysics)>.5f||
    policy::length(v(rig.head.position)-rig.view.previousHead)>.5f){
  rig.view={};rig.view.update(rig.owner,rig.generation,v(rig.head.position),root,rig.frame,rig.referenceYaw,true,now);
  rig.follow.reset(rig.owner,root,v(rig.head.position));rig.roomscaleSubmitted=false;
 }
 rig.roomscaleInputAt=now;
 const bool inGrass=s.gestureTraversal&&!strcmp(p.state,".?AVCrouch@Player@@")&&
  grass::snapshot().covered(playerIdentity(p),now);
 const bool manual=std::hypot(axes[0],axes[1])>.001f;
 rig.roomscaleManual=manual;
 rig.follow.useViewReference(rig.view,rig.owner,rig.generation);
 const auto basis=frame(movementYaw());
 const auto command=rig.follow.update(rig.owner,root,v(rig.head.position),rig.frame,rig.referenceYaw,
  basis.forward,basis.right,manual||inGrass,true,.015f,.006f,rig.roomscaleSubmitted,dt);
 rig.roomscaleSubmitted=false;
 rig.roomscaleTravel+=policy::length(rig.follow.acceptedStep);
 rig.view.update(rig.owner,rig.generation,v(rig.head.position),root,rig.frame,rig.referenceYaw,true,now,rig.follow.acceptedStep+rig.follow.discardedStep);
 // Hands are solved before Camera::Commit. Remove acknowledged HMD travel
 // from their cached view now; current native root translation is then added
 // by the existing arm carrier exactly once. Camera consumes this same origin.
 correctRoomscaleCarrier(oldOffset);
 const float length=std::hypot(command.x,command.y);
 if(!manual&&!inGrass&&length>.001f){
  // Native float2 is AFTER the controller deadzone. Do not copy Circle's
  // XInput deadzone pedestal here. Limit travel per simulation dt so collision
  // feedback cannot overshoot the remaining physical displacement at low FPS.
  const float speed=std::min({2.f*s.scale,.10f*s.scale/dt,.8f*rig.follow.requestedMeters*s.scale/dt});
  const float magnitude=std::min(1.f,speed/s.directWalkSpeed);
  rig.roomscaleSubmitted=magnitude>.001f;
  if(rig.roomscaleSubmitted){
   rig.follow.submittedMeters=magnitude*s.directWalkSpeed*dt/s.scale;
   axes[0]=command.x/length*magnitude;axes[1]=-command.y/length*magnitude;
  }
  else{axes[0]=axes[1]=0;rig.follow.commanded=rig.follow.following=false;}
 }
 static uint64_t next{};if(now>=next){next=now+1000;
  const auto offset=roomscaleOffset(rig.head.position);
  logf("ALPHA roomscale native state=%s stealth=%d manual=%d submitted=%d axes=(%.4f %.4f) residualM=%.4f ackM=%.4f totalM=%.3f root=(%.3f %.3f %.3f) dt=%.4f; post-deadzone input, collision feedback",
   p.state,stealthGroundMove(p),manual,rig.roomscaleSubmitted,axes[0],axes[1],circlevr::length(offset)/s.scale,
   policy::length(rig.follow.acceptedStep),rig.roomscaleTravel,root.x,root.y,root.z,dt);
 }
 return true;
}
bool firstPersonRoomscaleMotorActive(const NativePlayerSample& p){
 std::lock_guard lock(rigMutex);const auto now=GetTickCount64();
 return fresh()&&rig.walking&&!rig.mantle.active()&&rig.owner==p.handle&&rig.generation==p.generation&&
  rig.roomscaleInputAt&&now>=rig.roomscaleInputAt&&now-rig.roomscaleInputAt<100&&!rig.roomscaleManual;
}
bool firstPersonMovementOrientation(uintptr_t handle,uint32_t generation,Quat& orientation){
 std::lock_guard lock(rigMutex);
 if(!nativeWalkReady||!fresh()||!rig.walking||rig.mantle.active()||rig.owner!=handle||rig.generation!=generation)return false;
 orientation=yaw(movementYaw());return true;
}
bool firstPersonFlightInputOrientation(const NativePlayerSample& p,Quat& orientation){
 std::lock_guard lock(rigMutex);
 if(!flightInputOwner(p))return false;
 orientation=yaw(movementYaw());return true;
}
bool firstPersonStandingUpperOrientation(const NativePlayerSample& p,Quat& orientation){
 if(nativeHandAction(p)||retainNativePosture(p))return false;
 std::lock_guard lock(rigMutex);
 if(!fresh()||rig.mantle.active()||rig.owner!=p.handle||rig.generation!=p.generation||
    !rig.walking)return false;
 const auto q=alphaFlatTestEnabled()?rig.cameraRotation:
  yaw(rig.baseYaw+rig.turn.artificialYaw)*xrToNative(circlevr::conjugate(yaw(rig.referenceYaw))*rig.head.orientation);
 orientation=yaw(heading(q,rig.nativeYaw));return true;
}
bool firstPersonUpperFrame(const NativePlayerSample& p,Pose& frame,bool& headAnchored,uint64_t& postureEpoch,Vec3* visualFloorOffset){
 if(nativeHandOwnsPose(p))return false;
 const bool freeCrouch=freeCoverCrouchOwned(p);
 const bool physicalMelee=physicalMeleePoseActive(p);
 std::lock_guard lock(rigMutex);
 if(!fresh()||rig.mantle.active()||rig.owner!=p.handle||rig.generation!=p.generation)return false;
 if(p.body==BodyContext::Melee&&!physicalMelee)return false;
 const bool meleeReturn=rig.body==BodyContext::Melee&&freeGroundPlayerState(p.state);
 if(!freeCrouch&&!physicalMelee&&!meleeReturn&&(!rig.upperFrameValid||rig.body!=p.body))return false;
 // Animation precedes camera commit: retain this tick's accepted translation.
 const Vec3 delta=Vec3{p.root[0],p.root[1],p.root[2]}-rig.root;
 if(!p.rootValid||!validPoseStep(p,delta))return false;
 if(physicalMelee||meleeReturn){
  // Preserve this attack's native root displacement, but never use its
  // animated chest/head as the shoulders' carrier. Also cover the first
  // post-animation frame before camera commit has seen the new state.
  frame={Quat::identity(),Vec3{p.root[0],p.root[1],p.root[2]}};headAnchored=false;postureEpoch=0;
 }else if(freeCrouch){
  // The first crouch animation runs before the camera sees its new state.
  // Do not show native crawling for the whole850ms posture-settle interval.
  if(!rig.walking)return false;
  frame={Quat::identity(),Vec3{p.root[0],p.root[1],p.root[2]}};headAnchored=false;
  postureEpoch=rig.body==p.body&&rig.groundPosture==7&&rig.postureEye.locked?rig.upperPostureEpoch:0;
 }else{
  frame=rig.upperFrame;headAnchored=rig.upperHeadAnchored;postureEpoch=rig.upperPostureEpoch;
  frame.position=frame.position+delta;
 }
 const auto floor=groundFloorEligible(p,GetTickCount64())?rig.groundFloor.offset:Vec3{};
 frame.position=frame.position+floor;
 if(visualFloorOffset)*visualFloorOffset=floor;
 // Free crouch keeps a lowered pelvis, but its upper body follows the same
 // current head/stick heading as standing. Native crouch animation can still
 // turn its carrier after the input poll; never use that later yaw for arms.
 if(postureEpoch&&!freeCrouch){
  if(!p.rootRotationValid)return false;
  frame.orientation={p.rootRotation[0],p.rootRotation[1],p.rootRotation[2],p.rootRotation[3]};
  // The same accepted carrier rotation must move the swimmer's cached head
  // and its torso. Never combine yesterday's head position with today's pitch.
  if(headAnchored&&rig.swimEye.locked)
   frame.position=Vec3{p.root[0],p.root[1],p.root[2]}+circlevr::rotate(frame.orientation,rig.swimEye.position);
 }else{
  const auto q=alphaFlatTestEnabled()?rig.cameraRotation:
   yaw(rig.baseYaw+rig.turn.artificialYaw)*xrToNative(circlevr::conjugate(yaw(rig.referenceYaw))*rig.head.orientation);
  frame.orientation=yaw(heading(q,rig.nativeYaw));
 }
 return true;
}
void firstPersonFlatMouseLook(LONG dx,LONG dy){
 if(!alphaFlatTestEnabled()||observeScene().kind!=NativeScene::GameplayCandidate)return;
 std::lock_guard lock(rigMutex);if(!fresh()||(rig.boat&&!rig.boatFirst))return;
 // Independent desktop view: no locomotion-animation or auto-orbit yaw.
 // Native camera right is -X, forward is +Z. Positive mouse Y looks down.
 rig.baseYaw-=float(std::clamp(dx,LONG(-2000),LONG(2000)))*.10f;
 rig.flatPitch=std::clamp(rig.flatPitch+float(std::clamp(dy,LONG(-2000),LONG(2000)))*.10f,-85.f,85.f);
 static bool reported{};if(!reported&&(dx||dy)){reported=true;logf("ALPHA flat independent mouse look active; automatic camera yaw excluded");}
}
void firstPersonFlatStickLook(float x,float y){
 if(!alphaFlatTestEnabled()||!std::isfinite(x)||!std::isfinite(y))return;
 std::lock_guard lock(rigMutex);if(!fresh())return;
 rig.flatStickX=std::abs(x)>.18f?std::copysign((std::min(std::abs(x),1.f)-.18f)/.82f,x):0;
 rig.flatStickY=std::abs(y)>.18f?std::copysign((std::min(std::abs(y),1.f)-.18f)/.82f,y):0;
 rig.flatStickAt=GetTickCount64();
}
bool applyFirstPersonCamera(const NativePlayerSample& player,const SceneSample& scene,const Pose& head,bool valid,float (&pose)[8],std::optional<Vec3>* groundTrackingOrigin){
 std::lock_guard lock(rigMutex);const auto& s=alphaSettings();const auto now=GetTickCount64();
 if(groundTrackingOrigin)groundTrackingOrigin->reset();
 if(!alphaEnabled()||!valid||!player.player||!player.rootValid||scene.kind!=NativeScene::GameplayCandidate){rig.active=false;rig.wasActive=false;rig.follow={};rig.view={};rig.traversal.pause();rig.communityHead={};rig.climbInputYaw.reset();rig.swimYaw.pause();rig.coverYaw.pause();rig.coverPreparedAt=0;rig.coverShift={};rig.coverCarrier={};rig.pullUp={};rig.lateralClimb={};return false;}
 Quat native{pose[4],pose[5],pose[6],pose[7]};
 const float norm=native.x*native.x+native.y*native.y+native.z*native.z+native.w*native.w;
 if(!std::isfinite(norm)||norm<.9f||norm>1.1f||!finite(head.position)){rig.active=false;rig.pullUp={};rig.lateralClimb={};return false;}
 const Vec3 root{player.root[0],player.root[1],player.root[2]};
 const Quat body{player.rootRotation[0],player.rootRotation[1],player.rootRotation[2],player.rootRotation[3]};
 const bool boat=boatDriver(player.state)&&player.rootRotationValid;
 const bool boatFirst=boat&&s.firstPerson&&boatFirstPerson.load();
 const bool nativeVehicleView=player.body==BodyContext::Vehicle&&(!s.firstPerson||(boat&&!boatFirst));
 const auto handMode=s.firstPerson?nativeHandMode(player):NativeHandMode::None;
 const bool nativeHands=nativeHandOwnsPose(player,handMode);
 const bool ladder=handMode==NativeHandMode::Ladder&&!alphaFlatTestEnabled();
 if(!rig.initialized||rig.owner!=player.handle||rig.generation!=player.generation||circlevr::length(root-rig.root)>3.f){
  const bool keepMountEye=!rig.initialized&&rig.owner==player.handle&&rig.generation==player.generation&&
   rig.body==BodyContext::MountedWeapon&&player.body==BodyContext::MountedWeapon&&rig.genericEyeKnown;
  const auto mountEye=rig.genericEye;const auto mountSkeleton=rig.genericSkeleton;
  rig={};rig.owner=player.handle;rig.generation=player.generation;rig.root=root;rig.headZero=head.position;
  if(keepMountEye){rig.genericEye=mountEye;rig.genericSkeleton=mountSkeleton;rig.genericEyeKnown=true;rig.genericEyeLocal=true;
   memcpy(rig.genericState,player.state,sizeof(rig.genericState));}
  // A mounted recenter faces the attached body, not the authored third-person
  // orbit. Capture the current HMD heading as zero; subsequent HMD look stays free.
  const float bodyNorm=body.x*body.x+body.y*body.y+body.z*body.z+body.w*body.w;
  const bool mountedBody=s.firstPerson&&!alphaFlatTestEnabled()&&player.body==BodyContext::MountedWeapon&&
   player.rootRotationValid&&std::isfinite(bodyNorm)&&std::abs(bodyNorm-1.f)<.02f;
  const bool phone=lostLegacy()&&scene.document&&scene.journal&&player.rootRotationValid;
  rig.baseYaw=(mountedBody||phone)?heading(body,heading(native)):heading(native);
  rig.referenceYaw=policy::trackingYaw({head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w});
  rig.flatPitch=-std::asin(std::clamp(circlevr::rotate(native,{0,0,1}).y,-1.f,1.f))/policy::radians;
  rig.initialized=true;logf("ALPHA-R001 rig acquired handle=%p generation=%u nativeHeading=%.2f XRheading=%.2f; gravity Y-up",(void*)rig.owner,rig.generation,rig.baseYaw,rig.referenceYaw);
 }
 if(!rig.wasActive){rig.headZero.x=head.position.x;rig.headZero.z=head.position.z;rig.follow={};rig.view={};rig.turn.suspend();rig.pushing=false;rig.turret.view=false;rig.turret.command={};}
 rebaseRoomscaleParent(player);
 const bool boatChanged=boat!=rig.boat||(boat&&boatFirst!=rig.boatFirst);
 if(boatChanged&&boat){
  rig.headZero=head.position;rig.referenceYaw=policy::trackingYaw({head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w});
  rig.turn.artificialYaw=0;rig.turn.suspend();rig.flatPitch=0;rig.follow={};rig.view={};
  if(!rig.boat)rig.boatEye={};
  rig.baseYaw=boatFirst?heading(body):heading(native);
  logf("ALPHA boat view=%s state=%s; F4/right-stick release toggles, driver-relative position, world-up heading",boatFirst?"first-person":"third-person",player.state);
 }else if(boatFirst){
  // The attached actor locator follows the boat. Follow only its yaw delta;
  // authored orbit, steering animation, boat pitch and roll cannot tilt view.
  rig.baseYaw+=policy::wrap(heading(body,rig.boatYaw)-rig.boatYaw);
 }else if(nativeVehicleView){
  // Explicit boat third-person comparison retains the native orbit. Other
  // vehicles now default to a first-person anchor, like ordinary gameplay.
  rig.baseYaw=heading(native);rig.turn.artificialYaw=0;
 }
 rig.boat=boat;rig.boatFirst=boatFirst;rig.boatYaw=heading(body,rig.boatYaw);
 // A native ledge catch alone never grants a free hand. The animation
 // and the live inventory must agree on an equipped sidearm first.
 rig.weaponHands=ledgeWeaponContext(player.state)?
  s.gestureTraversal&&controllerWeaponStartup(player).equipped()&&
   controllerWeaponSlot(player,activeControllerWeapon(player))==0:
  controllerWeaponState(player.body,player.state)||player.body==BodyContext::MountedWeapon;
 mountedInput(s.firstPerson&&!alphaFlatTestEnabled()&&player.body==BodyContext::MountedWeapon);
 if(player.body==BodyContext::Swimming&&rig.body!=BodyContext::Swimming){
  rig.swimEye={};rig.swimPosture=0;rig.headZero=head.position;rig.follow={};rig.view={};
 }
 const bool coverTransition=(player.body==BodyContext::Cover)!=(rig.body==BodyContext::Cover);
 const auto priorCamera=rig.cameraPosition+(root-rig.root);
 const float coverDt=rig.at&&now>=rig.at?std::min(float(now-rig.at)*.001f,.05f):0;
 const bool blendCoverPosition=coverTransition&&rig.active&&rig.wasActive;
 if(coverTransition){
  rig.postureEye={};rig.groundPosture=0;
 }
 const bool rollTransition=(player.body==BodyContext::Evade)!=(rig.body==BodyContext::Evade);
 const bool slideTransition=(player.body==BodyContext::Sliding)!=(rig.body==BodyContext::Sliding);
 // Ledge/rope launches stay one first-person traversal through Edge/Rope -> Jump ->
 // Fixed camera -> Edge. Do not wait for the short Fixed segment to follow
 // the actor, and do not apply this policy to ordinary ground jumps.
 const bool ledgeJump=airborneCameraState(player.state)&&
  (rig.body==BodyContext::Climbing||rig.body==BodyContext::Rope||rig.ledgeJump||fixedJumpGameplayCamera(scene.name,player.state));
 const bool ledgeJumpTransition=ledgeJump!=rig.ledgeJump;
 if(ledgeJump&&!rig.ledgeJump)rig.traversal.beginFlight();
 // The new catch gets the same gentle initial alignment as any ledge catch;
 // once hanging, actor reversal must still not double the user's own look.
 if(rig.ledgeJump&&!ledgeJump&&player.body==BodyContext::Climbing)rig.traversal.reset();
 rig.ledgeJump=ledgeJump;
 const bool nativeHandsChanged=nativeHands!=rig.nativeHands;
 if(nativeHandsChanged||(constrainedTracking(player.body)||nativeHands)!=(constrainedTracking(rig.body)||rig.nativeHands)){
  // Physical motion made while attached must never become a ground catch-up
  // backlog on release. Rebase translation only; retain free HMD orientation.
  const float standingReference=rig.headZero.y;
  const bool coverGroundBoundary=player.body==BodyContext::Cover||rig.body==BodyContext::Cover;
  rig.follow={};rig.view={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;rig.headZero=head.position;
  // Cover suspends the physical walking motor, not the standing/crouching
  // calibration. Rebasing Y at entry would absorb the user's actual crouch.
  if(coverGroundBoundary||nativeHandsChanged)rig.headZero.y=standingReference;
 }
 if(nativeHandsChanged){
  rig.nativeHandEye={};rig.coverCarrier={};rig.coverShift={};
  rig.roomscaleHeight={};rig.groundFloor={};rig.cameraFloorOffset={};
  rig.turn.suspend();if(nativeHands)rig.nativeHandTurnRelease=true;
  logf("ALPHA native hand camera %s state=%s; live head anchor, HMD look retained",nativeHands?"attached":"released",player.state);
 }
 if((handMode==NativeHandMode::Ladder)!=(rig.handMode==NativeHandMode::Ladder))
  logf("TLL apartment ladder %s bodyHeading=%.2f; native climb input and level camera follow",handMode==NativeHandMode::Ladder?"enter":"exit",heading(body));
 rig.handMode=nativeHands?handMode:NativeHandMode::None;
 rig.nativeHands=nativeHands;
 settleRoomscale(player,head,now);
 rig.head=head;rig.root=root;rig.cameraParent=player.parent;rig.body=player.body;rig.nativeYaw=heading(native,rig.nativeYaw);rig.at=now;rig.active=true;rig.wasActive=true;updateFrame();
 // GunMove is grounded locomotion while holding aim, not a different input
 // coordinate system. Keep the same HMD/offhand basis across aim transitions.
 rig.walking=!nativeHands&&(freeGroundPlayerState(player.state)||freeCoverCrouchOwned(player));
 const bool wasHandoff=rig.mantle.active();rig.mantle.update(player.state,now);
 const bool mantleHandoff=rig.mantle.active();
 const bool airborne=airborneCameraState(player.state);
 rig.airborne=airborne;
 // A rope pendulum tilts/translates the neck around the actor origin. It is
 // continuous trajectory, not idle ledge effort. Keep this same anchor policy
 // through takeoff, so Jump cannot introduce a second correction/blend.
 const bool ropeNeck=player.body==BodyContext::Rope;
 const bool movingAction=airborne||ropeNeck||!strcmp(player.state,".?AVEdgeClimbUp@Player@@")||mantleHandoff;
 bool traversalRecovery=false;
 if(wasHandoff!=mantleHandoff){
  rig.follow={};rig.view={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;
  logf("ALPHA mantle handoff %s state=%s root=(%.3f %.3f %.3f); native final step/arms retained, first-person stays active",mantleHandoff?"begin":"end",player.state,root.x,root.y,root.z);
 }
 rig.edgeInput=!strcmp(player.state,".?AVEdge@Player@@")||!strcmp(player.state,".?AVOverHeadSwing@Player@@");
 if(!rig.edgeInput||alphaFlatTestEnabled())rig.climbInputYaw.reset();
 if(!rig.edgeInput){rig.climbTurnAt=0;rig.pullUp={};rig.lateralClimb={};rig.lateralSelection={};}
 rig.turnSettings.snap=s.snapTurn;rig.turnSettings.snapAngle=s.snapAngle;rig.turnSettings.smoothSpeed=s.smoothSpeed;
 const auto relative=circlevr::normalize(circlevr::conjugate(yaw(rig.referenceYaw))*head.orientation);
 rig.cameraRotation=circlevr::normalize(yaw(rig.baseYaw+rig.turn.artificialYaw)*xrToNative(relative));
 if(alphaFlatTestEnabled()&&!nativeVehicleView){
  // Native orbit also rotates during A/D/S. Only actual look input may change
  // this desktop substitute for an HMD. Shared locomotion consumes this pose.
  const float dt=rig.flatLookAt?std::min(float(now-rig.flatLookAt)*.001f,.05f):0;
  rig.flatLookAt=now;
  if(rig.flatStickAt&&now-rig.flatStickAt<150){
   rig.baseYaw-=rig.flatStickX*180.f*dt;
   rig.flatPitch=std::clamp(rig.flatPitch-rig.flatStickY*180.f*dt,-85.f,85.f);
  }
  rig.cameraRotation=circlevr::normalize(yaw(rig.baseYaw)*Quat::fromAxisAngle({1,0,0},rig.flatPitch*policy::radians));
  updateFrame();
 }else if(alphaFlatTestEnabled()){
  // Native third-person orbit remains mouse/gamepad controlled in Flat.
  rig.flatPitch=-std::asin(std::clamp(circlevr::rotate(native,{0,0,1}).y,-1.f,1.f))/policy::radians;
  rig.cameraRotation=circlevr::normalize(yaw(rig.baseYaw)*Quat::fromAxisAngle({1,0,0},rig.flatPitch*policy::radians));
 }
 const bool bodyFirstPerson=s.firstPerson&&firstPersonBody(player.body)&&!nativeVehicleView;
 const bool crouchState=!strcmp(player.state,".?AVCrouch@Player@@");
 const bool genericView=bodyFirstPerson&&!crouchState&&!rig.walking&&(player.body==BodyContext::GenericGameplay||player.body==BodyContext::PushPull||player.body==BodyContext::MountedWeapon||player.body==BodyContext::Dead||(player.body==BodyContext::Vehicle&&!boat));
 // Active ledge/rope/slide Player states own traversal heading. Component allocation
 // is not activity evidence. Ease only world-up yaw; HMD/stick look is additive.
 const bool traversalView=bodyFirstPerson&&(ladder||player.body==BodyContext::Climbing||player.body==BodyContext::Rope||player.body==BodyContext::Sliding||ledgeJump||mantleHandoff||
  (genericView&&(player.body==BodyContext::Vehicle||genericTraversalState(player.state))));
 const auto bodyForward=circlevr::rotate(body,{0,0,1});
 const bool bodyHeadingValid=player.rootRotationValid&&std::hypot(bodyForward.x,bodyForward.z)>.01f;
 const float bodyYaw=heading(body),viewYaw=heading(rig.cameraRotation);
 // PushPull's native motor turns both actor and cart. Follow ONLY its actual
 // world-up delta, never the authored orbit or HMD heading. Entering the
 // action does not cancel a physical look to the side. Native hands remain
 // on their contact points, so no later free-arm solve fights this rotation.
 const bool pushing=bodyFirstPerson&&player.body==BodyContext::PushPull&&bodyHeadingValid;
 if(pushing&&rig.pushing){
  const float delta=policy::wrap(bodyYaw-rig.pushYaw);
  rig.baseYaw+=delta;rig.cameraRotation=circlevr::normalize(yaw(delta)*rig.cameraRotation);updateFrame();
 }
 if(pushing!=rig.pushing)logf("ALPHA push-pull view %s; native body yaw, free HMD look, right stick steers cart",pushing?"attached":"released");
 rig.pushing=pushing;rig.pushYaw=bodyYaw;
 // Stick input changes ONLY the gun's target. Carry the view by the actual
 // mounted actor's yaw, after the native motor/limits have accepted it. Never
 // feed this delta back into the independent target or follow the flat camera.
 const bool mounted=bodyFirstPerson&&!alphaFlatTestEnabled()&&player.body==BodyContext::MountedWeapon&&bodyHeadingValid;
 if(mounted&&rig.turret.view){
  const float delta=policy::wrap(bodyYaw-rig.turret.bodyYaw);
  rig.baseYaw+=delta;rig.cameraRotation=circlevr::normalize(yaw(delta)*rig.cameraRotation);updateFrame();
 }
 if(mounted!=rig.turret.view)logf("ALPHA turret view %s; actual mount yaw only, independent stick target, free HMD look",mounted?"attached":"released");
 rig.turret.view=mounted;rig.turret.bodyYaw=bodyYaw;
 CoverStateSample cover;
 const bool inCover=bodyFirstPerson&&player.body==BodyContext::Cover&&readCoverState(player,cover);
 const unsigned coverGroup=inCover?coverViewPosture(cover.vtable-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))):0;
 // Tracked arms prepare this yaw BEFORE solving wrists. Camera commit
 // consumes it without advancing a second time after those wrists exist.
 // Flat/no-arm mode still advances here through the same policy.
 if(alphaFlatTestEnabled()||!s.armIK||!rig.coverPreparedAt||now<rig.coverPreparedAt||now-rig.coverPreparedAt>100)
  advanceCoverYaw(player,now);
 const bool following=rig.traversal.active;const float before=rig.traversal.remaining;
 // Edge and OverHeadSwing can alternate at the same pole, with a native
 // reversal already starting in Edge. Follow both in VR, crediting look the
 // user already made and excluding automatic yaw from a held movement ray.
 const bool drivenRope=nativeRopeFacingReady&&!alphaFlatTestEnabled()&&!strcmp(player.state,".?AVFreeRope@Player@@");
 if(drivenRope)rig.traversal.remaining=0; // also discard an unfinished Grapple/WallRope catch alignment
 const bool attachedVrTurn=rig.edgeInput&&!alphaFlatTestEnabled();
 const bool followTraversalBody=!drivenRope&&(!rig.edgeInput||attachedVrTurn);
 // Retain initial rope catch alignment. After that, credit an HMD/stick turn
 // already made before the body follows it, just as for an opposite-ledge jump.
 // FreeRope now follows the view, including idle HMD/stick turns. Feeding its
 // yaw back into the view would double the turn (or create a catch-up loop).
 // Wall ropes, slides and takeoff retain their native traversal follow.
 const bool lookCredit=drivenRope||ledgeJump||((ropeNeck||attachedVrTurn)&&following);
 const float traversalDelta=rig.traversal.update(traversalView,bodyHeadingValid,bodyYaw,viewYaw,now,followTraversalBody,.16f,360.f,lookCredit);
 if(traversalDelta!=0){
  rig.baseYaw+=traversalDelta;
  rig.cameraRotation=circlevr::normalize(yaw(traversalDelta)*rig.cameraRotation);
  updateFrame();
 }
 if(attachedVrTurn)rig.climbInputYaw.advance(traversalDelta);
 const bool attachedTurning=attachedVrTurn&&(std::abs(rig.traversal.bodyStep)>.05f||std::abs(rig.traversal.remaining)>.5f);
 static uint64_t nextAttachedTurnReport{};
 if(attachedTurning&&now>=nextAttachedTurnReport){nextAttachedTurnReport=now+500;
  logf("ALPHA attached turn state=%s body=%.2f view=%.2f step=%.3f credit=%.3f applied=%.3f pending=%.3f inputYaw=%.3f; body-carried eye, no held-input feedback",
   player.state,bodyYaw,heading(rig.cameraRotation),rig.traversal.bodyStep,rig.traversal.lookCredit,traversalDelta,rig.traversal.remaining,
   policy::wrap(rig.climbInputYaw.applied-rig.climbInputYaw.baseline));
 }
 // Bounded evidence of the actual applied correction, not the authored orbit.
 static unsigned ledgeYawReports{};static uint64_t nextLedgeYawReport{};
 if(ledgeJump&&ledgeYawReports<180&&now>=nextLedgeYawReport){
  ++ledgeYawReports;nextLedgeYawReport=now+80;
  logf("ALPHA ledge yaw body=%.2f viewBefore=%.2f nativeStep=%.3f alreadyLooked=%.3f applied=%.3f pending=%.3f state=%s; prior look credited once",
   bodyYaw,viewYaw,rig.traversal.bodyStep,rig.traversal.lookCredit,traversalDelta,rig.traversal.remaining,player.state);
 }
 if(following!=rig.traversal.active||(following&&std::abs(before)>.5f&&std::abs(rig.traversal.remaining)<=.5f))
  logf("ALPHA traversal yaw %s state=%s body=%.2f view=%.2f pending=%.2f; level native body heading, player look additive",!following?"enter":(rig.traversal.active?"aligned":"exit"),player.state,bodyYaw,heading(rig.cameraRotation),rig.traversal.remaining);
 // A swimmer's forward axis can point vertically while diving. Its lateral
 // axis supplies stable world-up yaw across that singularity; pitch/roll never
 // enter the user's view. Reuse the rope easing with swim feedback exclusion.
 const auto swimRight=circlevr::rotate(body,{1,0,0});
 const bool swimHeadingValid=player.rootRotationValid&&std::hypot(swimRight.x,swimRight.z)>.25f;
 const float swimHeading=std::atan2(-swimRight.z,swimRight.x)/policy::radians;
 const float swimTurn=rig.swimYaw.update(bodyFirstPerson&&player.body==BodyContext::Swimming,
  swimHeadingValid,swimHeading,heading(rig.cameraRotation),now);
 if(swimTurn!=0){rig.baseYaw+=swimTurn;rig.cameraRotation=circlevr::normalize(yaw(swimTurn)*rig.cameraRotation);updateFrame();}
 static uint64_t swimTurnReport{};
 if(player.body==BodyContext::Swimming&&now-swimTurnReport>=2000){swimTurnReport=now;
  logf("ALPHA swim yaw body=%.2f view=%.2f applied=%.3f pending=%.2f inputCompensation=%.2f moving=%d; rope easing, no steering feedback",
   swimHeading,heading(rig.cameraRotation),swimTurn,rig.swimYaw.follow.remaining,policy::wrap(rig.swimYaw.automaticYaw-rig.swimYaw.inputBaseline),rig.swimYaw.moving);
 }
 rig.upperFrameValid=false;rig.upperHeadAnchored=false;rig.upperPostureEpoch=0;
 const Vec3 groundFloorOffset=sampleGroundFloor(player,now,false);
 Vec3 anchor{pose[0],pose[1],pose[2]};float physicalYContribution{},crouchBase{};bool crouchCarrier{};
 const float characterHeight=avatarHeight(player,now);
 if(boatFirst){
  // BoatDriving can precede CameraControlVehicle by several seconds after
  // combat. Its first cached head is still the entering/shooting pose. Follow
  // that translation until a neutral, settled driver anchor is available.
  // Rotation stays independent and level throughout; no lazy joint evaluation.
  Vec3 joint{},local{};uint64_t attachment{};float steer{};
  const bool hasJoint=jointPosition(player,joint);
  if(hasJoint)local=circlevr::rotate(circlevr::conjugate(body),joint-root)+Vec3{0,.06f,s.avatarEyeForward};
  const bool hasFrame=readField(player.player+0x108,attachment);
  const bool neutral=readField(player.player+gameRva(0x3768,0x39c8),steer)&&std::isfinite(steer)&&std::abs(steer)<.12f;
  const bool wasLocked=rig.boatEye.locked;
  rig.boatEye.update(local,hasJoint&&hasFrame,!strcmp(scene.name,"CameraControlVehicle"),neutral,attachment,rig.skeleton,now);
  if(rig.boatEye.locked&&!wasLocked)
   logf("ALPHA boat driver eye settled local=(%.3f %.3f %.3f) attachment=%llx; Vehicle camera + neutral steering + stable head window",
    rig.boatEye.position.x,rig.boatEye.position.y,rig.boatEye.position.z,attachment);
  static uint64_t boatReport{};
  if(now-boatReport>=2000){boatReport=now;
   logf("ALPHA boat anchor locked=%d headValid=%d steer=%.3f localHead=(%.3f %.3f %.3f) anchor=(%.3f %.3f %.3f) camera=%s",
    rig.boatEye.locked,hasJoint,steer,local.x,local.y,local.z,rig.boatEye.position.x,rig.boatEye.position.y,rig.boatEye.position.z,scene.name);
  }
  anchor=root+circlevr::rotate(body,rig.boatEye.position);
  // Stay at the driver anchor. Physical steps/lean cannot leave the helm;
  // only the bounded world-up height offset is added. HMD/stick look is free.
  anchor.y+=boundedHeadHeightOffset(head.position.y-rig.headZero.y)*s.scale;
  rig.follow={};rig.view={};
 }else if(bodyFirstPerson&&nativeHands){
  anchor=nativeHandPosition(player,characterHeight,true,now);
  rig.follow={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;
 }else if(bodyFirstPerson&&player.body==BodyContext::Swimming){
  // Reuse the settled hanging anchor. Stroke/effort animation cannot move
  // the locked eye; real actor translation and physical head lean still do.
  // Surface <-> underwater is a real posture change, unlike individual strokes.
  const unsigned posture=strstr(scene.name,"Underwater")?2u:
   strstr(scene.name,"SurfaceSwim")?1u:(rig.swimPosture?rig.swimPosture:1u);
  if(rig.swimPosture!=posture){rig.swimEye={};rig.swimPosture=posture;}
  Vec3 joint{};uint64_t attachment{};
  const bool hasJoint=jointPosition(player,joint);
  const bool hasFrame=readField(player.player+0x108,attachment);
  // Position follows the swimmer's full carrier rotation (including diving
  // and turning). View orientation remains independently level/HMD controlled.
  const auto basis=player.rootRotationValid?body:yaw(bodyYaw);
  const auto local=circlevr::rotate(circlevr::conjugate(basis),joint-root);
  const bool wasLocked=rig.swimEye.locked;
  rig.swimEye.update(local,hasJoint&&hasFrame&&player.rootRotationValid,true,attachment,rig.skeleton,now);
  const auto nativeEye=root+circlevr::rotate(basis,rig.swimEye.initialized?rig.swimEye.position:Vec3{0,.65f,0});
  anchor=nativeEye+circlevr::rotate(basis,Vec3{0,.04f,.06f});
  rig.upperFrame={player.rootRotationValid?body:basis,nativeEye};
  rig.upperFrameValid=rig.swimEye.locked;rig.upperHeadAnchored=true;
  rig.upperPostureEpoch=rig.swimEye.settleAt;
  if(!wasLocked&&rig.swimEye.locked)
   logf("ALPHA swim eye locked posture=%u offset=(%.3f %.3f %.3f); stroke bob excluded, actor translation retained",posture,rig.swimEye.position.x,rig.swimEye.position.y,rig.swimEye.position.z);
  // Swimming owns its body anchor. Physical room translation is suspended;
  // head orientation and native swimming translation remain live.
  rig.follow={};rig.view={};
 }else if(bodyFirstPerson){
  Vec3 joint{};const bool hasJoint=player.body!=BodyContext::Evade&&jointPosition(player,joint);
  if(rig.referenceHeight>0){rig.standingJointHeight=rig.referenceHeight;rig.heightKnown=true;}
  if(hasJoint&&!rig.heightKnown&&player.body==BodyContext::OnFoot){
   const float height=joint.y-root.y;
   if(height>.4f&&height<std::max(2.5f,s.avatarEyeHeight*1.5f)){rig.standingJointHeight=height;rig.heightKnown=true;logf("ALPHA-R001 native head height=%.3f game units; camera anchor height=%.3f units; XR unitsPerMetre=%.3f",height,s.avatarEyeHeight,s.scale);}
  }
  const bool trackedCover=player.body==BodyContext::Cover&&!alphaFlatTestEnabled();
  const bool heightOnlyVehicle=player.body==BodyContext::Vehicle;
  const float rawPhysicalY=constrainedTracking(player.body)&&!trackedCover&&!heightOnlyVehicle?0.f:std::clamp(head.position.y-rig.headZero.y,-1.4f,.8f);
  const float physicalY=boundedHeadHeightOffset(rawPhysicalY);
  const bool nativePosture=retainNativePosture(player);
  const bool freeCrouch=freeCoverCrouchOwned(player);
  if(!freeCrouch)rig.crouchEye={};
  const bool uprightGround=stealthGroundMove(player)||(freeCrouch&&s.stableUpperBody&&s.armIK);
  float nativeDepth=hasJoint&&rig.heightKnown&&nativePosture?std::clamp(rig.standingJointHeight-(joint.y-root.y),0.f,1.1f):0.f;
  const bool ground=crouchState||rig.walking;
  unsigned posture=0;
  // Native PeekAround is a preparatory lean, not a new camera height. Keep
  // the settled cover eye while that animation prepares the corner action;
  // actor translation and a real side/corner change continue to carry it.
  if(inCover)posture=16u+cover.side+8u*(coverGroup==6?1u:coverGroup);
  else if(ground&&nativePosture)posture=freeCrouch?7:uprightGround?6:5;
  if(posture){
   if(rig.groundPosture!=posture){
    // Keep a continuous eye position across side/aim changes, but settle a
    // fresh posture. Do not lock an entering/corner/vault transition.
    if(inCover){rig.postureEye.locked=false;rig.postureEye.settleAt=0;rig.postureEye.sum={};rig.postureEye.weight=0;}
    else rig.postureEye={};
    rig.groundPosture=posture;
   }
   const float standing=rig.heightKnown?rig.standingJointHeight:characterHeight;
   float measured=hasJoint?std::clamp(standing-(joint.y-root.y),0.f,1.1f):
    ((inCover&&cover.low)||crouchState?.65f:nativeDepth);
   bool measuredValid=hasJoint;
   if(uprightGround){
    // Match the upright visual upper branch above its retained LOW pelvis.
    // Lowering by the bent head would put the eye inside the now-upright chest.
    float rootHeight{};Vec3 rootWorld{};
    // Owned crouch stores its visual correction in native-carrier locals.
    // Once evaluated, use the actual world height rather than interpreting
    // those locals in a possibly different actor rotation a second time.
    const bool worldHeight=freeCrouch&&cachedJointPosition(player,0,rootWorld);
    // The visual root already contains the shared stair-floor correction.
    // It is motion of the floor, not a deeper/shallower crouch posture.
    if(worldHeight)rootHeight=rootWorld.y-root.y-groundFloorOffset.y;
    measuredValid=rig.referenceRootHeight>.1f&&(worldHeight||evaluatedRootHeight(player,rootHeight))&&
     std::isfinite(rootHeight)&&rootHeight>.1f&&rootHeight<2.5f;
    if(measuredValid)measured=std::clamp(rig.referenceRootHeight-rootHeight,0.f,1.1f);
   }
   uint64_t attachment{};const bool hasFrame=readField(player.player+0x108,attachment);
   const bool wasLocked=rig.postureEye.locked;
   const auto target=inCover?circlevr::rotate(circlevr::conjugate(body),joint-root):Vec3{0,measured,0};
   rig.postureEye.update(target,measuredValid&&hasFrame&&(!inCover||player.rootRotationValid),
    !inCover||coverGroup!=0,attachment,rig.skeleton,now);
   nativeDepth=rig.postureEye.initialized?(inCover?
    std::clamp(standing-circlevr::rotate(body,rig.postureEye.position).y,0.f,1.1f):rig.postureEye.position.y):measured;
   if(!wasLocked&&rig.postureEye.locked)
    logf("ALPHA ground posture locked mode=%u depth=%.3f local=(%.3f %.3f %.3f) cover=%d; full cover head offset, actor translation retained",posture,nativeDepth,
     rig.postureEye.position.x,rig.postureEye.position.y,rig.postureEye.position.z,inCover);
  }else{rig.groundPosture=0;rig.postureEye={};}
  if(ground||inCover){
   rig.upperFrame={posture&&player.rootRotationValid?body:yaw(viewYaw),root};
   rig.upperFrameValid=freeCrouch||!posture||rig.postureEye.locked;
   rig.upperPostureEpoch=posture&&(!freeCrouch||rig.postureEye.locked)?rig.postureEye.settleAt:0;
  }
  // Physical and animated crouching describe one lowered head, never two.
  // A physical crouch must not add the game's full animation drop to the
  // user's real head displacement. Button crouching keeps the native drop.
  // Consume the COMMITTED view depth shared with the stabilized chest and
  // arms. The foot solver's per-step pelvis depth is deliberately separate.
  if(freeCrouch&&rig.crouchEye.at&&now>=rig.crouchEye.at&&now-rig.crouchEye.at<=100)
   nativeDepth=rig.crouchEye.depth;
  const bool ceilingBlocked=freeCoverCrouchBlocked(player);
  nativeDepth=rig.ceilingEye.update(ceilingBlocked,crouchState,nativeDepth);
  const auto crouchHeight=crouchViewHeight(characterHeight,rawPhysicalY*s.scale,nativeDepth,
   !freeCrouch||freeCoverButtonCrouch(player),ceilingBlocked,.25f*s.scale,s.scale);
  float height=crouchHeight.height;
  physicalYContribution=crouchHeight.physical;
  crouchCarrier=freeCrouch;crouchBase=crouchHeight.base;
  // A standing roomscale actor turns under the physical head. A horizontal
  // offset tied only to artificial yaw leaves the eye behind the torso after
  // a physical half-turn. Center this anchor on the native ground/root pivot.
  const bool centeredRoomscale=s.roomscale&&!alphaFlatTestEnabled()&&(rig.walking||player.body==BodyContext::Melee)&&
   (!nativePosture||stealthGroundMove(player)||freeCrouch)&&!mantleHandoff;
  anchor=(centeredRoomscale||player.body==BodyContext::MountedWeapon||player.body==BodyContext::Vehicle)?root:root+circlevr::rotate(yaw(rig.baseYaw+rig.turn.artificialYaw),{0,0,s.avatarEyeForward});
  // Shared with this animation's body and hands. Only floor-local stair
  // height is eased; moving platforms, jumps and physical head height are live.
  anchor=anchor+groundFloorOffset;
  anchor.y+=std::max(.25f*s.scale,height);
  if(inCover&&rig.postureEye.initialized&&player.rootRotationValid){
   // Cover head X/Z can be half a metre away from the generic root anchor.
   // Use the complete settled head position in the same carrier as the upper
   // body. No extra standing forward offset, no animated head pitch/roll.
   anchor=root+circlevr::rotate(body,rig.postureEye.position);
   // Cover's settled neck remains the anchor. Physical crouch/tiptoe is an
   // additive offset in BOTH directions, not swallowed by native crouch depth.
   physicalYContribution=trackedCover?physicalY*s.scale:
    std::max(0.f,physicalY)*s.scale+std::min(0.f,nativeDepth+std::min(0.f,physicalY)*s.scale);
   anchor.y+=.065f*s.scale+physicalYContribution;
  }
  if(trackedCover){
   static uint64_t nextCoverHeight{};if(now>=nextCoverHeight){nextCoverHeight=now+2000;
    logf("ALPHA cover eye nativeDepth=%.3f reference=%.3f physicalY=%.3f height=%.3f low=%d; settled neck + additive physical Y, body motor suspended",nativeDepth,characterHeight,physicalY,anchor.y-root.y,inCover&&cover.low);
   }
  }
  // A slide follows its lowered head translation, never the authored
  // third-person orbit or the head's animated pitch/roll. No standing offset.
  if(player.body==BodyContext::Sliding&&hasJoint){
   anchor=joint;anchor.y+=(.065f+physicalY)*s.scale;
  }
  if(genericView){
   const bool localEye=pushing||player.body==BodyContext::MountedWeapon||
    (player.body==BodyContext::Vehicle&&player.rootRotationValid);
   if(strcmp(rig.genericState,player.state)||rig.genericEyeLocal!=localEye){
    // Never reinterpret a cached local offset as world-space (or vice versa)
    // if the actor's rotation becomes temporarily unavailable.
    memcpy(rig.genericState,player.state,sizeof(rig.genericState));rig.genericEyeKnown=false;rig.genericAt=0;rig.genericEyeLocal=localEye;
    logf("ALPHA generic first-person state=%s camera=%s cachedHead=%d; native motion/contacts, independent level view",player.state,scene.name,hasJoint);
   }
   if(hasJoint){
    // Filter only the head offset, never authoritative actor translation.
    // Reuse evaluated joints; no lazy animation calls, camera orbit or body
    // rotation is copied into the user's view. Missing joints retain the last
    // offset relative to this actor, or use the ordinary root-height fallback.
    // During cart/vehicle steering, smooth animation in the body's local
    // frame. Smoothing a world-space offset trails behind the actual turn.
    const Vec3 target=localEye?circlevr::rotate(circlevr::conjugate(body),joint-root):joint-root+Vec3{0,.065f*s.scale,0};
    const float dt=rig.genericAt&&now>=rig.genericAt?std::min(float(now-rig.genericAt)*.001f,.05f):0;
    const bool driverSeat=localEye&&!strcmp(player.state,".?AVDrive@Player@@");
    const bool reset=!rig.genericEyeKnown||rig.genericSkeleton!=rig.skeleton||(!driverSeat&&circlevr::length(target-rig.genericEye)>.75f*s.scale);
    // A fixed gun has native contact animations even at rest. Keep its eye
    // offset in the body frame; those animations must not move the VR world.
    // Actual actor translation/yaw below and physical HMD look remain live.
    if(reset)rig.genericEye=target;
    else if(!driverSeat&&player.body!=BodyContext::MountedWeapon)
     rig.genericEye=rig.genericEye+(target-rig.genericEye)*(1.f-std::exp(-dt/.04f));
    rig.genericEyeKnown=true;rig.genericSkeleton=rig.skeleton;
   }
   if(rig.genericEyeKnown){anchor=root+(localEye?circlevr::rotate(body,rig.genericEye):rig.genericEye);anchor.y+=(physicalY+(localEye?.065f:0.f))*s.scale;}
   rig.genericAt=now;
  }else{rig.genericState[0]=0;rig.genericEyeKnown=false;rig.genericAt=0;}
  const bool hanging=hangingCameraState(player.state);
  const bool traversalAnchor=player.body==BodyContext::Climbing||player.body==BodyContext::Rope||airborne||hanging||mantleHandoff;
  if(traversalAnchor){
   if(bodyHeadingValid)rig.traversalEyeYaw=bodyYaw;
   const auto basis=yaw(rig.traversalEyeYaw);
   const auto local=circlevr::rotate(circlevr::conjugate(basis),joint-root);
   uint64_t attachment{};const bool validFrame=readField(player.player+0x108,attachment);
   const bool wasLocked=rig.traversalEye.locked;
   ClimbContactSample contact{};float magnitude{};
   const bool contactValid=readClimbContact(player,contact);
   // Native reversals continue after the stick is released. A zero axis is
   // not idle while the body/camera is still turning; do not lock its old
   // contact-relative eye partway through that animation.
   const bool idle=!attachedTurning&&readField(player.player+gameRva(0x37bc,0x3a1c),magnitude)&&std::isfinite(magnitude)&&magnitude<.001f;
   // Edge is also the state of animated ledge transfers. Its contact pair
   // changes to the destination mid-flight while native input can be zero.
   // Only evaluated wrists at the actual contacts may re-arm the idle lock.
   Vec3 wrists[2]{};const Vec3 contactPosition{contact.position[0],contact.position[1],contact.position[2]};
   const bool wristsValid=contactValid&&cachedJointPosition(player,rig.wristIndex[0],wrists[0])&&cachedJointPosition(player,rig.wristIndex[1],wrists[1]);
   const float reach=.28f+contact.halfSpan;
   const bool handsAttached=wristsValid&&circlevr::length(wrists[0]-contactPosition)<reach&&circlevr::length(wrists[1]-contactPosition)<reach;
   // Edge also contains takeoff/flight/catch. Releasing only the ROOT lock
   // left its old local eye height frozen up to59cm below the current head.
   // Use the same physical wrist evidence for both locks. Missing contact
   // samples cannot invent flight or destroy the accepted rope/idle anchor.
   if(strcmp(player.state,".?AVEdge@Player@@")&&strcmp(player.state,".?AVOverHeadSwing@Player@@"))rig.traversalContactEye=false;
   else if(wristsValid)rig.traversalContactEye=true;
   // A transient missing wrist cache retains the last hold decision; it must
   // not switch camera policy or shorten the catch-settling window for a frame.
   const bool holdEye=!ropeNeck&&hanging&&(!rig.traversalContactEye||(wristsValid?handsAttached&&idle:rig.traversalEye.hanging));
   rig.traversalEye.update(local,hasJoint&&validFrame,holdEye,
     attachment,rig.skeleton,now,movingAction||rig.traversalContactEye,rig.traversalContactEye?1200:500);
   traversalRecovery=rig.traversalContactEye&&!rig.traversalEye.locked;
   if(rig.traversalEye.initialized){
    const bool holdContact=rig.traversalGrip.update(!ropeNeck&&handsAttached&&rig.traversalEye.locked,idle,now);
    const bool wasContactLocked=rig.traversalContact.locked;
    const auto stableRoot=rig.traversalContact.update(root,
      {contact.position[0],contact.position[1],contact.position[2]},
      {contact.rotation[0],contact.rotation[1],contact.rotation[2],contact.rotation[3]},
      holdContact,contact.attachment,now);
    auto headOffset=circlevr::rotate(basis,rig.traversalEye.position);
    // Center the settled hanging view above its stable body/contact origin.
    // Native body reversals cannot sweep a forward eye offset behind the neck.
    // Flight/pull-up retain their actual head translation, never freeze root.
    // A rope's changing X/Z and height are real neck travel, including body
    // pitch and animated swing posture. Removing X/Z left the eye behind the
    // neck by up to1 unit in the captured swing. Rotation stays world-up above.
    if(hanging&&!traversalRecovery&&!ropeNeck){headOffset.x=0;headOffset.z=0;}
    anchor=stableRoot+headOffset;
    anchor.y+=physicalY*s.scale; // shared8cm clearance is applied below once
    if(wasContactLocked!=rig.traversalContact.locked)
     logf("ALPHA traversal contact %s state=%s valid=%d input=%.3f wrists=%d attached=%d; settled physical hand contact only",rig.traversalContact.locked?"held":"released",player.state,contactValid,magnitude,wristsValid,handsAttached);
    static uint64_t contactReport{};
    if(rig.traversalContact.locked&&now-contactReport>=2000){contactReport=now;
     const auto delta=stableRoot-root;
     logf("ALPHA traversal contact anchor=(%.4f %.4f %.4f) rootCorrection=(%.4f %.4f %.4f)",anchor.x,anchor.y,anchor.z,delta.x,delta.y,delta.z);
    }
   }
   if(wasLocked!=rig.traversalEye.locked)
    logf("ALPHA traversal eye %s state=%s offset=(%.3f %.3f %.3f); actor translation immediate, animated head offset stabilized",rig.traversalEye.locked?"settled":"released",player.state,rig.traversalEye.position.x,rig.traversalEye.position.y,rig.traversalEye.position.z);
  }else{rig.traversalEye={};rig.traversalContact={};rig.traversalGrip={};rig.traversalContactEye=false;}
  if(player.body==BodyContext::Vehicle){
   // No physical motor or visual roomscale residual while attached. Entering
   // and leaving constrainedTracking rebases without replaying ignored steps.
   rig.follow={};rig.view={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;
  }else{
   // Same Circle tracking-space origin is consumed by command feedback.
   if(!rig.view.tick){rig.view.update(rig.owner,rig.generation,v(head.position),v(root),rig.frame,rig.referenceYaw,true,now);rig.follow.reset(rig.owner,v(root),v(head.position));}
   anchor=anchor+roomscaleOffset(head.position);
   if(groundTrackingOrigin&&groundRoomscaleView())*groundTrackingOrigin=v(rig.view.trackingOrigin);
  }
 }else{
  if(player.body==BodyContext::Vehicle){
   // Explicit native/boat third-person view also ignores horizontal HMD
   // travel. Keep its authored camera origin and the same bounded height.
   anchor.y+=boundedHeadHeightOffset(head.position.y-rig.headZero.y)*s.scale;
   rig.follow={};rig.view={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;
  }else{
   auto p=rig.frame.trackingToWorld(v(head.position-rig.headZero),rig.referenceYaw);
   if(policy::length(p)>.35f*s.scale)p=p*(.35f*s.scale/policy::length(p));anchor=anchor+v(p);anchor.y+=(head.position.y-rig.headZero.y)*s.scale;
  }
 }
 // Shared neck clearance in every first-person posture (including swimming,
 // traversal and driving). World-up lift preserves horizontal roomscale
 // centering and never follows animated neck roll/pitch. Apply BEFORE cover
 // blending/carrier publication so cached hand and camera anchors contain it
 // exactly once; the native body/collision dimensions remain unchanged.
 if(bodyFirstPerson)anchor.y+=neckClearanceMetres*s.scale;
 // Ease only the discrete cover posture offset. Current root translation
 // and every HMD/roomscale sample remain immediate, including during the
 // blend. Cover's settled head offset already eases native lean/aim changes.
 if(nativeHands)rig.coverShift={};
 else if(blendCoverPosition&&bodyFirstPerson){
  rig.coverShift=priorCamera-anchor;
  const float length=circlevr::length(rig.coverShift),limit=.9f*s.scale;
  if(length>limit)rig.coverShift=rig.coverShift*(limit/length);
 }else rig.coverShift=rig.coverShift*std::exp(-coverDt/.08f);
 if(bodyFirstPerson)anchor=anchor+rig.coverShift;else rig.coverShift={};
 // Blend policy changes before publishing the shared arm/camera carrier.
 // Native trajectory remains immediate; hands consume the same staged anchor.
 if(bodyFirstPerson&&nativeHands){
  // Never blend entry behind the head. Save the exact attached eye so only
  // the return to ordinary walking gets the existing short transition ease.
  rig.actionView={};anchor=rig.actionView.update(anchor,root,true,now);
 }else if(bodyFirstPerson){
  const bool carry=player.body==BodyContext::Climbing||player.body==BodyContext::Rope||ledgeJump||mantleHandoff;
  anchor=rig.actionView.update(anchor,root,movingAction||traversalRecovery,now,yaw(rig.traversalEyeYaw),carry);
 }
 else rig.actionView={};
 // Publish the next body-relative cover anchor, then render the SAME carrier
 // used by this animation's arm solve. The old path changed the head offset
 // after IK on side/exit transitions. Only this native posture offset is
 // staged; authoritative root motion and current physical head lean are live.
 const bool platformCarrier=rig.walking&&player.parent.valid;
 const bool coverCarrier=bodyFirstPerson&&!nativeHands&&!alphaFlatTestEnabled()&&s.armIK&&
  (player.body==BodyContext::Cover||coverTransition||circlevr::length(rig.coverShift)>.001f||platformCarrier||freeCoverCrouchOwned(player));
 rig.coverCarrier.pending=coverCarrier;
 rig.cameraFloorOffset=groundFloorOffset;
 if(coverCarrier){
  rig.coverCarrier.nextOffset=anchor-root;
  rig.coverCarrier.nextFloor=groundFloorOffset;
  if(rig.coverCarrier.ready&&now>=rig.coverCarrier.at&&now-rig.coverCarrier.at<=100){
   // A new crouch posture changes the neutral eye height. Carry that base
   // once, plus its bounded HMD residual, using the same values as committed
   // IK. Raw physical lowering must not be added again after this limit.
   const float baseDelta=crouchCarrier&&rig.coverCarrier.crouch?crouchBase-rig.coverCarrier.crouchBase:0.f;
   const auto shared=rig.coverCarrier.anchor+(root-rig.coverCarrier.root)+roomscaleOffset(head.position)-roomscaleOffset(rig.coverCarrier.head)+Vec3{0,physicalYContribution-rig.coverCarrier.physicalY+baseDelta,0};
   static uint64_t next{};if(now>=next){next=now+2000;
    logf("ALPHA cover/platform shared carrier body=%s platform=%d posturePhaseDelta=%.5f ageMs=%llu; same arm/camera anchor, live root and HMD",bodyContextName(player.body),platformCarrier,circlevr::length(anchor-shared),now-rig.coverCarrier.at);
   }
   anchor=shared;
   rig.cameraFloorOffset=rig.coverCarrier.floor;
  }
 }
 rig.physicalY=physicalYContribution;
 rig.crouchBase=crouchBase;
 // Bound the shared carrier before both wrist and view consumers see it.
 // Use the live skeleton for moving contacts, including wading and catches.
 // The calibrated crouch carrier follows the pelvis and the moving parent.
 // Clamping it to a bent neck or a previous platform frame moves both eyes.
 if(s.gestureTraversal&&bodyFirstPerson&&!nativeHands&&!crouchCarrier&&!platformCarrier){
  auto& transition=rig.communityHead;
  const std::string_view state(player.state);
  const bool airborne=state==".?AVJump@Player@@"||state==".?AVFall@Player@@";
  if(airborne)transition.airborne=now;
  const bool ground=state==".?AVMove@Player@@"||state==".?AVGunMove@Player@@";
  if(!ground)transition.stood=0;
  else if(transition.low)transition.stood=now;
  transition.low=crouchState;
  const bool rising=transition.stood&&now-transition.stood<380;
  const bool water=player.body==BodyContext::Swimming||
   (ground&&!strcmp(player.moveMode,".?AVPlayerMoveModeWadeInWater@@"));
  const bool caught=state==".?AVEdge@Player@@"&&transition.airborne&&now-transition.airborne<=400;
  if(water||crouchState||rising||airborne||caught||state==".?AVEdgeClimbUp@Player@@"||state==".?AVOverHeadSwing@Player@@"){
   Vec3 joint{};
   if(jointPosition(player,joint)){
    const auto eye=joint+Vec3{0,neckClearanceMetres*s.scale,0};
    const auto delta=anchor-eye;
    const auto distance=circlevr::length(delta);
    const auto limit=(crouchState||rising?.16f:water?.095f:.085f)*s.scale;
    if(std::isfinite(distance)&&distance>limit&&distance<2.f*s.scale){
     const float t=rising?float(now-transition.stood)/380.f:0.f;
     anchor=eye+delta*std::lerp(limit/distance,1.f,t*t*(3.f-2.f*t));
    }
   }
  }
 }else rig.communityHead={};
 rig.cameraPosition=anchor;
 // Apply the world-up view offset after saving the unraised carrier. A
 // dismount, cover blend or subsequent camera commit cannot inherit it.
 anchor.y+=mountedEyeLift(lostLegacy()&&bodyFirstPerson&&!alphaFlatTestEnabled()&&!cinemaGame(),player.body,s.scale);
 if(nativeHands){
  static uint64_t next{};static unsigned reports{};
  if(reports<80&&now>=next){next=now+500;++reports;Vec3 headJoint{};const bool cached=jointPosition(player,headJoint);
   logf("ALPHA native hand camera head=%d state=%s root=(%.4f %.4f %.4f) joint=(%.4f %.4f %.4f) eye=(%.4f %.4f %.4f) residual=%.6f; no free-movement offset",
    cached,player.state,root.x,root.y,root.z,headJoint.x,headJoint.y,headJoint.z,anchor.x,anchor.y,anchor.z,
    cached?circlevr::length(anchor-headJoint-Vec3{0,neckClearanceMetres*s.scale,0}):-1.f);
  }
 }
 static unsigned ropeNeckReports{};static uint64_t nextRopeNeckReport{};
 Vec3 ropeHead{};
 if(bodyFirstPerson&&ropeNeck&&ropeNeckReports<64&&now>=nextRopeNeckReport&&jointPosition(player,ropeHead)){
  ++ropeNeckReports;nextRopeNeckReport=now+250;
  const auto residual=anchor-ropeHead-Vec3{0,neckClearanceMetres*s.scale,0}-rig.actionView.correction-rig.coverShift;
  logf("ALPHA rope neck n=%u state=%s head=(%.4f %.4f %.4f) view=(%.4f %.4f %.4f) residual=%.6f blend=%.5f; evaluated neck, level view, no centered hanging lock",
   ropeNeckReports,player.state,ropeHead.x,ropeHead.y,ropeHead.z,anchor.x,anchor.y,anchor.z,circlevr::length(residual),circlevr::length(rig.actionView.correction));
 }
 // Bounded live evidence at the actual first-person commit (the authored
 // CameraControl pose is third person and cannot diagnose this trajectory).
 static unsigned actionReports{};static uint64_t nextActionReport{};
 if((movingAction||traversalRecovery)&&actionReports<120&&now>=nextActionReport){
  nextActionReport=now+80;++actionReports;Vec3 currentHead{};const bool cachedHead=jointPosition(player,currentHead);
  logf("ALPHA action camera n=%u state=%s root=(%.4f %.4f %.4f) headValid=%d head=(%.4f %.4f %.4f) view=(%.4f %.4f %.4f) policyBlend=(%.4f %.4f %.4f); translation immediate, level look",
   actionReports,player.state,root.x,root.y,root.z,cachedHead,currentHead.x,currentHead.y,currentHead.z,anchor.x,anchor.y,anchor.z,
   rig.actionView.correction.x,rig.actionView.correction.y,rig.actionView.correction.z);
 }
 auditArmTurn();
 pose[0]=anchor.x;pose[1]=anchor.y;pose[2]=anchor.z;
 pose[4]=rig.cameraRotation.x;pose[5]=rig.cameraRotation.y;pose[6]=rig.cameraRotation.z;pose[7]=rig.cameraRotation.w;
 if(rollTransition)logf("ALPHA roll camera %s firstPerson=%d body=%s root=(%.3f %.3f %.3f) eyeHeight=%.3f heading=%.2f; look origin retained, native roll motion preserved",player.body==BodyContext::Evade?"enter":"exit",bodyFirstPerson,bodyContextName(player.body),root.x,root.y,root.z,anchor.y-root.y,heading(rig.cameraRotation));
 if(slideTransition)logf("ALPHA slide camera %s firstPerson=%d bodyHeading=%.2f viewHeading=%.2f eyeHeight=%.3f; native slide motion, level traversal yaw easing",player.body==BodyContext::Sliding?"enter":"exit",bodyFirstPerson,bodyYaw,heading(rig.cameraRotation),anchor.y-root.y);
 if(ledgeJumpTransition)logf("ALPHA ledge jump camera %s firstPerson=%d camera=%s bodyHeading=%.2f viewHeading=%.2f eyeHeight=%.3f; head translation and level traversal yaw",ledgeJump?"enter":"exit",bodyFirstPerson,scene.name,bodyYaw,heading(rig.cameraRotation),anchor.y-root.y);
 static uint64_t logged{};if(now-logged>5000){logged=now;logf("ALPHA-R001 rig body=%s firstPerson=%d camera=(%.3f %.3f %.3f) roomscaleAccepted=(%.3f %.3f) postureHeightValid=%d",bodyContextName(player.body),bodyFirstPerson||boatFirst,anchor.x,anchor.y,anchor.z,rig.follow.accepted.x,rig.follow.accepted.z,rig.heightKnown);}
 return true;
}
void firstPersonMovement(const hands::Snapshot& sample,XINPUT_GAMEPAD& pad,bool manualNative,const NativePlayerSample* currentPlayer,std::optional<NativeHandMode> polledHandMode){
 std::lock_guard lock(rigMutex);if(!fresh())return;const auto& s=alphaSettings();
 const auto handMode=polledHandMode?*polledHandMode:currentPlayer?nativeHandMode(*currentPlayer):rig.handMode;
 if(handMode==NativeHandMode::Reach){
  // Preserve LT, interaction/cancel buttons and free HMD orientation. Neither
  // stick may move the actor or orbit the attached view during native reach.
  pad.sThumbLX=pad.sThumbLY=pad.sThumbRX=pad.sThumbRY=0;
  rig.follow={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;
  rig.turn.suspend();rig.nativeHandTurnRelease=true;return;
 }
 if(rig.nativeHandTurnRelease){
  if(std::hypot(float(pad.sThumbRX),float(pad.sThumbRY))<.25f*32767.f)rig.nativeHandTurnRelease=false;
  else pad.sThumbRX=pad.sThumbRY=0; // no delayed snap on leaving the action
 }
 // Use this input poll's owned state, not yesterday's camera classification.
 // The first PushPull poll must not consume steering as a VR snap turn.
 const bool pushPull=currentPlayer?(currentPlayer->handle==rig.owner&&currentPlayer->generation==rig.generation&&currentPlayer->body==BodyContext::PushPull):rig.body==BodyContext::PushPull;
 const bool mounted=s.firstPerson&&!alphaFlatTestEnabled()&&(currentPlayer?currentPlayer->body==BodyContext::MountedWeapon:rig.body==BodyContext::MountedWeapon);
 mountedInput(mounted);
 if(rig.turret.release){
  // A stick still held to steer the gun must not become a free-view snap or
  // smooth turn on dismount. Require neutral once, then ordinary look resumes.
  if(std::hypot(float(pad.sThumbRX),float(pad.sThumbRY))<.25f*32767.f)rig.turret.release=false;
  else pad.sThumbRX=pad.sThumbRY=0;
 }
 const auto& off=sample.hands[0];
 const Quat offQ{off.aim.orientation.x,off.aim.orientation.y,off.aim.orientation.z,off.aim.orientation.w};
 const float norm=offQ.x*offQ.x+offQ.y*offQ.y+offQ.z*offQ.z+offQ.w*offQ.w;
 rig.offhandTracked=sample.focused&&off.aimTracked&&std::isfinite(norm)&&norm>.9f&&norm<1.1f;
 rig.offhandAt=sample.tick;rig.offhandForward=rig.offhandTracked?circlevr::rotate(offQ,{0,0,-1}):Vec3{};
 if(sample.sequence!=rig.inputSequence||sample.session!=rig.inputSession){
  rig.inputSequence=sample.sequence;rig.inputSession=sample.session;
  if(!(rig.boat&&!rig.boatFirst)){
   // Circle uses its microsecond clock for smooth turning. GetTickCount64
   // controller freshness stamps can advance in ~15.6ms chunks on Windows.
   const auto micros=uint64_t(performanceMs(performanceTick())*1000.0);
   if(mounted)rig.turret.command={sample.focused?pad.sThumbRX/32767.f:0.f,sample.tick,sample.session};
   else{
    const float before=rig.turn.artificialYaw;
    rig.turn.turnMicros(pushPull?0.f:pad.sThumbRX/32767.f,micros,rig.turnSettings,true);
    turnViewAnchor(policy::wrap(rig.turn.artificialYaw-before));updateFrame();
   }
  }
 }
 if(pushPull){
  // Native Player PushPull consumes BOTH stick world vectors. RX drives its
  // yaw request, not a second camera turn. Vertical look is HMD-only here.
  pad.sThumbRY=0;rig.follow={};return;
 }
 if(rig.body==BodyContext::Vehicle){
  if(!(rig.boat&&!rig.boatFirst))pad.sThumbRX=pad.sThumbRY=0;
  rig.follow={};return; // steering/throttle never use the head-relative walk mapper
 }
 pad.sThumbRX=pad.sThumbRY=0;
 if(handMode==NativeHandMode::Ladder){
  // Pass the analog left stick to the authored sequence in its own frame.
  // Head direction and the automatic catch turn must not rotate that stick.
  rig.follow={};rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;return;
 }
 if(mounted){
  // RX changes a separate turret target, never the camera's artificial yaw.
  // Neither stick drives walking or the native third-person orbit.
  pad.sThumbLX=pad.sThumbLY=0;rig.follow={};rig.view={};
  rig.roomscaleSubmitted=false;rig.roomscaleInputAt=0;return;
 }
 // R083 capture: authored orbit -153.65 degrees, actual joypad view +136.9.
 // Rotating the raw stick against that orbit in flight changed a held world
 // heading from 149.7 to 80.3 degrees. The native input hook now owns the ONE
 // conversion, including takeoff/landing before their first camera update.
 if((currentPlayer&&flightInputOwner(*currentPlayer))||
    (!currentPlayer&&nativeWalkReady&&s.firstPerson&&!alphaFlatTestEnabled()&&rig.airborne)){
  rig.follow={};return;
 }
 // Rope axes describe native climb/swing constraints, not free ground motion.
 // Keep analog left-stick axes/buttons/triggers intact in that action frame;
 // artificial right-stick look remains independent and level.
 if(rig.mantle.active()||(rig.body==BodyContext::GenericGameplay&&!rig.walking)||rig.body==BodyContext::Dead||rig.body==BodyContext::Rope||rig.body==BodyContext::Climbing||rig.body==BodyContext::Swimming||(nativeWalkReady&&rig.body==BodyContext::Cover)){rig.follow={};return;}
 const float x=pad.sThumbLX/32767.f,y=pad.sThumbLY/32767.f;
 // Ordinary walking now supplies its level HMD basis at NdPlayerJoypad's
 // world-vector calculation. Keep raw axes there: rotating them here too
 // would apply the head/stick turn twice. Constrained contexts keep their
 // previous native-camera input route until their own adapters are validated.
 auto motionFrame=frame(movementYaw());
 const bool nativeWalking=nativeWalkReady&&rig.walking&&!alphaFlatTestEnabled();
 const auto& inputFrame=nativeWalking?motionFrame:rig.nativeFrame;
 auto world=motionFrame.right*x+motionFrame.forward*y;
 float outX=nativeWalking?x:policy::dot(world,inputFrame.right),outY=nativeWalking?y:policy::dot(world,inputFrame.forward);
 // Roomscale now enters the owned native float2 after input merge/deadzones.
 // An XInput poll must not consume/reset collision feedback or issue a second
 // command against yesterday's cached root. Physical stick input is unchanged.
 if(!manualNative){pad.sThumbLX=SHORT(std::clamp(outX,-1.f,1.f)*32767);pad.sThumbLY=SHORT(std::clamp(outY,-1.f,1.f)*32767);}
}
namespace {
struct ManualTraversal {
 FreeHandClimbGesture gesture;
 NativeInputIdentity owner{};
 uint64_t session{},bindings{},attachment{},tick{};
 bool engaged{};
 struct Transfer {
  unsigned hand{2};
  Vec3 origin{};
  uint64_t start{},arrival{};
  bool flew{};
 } transfer;
};
ManualTraversal manual;
}
void resetManualClimb(){
 std::lock_guard lock(rigMutex);manual={};
}
bool firstPersonManualClimb(const NativePlayerSample& player,const hands::Snapshot& input,
 const std::array<bool,2>& held,XINPUT_GAMEPAD& pad){
 if(!alphaSettings().gestureTraversal)return false;
 std::lock_guard lock(rigMutex);
 const auto now=GetTickCount64();
 const auto id=playerInputIdentity(player,recenterSerial.load());
 if(!nativeClimbReady||!fresh()||!id.actor.matches(rig.owner,rig.generation)||!player.rootValid||
    !input.focused||!input.headTracked||!input.hands[0].tracked||!input.hands[1].tracked||
    !input.session||!input.tick||now<input.tick||now-input.tick>100||
    std::hypot(float(pad.sThumbLX),float(pad.sThumbLY))>7000.f){
  manual={};return false;
 }
 if(manual.owner!=id||manual.session!=input.session||manual.bindings!=input.bindingsEpoch||
    input.tick<manual.tick||input.tick-manual.tick>100){
  manual={};manual.owner=id;manual.session=input.session;manual.bindings=input.bindingsEpoch;
 }
 manual.tick=input.tick;
 auto& gesture=manual.gesture;auto& transfer=manual.transfer;
 if(transfer.hand<2&&now-transfer.start>2300)transfer={};
 if(airborneCameraState(player.state)&&transfer.hand<2){
  transfer.flew=true;gesture.clear();return false;
 }
 ClimbContactSample edge{};
 if(!rig.edgeInput||strcmp(player.state,".?AVEdge@Player@@")||!readClimbContact(player,edge)){
  manual={};return false;
 }
 const bool changed=manual.attachment!=edge.attachment;
 if(changed)gesture.clear();
 manual.attachment=edge.attachment;
 const Quat orientation{edge.rotation[0],edge.rotation[1],edge.rotation[2],edge.rotation[3]};
 const Vec3 center{edge.position[0],edge.position[1],edge.position[2]};
 const auto contactRight=circlevr::rotate(orientation,{-1,0,0});
 const Vec3 first=center-contactRight*edge.halfSpan;
 const Vec3 second=center+contactRight*edge.halfSpan;
 const auto line=second-first;
 const float lineLength=circlevr::length(line);
 const auto nativeRight=circlevr::rotate(orientation,{-1,0,0});
 const float flatRight=std::hypot(nativeRight.x,nativeRight.z);
 if(!finite(line)||!std::isfinite(flatRight)||flatRight<.1f){gesture.clear();return false;}
 const Vec3 wallRight{nativeRight.x/flatRight,0,nativeRight.z/flatRight};
 const auto viewBasis=yaw(rig.baseYaw+rig.turn.artificialYaw-rig.referenceYaw);
 std::array<ManualClimbHand,2> hands{};
 for(unsigned i=0;i<hands.size();++i){
  const auto& hand=input.hands[i];Pose world{};
  if(!handPose(hand,false,world)){manual={};return false;}
  const auto& grip=hand.grip.position;
  const auto position=circlevr::rotate(viewBasis,{-grip.x,grip.y,-grip.z});
  const auto relative=world.position-first;
  const float along=lineLength>.01f?std::clamp((relative.x*line.x+relative.y*line.y+relative.z*line.z)/(lineLength*lineLength),0.f,1.f):0.f;
  const auto contactDelta=relative-line*along;
  const bool index=hand.profile==thief::hands::Profile::Index;
  const float squeeze=index?hand.squeezeForce:hand.squeeze;
  if(!std::isfinite(squeeze)){manual={};return false;}
  hands[i]={position.x*wallRight.x+position.y*wallRight.y+position.z*wallRight.z,position.y,true,
   held[i],circlevr::length(contactDelta)<=.37f*alphaSettings().scale};
 }
 const auto gaze=circlevr::rotate(rig.cameraRotation,{0,0,1});
 const auto wallForward=circlevr::rotate(orientation,{0,0,1});
 const bool topIntent=gaze.y>.90f||(gaze.y>-.21f&&gaze.x*wallForward.x+gaze.z*wallForward.z>.20f);
 const auto pick=readPickContext(player,PickPhase::Traversal,reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),
  [](uintptr_t address,auto& value){return readField(address,value);},lostLegacy());
 // Until the first intentional grip, preserve native catches and button control.
 if(held[0]||held[1])manual.engaged=true;
 if(!manual.engaged)return false;
 if(transfer.hand<2){
  if(!transfer.arrival&&(transfer.flew||changed||circlevr::length(center-transfer.origin)>.30f))
   transfer.arrival=now;
  if(transfer.arrival){
   const auto& arriving=hands[transfer.hand];
   if((arriving.squeeze&&arriving.reachable)||now-transfer.arrival>=620){
    transfer={};gesture.clear();
   }else{
    if(!held[0]&&!held[1]&&!pick.planted&&now-transfer.arrival>=420)pad.wButtons|=XINPUT_GAMEPAD_B;
    return true;
   }
  }
 }
 const auto cmd=gesture.update(hands,input.tick,topIntent,pick.planted>0);
 if(cmd.launch&&gesture.leadingHand()<2&&transfer.hand==2)
  transfer={gesture.leadingHand(),center,now};
 pad.sThumbLX=SHORT(cmd.x*32767.f);pad.sThumbLY=SHORT(cmd.y*32767.f);
 if(cmd.launch)pad.wButtons|=XINPUT_GAMEPAD_A;
 if(cmd.drop&&!pick.planted)pad.wButtons|=XINPUT_GAMEPAD_B;
 return true;
}
bool firstPersonHand(unsigned hand,bool aim,Pose& result){
 if(hand>1)return false;auto sample=hands::visualLatest();if(!sample.focused||!sample.tick||GetTickCount64()-sample.tick>150)return false;
 std::lock_guard lock(rigMutex);if(!fresh()||rig.ledgeJump||!rig.weaponHands)return false;
 return handPose(sample.hands[hand],aim,result);
}
bool firstPersonTurretPose(const NativePlayerSample& player,NativeObjectIdentity turret,
 const Pose& nativeMuzzle,Pose& aim,float dt,float nativeYawRateRadians){
 const auto sample=hands::latest();const auto now=GetTickCount64();
 std::lock_guard lock(rigMutex);
 if(alphaFlatTestEnabled()||!alphaSettings().firstPerson||!fresh()||!turret.valid()||
    !playerIdentity(player).matches(rig.owner,rig.generation)||
    player.body!=BodyContext::MountedWeapon||rig.body!=BodyContext::MountedWeapon||!finite(nativeMuzzle.position))return false;
 const auto q=nativeMuzzle.orientation;const float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
 if(!std::isfinite(norm)||std::abs(norm-1.f)>.02f)return false;
 if(rig.turret.gun!=turret){
  // Keep a first input received before this mount's first aim update. A
  // different live turret must never inherit the previous gun's turn command.
  if(rig.turret.gun.valid())rig.turret.command={};
  rig.turret.gun=turret;
  rig.turret.pitch=std::asin(std::clamp(circlevr::rotate(q,{0,0,1}).y,-1.f,1.f));
 }
 // Freeze the last accepted pitch during controller sleep/loss. Never fall
 // back to a third-person reticle or feed physical HMD yaw into the gun.
 Pose hand;
 if(sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&handPose(sample.hands[1],true,hand))
  rig.turret.pitch=mountedControllerPitch(circlevr::rotate(hand.orientation,{0,0,1}).y,lostLegacy());
 // This local target supplies native SetTargetPos with controller pitch and
 // a bounded provisional heading. The rendered muzzle can lag the motor:
 // turret_control's motor hook MUST replace yaw from C5C immediately before
 // the native clamp. Never use this provisional heading to carry the view.
 const auto& cmd=rig.turret.command;
 const bool live=sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&
  cmd.tick&&cmd.session==sample.session&&now>=cmd.tick&&now-cmd.tick<=100;
 if(!live)rig.turret.command={};
 const float axis=live&&std::abs(cmd.axis)>.15f?
  std::copysign((std::min(std::abs(cmd.axis),1.f)-.15f)/.85f,cmd.axis):0.f;
 const float step=std::isfinite(dt)?std::clamp(dt,0.f,.05f):0.f;
 const float rate=std::isfinite(nativeYawRateRadians)?std::clamp(nativeYawRateRadians,0.f,360.f*policy::radians):0.f;
 const float lead=std::clamp(-axis*rate*step/policy::radians,-5.f,5.f);
 aim={circlevr::normalize(yaw(heading(q)+lead)*
       Quat::fromAxisAngle({1,0,0},-rig.turret.pitch)),nativeMuzzle.position};
 return true;
}
bool firstPersonTurretAxis(const NativePlayerSample& player,NativeObjectIdentity turret,float& axis){
 axis=0;const auto sample=hands::latest();const auto now=GetTickCount64();
 std::lock_guard lock(rigMutex);
 if(alphaFlatTestEnabled()||!alphaSettings().firstPerson||!fresh()||!turret.valid()||
    !playerIdentity(player).matches(rig.owner,rig.generation)||
    player.body!=BodyContext::MountedWeapon||rig.body!=BodyContext::MountedWeapon)return false;
 // Pose acquisition owns this identity. On an initial update before that
 // acquisition, hold the motor still rather than accept another mount's input.
 if(rig.turret.gun!=turret)return true;
 const auto& cmd=rig.turret.command;
 const bool live=sample.focused&&sample.tick&&now>=sample.tick&&now-sample.tick<=100&&
  cmd.tick&&cmd.session==sample.session&&now>=cmd.tick&&now-cmd.tick<=100;
 if(!live){rig.turret.command={};return true;}
 if(std::abs(cmd.axis)>.15f)axis=std::copysign((std::min(std::abs(cmd.axis),1.f)-.15f)/.85f,cmd.axis);
 return true;
}
bool firstPersonArmTargets(const NativePlayerSample& player,Pose (&poses)[2],bool (&tracked)[2],Pose* carriedHead){
 tracked[0]=tracked[1]=false;if(nativeHandOwnsPose(player))return false;const auto sample=hands::visualLatest();
 if(!sample.focused||!sample.tick||GetTickCount64()-sample.tick>150)return false;
 const bool driving=alphaSettings().gestureTraversal&&!strcmp(player.state,".?AVDrive@Player@@");
 if(driving){
  const auto frame=motionFrame(hands::latest(),GetTickCount64());
  if(!frame.driving||frame.stick||frame.owner!=playerInputIdentity(player,firstPersonRecenterSerial()))return false;
  std::lock_guard lock(rigMutex);
  if(!fresh()||!player.rootValid||rig.body!=BodyContext::Vehicle||!frame.owner.actor.matches(rig.owner,rig.generation))return false;
  for(unsigned h=0;h<2;++h)tracked[h]=!frame.onWheel[h]&&handPose(sample.hands[h],false,poses[h]);
  if(carriedHead)*carriedHead={rig.cameraRotation,rig.cameraPosition};
  return tracked[0]||tracked[1];
 }
 const bool armedLedge=alphaSettings().gestureTraversal&&ledgeWeaponContext(player.state);
 const unsigned firingHand=weaponHand(player.body);
 if(armedLedge&&(!controllerWeaponStartup(player).equipped()||
    controllerWeaponSlot(player,activeControllerWeapon(player))!=0))return false;
 std::lock_guard lock(rigMutex);
 if(!alphaSettings().firstPerson||!fresh()||rig.owner!=player.handle||rig.generation!=player.generation||!player.rootValid||
    rig.ledgeJump||rig.mantle.active()||(!armedLedge&&(!trackedFirstPersonArms(rig.body)||!trackedFirstPersonArms(player.body,player.state)))||(rig.boat&&!rig.boatFirst))return false;
 rebaseRoomscaleParent(player);
 settleRoomscale(player,rig.head,GetTickCount64());
 // Cover alignment must precede BOTH hands and camera, just like stick
 // yaw. Advancing it later in Camera::Commit rendered last-heading wrists
 // against a new-heading eye on every frame of a forced turn.
 if(rig.coverCarrier.pending)rig.cameraPosition=rig.root+rig.coverCarrier.nextOffset;
 const Vec3 oldFloor=rig.coverCarrier.pending?rig.coverCarrier.nextFloor:rig.cameraFloorOffset;
 const Vec3 floor=sampleGroundFloor(player,GetTickCount64(),true);
 advanceCoverYaw(player,GetTickCount64());rig.coverPreparedAt=GetTickCount64();
 // Swimming and cover keep free hands; traversal contact poses are rejected
 // above. Native locomotion and combat eligibility retain their own policy.
 // Animation precedes the next camera commit. Carry the accepted actor
 // translation and, for swimming, the same carrier rotation as the eye anchor.
 Vec3 step=Vec3{player.root[0],player.root[1],player.root[2]}-rig.root;
 if(!validPoseStep(player,step))return false;
 step=step+floor-oldFloor;
 if(player.body==BodyContext::Swimming&&rig.body==BodyContext::Swimming&&rig.swimEye.locked&&player.rootRotationValid){
  const Quat body{player.rootRotation[0],player.rootRotation[1],player.rootRotation[2],player.rootRotation[3]};
  const auto offset=rig.swimEye.position+Vec3{0,.04f,.06f};
  step=step+circlevr::rotate(body,offset)-circlevr::rotate(rig.upperFrame.orientation,offset);
 }
 if(player.body==BodyContext::Cover&&rig.body==BodyContext::Cover&&rig.postureEye.initialized&&player.rootRotationValid){
  const Quat body{player.rootRotation[0],player.rootRotation[1],player.rootRotation[2],player.rootRotation[3]};
  const auto carrier=circlevr::rotate(body,rig.postureEye.position)-circlevr::rotate(rig.upperFrame.orientation,rig.postureEye.position);
  step=step+carrier;
 }
 for(unsigned h=0;h<2;++h)if((!armedLedge||h==firingHand)&&(tracked[h]=handPose(sample.hands[h],false,poses[h])))poses[h].position=poses[h].position+step;
 if(carriedHead)*carriedHead={rig.cameraRotation,rig.cameraPosition+step}; // gunstock uses exactly the arms' carrier/update phase
 rig.coverCarrier.ready=tracked[0]||tracked[1];
 rig.coverCarrier.anchor=rig.cameraPosition+step;rig.coverCarrier.root={player.root[0],player.root[1],player.root[2]};
 rig.coverCarrier.head=rig.head.position;rig.coverCarrier.physicalY=rig.physicalY;rig.coverCarrier.at=GetTickCount64();
 rig.coverCarrier.floor=floor;
 rig.coverCarrier.crouch=rig.groundPosture==7&&freeCoverCrouchOwned(player);rig.coverCarrier.crouchBase=rig.crouchBase;
 if(tracked[0]||tracked[1]){rig.armYaw=rig.baseYaw+rig.turn.artificialYaw;rig.armAt=GetTickCount64();rig.armSequence=rig.inputSequence;rig.armPending=true;}
 return tracked[0]||tracked[1];
}
namespace {
float crouchViewDepthLocked(const NativePlayerSample& p,float solvedDepth){
 if(fresh()&&rig.owner==p.handle&&rig.generation==p.generation&&rig.body==p.body&&
    rig.groundPosture==7&&rig.postureEye.locked)
  return rig.postureEye.position.y;
 return solvedDepth;
}
}
float firstPersonCrouchViewDepth(const NativePlayerSample& p,float solvedDepth){
 if(!freeCoverCrouchOwned(p)||!std::isfinite(solvedDepth))return solvedDepth;
 const bool blocked=freeCoverCrouchBlocked(p);
 std::lock_guard lock(rigMutex);
 if(!fresh()||rig.owner!=p.handle||rig.generation!=p.generation)return solvedDepth;
 auto ceiling=rig.ceilingEye;
 return ceiling.update(blocked,true,crouchViewDepthLocked(p,solvedDepth));
}
CrouchEyeAdjustment firstPersonCrouchTargets(const NativePlayerSample& p,float depth,Pose (&poses)[2],Pose& head){
 CrouchEyeAdjustment result;
 if(!freeCoverCrouchOwned(p)||!std::isfinite(depth)||depth<0||depth>1.4f*alphaSettings().scale)return result;
 const bool button=freeCoverButtonCrouch(p),blocked=freeCoverCrouchBlocked(p);
 std::lock_guard lock(rigMutex);
 const auto now=GetTickCount64();const auto& s=alphaSettings();
 if(!fresh()||!p.rootValid||rig.owner!=p.handle||rig.generation!=p.generation||!rig.walking||
    !rig.coverCarrier.ready||now<rig.coverCarrier.at||now-rig.coverCarrier.at>100)return result;
 const float reference=rig.referenceHeight>0?std::min(s.avatarEyeHeight,rig.referenceHeight):s.avatarEyeHeight;
 const float physical=std::clamp(rig.head.position.y-rig.headZero.y,-1.4f,.8f)*s.scale;
 depth=crouchViewDepthLocked(p,depth);
 auto ceiling=rig.ceilingEye;depth=ceiling.update(blocked,true,depth);
 const auto view=crouchViewHeight(reference,physical,depth,button,blocked,.25f*s.scale,s.scale);
 const float height=view.height;
 result.depth=depth;result.baseHeight=view.base;result.physicalY=view.physical;
 const float wanted=p.root[1]+rig.coverCarrier.floor.y+height+neckClearanceMetres*s.scale+rig.coverShift.y+rig.actionView.correction.y;
 result.delta={0,wanted-head.position.y,0};
 if(!finite(result.delta)||std::abs(result.delta.y)>1.4f*s.scale)return {};
 for(auto& pose:poses)pose.position=pose.position+result.delta;
 head.position=head.position+result.delta;result.valid=true;return result;
}
void commitFirstPersonCrouchEye(const NativePlayerSample& p,const CrouchEyeAdjustment& correction){
 if(!correction.valid||!freeCoverCrouchOwned(p))return;
 std::lock_guard lock(rigMutex);
 if(!fresh()||rig.owner!=p.handle||rig.generation!=p.generation)return;
 const auto now=GetTickCount64();
 rig.crouchEye={correction.depth,now};
 rig.cameraPosition=rig.cameraPosition+correction.delta;
 if(rig.coverCarrier.pending)rig.coverCarrier.nextOffset=rig.coverCarrier.nextOffset+correction.delta;
 rig.coverCarrier.anchor=rig.coverCarrier.anchor+correction.delta;
 rig.coverCarrier.physicalY=rig.physicalY=correction.physicalY;
 rig.coverCarrier.crouch=true;rig.coverCarrier.crouchBase=rig.crouchBase=correction.baseHeight;
 static uint64_t next{};if(now>=next){next=now+2000;
  logf("ALPHA crouch eye committed depth=%.4f shiftY=%.5f physicalY=%.4f platform=%d; validated pelvis, both hands and camera in one frame",
   correction.depth,correction.delta.y,correction.physicalY,p.parent.valid);
 }
}
}

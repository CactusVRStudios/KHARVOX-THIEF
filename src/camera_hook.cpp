#include "native_hand_action.hpp"
#include "portrait_inspection.hpp"
#include "diagnostic_input.hpp"
#include "camera_hook.hpp"
#include "renderer_path_probe.hpp"
#include "scene_state.hpp"
#include "common/pose.hpp"
#include "first_person.hpp"
#include "free_cover.hpp"
#include "free_cover_policy.hpp"
#include "roomscale_follow.hpp"
#include "alpha_settings.hpp"
#include "self_visibility.hpp"
#include "direct_walk.hpp"
#include "arm_ik.hpp"
#include "stall_probe.hpp"
#include <safetyhook.hpp>
#include <mutex>
#include <atomic>
#include <array>
#include <algorithm>
namespace {
std::mutex trackingMutex;
circlevr::Pose tracked;uint64_t trackedAt{};bool trackingValid{};
circlevr::Pose reference;bool centered{};uintptr_t owner{};uint32_t generation{};
std::atomic<bool> armed{false};
std::atomic<bool> installed{false};
std::atomic<uint64_t> legacyFirstPersonAt{};
struct LegacyViewSample {
 uintptr_t handle{};uint32_t generation{};
 circlevr::Pose view{};circlevr::Vec3 root{};
};
LegacyViewSample legacySample;
namespace locomotion=circle::motor::locomotion;
safetyhook::MidHook* hook{}; // Owned for process lifetime; no unsafe unload while game threads run.
struct AppliedTracking {XrPosef pose{};uint64_t at{};uintptr_t owner{};uint32_t generation{};bool valid{};std::optional<circlevr::Vec3> groundOrigin;};
AppliedTracking appliedTracking;
struct PreparedTracking {AppliedTracking tracking;uintptr_t params{},camera{};uint64_t frame{};};
std::array<PreparedTracking,16> preparedTracking{};unsigned preparedIndex{};
// Native GetViewPose has finished copying the validated screen component into
// the caller's result here. Only the successful, screen-zero return is adapted.
std::mutex portraitMutex;
uintptr_t portraitComponent{};
uint64_t portraitPoseTick{};
std::array<float,8> portraitPose{};
void portraitViewResult(safetyhook::Context& c){
 const auto now=GetTickCount64();
 const auto active=thief::portraitInspectionTick.load(std::memory_order_relaxed);
 if(c.rdi!=0||!thief::portraitInspectionFresh(active,now))return;
 std::lock_guard lock(portraitMutex);
 if(!thief::portraitPoseMatches(portraitComponent,c.r8,portraitPoseTick,active,now))return;
 auto* result=reinterpret_cast<float*>(c.rbx);
 memcpy(result,portraitPose.data(),3*sizeof(float));
 memcpy(result+4,portraitPose.data()+4,4*sizeof(float));
 static unsigned reports{};
 if(reports<12){++reports;logf("portrait native view read from centered first-person pose; screen zero");}
}
void commitCamera(safetyhook::Context& ctx){
 alignas(32) static thread_local std::array<unsigned char,0x50> copy;
 static std::atomic<uint64_t> observations{},applied{};
 auto scene=thief::observeScene();
 auto n=++observations;if(n==1||n%1200==0)logf("camera commit observed=%llu scene=%s owner=%p target=%p input=%p",n,thief::sceneName(scene.kind),(void*)ctx.rdi,(void*)ctx.rcx,(void*)ctx.rdx);
 // The game also commits screen 1. It must not reset screen 0's shared XR origin.
 if(scene.manager && ctx.rdi!=scene.manager)return;
 thief::StallScope stall(thief::StallLane::Camera,"rig-and-visibility",scene.kind==thief::NativeScene::GameplayCandidate);
 {std::lock_guard lock(trackingMutex);appliedTracking.valid=false;}
 if(thief::alphaEnabled()){
  circlevr::Pose head;bool valid{};
  {std::lock_guard lock(trackingMutex);head=tracked;valid=armed&&trackingValid&&(GetTickCount64()-trackedAt<150||thief::retainVrPresentation());}
  if(!thief::readMemory(ctx.rdx,copy.data(),copy.size()))return;
  float values[8];memcpy(values,copy.data(),sizeof(values));
  if(thief::alphaFlatTestEnabled()){head={{0,0,0,1},{0,1.65f,0}};valid=armed;}
  auto player=thief::observeNativePlayer(scene.manager);
  // Only this camera sample inherits the ordinary grounded eye anchor.
  // Input, weapon and animation consumers still see the native Entry state.
  if(scene.entryPresentation&&!scene.loading&&!scene.nativeMovieOverlay&&
     scene.kind==thief::NativeScene::GameplayCandidate&&!strcmp(player.state,".?AVEntry@Player@@"))
   player.body=thief::BodyContext::OnFoot;
  std::optional<circlevr::Vec3> groundOrigin;
  if(thief::lostLegacy()&&!thief::alphaFlatTestEnabled())valid=valid&&nativeStereoRequested()&&thief::alphaSettings().firstPerson;
  const bool applied=thief::applyFirstPersonCamera(player,scene,head,valid,values,&groundOrigin);
  if(thief::lostLegacy()){
   {std::lock_guard lock(thief::legacyEntryMutex);
    thief::legacyEntryCamera.record(scene,thief::playerIdentity(player),applied,GetTickCount64());
   }
   std::lock_guard lock(trackingMutex);
   if(applied)legacySample={player.handle,player.generation,{{values[4],values[5],values[6],values[7]},{values[0],values[1],values[2]}},{player.root[0],player.root[1],player.root[2]}};
   legacyFirstPersonAt.store(applied?GetTickCount64():0);
  }
  thief::updateAlphaSelfVisibility(player,applied&&thief::firstPersonSelfView(player),
   !applied&&armed&&thief::alphaSettings().firstPerson&&scene.kind==thief::NativeScene::GameplayCandidate);
  if(!applied)return;
  if(thief::portraitInspectionFresh(thief::portraitInspectionTick.load(std::memory_order_relaxed),GetTickCount64())&&
     !strcmp(scene.name,"CameraControlZoom")&&thief::nativeHandAction(player)){
   std::lock_guard lock(portraitMutex);portraitComponent=scene.component;portraitPoseTick=GetTickCount64();
   memcpy(portraitPose.data(),values,sizeof(values));
  }
  memcpy(copy.data(),values,sizeof(values));ctx.rdx=(uintptr_t)copy.data();
  {std::lock_guard lock(trackingMutex);appliedTracking={{{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w},{head.position.x,head.position.y,head.position.z}},GetTickCount64(),scene.manager,scene.generation,true,groundOrigin};}
  return;
 }
 if(thief::lostLegacy()&&(scene.kind!=thief::NativeScene::GameplayCandidate||!armed||!nativeStereoRequested()||!thief::alphaSettings().firstPerson)){
  if(legacyFirstPersonAt.exchange(0)){
   {std::lock_guard lock(trackingMutex);centered=false;}
   thief::updateAlphaSelfVisibility({},false);
  }
  return;
 }
 thief::NativePlayerSample actor;
 if(thief::lostLegacy()){
  actor=thief::observeNativePlayer(scene.manager,false);
  if(!actor.rootValid||!actor.rootRotationValid)return;
 }
 circlevr::Pose head,origin;
 {std::lock_guard lock(trackingMutex);
  if(!armed||scene.kind!=thief::NativeScene::GameplayCandidate||!trackingValid||GetTickCount64()-trackedAt>150){centered=false;return;}
  head=tracked;
  static uint64_t legacyRecenter{};
  const bool legacy=thief::lostLegacy();
  const auto recenter=legacy?thief::firstPersonRecenterSerial():0;
  if(!centered||owner!=scene.manager||generation!=scene.generation||
     (legacy&&(recenter!=legacyRecenter||legacySample.handle!=actor.handle||legacySample.generation!=actor.generation))){
   reference=head;owner=scene.manager;generation=scene.generation;centered=true;legacyRecenter=recenter;
   if(legacy){
    const auto forward=circlevr::rotate(head.orientation,{0,0,-1});
    const float yaw=.5f*std::atan2(-forward.x,-forward.z);
    reference.orientation={0,std::sin(yaw),0,std::cos(yaw)};
   }
   logf("camera tracking origin captured");
  }
  origin=reference;
 }
 if(!thief::readMemory(ctx.rdx,copy.data(),copy.size()))return;
 float values[8];memcpy(values,copy.data(),sizeof(values));for(auto f:values)if(!std::isfinite(f))return;
 circlevr::Quat game{values[4],values[5],values[6],values[7]};float norm=game.x*game.x+game.y*game.y+game.z*game.z+game.w*game.w;if(norm<.9f||norm>1.1f)return;
 bool groundPosture=false;
 if(thief::lostLegacy()){
  // The phone's authored close-up orbits the prop as album items change.
  // Keep head tracking in Chloe's world frame throughout that animation.
  const circlevr::Quat body{actor.rootRotation[0],actor.rootRotation[1],actor.rootRotation[2],actor.rootRotation[3]};
  const auto forward=circlevr::rotate(scene.document?body:game,{0,0,1});
  const auto& settings=thief::alphaSettings();
  float angle=std::atan2(forward.x,forward.z)/locomotion::radians;
  const bool crouching=!strcmp(actor.state,".?AVCrouch@Player@@");
  groundPosture=crouching||thief::freeGroundPlayerState(actor.state);
  game=circlevr::Quat::fromAxisAngle({0,1,0},angle*locomotion::radians);
  const float depth=crouching?.65f:0.f;
  const auto posture=thief::crouchViewHeight(settings.avatarEyeHeight,(head.position.y-origin.position.y)*settings.scale,depth,
   crouching&&thief::freeCoverButtonCrouch(actor),crouching&&thief::freeCoverCrouchBlocked(actor),.25f*settings.scale,settings.scale);
  auto offset=circlevr::rotate(game,{0,groundPosture?posture.height:settings.avatarEyeHeight,settings.avatarEyeForward});
  values[0]=actor.root[0]+offset.x;values[1]=actor.root[1]+offset.y+thief::recenterLiftMetres*settings.scale;values[2]=actor.root[2]+offset.z;
 }
 auto relative=circlevr::normalize(circlevr::conjugate(origin.orientation)*head.orientation);
 // Camera basis differs from XR by a half-turn around local Y: yaw is retained,
 // pitch/roll change sign. Yaw was visually confirmed; raw XR pitch was inverted.
 // Translation uses the same basis change; physical scale is still a probe limit.
 circlevr::Quat inGameBasis{-relative.x,relative.y,-relative.z,relative.w};
 auto rotation=circlevr::normalize(game*inGameBasis);
 auto delta=head.position-origin.position;
 if(groundPosture)delta.y=0; // Physical height is already included in the posture above.
 auto movement=circlevr::rotate(circlevr::conjugate(origin.orientation),delta);
 movement.x=-movement.x;movement.z=-movement.z;
 // Initial scale hypothesis: 1 engine unit/metre, limited until live parallax validation.
 const auto length=circlevr::length(movement);if(length>.5f)movement=movement*(.5f/length);
 movement=circlevr::rotate(game,movement);
 values[0]+=movement.x;values[1]+=movement.y;values[2]+=movement.z;
 values[4]=rotation.x;values[5]=rotation.y;values[6]=rotation.z;values[7]=rotation.w;
 memcpy(copy.data(),values,sizeof(values));ctx.rdx=(uintptr_t)copy.data();
 if(thief::lostLegacy()){
  {std::lock_guard lock(trackingMutex);
   legacySample={actor.handle,actor.generation,{rotation,{values[0],values[1],values[2]}},{actor.root[0],actor.root[1],actor.root[2]}};
   legacyFirstPersonAt.store(GetTickCount64());
  }
  thief::updateAlphaSelfVisibility(actor,true);
 }
 {std::lock_guard lock(trackingMutex);
  appliedTracking={{{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w},{head.position.x,head.position.y,head.position.z}},GetTickCount64(),scene.manager,scene.generation,true,{}};
 }
 auto a=++applied;if(a==1||a%600==0)logf("camera probe applied=%llu delta=(%.3f %.3f %.3f) quaternion=(%.3f %.3f %.3f %.3f)",a,movement.x,movement.y,movement.z,relative.x,relative.y,relative.z,relative.w);
}
}
bool lostLegacyFirstPersonActive(){
 const auto last=legacyFirstPersonAt.load();
 return last&&armed&&nativeStereoRequested()&&GetTickCount64()-last<150;
}
bool lostLegacyGameplayInput(const thief::SceneSample& scene){
 if(!armed||!nativeStereoRequested()||!thief::alphaSettings().firstPerson||thief::cinemaGame())return false;
 if(scene.loading||scene.mainMenu||scene.nativeMovieOverlay||scene.entryPresentation||scene.lockpick.valid()||scene.dt<=0)return false;
 if(scene.kind==thief::NativeScene::GameplayCandidate)return true;
 return scene.kind==thief::NativeScene::Unknown&&!strcmp(scene.name,"CameraControlStrafe")&&
  thief::observeNativePlayer(scene.manager,false).rootValid;
}
bool lostLegacyView(const thief::NativePlayerSample& actor,circlevr::Pose& view){
 std::lock_guard lock(trackingMutex);
 if(!actor.rootValid||!lostLegacyFirstPersonActive()||actor.handle!=legacySample.handle||actor.generation!=legacySample.generation)return false;
 const auto step=circlevr::Vec3{actor.root[0],actor.root[1],actor.root[2]}-legacySample.root;
 if(!(circlevr::length(step)<1.f))return false;
 view=legacySample.view;view.position=view.position+step;return true;
}
bool lostLegacyHand(const thief::NativePlayerSample& actor,unsigned index,bool aim,circlevr::Pose& result){
 if(index>=2)return false;
 const auto sample=thief::hands::latest();const auto& hand=sample.hands[index];const auto now=GetTickCount64();
 if(!sample.focused||!sample.headTracked||!sample.tick||now<sample.tick||now-sample.tick>100||!(aim?hand.aimTracked:hand.tracked))return false;
 circlevr::Pose view;if(!lostLegacyView(actor,view))return false;
 const auto pose=[](const XrPosef& xr){return circlevr::Pose{{xr.orientation.x,xr.orientation.y,xr.orientation.z,xr.orientation.w},{xr.position.x,xr.position.y,xr.position.z}};};
 auto local=circlevr::compose(circlevr::inverse(pose(sample.head)),pose(aim?hand.aim:hand.grip));
 if(!(circlevr::length(local.position)<1.8f))return false;
 local.position={-local.position.x,local.position.y,-local.position.z};
 local.position=local.position*thief::alphaSettings().scale;
 local.orientation={-local.orientation.x,local.orientation.y,-local.orientation.z,local.orientation.w};
 result=circlevr::compose(view,local);return true;
}
void latchPreparedCameraTracking(uintptr_t params,uintptr_t camera){
 uint64_t frame{};if(!thief::readField(params,frame))return;
 auto scene=thief::observeScene();std::lock_guard lock(trackingMutex);
 if(!appliedTracking.valid||appliedTracking.owner!=scene.manager||appliedTracking.generation!=scene.generation||GetTickCount64()-appliedTracking.at>150)return;
 preparedTracking[preparedIndex++%preparedTracking.size()]={appliedTracking,params,camera,frame};
}
bool preparedCameraTracking(uintptr_t params,uint64_t frame,uintptr_t camera,const XrVector3f& latestHead,XrPosef& pose){
 std::lock_guard lock(trackingMutex);
 if(!armed||!trackingValid)return false;
 for(unsigned i=0;i<preparedTracking.size();++i){const auto& p=preparedTracking[(preparedIndex-1-i)%preparedTracking.size()];
  if(p.tracking.valid&&p.params==params&&p.frame==frame&&p.camera==camera&&GetTickCount64()-p.tracking.at<150){
   pose=p.tracking.pose;
   if(p.tracking.groundOrigin){
    const auto origin=*p.tracking.groundOrigin;
    const auto bounded=thief::lateGroundEyeReference({pose.position.x,pose.position.y,pose.position.z},
     {latestHead.x,latestHead.y,latestHead.z},{origin.x,origin.y,origin.z},thief::alphaSettings().scale);
    pose.position={bounded.x,bounded.y,bounded.z};
   }
   return true;
  }
 }
 return false;
}
void updateCameraTracking(const XrPosef& p,bool valid){std::lock_guard lock(trackingMutex);if(!valid&&thief::retainVrPresentation())return;tracked={{p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w},{p.position.x,p.position.y,p.position.z}};trackingValid=valid;trackedAt=GetTickCount64();}
void disableCameraTracking(){thief::endVrPresence();std::lock_guard lock(trackingMutex);trackingValid=false;armed=false;centered=false;thief::suspendFirstPerson();}
void pollCameraToggle(){
 if(!installed)return;
 static bool down=false;bool now=debugHotkeyDown(VK_F8);
 if(now&&!down&&diagnosticGameFocused()){std::lock_guard lock(trackingMutex);armed=!armed.load();centered=false;logf("camera probe armed=%d",armed.load());}down=now;
}
void installCameraHook(){
 if(thief::cinemaGame()){logf("3D Cinema Game: native camera/actor retained; no first-person, body, arm or locomotion hooks");return;}
 wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_CAMERA_PROBE",flag,2);if(flag[0]!=L'1')return;
 const auto base=(uintptr_t)GetModuleHandleW(nullptr);
 const auto commit=base+thief::gameRva(0x1afd511,0x1c0ccc1);
 const std::array<unsigned char,12> u4{0xe8,0x8a,0x6b,0xb3,0xff,0x48,0x8b,0x8f,0x18,0x01,0,0},tll{0xe8,0x8a,0xb0,0xb1,0xff,0x48,0x8b,0x8f,0x18,0x01,0,0};
 std::array<unsigned char,12> actual{};
 if(!thief::readMemory(commit,actual.data(),actual.size())||actual!=(thief::lostLegacy()?tll:u4)){logf("camera probe refused: commit call signature mismatch");return;}
 hook=new safetyhook::MidHook(safetyhook::create_mid((void*)commit,commitCamera));
 installed=bool(*hook);
 if(installed&&thief::alphaSettings().firstPerson){
  const unsigned char signature[]{0xc5,0xf8,0x77,0x48,0x8b,0x5c,0x24,0x50};
  unsigned char bytes[sizeof(signature)]{};
  if(thief::readMemory(base+thief::gameRva(0x1af83d3,0x1c07893),bytes,sizeof(bytes))&&!memcmp(bytes,signature,sizeof(bytes))){
   auto* adapter=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+thief::gameRva(0x1af83d3,0x1c07893)),portraitViewResult));
   logf("portrait centered native camera query installed=%d",bool(*adapter));
  }
 }
 if(installed)thief::installAlphaSelfVisibility();
 if(installed)thief::installAlphaDirectWalk();
 if(installed)thief::installAlphaArmIK();
 wchar_t vr[2]{};GetEnvironmentVariableW(L"THIEF_STEREO",vr,2);armed=installed&&(vr[0]==L'1'||thief::alphaFlatTestEnabled());
 logf("camera probe hook installed=%d rva=%llx; F8 toggles; autoArmed=%d",bool(*hook),static_cast<unsigned long long>(commit-base),armed.load());
}

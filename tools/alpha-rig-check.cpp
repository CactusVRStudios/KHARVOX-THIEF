// Exercises the production rig without injection, OpenXR, or game memory access.
// All native samples are explicit local fixtures; absent joints fail closed.
#include "first_person.hpp"
#include "combat_control.hpp"
#include "native_hand_action.hpp"
#include "direct_walk.hpp"
#include "traversal_view.hpp"
#include "climb_input.hpp"
#include "cover_state.hpp"
#include "boat_controls.hpp"
#include "turret_control.hpp"
#include "eye_resolution.hpp"
#include "upper_body_policy.hpp"
#include "crouch_pose.hpp"
#include "free_cover_policy.hpp"
#include "melee_pose.hpp"
#include "locomotion/locomotion_policy.hpp"
#include "roomscale_follow.hpp"
#include "scripted_interaction_view.hpp"
#include <cstdio>
#include <stdexcept>
#include <cmath>
#include <array>
void logf(const char*,...){}
namespace thief {
void clearStereoBridge(){}
// The fixture is unarmed, including while hanging.
uintptr_t activeControllerWeapon(const NativePlayerSample&){return 0;}
WeaponStartupSample controllerWeaponStartup(const NativePlayerSample&){return {};}
int controllerWeaponSlot(const NativePlayerSample&,uintptr_t){return -1;}
bool testFreeCrouch{},testCrouchButton{},testCrouchBlocked{};
bool testNativeHands{};
bool testLadder{};
NativeHandMode nativeHandMode(const NativePlayerSample&){
 if(testLadder)return NativeHandMode::Ladder;
 return testNativeHands?NativeHandMode::Reach:NativeHandMode::None;
}
bool testPhysicalMeleePose{};
bool physicalMeleePoseActive(const NativePlayerSample& p){return testPhysicalMeleePose&&p.body==BodyContext::Melee;}
bool freeCoverCrouchOwned(const NativePlayerSample& p){return testFreeCrouch&&!strcmp(p.state,".?AVCrouch@Player@@");}
bool freeCoverButtonCrouch(const NativePlayerSample& p){return freeCoverCrouchOwned(p)&&testCrouchButton;}
bool freeCoverCrouchBlocked(const NativePlayerSample& p){return freeCoverGroundState(p.state)&&testCrouchBlocked;}
NativePlayerSample observeNativePlayer(uintptr_t,bool){return {};}
ClimbContactSample testContact{};bool testContactValid{};
bool readClimbContact(const NativePlayerSample&,ClimbContactSample& out){out=testContact;return testContactValid;}
}
namespace circle::motor::hands {Snapshot testHands;Snapshot latest(){return testHands;}}
namespace thief::hands {Snapshot latest(){return circle::motor::hands::latest();}Snapshot visualLatest(){return latest();}}
namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
bool closeFloat(float a,float b){return std::abs(a-b)<.0001f;}
void fillPose(float* values,circlevr::Quat q={0,0,0,1}){for(int i=0;i<8;++i)values[i]=0;values[4]=q.x;values[5]=q.y;values[6]=q.z;values[7]=q.w;}
}
int main(int argc,char** argv){
 {
  using namespace thief;
  std::array<unsigned char,0x2100> actor{};std::array<unsigned char,0x700> inspect{},journal{};
  NativePlayerSample p{};p.player=reinterpret_cast<uintptr_t>(actor.data());p.rootValid=true;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  auto put=[](auto& bytes,size_t offset,auto value){memcpy(bytes.data()+offset,&value,sizeof(value));};
  put(actor,0x1da0,reinterpret_cast<uintptr_t>(inspect.data()));put(inspect,0,base+0x28dc300);put(inspect,0x108,p.player);
  put(actor,0x1c98,reinterpret_cast<uintptr_t>(journal.data()));put(journal,0,base+0x28ddcf8);put(journal,0x108,p.player);
  strcpy_s(p.state,".?AVInvestigate@Player@@");
  if(!observeDocument(p).active||observeDocument(p).text)return 2;
  inspect[0x218]=1;if(!observeDocument(p).text)return 2;
  strcpy_s(p.state,".?AVMove@Player@@");if(observeDocument(p).active)return 2; // stale read bit
  strcpy_s(p.state,".?AVScript@Player@@");if(observeDocument(p).active)return 2; // films are not notes
  // Pickup/put-away use the generic full-body controller. Only its live,
  // generation-valid script process owned by an interacting note qualifies.
  std::array<unsigned char,0x380> full{};
  std::array<unsigned char,0x590> item{};
  std::array<unsigned char,0x130> process{},actions{};
  std::array<unsigned char,0x50> task{};
  std::array<unsigned char,16> actorNode{},processNode{},itemNode{},sentinel{};
  const auto ptr=[](auto& bytes){return reinterpret_cast<uintptr_t>(bytes.data());};
  put(actor,0xbc,uint32_t(42));put(actorNode,8,p.player);
  put(actor,0x1c10,ptr(full));put(full,0,base+0x28edfb0);
  put(full,0x10,ptr(actorNode));put(full,0x18,uint32_t(42));
  put(full,0x250,base+0x28ee050);put(full,0x358,p.player);put(full,0x360,ptr(actions));
  put(actions,0x120,ptr(sentinel));put(sentinel,0,ptr(task));
  put(task,0x28,ptr(full)+0x250);put(task,0x18,uint32_t(1));
  put(full,0x38,ptr(processNode));put(full,0x40,uint32_t(17));put(processNode,8,ptr(process));
  put(process,0,base+0x2a34b28);put(process,0xbc,uint32_t(17));put(process,0x80,ptr(itemNode));
  {
   std::array<unsigned char,0xc0> track{},parent{};
   std::array<unsigned char,16> node{};
   const auto read=[](uintptr_t a,auto& v){return readField(a,v);};
   put(track,0,base+0x2b8b8e8);put(track,0x80,ptr(node));put(node,8,ptr(parent));
   put(parent,0,base+0x2b926b0);put(parent,0xa8,ptr(node));put(parent,0xbc,uint32_t(19));
   constexpr char name[]="ss-sri-apartment-window-jump-1";
   memcpy(parent.data()+8,name,sizeof(name));
   if(!legacyLadderTrack(base,ptr(track),read))return 2;
   parent[8+sizeof(name)-1]='0';if(legacyLadderTrack(base,ptr(track),read))return 2;
   parent[8+sizeof(name)-1]=0;put(parent,0,base+0x29b7400);
   if(legacyLadderTrack(base,ptr(track),read))return 2; // same name on a collectible
   put(parent,0,base+0x2b926b0);put(parent,0xa8,uintptr_t(0));
   if(legacyLadderTrack(base,ptr(track),read))return 2;
   put(parent,0xa8,ptr(node));auto replaced=[&](uintptr_t a,auto& v){
    bool ok=read(a,v);if(a==ptr(parent)+8)put(parent,0xbc,uint32_t(20));return ok;
   };
   if(legacyLadderTrack(base,ptr(track),replaced))return 2;
  }
  put(itemNode,8,ptr(item));put(item,0,base+0x286ee48);put(item,0xa8,ptr(itemNode));
  put(item,0x530,ptr(actorNode));put(item,0x538,uint32_t(42));
  auto transition=observeDocument(p);if(!transition.active||!transition.transition||transition.text)return 2;
  put(task,0x18,uint32_t(3));if(!observeDocument(p).active)return 2;
  put(process,0xbc,uint32_t(18));if(observeDocument(p).active)return 2; // recycled script process
  put(process,0xbc,uint32_t(17));put(item,0x538,uint32_t(41));if(observeDocument(p).active)return 2;
  put(item,0x538,uint32_t(42));put(item,0,base+0x123);if(observeDocument(p).active)return 2; // other film source
  put(item,0,base+0x286ee48);put(task,0x28,uintptr_t(0));if(observeDocument(p).active)return 2; // finished action
  put(task,0x28,ptr(full)+0x250);put(task,0x18,uint32_t(4));if(observeDocument(p).active)return 2;
  put(task,0x18,uint32_t(3));strcpy_s(p.state,".?AVMove@Player@@");if(observeDocument(p).active)return 2;
  strcpy_s(p.state,".?AVJournal@Player@@");journal[0x6e0]=1;
  if(!observeDocument(p).journal||!observeDocument(p).text)return 2;
  put(journal,0x108,uintptr_t(0));if(observeDocument(p).active)return 2; // foreign owner
  {
   auto script=[&]{return observeDocumentScript(p,true);};
   put(actor,0x1e70,ptr(full));put(full,0,base+0x2a3b608);put(full,0x250,base+0x2a3b5d8);
   put(process,0,base+0x2b8b8e8);put(item,0,base+0x29b7400);
   if(script().active)return 2; // only the obsolete U4 owner slot is populated
   put(item,0x570,ptr(actorNode));put(item,0x578,uint32_t(42));
   if(!script().transition||script().journal||script().text)return 2;
   put(task,0x18,uint32_t(1));if(!script().transition)return 2;
   put(item,0x578,uint32_t(41));if(script().active)return 2;
   put(item,0x578,uint32_t(42));put(task,0x28,uintptr_t(0));if(script().active)return 2;
   put(task,0x28,ptr(full)+0x250);put(item,0,base+0x286ee48);if(script().active)return 2;
   put(item,0,base+0x29b7400);put(actor,0x1e70,uintptr_t(0));if(script().active)return 2;
  }
  {
   std::array<unsigned char,0x4a80> chloe{};std::array<unsigned char,0x30> phoneState{};
   p.player=ptr(chloe);
   put(chloe,0x4a70,ptr(phoneState));put(phoneState,0,base+0x2a2aee0);put(phoneState,8,p.player);
   put(chloe,0x1ef8,ptr(journal));put(journal,0,base+0x2a2bff0);put(journal,0x108,p.player);
   auto phone=[&]{return observeLegacyPhone(p,base,[](uintptr_t at,auto& v){return readField(at,v);});};
   const auto view=phone();
   require(view.active&&view.journal&&!view.text&&!view.pages,"TLL phone uses the world prop, independently of U4 text/page bytes");
   put(journal,0x108,uintptr_t(0));require(!phone().active,"foreign phone controller");put(journal,0x108,p.player);
   put(phoneState,8,uintptr_t(0));require(!phone().active,"foreign journal state");put(phoneState,8,p.player);
   strcpy_s(p.state,".?AVMove@Player@@");require(!phone().active,"allocated phone outside journal");
  }
  if(argc>1&&!strcmp(argv[1],"--documents")){puts("Owned readers/text and note pickup/put-away scripts; actor/process generations, stale state, foreign film/action exclusions passed (offline).");return 0;}
  if(argc>1&&!strcmp(argv[1],"--tll-documents")){puts("Lost Legacy collectible pickup/put-away, title-specific owner, stale generation and unrelated task exclusions passed (offline).");return 0;}
 }
 try{
  if(argc>1&&!strcmp(argv[1],"--cabinet")){
   using namespace circlevr;using namespace thief;
   SceneSample scene;scene.kind=NativeScene::GameplayCandidate;strcpy_s(scene.name,"CameraControlStrafe");
   NativePlayerSample p;p.rootValid=true;strcpy_s(p.state,".?AVScript@Player@@");
   require(scriptedInteractionScene(scene,p),"cabinet selection");
   scene.document=true;require(!scriptedInteractionScene(scene,p),"item already being read");scene.document=false;
   scene.kind=NativeScene::Paused;require(!scriptedInteractionScene(scene,p),"pause");scene.kind=NativeScene::GameplayCandidate;
   strcpy_s(p.state,".?AVInvestigate@Player@@");require(!scriptedInteractionScene(scene,p),"inspection");
   // R229 capture. The authored camera favours the coin even while the user
   // looks at the cross. Repeat with two distinct head pitches and headings.
   const Vec3 eye{-61.365f,5.939f,22.438f},crossTarget{-60.89717f,5.59328f,21.49385f},coin{-60.66750f,5.46770f,21.94280f};
   const Pose original{{.05268218f,.943195f,-.1821233f,.2728348f},{-61.46415f,6.178688f,23.27685f}};
   const auto originalForward=rotate(original.orientation,{0,0,1});
   require(dot(normalize(coin-original.position),originalForward)>dot(normalize(crossTarget-original.position),originalForward),"captured flat view favours coin");
   for(auto target:{crossTarget,coin}){
    const auto toItem=normalize(target-eye);
    const auto yaw=Quat::fromAxisAngle({0,1,0},std::atan2(toItem.x,toItem.z));
    const Pose head{yaw*Quat::fromAxisAngle({1,0,0},-std::asin(toItem.y)),eye};
    float origin[4]{-61.46415f,6.178688f,23.27685f,1.6818944f},forward[4]{0,0,1,9};
    require(scriptedInteractionRay(origin,forward,head),"center ray");
    const Vec3 pos{origin[0],origin[1],origin[2]},dir{forward[0],forward[1],forward[2]};
    const auto other=target.x==coin.x?crossTarget:coin;
    require(length(pos-eye)<1e-5f&&dot(normalize(target-pos),dir)>.99999f&&dot(normalize(other-pos),dir)<.95f,"select the looked-at shelf item");
    require(origin[3]==1.6818944f&&forward[3]==9,"native fourth lanes preserved");
    float facing[8]{-61.496826f,4.454134f,22.579348f,1.043797f,0,.846513f,0,.532369f};
    scriptedInteractionFacing(facing,head);
    const auto horizontal=rotate({facing[4],facing[5],facing[6],facing[7]},{0,0,1});
    require(length(horizontal-normalize(Vec3{dir.x,0,dir.z}))<1e-5f&&facing[3]==1.043797f,"horizontal search width independent of pitch");
   }
   puts("Cabinet: captured cross and coin, two downward views, native fourth lanes, horizontal facing and scene exclusions passed.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--turret-jitter")){
   using namespace thief;using namespace circlevr;
   // R272, TLL vehicle mount: the saved reticle points down more steeply
   // than the evaluated barrel. Native emission gives the target flag priority.
   const Vec3 gunOrigin{1301.5876f,-23.1799f,1591.4141f};
   const Vec3 reticle{1273.3571f,-25.2189f,1612.1659f};
   {
    // R274 convoy: the visible muzzle is 1.13 m ahead of pitch joint 2,
    // while an identity camera scratch orientation points behind its barrel.
    const Vec3 pivot{1451.8540f,-20.194397f,1487.83350f};
    const Pose muzzle{normalize(Quat{.020f,.930f,.039f,-.365f}),{1451.0892f,-20.09565f,1487.00751f}};
    float spawn[4]{0,0,0,17},scratch[8]{0,0,0,23,0,0,0,1};
    writeMountedOrigin(muzzle,spawn,scratch);
    Vec3 point=reticle,direction{};uint8_t flags=0x1f;
    const Vec3 queued{spawn[0],spawn[1],spawn[2]},initial{scratch[0],scratch[1],scratch[2]};
    require(alignMountedShot({scratch[4],scratch[5],scratch[6],scratch[7]},queued,1.f,point,direction,flags)&&
     dot(direction,normalize(muzzle.position-pivot))>.9999f&&direction.z<-.7f&&length(queued-muzzle.position)==0&&
     length(initial-queued)==0&&spawn[3]==17&&scratch[3]==23,"convoy mesh controls both spawn origins and forward hemisphere");
   }
   // R273 convoy recording: emission stayed almost level with the VR input
   // tilted down. Opposite controller tilts must reach the shot with the
   // requested TLL polarity, even when its stored muzzle is horizontal.
   for(float inputY:{-.26f,0.f,.45f}){
    const auto pitch=mountedControllerPitch(inputY,true);
    const auto heading=Quat::fromAxisAngle({0,1,0},.73f);
    const auto aim=heading*Quat::fromAxisAngle({1,0,0},-pitch);
    uint8_t flags=0x1f;Vec3 point=reticle,direction{};
    require(alignMountedShot(aim,gunOrigin,1.f,point,direction,flags)&&std::abs(direction.y+inputY)<.0001f&&
     std::abs(std::atan2(direction.x,direction.z)-.73f)<.0001f,"convoy shot uses reversed controller elevation and actual yaw");
    require(std::abs(std::sin(mountedControllerPitch(inputY,false))-inputY)<.0001f,"U4 turret polarity");
   }
   for(auto barrel:{Quat{.0187f,.9901f,-.0372f,.1343f},Quat::fromAxisAngle({1,0,0},-.48f),Quat::fromAxisAngle({1,0,0},.5f)}){
    for(uint8_t nativeFlags:{0x1f,0x84,0x22}){
     Vec3 point=reticle,direction{.1009f,-.6186f,-.7792f};uint8_t flags=nativeFlags;
     const auto expected=rotate(normalize(barrel),{0,0,1});
     require(alignMountedShot(barrel,gunOrigin,1.f,point,direction,flags),"owned mount emission accepts native muzzle");
     require(length(direction-expected)<.00001f&&length(normalize(point-gunOrigin)-expected)<.00002f,"point and direction modes follow this shot's barrel");
     require(flags==((nativeFlags&~2u)|4u),"only native aiming flags change");
    }
   }
   require(mountedEyeLift(true,BodyContext::MountedWeapon,1.f)==.20f&&mountedEyeLift(true,BodyContext::MountedWeapon,2.f)==.40f&&
    mountedEyeLift(false,BodyContext::MountedWeapon,1.f)==0&&mountedEyeLift(true,BodyContext::Vehicle,1.f)==0&&
    mountedEyeLift(true,BodyContext::OnFoot,1.f)==0,"scaled eye lift belongs only to the occupied TLL VR mount");
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");
   SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   std::array<unsigned char,0x120> anim{};std::array<unsigned char,0x80> sk{};
   std::array<uint32_t,4> names{0x12249e7c,0,0,0};float joints[8]{.12f,1.55f,.18f,1,0,0,0,1};
   auto put=[](auto& a,size_t off,const auto& v){memcpy(a.data()+off,&v,sizeof(v));};
   put(anim,0x18,reinterpret_cast<uintptr_t>(sk.data()));put(anim,0x108,reinterpret_cast<uintptr_t>(joints));
   put(sk,0x38,uint32_t(1));put(sk,0x58,reinterpret_cast<uintptr_t>(names.data()));
   NativePlayerSample p;p.player=p.handle=1;p.generation=7;p.anim=reinterpret_cast<uintptr_t>(anim.data());
   p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;p.body=BodyContext::MountedWeapon;strcpy_s(p.state,".?AVTurretControl@Player@@");
   SceneSample scene;scene.kind=NativeScene::GameplayCandidate;scene.dt=.0222f;strcpy_s(scene.name,"CameraControlZoom");
   Pose head{{0,0,0,1},{0,1.7f,0}},view;float data[8];
   auto& s=hands::testHands;s={};s.focused=true;s.session=1;s.sequence=1;s.tick=GetTickCount64();
   auto commit=[&]{s.tick=GetTickCount64();fillPose(data);require(applyFirstPersonCamera(p,scene,head,true,data)&&firstPersonView(p,view),"mounted fixture view");};
   commit();const auto settled=view;NativeObjectIdentity gun{99,5};Pose muzzle{{0,0,0,1},{0,1.4f,.5f}},aim;
   require(firstPersonTurretPose(p,gun,muzzle,aim,.0222f,1.f),"acquire mounted input identity");
   float actual=.3f,axis{},target{};
   for(unsigned n=0;n<180;++n){
    const float wobble=n%2?.0232f:-.0232f;
    joints[0]=.12f+wobble;joints[1]=1.55f-wobble;joints[2]=.18f+wobble;
    muzzle.orientation=Quat::fromAxisAngle({0,1,0},actual+wobble);
    require(firstPersonTurretPose(p,gun,muzzle,aim,.0222f,1.f)&&firstPersonTurretAxis(p,gun,axis),"animated muzzle still supplies pitch/origin");
    require(turretMotorTarget(actual,.0232f,axis,target)&&target==actual,"measured alternating muzzle cannot move neutral motor");
    commit();require(length(view.position-settled.position)<.00001f,"idle/recoil head animation cannot move VR world");
   }
   recenterFirstPerson();commit();require(length(view.position-settled.position)<.00001f,"recenter keeps locked mounted eye despite animated head");
   const auto turn=Quat::fromAxisAngle({0,1,0},.6f);p.rootRotation[1]=turn.y;p.rootRotation[3]=turn.w;p.root[0]=.2f;
   commit();const auto expected=Vec3{.2f,0,0}+rotate(turn,settled.position-Vec3{0,.065f,0})+Vec3{0,.065f,0};
   require(length(view.position-expected)<.00001f,"locked local eye follows accepted body turn and translation immediately");
   const auto carried=view;head.orientation=Quat::fromAxisAngle({0,1,0},.4f);head.position.x+=.5f;commit();
   require(length(view.position-carried.position)<.00001f&&length(rotate(view.orientation,{0,0,1})-rotate(carried.orientation,{0,0,1}))>.1f,"head look free, roomscale translation blocked");
   puts("Turret jitter: measured 1.33-degree alternating muzzle, 180 idle head animation samples, fixed eye, recenter, actual mount carry and free HMD look passed.");return 0;
  }
  if(argc>1&&(!strcmp(argv[1],"--turret")||!strcmp(argv[1],"--turret-smooth"))){
   using namespace thief;using namespace circlevr;
   const bool smooth=!strcmp(argv[1],"--turret-smooth");
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");
   SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_SNAP_TURN",smooth?L"0":L"1");SetEnvironmentVariableW(L"THIEF_SNAP_ANGLE",L"30");
   SetEnvironmentVariableW(L"THIEF_SMOOTH_SPEED",L"90");
   NativePlayerSample p;p.player=p.handle=1;p.generation=7;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
   strcpy_s(p.state,".?AVTurretControl@Player@@");p.body=classifyNativeBody(p.state);
   SceneSample scene;scene.dt=.016f;scene.kind=NativeScene::GameplayCandidate;strcpy_s(scene.name,"CameraControlZoom");
   Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];fillPose(pose);
   auto& sample=hands::testHands;sample={};sample.focused=true;sample.session=1;sample.sequence=1;sample.tick=GetTickCount64();
   auto& right=sample.hands[1];right.tracked=right.aimTracked=true;right.aim.orientation.w=1;right.aim.position.y=1.4f;
   require(applyFirstPersonCamera(p,scene,head,true,pose),"mounted state stays in full VR");
   const Vec3 anchor{pose[0],pose[1],pose[2]};const NativeObjectIdentity gun{99,5};
   Pose native{Quat::fromAxisAngle({0,1,0},.5f),{0,1.4f,.5f}},aim;
   float yawRate=60.f*circle::motor::locomotion::radians;
   auto turretAim=[&]{return firstPersonTurretPose(p,gun,native,aim,scene.dt,yawRate);};
   require(turretAim(),"active owned mounted aim");
   auto initial=rotate(aim.orientation,{0,0,1});
   require(length(initial-rotate(native.orientation,{0,0,1}))<.0001f,"entry keeps actual turret yaw");
   head.position={.4f,2.3f,.5f};head.orientation=Quat::fromAxisAngle({0,1,0},1.4f)*Quat::fromAxisAngle({1,0,0},.4f);
   right.aim.position.y=head.position.y-.3f;right.aim.position.x=head.position.x;right.aim.position.z=head.position.z;
   sample.tick=GetTickCount64();fillPose(pose);require(applyFirstPersonCamera(p,scene,head,true,pose),"mounted physical look accepted");
   require(length(Vec3{pose[0],pose[1],pose[2]}-anchor)<.0001f,"mounted physical XYZ translation completely suppressed");
   require(std::abs(pose[5])>.1f&&std::abs(pose[4])>.1f,"free HMD yaw/pitch retained");
   require(turretAim()&&length(rotate(aim.orientation,{0,0,1})-initial)<.0001f,"HMD orientation cannot steer turret");
   const auto controller=Quat::fromAxisAngle({0,1,0},1.1f)*Quat::fromAxisAngle({1,0,0},.3f);
   right.aim.orientation={controller.x,controller.y,controller.z,controller.w};
   require(turretAim(),"controller pitch accepted");auto raised=rotate(aim.orientation,{0,0,1});
   require(std::abs(raised.y-std::sin(.3f))<.0001f&&std::abs(std::atan2(raised.x,raised.z)-.5f)<.0001f,"right controller pitch only; its yaw ignored");
   right.aimTracked=false;right.aim.orientation={0,0,0,1};sample.tick=GetTickCount64();
   require(turretAim()&&length(rotate(aim.orientation,{0,0,1})-raised)<.0001f,"tracking loss freezes pitch without flat aim fallback");
   XINPUT_GAMEPAD pad{};pad.sThumbLX=24000;pad.sThumbLY=27000;pad.bRightTrigger=255;
   Pose view;require(firstPersonView(p,view),"mounted view available before steering");const auto originalView=view;
   firstPersonMovement(sample,pad,false,&p);Sleep(30);sample.sequence++;sample.tick=GetTickCount64();
   pad.sThumbRX=32767;firstPersonMovement(sample,pad,false,&p);
   require(!pad.sThumbLX&&!pad.sThumbLY&&!pad.sThumbRX&&!pad.sThumbRY&&pad.bRightTrigger==255,"mounted input consumes movement/look axes but preserves fire");
   require(turretAim()&&length(rotate(aim.orientation,{0,0,1})-raised)>.01f,"right stick changes turret yaw");
   const auto requested=aim.orientation;
   auto yawOf=[](Quat q){const auto d=rotate(q,{0,0,1});return std::atan2(d.x,d.z);};
   auto yawError=[&]{return std::remainder(yawOf(aim.orientation)-yawOf(native.orientation),6.283185307f);};
   require(std::abs(yawError()+yawRate*scene.dt)<.00001f,"held input leads actual motor by one simulation step, even with snap enabled");
   auto sameOrientation=[](Quat a,Quat b){return length(rotate(a,{0,0,1})-rotate(b,{0,0,1}))<.0001f&&length(rotate(a,{0,1,0})-rotate(b,{0,1,0}))<.0001f;};
   require(firstPersonView(p,view)&&sameOrientation(view.orientation,originalView.orientation)&&length(view.position-originalView.position)<.0001f,"stick command cannot move or turn view ahead of native gun motor");
   auto commit=[&]{sample.tick=GetTickCount64();fillPose(pose);require(applyFirstPersonCamera(p,scene,head,true,pose),"mounted view commit");require(firstPersonView(p,view),"committed view available");};
   commit();require(sameOrientation(view.orientation,originalView.orientation),"camera commit cannot copy desired turret yaw into view");
   // Model a motor which has moved only partway, then stops at an authored
   // limit. Both first-person and the aim hook consume the real production rig.
   const auto motor=Quat::fromAxisAngle({0,1,0},-.2f);
   p.rootRotation[1]=motor.y;p.rootRotation[3]=motor.w;p.root[0]=.1f;
   native.orientation=motor*native.orientation;
   commit();const auto carried=view;
   require(sameOrientation(carried.orientation,motor*originalView.orientation),"view follows exactly the actual mounted body yaw, with HMD look retained");
   require(length(carried.position-originalView.position-Vec3{.1f,0,0})<.0001f,"eye follows real mount position only");
   require(turretAim()&&std::abs(yawError()+yawRate*scene.dt)<.00001f,"steering follows actual muzzle with bounded lead, not a stored view angle");
   const auto boundedRequest=aim.orientation;
   commit();require(sameOrientation(view.orientation,carried.orientation),"unchanged/limited motor cannot double view rotation");
   require(turretAim()&&sameOrientation(aim.orientation,boundedRequest),"repeat commits cannot create target feedback");
   head.orientation=Quat::fromAxisAngle({0,1,0},-.8f);commit();
   require(!sameOrientation(view.orientation,carried.orientation)&&turretAim()&&sameOrientation(aim.orientation,boundedRequest),"physical look remains free after mounted turn without steering gun");
   // Repeated XInput polls of one controller snapshot must not integrate twice.
   pad.sThumbRX=32767;firstPersonMovement(sample,pad,false,&p);
   require(turretAim()&&sameOrientation(aim.orientation,boundedRequest),"same input snapshot cannot advance gun twice");
   // Saturate the motor for many frames: neither a hard limit nor low FPS
   // may accumulate a target. Releasing/reversing must take effect immediately.
   for(int i=0;i<400;++i){
    sample.tick=GetTickCount64();++sample.sequence;pad.sThumbRX=32767;
    firstPersonMovement(sample,pad,false,&p);
    require(turretAim()&&std::abs(yawError()+yawRate*scene.dt)<.00001f,"limited motor cannot accumulate steering debt");
   }
   auto steer=[&](SHORT axis){sample.tick=GetTickCount64();++sample.sequence;pad.sThumbRX=axis;firstPersonMovement(sample,pad,false,&p);require(turretAim(),"steering request accepted");};
   steer(0);require(std::abs(yawError())<.00001f,"release discards all pending yaw in the first update");
   steer(-32767);require(std::abs(yawError()-yawRate*scene.dt)<.00001f,"reverse from a limit is immediate");
   steer(2000);require(std::abs(yawError())<.00001f,"neutral deadzone does not drift");
   steer(16384);require(yawError()<0&&std::abs(yawError())<yawRate*scene.dt*.6f,"partial stick uses proportional native speed");
   yawRate=100.f*circle::motor::locomotion::radians;scene.dt=.033f;steer(32767);
   require(std::abs(yawError()+yawRate*scene.dt)<.00001f,"faster native turret retains its authored speed");
   scene.dt=2.f;steer(32767);require(std::abs(yawError())<=5.001f*circle::motor::locomotion::radians,"long stalls cannot create a large turn backlog");
   scene.dt=.016f;yawRate=60.f*circle::motor::locomotion::radians;
   sample.focused=false;require(turretAim()&&std::abs(yawError())<.00001f,"focus loss cancels steering");
   sample.focused=true;require(turretAim()&&std::abs(yawError())<.00001f,"focus restore cannot replay the canceled command");
   steer(32767);sample.session++;
   require(turretAim()&&std::abs(yawError())<.00001f,"new XR session rejects previous steering");
   steer(32767);Sleep(110);sample.tick=GetTickCount64();commit();
   require(turretAim()&&std::abs(yawError())<.00001f,"fresh HMD with stale input cannot continue steering");
   steer(32767);suspendFirstPerson();commit();
   require(turretAim()&&std::abs(yawError())<.00001f,"pause/resume cancels pending steering without catch-up");
   // Recenter with a deliberately unrelated authored flat-camera heading.
   // Keep the HMD physically turned: its current heading becomes the new zero.
   const auto preRecenter=view;const auto mountBefore= native.orientation;
   recenterFirstPerson();fillPose(pose);auto flatCamera=Quat::fromAxisAngle({0,1,0},1.7f);
   pose[5]=flatCamera.y;pose[7]=flatCamera.w;sample.tick=GetTickCount64();
   require(applyFirstPersonCamera(p,scene,head,true,pose)&&firstPersonView(p,view),"mounted recenter commits");
   require(std::abs(std::remainder(yawOf(view.orientation)-yawOf(motor),6.283185307f))<.0001f,"recenter faces actual mounted body, not flat camera or old HMD offset");
   require(length(view.position-preRecenter.position)<.0001f,"recenter retains attached eye position");
   require(turretAim()&&std::abs(yawError())<.00001f&&sameOrientation(native.orientation,mountBefore),"recenter never steers actual turret");
   const auto centered=view;head.orientation=Quat::fromAxisAngle({0,1,0},-.5f);commit();
   require(!sameOrientation(view.orientation,centered.orientation)&&turretAim()&&std::abs(yawError())<.00001f,"free physical look resumes after recenter without turret steering");
   Pose wrists[2];bool tracked[2];require(!firstPersonArmTargets(p,wrists,tracked),"turret keeps native contact arms");
   float axes[2]{};require(!firstPersonWalkOwner(p.handle,p.generation)&&!firstPersonRoomscaleInput(p,axes,.016f),"no mounted roomscale motor");
   p.generation++;require(!turretAim(),"recycled actor cannot retain turret direction");p.generation--;
   p.body=BodyContext::OnFoot;strcpy_s(p.state,".?AVMove@Player@@");
   require(!turretAim(),"unmount blocks aim before next render update");
   require(firstPersonView(p,view),"last mounted view remains available at dismount");const auto exitView=view;
   pad.sThumbRX=32767;sample.sequence++;firstPersonMovement(sample,pad,false,&p);
   require(firstPersonView(p,view)&&sameOrientation(view.orientation,exitView.orientation),"held gun steering cannot become free camera turn on dismount before camera commit");
   fillPose(pose);require(applyFirstPersonCamera(p,scene,head,true,pose),"unmount returns to ordinary first person");
   pad.sThumbRX=0;sample.sequence++;firstPersonMovement(sample,pad,false,&p);Sleep(30);
   pad.sThumbRX=32767;sample.sequence++;sample.tick=GetTickCount64();firstPersonMovement(sample,pad,false,&p);
   require(firstPersonView(p,view)&&!sameOrientation(view.orientation,exitView.orientation),"free camera steering resumes after stick neutral");
   // Current state can enter TurretControl before the next camera commit.
   // First steering input must reach that gun, never the old walking view.
   const auto beforeMount=view;
   p.body=BodyContext::MountedWeapon;strcpy_s(p.state,".?AVTurretControl@Player@@");
   pad.sThumbRX=0;sample.sequence++;firstPersonMovement(sample,pad,false,&p);Sleep(30);
   pad.sThumbRX=32767;sample.sequence++;sample.tick=GetTickCount64();firstPersonMovement(sample,pad,false,&p);
   require(firstPersonView(p,view)&&sameOrientation(view.orientation,beforeMount.orientation),"first mounted poll suppresses walking view before camera classification catches up");
   fillPose(pose);require(applyFirstPersonCamera(p,scene,head,true,pose),"mount after initial input");
   native.orientation=Quat::fromAxisAngle({0,1,0},-.7f);
   require(turretAim()&&std::abs(std::atan2(rotate(aim.orientation,{0,0,1}).x,rotate(aim.orientation,{0,0,1}).z)+.7f)>.01f,"first mounted input survives initial muzzle acquisition");
   p.body=BodyContext::OnFoot;strcpy_s(p.state,".?AVMove@Player@@");fillPose(pose);applyFirstPersonCamera(p,scene,head,true,pose);
   p.body=BodyContext::MountedWeapon;strcpy_s(p.state,".?AVTurretControl@Player@@");fillPose(pose);applyFirstPersonCamera(p,scene,head,true,pose);
   native.orientation=Quat::fromAxisAngle({0,1,0},-1.f);
   require(turretAim()&&std::abs(std::atan2(rotate(aim.orientation,{0,0,1}).x,rotate(aim.orientation,{0,0,1}).z)+1.f)<.0001f,"remount captures fresh gun yaw");
   {
    std::array<unsigned char,0x4800> actor{};std::array<unsigned char,0x200> control{};
    std::array<unsigned char,0x100> state{},actorNode{},gunNode{},object{};
    std::array<uintptr_t,0x120> gunVt{};
    auto ptr=[](const auto& value){return reinterpret_cast<uintptr_t>(value.data());};
    auto put=[&](auto& value,size_t off,const auto& field){memcpy(reinterpret_cast<unsigned char*>(value.data())+off,&field,sizeof(field));};
    constexpr uintptr_t image=0x140000000;
    NativeObjectIdentity playerId{ptr(actorNode),17},gunId{ptr(gunNode),29};
    put(actorNode,8,ptr(actor));put(gunNode,8,ptr(object));put(actor,0xbc,playerId.generation);put(object,0xbc,gunId.generation);
    put(actor,0,image+0x28fd958);put(actor,0x4740,ptr(state));put(actor,0x1c60,ptr(control));
    put(state,0,image+0x28f6690);put(state,8,ptr(actor));put(control,0,image+0x28f65f8);put(control,0x108,ptr(actor));
    put(control,0x120,gunId.handle);put(control,0x128,gunId.generation);put(object,0,ptr(gunVt));
    put(gunVt,0x870,image+0x149f510);put(gunVt,0x8f0,image+0x149bea0);
    OwnedTurret owned;auto read=[](uintptr_t a,auto& value){return readField(a,value);};
    auto qualified=[&]{return ownedTurret(image,playerId,ptr(actor),ptr(control),ptr(object),read,owned);};
    require(qualified()&&owned.gun==gunId,"owned active turret qualifies");
    put(state,0,image+0x123);require(!qualified(),"non-turret state rejected");put(state,0,image+0x28f6690);
    put(control,0x108,ptr(actor)+8);require(!qualified(),"foreign controller rejected");put(control,0x108,ptr(actor));
    put(object,0xbc,uint32_t(30));require(!qualified(),"recycled turret rejected");put(object,0xbc,gunId.generation);
    put(gunVt,0x870,image+0x123);require(!qualified(),"unvalidated muzzle implementation rejected");put(gunVt,0x870,image+0x149f510);
    unsigned reads{};auto race=[&](uintptr_t a,auto& value){if(a==ptr(actor)+0x4740&&++reads==2)put(actor,0x4740,uintptr_t(0));return readField(a,value);};
    require(!ownedTurret(image,playerId,ptr(actor),ptr(control),ptr(object),race,owned),"unmount during read rejected");
   }
   puts("Turret rig: bounded analog rate, limited motor/release/reversal, snap/smooth isolation, stale/session/focus cancellation, body-aligned recenter, actual-motor-only view, contact/ownership and entry/exit passed.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--puzzle-camera")){
   using namespace thief;using namespace circlevr;
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");
   NativePlayerSample p;p.player=p.handle=1;p.generation=7;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
   strcpy_s(p.state,".?AVMove@Player@@");p.body=classifyNativeBody(p.state);
   SceneSample scene;scene.dt=.016f;scene.kind=NativeScene::GameplayCandidate;strcpy_s(scene.name,"CameraControlFixed");
   Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];fillPose(pose);
   require(applyFirstPersonCamera(p,scene,head,true,pose),"ordinary Fixed camera retains first person");
   applyPuzzleScene(scene,true);
   // Recorded authored rear view from the active wheel, not actor eye position.
   const float authored[]{7.9874f,-34.961f,241.06f,1.1625f,-.0714f,.81787f,.10402f,.5614f};
   memcpy(pose,authored,sizeof(pose));head.position.x+=1;head.orientation=Quat::fromAxisAngle({0,1,0},1.2f);
   require(!applyFirstPersonCamera(p,scene,head,true,pose)&&!memcmp(pose,authored,sizeof(pose)),"HMD cannot overwrite authored wheel view");
   Pose wrists[2];bool tracked[2];require(!firstPersonArmTargets(p,wrists,tracked),"puzzle uses native animated hands");
   scene.puzzle=false;scene.kind=NativeScene::GameplayCandidate;strcpy_s(scene.name,"CameraControlStrafe");
   require(applyFirstPersonCamera(p,scene,head,true,pose),"releasing wheel reacquires first person");
   puts("Puzzle rig: preserves recorded rear-view pose, releases controller-arm overrides and returns to first person.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--loading-handoff")){
   using namespace thief;
   EntryCameraHistory history;
   SceneSample entry;entry.dt=.016f;entry.kind=NativeScene::GameplayCandidate;
   strcpy_s(entry.name,"CameraControlStrafe");entry.manager=12;entry.generation=2;
   entry.controllerHandle=42;entry.controllerGeneration=8;
   NativeObjectIdentity chloe{55,3};
   require(!history.continues(entry,chloe,1000),"fresh launch cannot inherit a camera");
   history.record(entry,chloe,true,1000);entry.entryPresentation=true;
   require(history.continues(entry,chloe,1609),"recorded 609ms Entry retains the same camera");
   history.record(entry,chloe,true,1609);
   require(!history.continues(entry,chloe,1901),"Entry does not renew its own deadline");
   require(!history.continues(entry,{55,4},1610),"recycled player resets handoff");
   ++entry.controllerGeneration;
   require(!history.continues(entry,chloe,1610),"recycled camera resets handoff");
   --entry.controllerGeneration;entry.loading=true;
   require(!history.continues(entry,chloe,1610),"loading interrupts handoff");
   history.record(entry,chloe,false,1610);entry.loading=false;
   require(!history.continues(entry,chloe,1611),"an intervening loss of camera clears history");
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");
   SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   for(const char* state:{".?AVMove@Player@@",".?AVCover@Player@@",".?AVCrouch@Player@@",".?AVGunMove@Player@@",".?AVEdge@Player@@",".?AVSwim@Player@@"}){
    SceneSample live;live.dt=.016f;strcpy_s(live.name,"CameraControlStrafe");
    live.kind=classifyAlphaScene(live.dt,live.name,true,true,classifyNativeBody(state),state);
    require(live.kind==NativeScene::GameplayCandidate,"valid respawn state classified as gameplay");
    for(uint32_t phase:{0u,1u,2u}){
     auto s=live;applyLoadingScene(s,{1,1,phase});
     require(s.loading&&s.kind==NativeScene::Unknown&&!stereoScene(s),"true loading still excludes the old allocated actor");
    }
    for(uint32_t phase:{3u,4u,5u}){
     auto s=live;applyLoadingScene(s,{0,uint8_t(phase<5),phase});
     require(!s.loading&&s.kind==NativeScene::GameplayCandidate&&stereoScene(s)&&!controllerGuideScene(s),"first ready frame enters VR without fade timer or panels");
     float pose[8];fillPose(pose);NativePlayerSample player;player.player=player.handle=1;player.generation=1;player.rootValid=true;player.body=classifyNativeBody(state);strcpy_s(player.state,state);
     require(applyFirstPersonCamera(player,s,{{0,0,0,1},{0,1.7f,0}},true,pose),"camera available on same gameplay handoff frame");
    }
   }
   for(bool live:{false,true})for(bool root:{false,true}){
    SceneSample s;s.dt=.016f;s.kind=classifyAlphaScene(s.dt,"CameraControlStrafe",live,root,BodyContext::Unknown,".?AVEntry@Player@@");
    applyLoadingScene(s,{0,1,4});require(s.loading&&!stereoScene(s),"initialization/invalid actors cannot skip loader");
   }
   SceneSample paused;paused.dt=0;paused.kind=NativeScene::Paused;
   applyLoadingScene(paused,{0,1,4});require(paused.loading&&!stereoScene(paused),"stopped scene cannot masquerade as playable fade tail");
   applyLoadingScene(paused,{});paused.kind=NativeScene::Paused;require(!stereoScene(paused)&&controllerGuideScene(paused),"manual pause still uses cinema and guides");
   SceneSample film;film.dt=.016f;film.kind=NativeScene::Cutscene;film.filmImage=true;strcpy_s(film.name,"CameraControlAnimated");
   applyLoadingScene(film,{0,1,4});require(film.kind==NativeScene::Cutscene&&film.filmImage&&!film.loading,"real films remain films after loading fade");
   film.nativeMovieOverlay=true;require(!stereoCinemaScene(film),"video/title overlay remains flat");
   puts("Loading handoff: first ready respawn/cover/crouch/aim/traversal frame; true-load/invalid-actor guards, manual pause and cinema passed.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--tracking-pause")){
   using namespace thief;using namespace circlevr;
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ARM_IK",L"1");
   NativePlayerSample p;p.player=p.handle=1;p.generation=7;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
   strcpy_s(p.state,".?AVMove@Player@@");p.body=classifyNativeBody(p.state);
   SceneSample scene;scene.kind=NativeScene::GameplayCandidate;Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];fillPose(pose);
   auto& input=hands::testHands;input.focused=input.headTracked=true;input.session=1;input.tick=GetTickCount64();
   for(auto& h:input.hands){h.tracked=true;h.grip.orientation.w=1;h.grip.position={.2f,1.4f,-.3f};}
   require(applyFirstPersonCamera(p,scene,head,true,pose),"live VR camera acquired");
   presenceState::active=presenceState::headKnown=presenceState::blocked=true;
   Sleep(180);input.tick=GetTickCount64();
   Pose wrists[2];bool tracked[2];
   require(firstPersonActive()&&firstPersonArmTargets(p,wrists,tracked)&&tracked[0]&&tracked[1],"headset loss cannot age out retained controller arms");
   scene.dt=.016f;fillPose(pose);
   require(applyFirstPersonCamera(p,scene,head,true,pose),"continuing gameplay still accepts VR view during recovery");
   auto other=p;++other.generation;
   require(!firstPersonArmTargets(other,wrists,tracked),"retained pose cannot leak to another actor generation");
   strcpy_s(p.state,".?AVEdge@Player@@");p.body=classifyNativeBody(p.state);
   require(!firstPersonArmTargets(p,wrists,tracked),"native climbing contact remains authoritative during recovery");
   scene.kind=NativeScene::Paused;scene.dt=0;fillPose(pose);
   require(!applyFirstPersonCamera(p,scene,head,true,pose),"manual pause keeps its normal menu route");
   presenceState::active=presenceState::headKnown=presenceState::blocked=false;
   puts("Tracking-loss rig: retained VR arms, continued gameplay, native contact/actor guards and manual menu route passed.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--native-hands")){
   using namespace thief;using namespace circlevr;
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"1");
   SetEnvironmentVariableW(L"THIEF_ARM_IK",L"1");setFirstPersonNativeWalkReady(true);
   NativePlayerSample p;p.player=p.handle=1;p.generation=7;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
   strcpy_s(p.state,".?AVGunMove@Player@@");p.body=classifyNativeBody(p.state);
   SceneSample scene;scene.kind=NativeScene::GameplayCandidate;Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];
   auto& input=hands::testHands;input.focused=input.headTracked=true;input.session=1;input.tick=GetTickCount64();
   for(auto& h:input.hands){h.tracked=true;h.grip.orientation.w=1;h.grip.position={.2f,1.4f,-.3f};}
   auto commit=[&]{fillPose(pose);require(applyFirstPersonCamera(p,scene,head,true,pose),"native interaction retains VR view");};
   commit();Pose targets[2],view;bool tracked[2];Quat heading;float axes[2]{};
   require(firstPersonArmTargets(p,targets,tracked),"armed/default GunMove has controller arms");
   testNativeHands=true;
   require(!firstPersonArmTargets(p,targets,tracked)&&!tracked[0]&&!tracked[1],"native reach rejects controller wrists immediately, even before next camera commit");
   require(!firstPersonStandingWalkOrientation(p,heading)&&!firstPersonStandingUpperOrientation(p,heading),"native reach releases body/torso facing overrides");
   require(!firstPersonRoomscaleInput(p,axes,.016f),"physical steps cannot drag actor out of authored reach");
   commit();require(firstPersonView(p,view),"native interaction still has a current HMD view");
   head.orientation=Quat::fromAxisAngle({0,1,0},.7f);commit();Pose turned;require(firstPersonView(p,turned),"physical look remains free");
   require(dot(rotate(view.orientation,{0,0,1}),rotate(turned.orientation,{0,0,1}))<.9f,"native hand ownership cannot lock head orientation");
   testNativeHands=false;require(firstPersonArmTargets(p,targets,tracked),"controller hands return after native task");
   puts("Native hands rig: immediate wrist/body/motor handoff, uninterrupted HMD camera and free-hand return passed.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--rope-facing")){
   using namespace thief;using namespace circlevr;
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_SNAP_TURN",L"1");SetEnvironmentVariableW(L"THIEF_SNAP_ANGLE",L"30");
   setFirstPersonRopeFacingReady(true);
   NativePlayerSample p;p.player=p.handle=1;p.generation=5;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
   SceneSample scene;scene.kind=NativeScene::GameplayCandidate;
   Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];Quat wanted{};
   auto apply=[&](const char* state){strcpy_s(p.state,state);p.body=classifyNativeBody(state);fillPose(pose);return applyFirstPersonCamera(p,scene,head,true,pose);};
   auto& controls=hands::testHands;controls.focused=controls.headTracked=true;controls.session=1;
   auto input=[&](SHORT turn=0){controls.tick=GetTickCount64();++controls.sequence;XINPUT_GAMEPAD pad{};pad.sThumbRX=turn;firstPersonMovement(controls,pad,false,&p);};
   require(apply(".?AVMove@Player@@"),"initialize normal view");input();
   require(!firstPersonRopeOrientation(p,wanted),"walking never acquires rope motor");
   const auto nativeYaw=Quat::fromAxisAngle({0,1,0},-1.2f);memcpy(p.rootRotation,&nativeYaw,16);
   require(apply(".?AVGrapple@Player@@"),"catch initially has native alignment debt");Sleep(5);
   require(apply(".?AVFreeRope@Player@@"),"enter free rope");input();
   require(firstPersonRopeOrientation(p,wanted),"idle hanging acquires facing without grip or stick");
   require(length(rotate(wanted,{0,0,1})-Vec3{0,0,1})<.0001f,"catch cannot redirect the HMD toward old body heading");
   for(unsigned i=0;i<100;++i){
    const float t=float(i)*.08f;
    // Physical turn crosses +/-180; head pitch/roll must not enter facing.
    head.orientation=Quat::fromAxisAngle({0,1,0},t)*Quat::fromAxisAngle({1,0,0},.4f)*Quat::fromAxisAngle({0,0,1},.3f);
    apply(".?AVFreeRope@Player@@");input();require(firstPersonRopeOrientation(p,wanted),"tracked free rope view");
    auto expected=rotate(Quat{pose[4],pose[5],pose[6],pose[7]},{0,0,1});expected.y=0;expected=expected*(1.f/length(expected));
    require(length(rotate(wanted,{0,0,1})-expected)<.0001f,"motor follows level physical gaze");
    // Native body catches up and tilts with the pendulum. No second camera yaw.
    const auto body=wanted*Quat::fromAxisAngle({1,0,0},.6f*std::sin(t));memcpy(p.rootRotation,&body,16);
    Sleep(2);apply(".?AVFreeRope@Player@@");
    auto actual=rotate(Quat{pose[4],pose[5],pose[6],pose[7]},{0,0,1});actual.y=0;actual=actual*(1.f/length(actual));
    require(length(actual-expected)<.0001f,"pendulum body following never turns view twice");
   }
   input();firstPersonRopeOrientation(p,wanted);const auto before=rotate(wanted,{0,0,1});
   input(32767);require(firstPersonRopeOrientation(p,wanted),"stick turn facing ready before next camera commit");
   require(dot(before,rotate(wanted,{0,0,1}))<.9f,"right stick turns rope body with neutral left stick and no grips");
   const auto after=rotate(wanted,{0,0,1});memcpy(p.rootRotation,&wanted,16);apply(".?AVFreeRope@Player@@");
   firstPersonRopeOrientation(p,wanted);require(length(after-rotate(wanted,{0,0,1}))<.0001f,"stick yaw applied exactly once");
   p.player=2;require(firstPersonRopeOrientation(p,wanted),"relocated player address with same live identity remains valid");
   ++p.generation;require(!firstPersonRopeOrientation(p,wanted),"recycled generation rejected");--p.generation;
   controls.focused=false;require(!firstPersonRopeOrientation(p,wanted),"focus loss releases body following");controls.focused=true;
   controls.headTracked=false;require(!firstPersonRopeOrientation(p,wanted),"missing HMD tracking rejected");controls.headTracked=true;
   ++controls.session;require(!firstPersonRopeOrientation(p,wanted),"old rig rejects new XR session");--controls.session;
   controls.tick=GetTickCount64()-200;require(!firstPersonRopeOrientation(p,wanted),"stale tracking rejected");input();
   for(const char* state:{".?AVWallRope@Player@@",".?AVEdge@Player@@",".?AVJump@Player@@",".?AVGrapple@Player@@",".?AVSwim@Player@@"}){
    strcpy_s(p.state,state);p.body=classifyNativeBody(state);require(!firstPersonRopeOrientation(p,wanted),"constrained wall/ledge and detached actions stay native");
   }
   apply(".?AVFreeRope@Player@@");setFirstPersonRopeFacingReady(false);require(!firstPersonRopeOrientation(p,wanted),"failed hook installation leaves original route");
   puts("Free rope: idle HMD/stick facing, wrap/pitch/roll, no body-view feedback, native wall/edge exclusions and owner/tracking guards passed (production rig, offline).");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--push-pull")){
   using namespace thief;using namespace circlevr;
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"1");
   SetEnvironmentVariableW(L"THIEF_SNAP_TURN",L"1");SetEnvironmentVariableW(L"THIEF_SNAP_ANGLE",L"30");
   static_assert(classifyNativeBody(".?AVPushPull@Player@@")==BodyContext::PushPull);
   static_assert(!trackedFirstPersonArms(BodyContext::PushPull));
   NativePlayerSample p;p.player=p.handle=1;p.generation=1;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
   p.body=BodyContext::OnFoot;strcpy_s(p.state,".?AVMove@Player@@");
   SceneSample scene;scene.kind=NativeScene::GameplayCandidate;
   Pose head{{0,0,0,1},{0,1.7f,0}},view;float pose[8];fillPose(pose);
   require(applyFirstPersonCamera(p,scene,head,true,pose),"push fixture acquires ground view");
   auto& controls=hands::testHands;controls.focused=true;controls.tick=GetTickCount64();controls.sequence=1;controls.session=1;
   for(auto& hand:controls.hands){hand.tracked=true;hand.grip.orientation.w=1;}
   // The input poll can see attachment before the next camera commit.
   p.body=BodyContext::PushPull;strcpy_s(p.state,".?AVPushPull@Player@@");
   XINPUT_GAMEPAD pad{};pad.sThumbLX=12000;pad.sThumbLY=23000;pad.sThumbRX=32767;pad.sThumbRY=14000;pad.wButtons=XINPUT_GAMEPAD_Y;
   firstPersonMovement(controls,pad,false,&p);
   require(pad.sThumbLX==12000&&pad.sThumbLY==23000&&pad.sThumbRX==32767&&pad.sThumbRY==0&&pad.wButtons==XINPUT_GAMEPAD_Y,"attachment keeps both native sticks/interaction, clears vertical camera axis");
   fillPose(pose,Quat::fromAxisAngle({0,1,0},-2.f));applyFirstPersonCamera(p,scene,head,true,pose);
   require(firstPersonView(p,view)&&closeFloat(view.orientation.y,0),"right stick never snaps view on first attachment poll");
   require(!firstPersonWalkOwner(p.handle,p.generation),"cart never enters free walking motor");
   Pose targets[2];bool tracked[2];require(!firstPersonArmTargets(p,targets,tracked),"cart contact hands are not overwritten by free IK");
   head.orientation=Quat::fromAxisAngle({0,1,0},.4f);
   auto body=Quat::fromAxisAngle({0,1,0},.6f);memcpy(p.rootRotation,&body,sizeof(body));
   fillPose(pose,Quat::fromAxisAngle({0,1,0},2.f));applyFirstPersonCamera(p,scene,head,true,pose);
   require(firstPersonView(p,view)&&closeFloat(view.orientation.y,std::sin(.5f)),"actual body yaw and independent HMD look add once, authored orbit ignored");
   const auto before=view;
   pad={};pad.sThumbRX=-32767;controls.sequence++;firstPersonMovement(controls,pad,false,&p);
   fillPose(pose);applyFirstPersonCamera(p,scene,head,true,pose);firstPersonView(p,view);
   require(pad.sThumbRX==-32767&&closeFloat(view.orientation.y,before.orientation.y),"blocked native cart cannot turn camera independently");
   head.orientation=Quat::fromAxisAngle({0,1,0},-.3f);fillPose(pose);applyFirstPersonCamera(p,scene,head,true,pose);firstPersonView(p,view);
   require(closeFloat(view.orientation.y,std::sin(.15f)),"physical look remains free while attached");
   // Release restores ordinary snap-turn without a native turn request.
   p.body=BodyContext::OnFoot;strcpy_s(p.state,".?AVMove@Player@@");fillPose(pose);applyFirstPersonCamera(p,scene,head,true,pose);firstPersonView(p,view);
   const auto release=view.orientation;pad={};pad.sThumbRX=32767;controls.sequence++;firstPersonMovement(controls,pad,false,&p);
   fillPose(pose);applyFirstPersonCamera(p,scene,head,true,pose);firstPersonView(p,view);
   const auto expected=normalize(Quat::fromAxisAngle({0,1,0},-30.f*3.14159265359f/180.f)*release);
   require(pad.sThumbRX==0&&closeFloat(view.orientation.y,expected.y)&&closeFloat(view.orientation.w,expected.w),"release restores ordinary snap turning");
   puts("PushPull native steering, first-poll handoff, attached view, free HMD look/contact arms and release checks passed.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--crouch-legs")){
   using namespace circlevr;namespace cp=thief::crouchpose;
   // A nearly reversed leg direction is NOT an exact180-degree rotation.
   // The previous antiparallel cutoff left millimetres of foot error and
   // made the entire upright crouch fall back to the native crawling pose.
   for(float angle:{3.13f,3.135f,3.14f,3.14159265f})for(Vec3 axis:{Vec3{0,1,0},Vec3{0,0,1},normalize(Vec3{1,2,3})}){
    const Vec3 from=normalize(cross(axis,Vec3{.3f,-.9f,.1f}));
    const Vec3 to=rotate(Quat::fromAxisAngle(axis,angle),from);
    require(length(rotate(cp::between(from,to),from)-to)<.00001f,"near-antiparallel rotation reaches actual target, not approximate180-degree direction");
   }
   for(float scale:{.5f,1.f,2.f})for(float heading:{-2.f,0.f,1.4f})for(float side:{-1.f,1.f}){
    const Pose carrier{Quat::fromAxisAngle({0,1,0},heading),{10,2,-8}};
    Pose old[3]{{{},Vec3{side*.1f,.78f,0}*scale},{{},Vec3{side*.1f,.39f,.25f}*scale},{{},Vec3{side*.1f,.04f,-.03f}*scale}};
    old[0].orientation=cp::between({0,0,side},old[1].position-old[0].position);
    old[1].orientation=cp::between({0,0,side},old[2].position-old[1].position);
    old[2].orientation=Quat::fromAxisAngle({1,0,0},.1f);
    for(auto& p:old)p=compose(carrier,p);
    Pose out[3];const auto drop=Vec3{0,-cp::extraDepth(.3f*scale,scale),0};
    require(cp::lowerLeg(old,drop,rotate(carrier.orientation,{0,0,1}),out),"deeper crouch solves both anatomical legs at different scales/headings");
    require(closeFloat(drop.y,-.48f*scale)&&length(out[0].position-old[0].position-drop)<.0001f,"pelvis/hip requests48cm total (10cm deeper) in metres");
    require(length(out[2].position-old[2].position)<.0001f&&out[2].orientation==old[2].orientation,"foot contact and rotation remain unchanged");
    Pose rebuilt=out[0];
    for(unsigned k=1;k<3;++k){
     const auto local=compose(inverse(old[k-1]),old[k]);
     const Pose corrected{normalize(conjugate(out[k-1].orientation)*out[k].orientation),local.position};
     rebuilt=compose(rebuilt,corrected);
     require(length(rebuilt.position-out[k].position)<.0001f,"native local translation/bone length reaches knee and planted foot after rotation-only solve");
    }
    require(closeFloat(cp::extraDepth(0,scale),0)&&closeFloat(cp::extraDepth(.1f*scale,scale),.24f*scale),"additional drop blends with crouch entry");
    require(!cp::lowerLeg(old,{0,5*scale,0},{0,0,1},out),"unreachable foot rejects visual override rather than stretching leg");
   }
   for(float scale:{.5f,1.f,2.f}){
    require(cp::footPositionValid(.0015f*scale,scale),"millimetre native float error cannot roll back whole torso");
    require(!cp::footPositionValid(.01f*scale,scale)&&!cp::footPositionValid(NAN,scale),"centimetre drift and invalid foot coordinates still reject");
   }
   // Same rotations at remote world coordinates, with feet on uneven/tilted
   // ground. Reconstruct using untouched native local bone translations.
   for(float tilt:{-.3f,0.f,.3f})for(float step:{0.f,.1f,.2f}){
    const Pose carrier{Quat::fromAxisAngle({0,0,1},tilt)*Quat::fromAxisAngle({0,1,0},1.3f),{-72,19,-871}};
    Pose legs[2][3]{};
    for(unsigned h=0;h<2;++h){const float x=h?.1f:-.1f;
     legs[h][0].position={x,.78f,0};legs[h][1].position={x,.39f,.25f};legs[h][2].position={x,.04f+(h?step:0),-.03f};
     legs[h][0].orientation=cp::between({0,0,1},legs[h][1].position-legs[h][0].position);
     legs[h][1].orientation=cp::between({0,0,1},legs[h][2].position-legs[h][1].position);
     for(auto& bone:legs[h])bone=compose(carrier,bone);
    }
    const float depth=cp::commonDepth(legs,.48f);require(depth>0,"remote uneven ground supplies a reachable crouch");
    for(const auto& leg:legs){Pose out[3];require(cp::lowerLeg(leg,{0,-depth,0},rotate(carrier.orientation,{0,0,1}),out),"remote leg solve succeeds");
     auto rebuilt=out[0];
     for(unsigned k=1;k<3;++k){
      const Vec3 local=rotate(conjugate(leg[k-1].orientation),leg[k].position-leg[k-1].position);
      rebuilt=compose(rebuilt,{normalize(conjugate(out[k-1].orientation)*out[k].orientation),local});
     }
     require(length(rebuilt.position-leg[2].position)<.0005f,"remote planted foot reconstructs within half a millimetre");
    }
   }
   // Regression: asymmetric/raised animated feet cannot reach the full
   // requested drop. Previously one failure discarded both legs' lowering.
   for(float scale:{.5f,1.f,2.f})for(float tilt:{-.2f,0.f,.2f}){
    const Pose carrier{Quat::fromAxisAngle({0,0,1},tilt),{8,3,-4}};
    Pose legs[2][3]{};
    for(unsigned h=0;h<2;++h){
     const float x=h?.1f:-.1f;
     legs[h][0].position=Vec3{x,.58f,0}*scale;
     legs[h][1].position=Vec3{x,.15f,.15f}*scale;
     legs[h][2].position=Vec3{x,.08f,-.1f}*scale;
     legs[h][0].orientation=cp::between({0,0,1},legs[h][1].position-legs[h][0].position);
     legs[h][1].orientation=cp::between({0,0,1},legs[h][2].position-legs[h][1].position);
     for(auto& bone:legs[h])bone=compose(carrier,bone);
    }
    const float depth=cp::commonDepth(legs,.38f*scale);
    require(depth>.20f*scale&&depth<.38f*scale,"unreachable full depth retains a substantial common crouch instead of standing back up");
    for(const auto& leg:legs){
     Pose lowered[3]{};
     require(cp::lowerLeg(leg,{0,-depth,0},rotate(carrier.orientation,{0,0,1}),lowered),"both legs reach common depth on tilted platform");
     require(length(lowered[2].position-leg[2].position)<.0001f,"limited crouch keeps actual foot contact");
     require(std::abs(length(lowered[1].position-lowered[0].position)-length(leg[1].position-leg[0].position))<.0001f,"limited crouch keeps thigh length");
     require(std::abs(length(lowered[2].position-lowered[1].position)-length(leg[2].position-leg[1].position))<.0001f,"limited crouch keeps shin length");
    }
    float previous=0;
    for(unsigned n=0;n<=40;++n){const float d=cp::commonDepth(legs,n*.01f*scale);
     require(d>=previous-.00001f&&d-previous<=.0101f*scale,"reachable depth saturates continuously instead of snapping to zero");previous=d;}
    require(cp::commonDepth(legs,NAN)==0&&cp::commonDepth(legs,-1)==0,"invalid depth is rejected");
   }
   puts("Crouch legs: full/limited common drop, tilted platforms, continuous saturation, planted feet and unchanged bone lengths passed.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--ground-carrier")){
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"1");
   SetEnvironmentVariableW(L"THIEF_ARM_IK",L"1");SetEnvironmentVariableW(L"THIEF_WORLD_SCALE",L"1");
   SetEnvironmentVariableW(L"THIEF_AVATAR_EYE_HEIGHT",L"1.65");
   thief::setFirstPersonNativeWalkReady(true);
   thief::NativePlayerSample p;p.player=p.handle=1;p.generation=1;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
   // StrafeMelee shares the free-ground path and has no native posture query;
   // no game code or fake executable signatures are needed by this fixture.
   strcpy_s(p.state,".?AVStrafeMelee@Player@@");p.body=thief::classifyNativeBody(p.state);
   thief::SceneSample scene;scene.kind=thief::NativeScene::GameplayCandidate;
   circlevr::Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];
   auto& sample=circle::motor::hands::testHands;sample.focused=true;sample.session=1;
   for(unsigned h=0;h<2;++h){sample.hands[h].tracked=true;sample.hands[h].grip.orientation.w=1;
    sample.hands[h].grip.position={h?.2f:-.2f,1.45f,-.3f};}
   auto commit=[&]{fillPose(pose);require(thief::applyFirstPersonCamera(p,scene,head,true,pose),"ground camera active");};
   commit();sample.tick=GetTickCount64();float axes[2]{0,-1};
   require(thief::firstPersonRoomscaleInput(p,axes,.02f),"manual free-ground input enables floor comfort");commit();
   const float eyeHeight=pose[1];float maxHandError{},maxBodyError{},maxFloorOffset{},maxRebuildError{},oldRebuildError{};
   for(unsigned n=0;n<28;++n){
    Sleep(12);sample.tick=GetTickCount64();++sample.sequence;
    require(thief::firstPersonRoomscaleInput(p,axes,.02f),"ground input retained");
    p.root[0]+=.015f;p.root[1]=n<14?float(n/3)*.06f:float((27-n)/3)*.06f;
    circlevr::Pose hands[2],carrier,upper;circlevr::Vec3 floor;bool tracked[2],headAnchored{};uint64_t epoch{};
    require(thief::firstPersonArmTargets(p,hands,tracked,&carrier)&&tracked[0]&&tracked[1],"arms before camera commit");
    require(thief::firstPersonUpperFrame(p,upper,headAnchored,epoch,&floor),"upper frame before camera commit");
    commit();
    maxHandError=std::max(maxHandError,std::abs((hands[0].position.y-pose[1])+.25f));
    maxBodyError=std::max(maxBodyError,std::abs((pose[1]-upper.position.y)-eyeHeight));
    maxFloorOffset=std::max(maxFloorOffset,std::abs(pose[1]-p.root[1]-eyeHeight));
    // A later native skin pass rebuilds WORLD joints from actual local poses
    // and its own carrier, discarding our temporary world cache. Exercise
    // that rebuild with the production floor sample and tracked-hand targets.
    // Tilt/yaw the carrier: world-up compensation must stay world-up even on
    // sloping ground, without cancelling native leg rotation or translation.
    using namespace circlevr;
    const Pose nativeCarrier{normalize(Quat::fromAxisAngle({0,1,0},n*.19f)*Quat::fromAxisAngle({1,0,0},.23f)),{p.root[0],p.root[1],p.root[2]}};
    const Pose rootLocal{Quat::fromAxisAngle({0,0,1},.14f),{.02f,.85f,.04f}};
    const auto rootWorld=compose(nativeCarrier,rootLocal);
    const Pose shiftedRoot{rootWorld.orientation,rootWorld.position+floor};
    const auto encoded=thief::encodeVisualRoot(nativeCarrier,shiftedRoot);
    const auto rebuiltRoot=compose(nativeCarrier,encoded);
    const Pose torso{upper.orientation,upper.position+rotate(upper.orientation,{0,1.12f,0})};
    const auto torsoLocal=compose(inverse(shiftedRoot),torso);
    const auto rebuiltTorso=compose(rebuiltRoot,torsoLocal);
    maxRebuildError=std::max(maxRebuildError,length(rebuiltTorso.position-torso.position));
    require(length(rotate(rebuiltTorso.orientation,{0,1,0})-Vec3{0,1,0})<.0001f,"standing torso stays upright after native root reevaluation");
    for(unsigned h=0;h<2;++h){
     const auto solvedWrist=compose(inverse(torso),hands[h]);
     const auto rebuiltWrist=compose(rebuiltTorso,solvedWrist);
     maxRebuildError=std::max(maxRebuildError,length(rebuiltWrist.position-hands[h].position));
     const auto oldWrist=compose(compose(rootWorld,torsoLocal),solvedWrist);
     oldRebuildError=std::max(oldRebuildError,length(oldWrist.position-hands[h].position));
    }
    const Pose legLocal{Quat::fromAxisAngle({1,0,0},n*.03f),{.1f,-.3f,.04f}};
    const auto legBefore=compose(rootWorld,legLocal),legAfter=compose(rebuiltRoot,legLocal);
    require(length(legAfter.position-legBefore.position-floor)<.0001f&&length(rotate(legAfter.orientation,{0,0,1})-rotate(legBefore.orientation,{0,0,1}))<.0001f,"native legs keep their animated pose with only the shared visual floor translation");
   }
   printf("Ground carrier: hand/view drift=%.6fm body/view drift=%.6fm floor correction=%.6fm\n",maxHandError,maxBodyError,maxFloorOffset);
   require(maxFloorOffset>.01f,"test actually traverses filtered stair heights");
   require(maxHandError<.0001f,"hands and rendered camera share one floor sample");
   require(maxBodyError<.0001f,"upper body and rendered camera share one floor sample");
   printf("Standing native rebuild: persistent error=%.6fm old cache-only error=%.6fm\n",maxRebuildError,oldRebuildError);
   require(maxRebuildError<.0001f&&oldRebuildError>.01f,"persistent root keeps torso/hands at camera targets when old cache-only correction would be lost");
   // Continuous slopes, stop/settle, and physical head height use the same
   // phase contract. A physical crouch must not be fed through the floor filter.
   for(unsigned n=0;n<18;++n){
    Sleep(12);sample.tick=GetTickCount64();p.root[1]+=.014f;
    thief::firstPersonRoomscaleInput(p,axes,.02f);
    circlevr::Pose hands[2],carrier,upper;bool tracked[2],anchored{};uint64_t epoch{};
    thief::firstPersonArmTargets(p,hands,tracked,&carrier);thief::firstPersonUpperFrame(p,upper,anchored,epoch);commit();
    require(closeFloat(pose[1],carrier.position.y)&&closeFloat(pose[1]-upper.position.y,eyeHeight),"slope uses one visual carrier");
   }
   const auto crouchStart=pose[1];head.position.y-=.2f;
   for(auto& hand:sample.hands)hand.grip.position.y-=.2f;
   commit();require(closeFloat(pose[1]-crouchStart,-.05f),"bounded physical crouch is immediate and not floor-smoothed");
   head.position.y+=.2f;for(auto& hand:sample.hands)hand.grip.position.y+=.2f;
   // A moving parent's WORLD heave must not become stair smoothing again.
   ++p.generation;p.parent.valid=true;p.parent.binding=11;p.parent.rotation[3]=1;
   p.parent.local[1]=.5f;p.root[1]=.5f;commit();
   for(unsigned n=0;n<12;++n){
    Sleep(12);sample.tick=GetTickCount64();thief::firstPersonRoomscaleInput(p,axes,.02f);
    p.parent.position[1]=.18f*std::sin(n*.6f);p.root[1]=.5f+p.parent.position[1];
    circlevr::Pose hands[2],carrier,upper;circlevr::Vec3 floor;bool tracked[2],anchored{};uint64_t epoch{};
    thief::firstPersonArmTargets(p,hands,tracked,&carrier);thief::firstPersonUpperFrame(p,upper,anchored,epoch,&floor);commit();
    require(circlevr::length(floor)<.0001f&&closeFloat(pose[1]-p.root[1],eyeHeight),"platform motion stays immediate without false floor lag");
    require(closeFloat(pose[1],carrier.position.y),"platform camera stays in arm solve phase");
   }
   // Native airborne/traversal states cannot consume a previous stair offset.
   p.parent={};strcpy_s(p.state,".?AVJump@Player@@");p.body=thief::classifyNativeBody(p.state);
   sample.tick=GetTickCount64();require(!thief::firstPersonRoomscaleInput(p,axes,.02f),"jump suspends ground follow");commit();
   const float jumpStart=pose[1];p.root[1]+=.2f;commit();require(closeFloat(pose[1]-jumpStart,.2f),"jump translation is not stair-smoothed");
   puts("Ground carrier integration passed (production rig, offline only).");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--cinematic-input")){
   thief::SceneSample scene{};scene.kind=thief::NativeScene::Cutscene;scene.dt=.016f;
   thief::NativePlayerSample player{};player.player=1;player.rootValid=true;strcpy_s(player.state,".?AVMelee@Player@@");player.body=thief::BodyContext::Melee;
   require(thief::cinematicPlayerActions(scene,player),"authored melee camera retains player actions");
   scene.kind=thief::NativeScene::Paused;require(!thief::cinematicPlayerActions(scene,player),"pause overrides allocated player");
   scene.kind=thief::NativeScene::Unknown;require(!thief::cinematicPlayerActions(scene,player),"loading/unknown cannot acquire actions");
   scene.kind=thief::NativeScene::Cutscene;scene.dt=0;require(!thief::cinematicPlayerActions(scene,player),"stopped cutscene cannot acquire actions");scene.dt=.016f;
   scene.mainMenu=true;require(!thief::cinematicPlayerActions(scene,player),"animated main menu retains menu buttons");scene.mainMenu=false;
   scene.nativeMovieOverlay=true;require(!thief::cinematicPlayerActions(scene,player),"video/text card retains cinema controls");scene.nativeMovieOverlay=false;
   player.rootValid=false;require(!thief::cinematicPlayerActions(scene,player),"invalid player origin rejects actions");player.rootValid=true;
   player.player=0;require(!thief::cinematicPlayerActions(scene,player),"menu without live player rejects actions");player.player=1;
   for(const char* name:{".?AVFrontEnd@Player@@",".?AVEntry@Player@@",".?AVDeath@Player@@",""}){
    strcpy_s(player.state,name);player.body=thief::classifyNativeBody(name);require(!thief::cinematicPlayerActions(scene,player),"non-playable/invalid state cannot acquire actions");
   }
   puts("Cinematic input admission: owned playable actor, menu/pause/video/loading exclusions passed (offline).");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--ledge-yaw")){
   namespace loc=circle::motor::locomotion;
   // Recorded opposite-ledge launches: the user already faces ~-100deg,
   // body turns from +90 to -90, and old code added that half-turn AGAIN.
   // Cover both native rotation arcs and angle-wrap signs, independent of scene.
   for(float initialBody:{-179.f,-90.f,0.f,90.f,179.f})for(float arc:{-180.f,180.f})for(float error:{-25.f,0.f,25.f}){
    thief::TraversalViewYaw turn;float view=initialBody;
    turn.update(true,true,initialBody,view,1000,false);
    view=loc::wrap(initialBody+arc+error);const float chosen=view;
    turn.beginFlight();
    for(unsigned i=1;i<=40;++i){
     const float body=loc::wrap(initialBody+arc*i/40.f);
     view=loc::wrap(view+turn.update(true,true,body,view,1000+i*20,true,.16f,360.f,true));
     require(std::abs(loc::wrap(view-chosen))<=std::abs(error)+.01f,"opposite jump cannot add another half-turn to an already-directed view");
    }
    const float target=loc::wrap(initialBody+arc);
    const float catchError=std::abs(loc::wrap(target-view));
    require(catchError<=std::abs(error)+.01f,"catch may need only the residual aim error, not a second half-turn");
    turn.reset();turn.update(true,true,target,view,1820,false);
    for(unsigned i=1;i<=65;++i)view=loc::wrap(view+turn.update(true,true,target,view,1820+i*20,false));
    require(std::abs(loc::wrap(target-view))<.1f,"catch still aligns smoothly to the new ledge");
   }
   // No anticipatory turn: retain the requested soft native yaw following.
   thief::TraversalViewYaw follow;float view=0;
   follow.update(true,true,0,0,1000,false);follow.beginFlight();
   for(unsigned i=1;i<=40;++i){
    const float d=follow.update(true,true,90.f*i/40.f,view,1000+i*20,true,.16f,360.f,true);
    require(d>=0&&d<=7.2f,"unanticipated body turn remains bounded and monotonic");view+=d;
   }
   for(unsigned i=41;i<=110;++i)view+=follow.update(true,true,90,view,1000+i*20,true,.16f,360.f,true);
   require(std::abs(view-90)<.1f,"body turn not already performed by the player remains effective");
   const float looked=view+30;view=looked;
   view+=follow.update(true,true,90,view,3220,true,.16f,360.f,true);
   require(std::abs(view-looked)<.01f,"look during flight stays free");
   follow.pause();require(follow.update(true,true,-90,view,9000,true,.16f,360.f,true)==0,"resume cannot replay an unobserved half-turn");

   // Exercise the production wiring as well: physical look and right-stick
   // look, two directions, airborne state changes, native orbit changes/catch.
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"0");
   SetEnvironmentVariableW(L"THIEF_SNAP_TURN",L"1");SetEnvironmentVariableW(L"THIEF_SNAP_ANGLE",L"30");
   auto yaw=[](float d){return circlevr::Quat::fromAxisAngle({0,1,0},d*loc::radians);};
   auto heading=[](circlevr::Quat q){const auto f=circlevr::rotate(q,{0,0,1});return std::atan2(f.x,f.z)/loc::radians;};
   for(int stick=0;stick<2;++stick){
    thief::NativePlayerSample p;p.player=p.handle=100+stick;p.generation=1;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
    thief::SceneSample scene;scene.kind=thief::NativeScene::GameplayCandidate;strcpy_s(scene.name,"CameraControlEdge");
    circlevr::Pose head{{0,0,0,1},{0,1.7f,0}},out;float pose[8];
    auto apply=[&](const char* state,float b){
     strcpy_s(p.state,state);p.body=thief::classifyNativeBody(state);const auto body=yaw(b);memcpy(p.rootRotation,&body,sizeof(body));
     fillPose(pose,yaw(b+53)); // native third-person orbit is deliberately wrong
     require(thief::applyFirstPersonCamera(p,scene,head,true,pose)&&thief::firstPersonView(p,out),"ledge flight stays first person");
    };
    // Acquire with matching native/body heading; settle initial catch first.
    fillPose(pose);strcpy_s(p.state,".?AVEdge@Player@@");p.body=thief::classifyNativeBody(p.state);
    require(thief::applyFirstPersonCamera(p,scene,head,true,pose),"acquire ledge fixture");
    if(stick){
     circle::motor::hands::Snapshot controls;controls.focused=true;controls.session=controls.bindingsEpoch=1;
     for(int n=0;n<6;++n){for(short x:{short(0),short(32767)}){
      Sleep(2);apply(".?AVEdge@Player@@",0);XINPUT_GAMEPAD pad{};pad.sThumbRX=x;controls.sequence++;controls.tick=GetTickCount64();
      thief::firstPersonMovement(controls,pad,false);
     }}
    }else head.orientation=yaw(180);
    apply(".?AVEdge@Player@@",0);const float launch=heading(out.orientation);
    printf("Ledge fixture input=%s launchYaw=%.3f\n",stick?"stick":"head",launch);
    require(std::abs(std::abs(launch)-180)<.01f,"fixture physically/stick turns to the opposite ledge");
    const float arc=stick?-180.f:180.f;
    for(unsigned i=0;i<=30;++i){
     Sleep(4);p.root[2]+=.03f;
     strcpy_s(scene.name,i<10?"CameraControlStrafe":"CameraControlEdge");
     apply(i<15?".?AVJump@Player@@":i<23?".?AVFall@Player@@":".?AVFallingGrab@Player@@",arc*i/30.f);
     require(std::abs(loc::wrap(heading(out.orientation)-launch))<.03f,"production flight must not turn away from chosen opposite-ledge view");
    }
    for(unsigned i=0;i<12;++i){Sleep(4);apply(".?AVEdge@Player@@",arc);
     require(std::abs(loc::wrap(heading(out.orientation)-launch))<.03f,"catch does not turn back through another half-turn");}
   }
   puts("Ledge yaw: opposite arcs/wrap, residual catch, free look, physical and stick production paths passed (offline only).");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--jump-continuity")){
   using circlevr::Vec3;
   thief::TraversalEyeAnchor eye;
   for(uint64_t t=1000;t<=2000;t+=20)eye.update({.2f,.8f,.15f},true,true,1,1,t);
   require(eye.locked,"idle hanging reference settled");
   eye.update({.4f,1.1f,.2f},true,false,1,1,2020,true);
   require(!eye.locked&&circlevr::length(eye.position-Vec3{.4f,1.1f,.2f})<.00001f,"flight takes full current translation without posture lag");
   eye.update({.45f,1.6f,.3f},true,false,1,1,2040,true);
   require(closeFloat(eye.position.y,1.6f),"jump head may exceed standing height");
   thief::TraversalEyeAnchor recovery;
   recovery.update({0,.95f,0},true,true,1,1,1000,true,1200);
   for(uint64_t t=1020;t<=2000;t+=20)recovery.update({0,t<1700?.62f:.84f,0},true,true,1,1,t,true,1200);
   require(!recovery.locked&&closeFloat(recovery.position.y,.84f),"catch compression is not locked before head recovers");
   for(uint64_t t=2020;t<=2600;t+=20)recovery.update({0,.84f,0},true,true,1,1,t,true,1200);
   require(recovery.locked&&closeFloat(recovery.position.y,.84f),"recovered idle hanging still stabilizes");
   thief::ActionViewTransition view;
   const auto before=view.update({10,2.8f,5},{10,2,5},false,1000);
   const auto first=view.update({10.4f,3.3f,5.2f},{10,2.2f,5},true,1020);
   require(circlevr::length(first-before-Vec3{0,.2f,0})<.00001f,"takeoff blends anchor change but admits current root displacement");
   auto stationary=view,moving=view;
   const auto a=stationary.update({10.4f,3.3f,5.2f},{10,2.2f,5},true,1040);
   const auto b=moving.update({10.7f,3.8f,5.1f},{10.3f,2.7f,4.9f},true,1040);
   require(circlevr::length(b-a-Vec3{.3f,.5f,-.1f})<.00001f,"ongoing flight displacement passes unchanged despite transition blend");
   const auto caught=moving.update({10.3f,3.5f,4.9f},{10.3f,2.7f,4.9f},false,1060);
   require(circlevr::length(caught-b)<.00001f,"catch recenters without a position snap");
   for(uint64_t t=1080;t<=1900;t+=20)moving.update({10.3f,3.5f,4.9f},{10.3f,2.7f,4.9f},false,t);
   require(circlevr::length(moving.previous-Vec3{10.3f,3.5f,4.9f})<.0001f,"catch converges without permanent offset");
   thief::TraversalGripGate grip;
   require(!grip.update(true,true,1000),"catch does not immediately freeze an unfinished transfer");
   for(uint64_t t=1020;t<=1200;t+=20)grip.update(true,true,t);
   require(grip.update(true,true,1220),"settled wrists permit idle stabilization");
   require(!grip.update(false,true,1240),"neutral stick cannot freeze detached hands in an Edge transfer");
   require(!grip.update(true,true,1260),"destination catch must settle again");
   thief::TraversalContactAnchor contact;
   const Vec3 root0{9.1f,4.9f,14.6f},contact0{9.43f,5.74f,15.4f};
   const auto start=contact.update(root0,contact0,{0,0,0,1},true,1,1000);
   const auto shifted=contact.update(root0+Vec3{0,.03f,-.02f},contact0+Vec3{0,0,-1.433f},{0,0,0,1},true,1,1020);
   require(!contact.locked&&circlevr::length(shifted-start-Vec3{0,.03f,-.02f})<.00001f,"recorded1.433m destination-contact switch cannot teleport camera");
   thief::TraversalContactAnchor platform;
   platform.update(root0,contact0,{0,0,0,1},true,1,1000);
   const auto carried=platform.update(root0+Vec3{0,.1f,.4f},contact0+Vec3{0,.1f,.4f},{0,0,0,1},true,1,1020);
   require(platform.locked&&circlevr::length(carried-root0-Vec3{0,.1f,.4f})<.00001f,"real attachment motion remains immediate");
   thief::ClimbPullUpIntent intent;intent.update(0,.9f,1000);
   require(intent.update(1,.9f,1020)&&intent.consumeForward,"upward gesture starts one pulse");
   require(!intent.update(1,.9f,1140)&&!intent.consumeForward&&!intent.pressed(1140),"held direction resumes after pulse without repeated jump");
   puts("Jump trajectory, anchor-transition continuity and retained idle-hang lock passed (offline only).");return 0;
  }
  if(argc>1&&(!strcmp(argv[1],"--vehicle-position")||!strcmp(argv[1],"--roomscale-follow-camera")||!strcmp(argv[1],"--vertical-limit")||!strcmp(argv[1],"--mantle-camera")||!strcmp(argv[1],"--stealth-roomscale")||!strcmp(argv[1],"--free-crouch-roomscale")||!strcmp(argv[1],"--cover-peek")||!strcmp(argv[1],"--boxing-roomscale")||!strcmp(argv[1],"--rope-camera")||!strcmp(argv[1],"--pole-camera")||!strcmp(argv[1],"--melee-pose")||!strcmp(argv[1],"--native-hand-camera"))){
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"1");
   SetEnvironmentVariableW(L"THIEF_AVATAR_EYE_HEIGHT",L"1.67");SetEnvironmentVariableW(L"THIEF_WORLD_SCALE",L"1");
   SetEnvironmentVariableW(L"THIEF_SNAP_TURN",L"1");SetEnvironmentVariableW(L"THIEF_SNAP_ANGLE",L"30");
   thief::setFirstPersonNativeWalkReady(true);
   // Local native-layout fixture exercises the production reference reader,
   // camera and ownership gates. It never attaches to a game process.
   alignas(16) std::array<unsigned char,0x4200> asset{};
   alignas(16) std::array<unsigned char,0x4800> actor{};
   alignas(16) std::array<unsigned char,0x120> anim{};
   std::array<unsigned char,0x60> skeleton{};
   std::array<unsigned char,64*16> names{};
   struct Local{float scale[4];circlevr::Quat q;circlevr::Vec3 p;float pad;};
   struct World{circlevr::Vec3 p;float pad;circlevr::Quat q;};
   std::array<World,64> worlds{};
   auto put=[](auto& buffer,size_t offset,const auto& value){memcpy(buffer.data()+offset,&value,sizeof(value));};
   put(anim,0x18,uintptr_t(skeleton.data()));put(anim,0xf8,uintptr_t(asset.data()));put(anim,0x108,uintptr_t(worlds.data()));
   put(skeleton,0x38,uint32_t(64));put(skeleton,0x58,uintptr_t(names.data()));
   put(asset,0x20,uint32_t(0x200));put(asset,0x3c,uint32_t(0x2000));put(asset,0x2014,uint32_t(0x100));
   put(asset,0x2c,uint32_t(0x4000));put(asset,0x4012,uint16_t(32));put(asset,0x10,uint16_t(64));
   put(names,0,uint32_t(0x19d64d2a));put(names,16,uint32_t(0x12249e7c));
   put(names,32,uint32_t(0x57f325c7));put(names,48,uint32_t(0x658ac43c));
   put(asset,0x2104,int(-1));put(asset,0x2114,int(0));
   Local root{{1,1,1,0},{0,0,0,1},{0,.8f,0},0};
   Local headLocal{{1,1,1,0},{0,0,0,1},{0,.5925f,0},0};
   put(asset,0x200,root);put(asset,0x230,headLocal);
   thief::NativePlayerSample p;p.player=uintptr_t(actor.data());p.handle=1;p.generation=1;p.anim=uintptr_t(anim.data());
   p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;p.root[0]=10;p.root[1]=2;p.root[2]=5;
   thief::SceneSample scene;scene.kind=thief::NativeScene::GameplayCandidate;
   circlevr::Pose head{{0,0,0,1},{0,1.7f,0}},view0,view1;float pose[8];
   auto apply=[&](const char* state){strcpy_s(p.state,state);p.body=thief::classifyNativeBody(state);fillPose(pose);
    require(thief::applyFirstPersonCamera(p,scene,head,true,pose),"first-person retained through mantle");};
   if(!strcmp(argv[1],"--vehicle-position")){
    using namespace thief;using namespace circlevr;
    auto& input=hands::testHands;input.focused=input.headTracked=true;input.session=1;
    auto eye=[&]{return Vec3{pose[0],pose[1],pose[2]};};
    auto rootPosition=[&]{return Vec3{p.root[0],p.root[1],p.root[2]};};
    auto direction=[&]{return rotate(Quat{pose[4],pose[5],pose[6],pose[7]},{0,0,1});};
    auto poll=[&](SHORT turn){input.tick=GetTickCount64();++input.sequence;
     XINPUT_GAMEPAD pad{};pad.sThumbLX=14000;pad.sThumbLY=17000;pad.sThumbRX=turn;
     pad.bRightTrigger=200;pad.bLeftTrigger=100;firstPersonMovement(input,pad,false,&p);
     require(pad.sThumbLX==14000&&pad.sThumbLY==17000&&pad.bRightTrigger==200&&pad.bLeftTrigger==100,
      "vehicle steering/throttle/brake survive position lock");};
    uintptr_t groundMode=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+0x28e2a10;
    put(actor,0x3c50,uintptr_t(&groundMode));
    const Vec3 localHead{.12f,1.05f,.18f};
    strcpy_s(scene.name,"CameraControlVehicle");
    for(const char* state:{".?AVDrive@Player@@",".?AVBoatDriving@Player@@",".?AVBoatStanding@Player@@",".?AVRideHorse@Player@@"}){
     p.rootRotation[0]=p.rootRotation[1]=p.rootRotation[2]=0;p.rootRotation[3]=1;
     head={{0,0,0,1},{0,1.7f,0}};worlds[1].p=rootPosition()+localHead;
     recenterFirstPerson();apply(state);const auto fixed=eye();
     if(!strcmp(state,".?AVDrive@Player@@")){worlds[1].p.x+=.9f;apply(state);require(length(eye()-fixed)<.0001f,"driver torso lean cannot move seat camera");worlds[1].p=rootPosition()+localHead;}
     for(Vec3 physical: {Vec3{.6f,1.7f,.4f},Vec3{-.7f,1.7f,-.8f},Vec3{2.f,1.7f,1.5f},Vec3{0,1.7f,0}}){
      head.position=physical;apply(state);
      require(length(eye()-fixed)<.0001f,"all vehicle states ignore physical X/Z movement");
     }
     for(float dy:{-.8f,-.05f,0.f,.1f,.15f,.8f,0.f}){
      head.position={.5f,1.7f+dy,-.5f};apply(state);
      require(length(eye()-fixed-Vec3{0,std::clamp(dy,-.05f,.15f),0})<.0001f,
       "vehicle height is world-up, bounded and applied once");
     }
     const auto forward=direction();head.orientation=Quat::fromAxisAngle({0,1,0},.8f)*Quat::fromAxisAngle({1,0,0},.3f);
     apply(state);require(length(eye()-fixed)<.0001f&&length(direction()-forward)>.5f,"vehicle HMD look is free without orbiting seat");
     poll(0);Pose beforeTurn;require(firstPersonView(p,beforeTurn),"vehicle view before stick turn");
     poll(32767);Pose afterTurn;require(firstPersonView(p,afterTurn),"vehicle view after stick turn");
     require(length(afterTurn.position-beforeTurn.position)<.0001f&&
      length(rotate(afterTurn.orientation,{0,0,1})-rotate(beforeTurn.orientation,{0,0,1}))>.1f,
      "stick turn changes orientation only, even before camera commit");
     apply(state);require(length(eye()-fixed)<.0001f,"stick turn cannot create camera orbit on commit");poll(0);
     const Vec3 travel{.25f,.1f,-.4f};p.root[0]+=travel.x;p.root[1]+=travel.y;p.root[2]+=travel.z;worlds[1].p=worlds[1].p+travel;
     apply(state);require(length(eye()-fixed-travel)<.0001f,"real vehicle travel is immediate despite roomscale lock");
     const auto beforeYaw=eye();const auto rotation=Quat::fromAxisAngle({0,1,0},.7f);
     memcpy(p.rootRotation,&rotation,sizeof(rotation));worlds[1].p=rootPosition()+rotate(rotation,localHead);
     apply(state);
     const auto baseOffset=!strcmp(state,".?AVBoatDriving@Player@@")?localHead+Vec3{0,.06f,alphaSettings().avatarEyeForward}:localHead;
     require(length(eye()-beforeYaw-(rotate(rotation,baseOffset)-baseOffset))<.0002f,
      "seat anchor follows actual vehicle turn without world-space filter lag");
     if(strcmp(state,".?AVBoatDriving@Player@@")){
      const auto validFrame=eye();p.rootRotationValid=false;apply(state);
      require(length(eye()-validFrame)<.0002f,"temporarily missing carrier rotation cannot reinterpret local eye as world offset");
      p.rootRotationValid=true;apply(state);
      require(length(eye()-validFrame)<.0002f,"restored rotation reacquires correct local seat offset");
     }
     float axes[2]{};input.tick=GetTickCount64();require(!firstPersonRoomscaleInput(p,axes,.016f),"vehicle never submits roomscale locomotion");
     // Lose/reacquire tracking after a large physical step: no delayed X/Z.
     suspendFirstPerson();head.position.x+=1;head.position.z-=1;apply(state);
     require(length(eye()-beforeYaw-(rotate(rotation,baseOffset)-baseOffset))<.0002f,"resume discards attached translation backlog");
     // Changing to ground at the user's new physical location must start neutral.
     apply(".?AVMove@Player@@");input.tick=GetTickCount64();axes[0]=axes[1]=0;
     require(firstPersonRoomscaleInput(p,axes,.016f)&&axes[0]==0&&axes[1]==0,
      "dismount rebases ignored steps instead of walking automatically");
    }
    // Boat third-person comparison remains attached too; its native orbit stays.
    head={{0,0,0,1},{0,1.7f,0}};recenterFirstPerson();apply(".?AVBoatDriving@Player@@");
    toggleBoatView();apply(".?AVBoatDriving@Player@@");const auto external=eye();
    head.position={1,2.5f,-1};apply(".?AVBoatDriving@Player@@");
    require(length(eye()-external-Vec3{0,.15f,0})<.0001f,"external boat view has height-only physical travel");
    toggleBoatView();apply(".?AVBoatDriving@Player@@");
    // No evaluated skeleton: fallback is the actor center, never eye-forward
    // swept around by artificial yaw, and still permits bounded height.
    p.anim=0;p.rootRotation[0]=p.rootRotation[1]=p.rootRotation[2]=0;p.rootRotation[3]=1;
    head={{0,0,0,1},{0,1.7f,0}};recenterFirstPerson();apply(".?AVDrive@Player@@");const auto fallback=eye();
    require(closeFloat(fallback.x,p.root[0])&&closeFloat(fallback.z,p.root[2]),"missing vehicle pose remains centered on driver");
    head.position={.8f,1.8f,.6f};poll(0);poll(32767);apply(".?AVDrive@Player@@");
    require(length(eye()-fallback-Vec3{0,.1f,0})<.0001f,"fallback has no physical/stick positional drift");
    puts("Vehicle position: car/boat/boat-standing/horse XZ lock, +/-15/5cm height, free HMD/stick look, native driving, real carrier motion, tracking resume, dismount, external boat and missing-pose fallback passed.");return 0;
   }
   if(!strcmp(argv[1],"--roomscale-follow-camera")){
    using namespace thief;using namespace circlevr;
    // The standalone fixture cannot invoke the game's crouch predicate.
    // Use its known free-ground profile for Move/GunMove eligibility.
    uintptr_t groundMode=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+0x28e2a10;
    put(actor,0x3c50,uintptr_t(&groundMode));
    auto& input=hands::testHands;input.focused=input.headTracked=true;input.session=1;
    auto handsNow=[&]{input.tick=GetTickCount64();++input.sequence;
     for(unsigned h=0;h<2;++h){auto& hand=input.hands[h];hand.tracked=hand.aimTracked=true;hand.grip.orientation.w=1;
      hand.grip.position={head.position.x+(h?.2f:-.2f),head.position.y-.25f,head.position.z-.3f};hand.aim=hand.grip;}};
    auto poll=[&](float (&axes)[2]){handsNow();require(firstPersonRoomscaleInput(p,axes,.02f),"physical-follow native input is eligible");};
    Vec3 expectedArmCarrier{};bool checkArmCarrier=false;
    auto arms=[&]{handsNow();Pose targets[2],carrier;bool tracked[2];
     require(firstPersonArmTargets(p,targets,tracked,&carrier)&&tracked[0]&&tracked[1],"follow keeps both tracked arms");
     if(checkArmCarrier)require(std::hypot(carrier.position.x-expectedArmCarrier.x,carrier.position.z-expectedArmCarrier.z)<.0002f,"arm solve sees cancellation before camera commit");
     for(unsigned h=0;h<2;++h)require(closeFloat(targets[h].position.x-carrier.position.x,h?-.2f:.2f)&&closeFloat(targets[h].position.z-carrier.position.z,.3f),"wrists keep tracked separation from corrected carrier");};
    Local liveRoot=root;liveRoot.p={0,.55f,0};put(anim,0x100,uintptr_t(&liveRoot));put(anim,0x110,uintptr_t(1));put(anim,0x70,uint64_t(0xe));
    for(const char* state:{".?AVMove@Player@@",".?AVGunMove@Player@@",".?AVCrouch@Player@@"})for(bool platform:{false,true}){
     testFreeCrouch=testCrouchButton=!strcmp(state,".?AVCrouch@Player@@");
     p.root[0]=10;p.root[1]=2;p.root[2]=5;p.parent={};
     if(platform){p.parent.valid=true;p.parent.binding=18;p.parent.rotation[3]=1;p.parent.local[0]=10;p.parent.local[1]=2;p.parent.local[2]=5;}
     head={{0,0,0,1},{0,1.7f,0}};worlds[0].p={10,2.55f,5};worlds[1].p={10,3.1f,5};
     recenterFirstPerson();handsNow();apply(state);float axes[2]{};poll(axes);
     const Vec3 initial{pose[0],pose[1],pose[2]};checkArmCarrier=true;
     auto check=[&](const char* why){
      const float x=initial.x-head.position.x+(platform?p.parent.position[0]:0);
      const float z=initial.z-head.position.z+(platform?p.parent.position[2]:0);
      if(std::abs(pose[0]-x)>.0002f||std::abs(pose[2]-z)>.0002f)
       fprintf(stderr,"%s platform=%d expectedXZ=(%.6f %.6f) actual=(%.6f %.6f) %s\n",state,platform,x,z,pose[0],pose[2],why);
      require(std::abs(pose[0]-x)<.0002f&&std::abs(pose[2]-z)<.0002f,why);
     };
     auto travel=[&](float x,float z){p.root[0]+=x;p.root[2]+=z;if(platform){p.parent.local[0]+=x;p.parent.local[2]+=z;}};
     head.position.x=.07f;head.position.z=.02f;apply(state);check("ordinary physical head travel reaches the camera immediately");
     expectedArmCarrier={initial.x-head.position.x,initial.y,initial.z-head.position.z};
     axes[0]=axes[1]=0;poll(axes);require(std::hypot(axes[0],axes[1])>.1f,"body-follow command issued");
     // Two camera calls BEFORE integration must not spend the movement lease.
     arms();apply(state);apply(state);check("zero-delta camera commits retain pending feedback");
     travel(-.04f,-.015f);arms();apply(state);check("early collision delta canceled before both arms and camera, including crouch");
     travel(-.025f,.007f);apply(state);check("later off-axis integration phase cannot drag an already prepared carrier");
     // The head returns while the previous native step is still in flight.
     head.position.x=0;head.position.z=0;travel(-.010f,-.003f);apply(state);check("head reversal cannot clip actual movement feedback to remaining demand");
     expectedArmCarrier=initial;
     if(platform){p.parent.position[0]+=1.25f;p.root[0]+=1.25f;expectedArmCarrier.x+=1.25f;arms();apply(state);check("real platform travel is not mistaken for body follow");}
     for(unsigned n=0;n<100;++n){
      axes[0]=axes[1]=0;poll(axes);arms();apply(state); // delayed integration order
      travel(-axes[0]*4.f*.02f,-axes[1]*4.f*.02f);arms();apply(state);check("resolved body catch-up never moves the physical camera");
     }
     axes[0]=axes[1]=0;poll(axes);require(axes[0]==0&&axes[1]==0,"settled physical follow releases native axes exactly");
     for(unsigned n=0;n<8;++n){apply(state);axes[0]=axes[1]=0;poll(axes);require(axes[0]==0&&axes[1]==0,"stationary head cannot renew a completed movement request");}
     // A real thumbstick move still translates the view and stops on release.
     const Vec3 before{pose[0],pose[1],pose[2]};axes[0]=.6f;axes[1]=0;poll(axes);travel(-.04f,0);expectedArmCarrier.x-=.04f;arms();apply(state);
     require(closeFloat(pose[0]-before.x,-.04f),"manual walking remains real camera travel");
     axes[0]=axes[1]=0;poll(axes);require(axes[0]==0&&axes[1]==0,"releasing stick does not create roomscale backlog");
     // Collision refuses all motion into a wall. The HMD continues for
     // 60cm, then takes a short step back without returning to its origin.
     checkArmCarrier=false;
     auto wallEye=Vec3{p.root[0],pose[1],p.root[2]};
     auto wallDistance=[&]{return std::hypot(pose[0]-wallEye.x,pose[2]-wallEye.z);};
     for(int n=0;n<30;++n){
      head.position.x+=.02f;apply(state);axes[0]=axes[1]=0;poll(axes);arms();apply(state);
      if(wallDistance()>=.081f)fprintf(stderr,"wall state=%s platform=%d step=%d before=(%.4f %.4f) now=(%.4f %.4f) root=(%.4f %.4f)\n",state,platform,n,wallEye.x,wallEye.z,pose[0],pose[2],p.root[0],p.root[2]);
      require(wallDistance()<.081f,"blocked root bounds eye even between native input polls");
     }
     expectedArmCarrier={pose[0],pose[1],pose[2]};checkArmCarrier=true;arms();
     const auto blockedX=pose[0];
     head.position.x-=.03f;apply(state);
     require(pose[0]>blockedX+.025f,"first short backward movement leaves the wall immediately");
     checkArmCarrier=false;
     head.position.x-=.12f;apply(state);axes[0]=axes[1]=0;poll(axes);
     require(axes[0]<-.01f,"native body reverses without replaying rejected wall travel");
    }
    testFreeCrouch=testCrouchButton=false;
    puts("Roomscale ground, aim, crouch and platform carriers: open travel, wall stops, reverse, delayed root feedback and hand alignment passed.");return 0;
   }
   if(!strcmp(argv[1],"--vertical-limit")){
    using namespace thief;using namespace circlevr;
    auto& input=hands::testHands;input.focused=input.headTracked=true;input.session=1;
    for(auto& h:input.hands){h.tracked=true;h.aimTracked=true;h.grip.orientation.w=h.aim.orientation.w=1;}
    for(float neutral:{1.7f,1.05f}){
     head.position={0,neutral,0};recenterFirstPerson();apply(".?AVMove@Player@@");
     const float baseline=pose[1];
     require(closeFloat(baseline-p.root[1],1.3925f+.08f+.05f),"recenter raises the previous neutral eye by 5 cm at either headset height");
     for(const char* state:{".?AVMove@Player@@",".?AVGunMove@Player@@"}){
      for(float offset:{0.f,.1f,.15f,.3f,.8f,.15f,.03f,-.03f,-.05f,-.15f,-.6f,-.05f,0.f}){
       head.position.y=neutral+offset;head.orientation=Quat::fromAxisAngle({0,1,0},.4f);apply(state);
       const float expected=std::clamp(offset,-.05f,.15f);
       require(closeFloat(pose[1]-baseline,expected),"standing/seated calibration: shared +/-15/5cm limit in normal and aim mode, immediate return inside bounds");
       float rawDrop{};require(firstPersonCrouchContext(p,rawDrop)&&closeFloat(rawDrop,std::max(0.f,-offset)),"physical crouch detector retains raw HMD height beyond camera limit");
       for(unsigned h=0;h<2;++h){input.hands[h].grip.position={h?.2f:-.2f,head.position.y-.25f,-.3f};input.hands[h].aim=input.hands[h].grip;}
       input.tick=GetTickCount64();Pose wrists[2],carried;bool tracked[2];
       require(firstPersonArmTargets(p,wrists,tracked,&carried)&&tracked[0]&&tracked[1],"bounded camera retains controller arms");
       require(closeFloat(carried.position.y,pose[1])&&closeFloat(wrists[1].position.y-carried.position.y,-.25f),"arms and camera share bounded height without changing tracked separation");
       Pose weapon;require(firstPersonHand(1,true,weapon)&&closeFloat(weapon.position.y,wrists[1].position.y),"weapon and wrist use same bounded frame");
      }
     }
    }
    // Limits do not absorb real actor/root travel or the user's look rotation.
    head.position.y+=.8f;head.orientation=Quat::fromAxisAngle({0,1,0},.8f);apply(".?AVMove@Player@@");const float before=pose[1];
    p.root[1]+=.35f;apply(".?AVMove@Player@@");require(closeFloat(pose[1]-before,.35f),"actor height remains independent of physical head limit");
    const auto direction=rotate(Quat{pose[4],pose[5],pose[6],pose[7]},{0,0,1});
    require(std::abs(direction.x)>.3f,"free head yaw remains live at height boundary");
    puts("Vertical limits: standing/seated reference, normal/aim, clamps/re-entry, raw physical crouch, shared hands/weapon, actor motion and free look passed.");return 0;
   }
   if(!strcmp(argv[1],"--native-hand-camera")){
    using namespace thief;using namespace circlevr;
    auto& input=hands::testHands;input.focused=input.headTracked=true;input.session=1;input.tick=GetTickCount64();
    for(auto& h:input.hands){h.tracked=true;h.grip.orientation.w=1;h.grip.position={.2f,1.4f,-.3f};}
    const Vec3 clearance{0,.13f,0};
    auto rootPosition=[&]{return Vec3{p.root[0],p.root[1],p.root[2]};};
    auto eye=[&]{return Vec3{pose[0],pose[1],pose[2]};};
    worlds[1].p=rootPosition()+Vec3{0,1.3925f,0};apply(".?AVMove@Player@@");
    const auto standing=eye();
    testNativeHands=true;worlds[1].p=rootPosition()+Vec3{.1f,1.22f,.65f};
    // First target query can precede Camera::Commit and must already see lean.
    strcpy_s(p.state,".?AVGunMove@Player@@");p.body=classifyNativeBody(p.state);
    Pose query;require(firstPersonView(p,query)&&length(query.position-worlds[1].p-clearance)<.00001f,"first interaction query follows current head before camera commit");
    apply(".?AVGunMove@Player@@");
    require(length(eye()-worlds[1].p-clearance)<.00001f&&length(eye()-standing)>.5f,"first reach frame follows forward lean instead of standing pivot or blend lag");
    float maxError{};
    for(unsigned i=0;i<100;++i){
     const float t=i*.035f;const auto body=normalize(Quat::fromAxisAngle({0,1,0},t)*Quat::fromAxisAngle({1,0,0},.4f*std::sin(t)));
     memcpy(p.rootRotation,&body,16);p.root[0]+=.01f;p.root[1]+=.002f;p.root[2]-=.006f;
     const Vec3 local{.1f*std::sin(t),1.05f+.12f*std::cos(t),.55f+.2f*std::sin(t)};
     worlds[1].p=rootPosition()+rotate(body,local);
     // Physical room travel, crouching/tiptoe and body animation cannot add a
     // second positional offset. Only the real HMD orientation remains free.
     head.position={.5f*std::sin(t),1.1f+.5f*std::cos(t),.5f*std::cos(t)};
     head.orientation=Quat::fromAxisAngle({0,1,0},t*.2f);
     apply(i%3==0?".?AVGunMove@Player@@":".?AVScript@Player@@");
     maxError=std::max(maxError,length(eye()-worlds[1].p-clearance));
     require(firstPersonView(p,query)&&length(query.position-eye())<.00001f,"target ray and rendered eye share animated anchor");
     require(std::abs(rotate(query.orientation,{0,1,0}).y-1)<.00001f,"native head/body tilt never tilts the horizon");
     input.tick=GetTickCount64();++input.sequence;XINPUT_GAMEPAD pad{};
     pad.sThumbLX=pad.sThumbLY=pad.sThumbRX=pad.sThumbRY=32767;pad.bLeftTrigger=255;pad.wButtons=XINPUT_GAMEPAD_B;
     const auto before=rotate(query.orientation,{0,0,1});firstPersonMovement(input,pad,true,&p);
     require(!pad.sThumbLX&&!pad.sThumbLY&&!pad.sThumbRX&&!pad.sThumbRY&&pad.bLeftTrigger==255&&pad.wButtons==XINPUT_GAMEPAD_B,"both movement sticks blocked without consuming native LT/cancel, including real gamepad");
     require(firstPersonView(p,query)&&length(rotate(query.orientation,{0,0,1})-before)<.00001f,"stick cannot orbit attached camera during reach");
     float axes[2]{};require(!firstPersonRoomscaleInput(p,axes,.02f),"no roomscale motor while attached");
    }
    require(maxError<.00001f,"animated head trajectory stays exact throughout GunMove/Script");
    // Native joint data advances before the next render-camera hook.
    worlds[1].p=worlds[1].p+Vec3{.07f,-.04f,.11f};
    require(firstPersonView(p,query)&&length(query.position-worlds[1].p-clearance)<.00001f,"query cannot use stale previous-frame eye during hand motion");
    apply(".?AVScript@Player@@");
    const Quat beforeBody{p.rootRotation[0],p.rootRotation[1],p.rootRotation[2],p.rootRotation[3]};
    const auto lastLocal=rotate(conjugate(beforeBody),worlds[1].p-rootPosition());
    put(anim,0x110,uintptr_t(1));put(anim,0x70,uint64_t(0)); // head not evaluated in this cache
    const auto nextBody=normalize(Quat::fromAxisAngle({0,1,0},.17f)*beforeBody);memcpy(p.rootRotation,&nextBody,16);p.root[2]+=.15f;
    apply(".?AVScript@Player@@");const auto carried=rootPosition()+rotate(nextBody,lastLocal)+clearance;
    require(length(eye()-carried)<.00001f&&firstPersonView(p,query)&&length(query.position-carried)<.00001f,"missing cache bit carries last local head with current actor, never standing or frozen world eye");
    auto relocated=actor;p.player=uintptr_t(relocated.data());apply(".?AVScript@Player@@");
    require(length(eye()-carried)<.00001f,"same actor lifetime survives storage relocation");
    ++p.generation;apply(".?AVScript@Player@@");
    require(length(eye()-carried)>.1f,"recycled actor cannot inherit cached native hand offset");
    put(anim,0x70,uint64_t(2));worlds[1].p=rootPosition()+Vec3{.12f,1.23f,.6f};apply(".?AVScript@Player@@");
    const auto lastEye=eye();testNativeHands=false;apply(".?AVMove@Player@@");
    require(length(eye()-lastEye)<.001f,"leaving reach eases back without instant position snap");
    input.tick=GetTickCount64();++input.sequence;XINPUT_GAMEPAD held{};held.sThumbRX=32767;
    require(firstPersonView(p,query),"normal view after native action");const auto lastForward=rotate(query.orientation,{0,0,1});
    firstPersonMovement(input,held,false,&p);require(firstPersonView(p,query)&&length(rotate(query.orientation,{0,0,1})-lastForward)<.00001f,"held turn does not produce a delayed exit snap");
    XINPUT_GAMEPAD neutral{};++input.sequence;firstPersonMovement(input,neutral,false,&p);
    held.sThumbRX=32767;++input.sequence;firstPersonMovement(input,held,false,&p);
    require(firstPersonView(p,query)&&dot(rotate(query.orientation,{0,0,1}),lastForward)<.9f,"fresh right-stick press restores normal turning");
    Pose targets[2];bool tracked[2];require(firstPersonArmTargets(p,targets,tracked),"native hand ownership releases tracked wrists");
    // The standalone executable has no native Move crouch predicate, which
    // deliberately fails closed. StrafeMelee supplies an explicit upright
    // ground posture without calling game code in this offline fixture.
    for(unsigned i=0;i<65;++i){Sleep(10);input.tick=GetTickCount64();apply(".?AVStrafeMelee@Player@@");}
    require(length(Vec3{eye().x-p.root[0],0,eye().z-p.root[2]})<.01f,"native hand offset decays completely after walking resumes");
    input.tick=GetTickCount64();float axes[2]{};require(firstPersonRoomscaleInput(p,axes,.02f),"roomscale returns after attachment without a motion backlog");
    head.orientation={0,0,0,1};recenterFirstPerson();apply(".?AVMove@Player@@");
    const auto facing=Quat::fromAxisAngle({0,1,0},1.57f);memcpy(p.rootRotation,&facing,sizeof(facing));
    testLadder=true;apply(".?AVScript@Player@@");
    for(int i=0;i<70;++i){
     Sleep(10);input.tick=GetTickCount64();++input.sequence;apply(".?AVScript@Player@@");
     XINPUT_GAMEPAD climb{};climb.sThumbLX=4321;
     const SHORT vertical=i%3==0?0:i%3==1?23456:-21345;climb.sThumbLY=vertical;
     firstPersonMovement(input,climb,false,&p);
     require(climb.sThumbLY==vertical&&climb.sThumbLX==4321,"ladder forwards both directions and release in native axes");
    }
    require(firstPersonView(p,query)&&dot(rotate(query.orientation,{0,0,1}),rotate(facing,{0,0,1}))>.995f,
            "ladder catch aligns the view with the actor");
    const auto aligned=rotate(query.orientation,{0,0,1});
    head.orientation=Quat::fromAxisAngle({0,1,0},.5f);apply(".?AVScript@Player@@");
    require(firstPersonView(p,query)&&dot(rotate(query.orientation,{0,0,1}),aligned)<.94f,"free head turn survives ladder alignment");
    require(!firstPersonArmTargets(p,targets,tracked)&&!firstPersonRoomscaleInput(p,axes,.02f),"ladder keeps hand contacts and native root ownership");
    testLadder=false;testNativeHands=true;apply(".?AVScript@Player@@");
    XINPUT_GAMEPAD reach{};reach.sThumbLY=20000;firstPersonMovement(input,reach,false,&p);
    require(!reach.sThumbLY,"different reach in the same Script state reacquires the native stick lock");
    puts("PASS scripted ladder: analog up/down/release, body yaw, free look, contact ownership and exit");
    printf("Native hand camera: max animated head error %.6fm; query/render phase, cache misses, relocation/lifetime, stick lock, HMD look and release passed.\n",maxError);return 0;
   }
   if(!strcmp(argv[1],"--melee-pose")){
    worlds[1].p={10.2f,3.1f,5.1f};apply(".?AVStrafeMelee@Player@@");
    circlevr::Pose upper;bool anchored{};uint64_t epoch{};
    strcpy_s(p.state,".?AVMelee@Player@@");p.body=thief::BodyContext::Melee;
    require(!thief::firstPersonUpperFrame(p,upper,anchored,epoch),"unrequested melee cannot inherit stabilized attack pose");
    thief::testPhysicalMeleePose=true;
    require(thief::firstPersonUpperFrame(p,upper,anchored,epoch)&&!anchored&&!epoch,"first attack animation is stabilized before next camera commit");
    apply(".?AVMelee@Player@@");
    require(thief::firstPersonUpperFrame(p,upper,anchored,epoch),"controller melee must expose stable upper-body frame during native attack");
    const auto stable=upper;const circlevr::Vec3 eye{pose[0],pose[1],pose[2]};
    auto& controls=thief::hands::testHands;controls.focused=true;controls.tick=GetTickCount64();
    for(unsigned h=0;h<2;++h){controls.hands[h].tracked=true;controls.hands[h].grip.orientation.w=1;controls.hands[h].grip.position={h?.2f:-.2f,1.4f,-.35f};}
    circlevr::Pose armsBefore[2],armsAfter[2];bool tracked[2]{};
    require(thief::firstPersonArmTargets(p,armsBefore,tracked)&&tracked[0]&&tracked[1],"controller targets remain available during physical attack");
    worlds[1].p={10.7f,2.6f,4.4f};apply(".?AVMelee@Player@@");controls.tick=GetTickCount64();
    require(thief::firstPersonUpperFrame(p,upper,anchored,epoch)&&circlevr::length(upper.position-stable.position)<.0001f,"native strike head/lean cannot move stable shoulder carrier");
    require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-eye)<.0001f,"strike head animation cannot bob the camera");
    require(thief::firstPersonArmTargets(p,armsAfter,tracked)&&circlevr::length(armsAfter[0].position-armsBefore[0].position)<.0001f&&circlevr::length(armsAfter[1].position-armsBefore[1].position)<.0001f,"head/torso animation cannot displace controller targets");
    p.root[0]+=.15f;apply(".?AVMelee@Player@@");
    require(thief::firstPersonUpperFrame(p,upper,anchored,epoch)&&closeFloat(upper.position.x-stable.position.x,.15f),"native attack translation is retained, never canceled to freeze torso");
    float axes[2]{};controls.tick=GetTickCount64();
    require(!thief::firstPersonRoomscaleInput(p,axes,.02f),"presentation correction does not enable ground motor during native attack");
    thief::testPhysicalMeleePose=false;
    require(!thief::firstPersonUpperFrame(p,upper,anchored,epoch),"expired or canceled gesture relinquishes melee presentation");
    strcpy_s(p.state,".?AVStrafeMelee@Player@@");p.body=thief::classifyNativeBody(p.state);
    require(thief::firstPersonUpperFrame(p,upper,anchored,epoch)&&!epoch,"return animation has stable frame before camera sees locomotion");
    puts("Melee presentation: first-frame/return carrier, tracked targets, animated-head rejection, native translation and motor exclusion passed (offline).");return 0;
   }
   if(!strcmp(argv[1],"--pole-camera")){
    using namespace thief;using namespace circlevr;namespace loc=circle::motor::locomotion;
    auto yaw=[](float degrees){return Quat::fromAxisAngle({0,1,0},degrees*loc::radians);};
    auto angle=[](Quat q){const auto f=rotate(q,{0,0,1});return std::atan2(f.x,f.z)/loc::radians;};
    auto same=[](Vec3 a,Vec3 b){return length(a-b)<.001f;};
    // Old body turn was suppressed throughout Edge/OverHeadSwing. It must
    // now reach the view once, but never feed back into a held steering ray.
    for(float arc:{-180.f,180.f}){
     TraversalViewYaw turn;TraversalInputYaw input;float view=0;
     turn.update(true,true,0,view,1000);input.correction(1);
     for(unsigned n=1;n<=160;++n){
      const float body=arc*std::min(n/40.f,1.f);
      const float delta=turn.update(true,true,body,view,1000+n*20,true,.16f,360,true);
      view=loc::wrap(view+delta);input.advance(delta);
      require(std::abs(loc::wrap(view-input.correction(1)))<.002f,"held pole direction excludes automatic body-follow yaw");
     }
     require(std::abs(loc::wrap(view-arc))<.01f,"unanticipated full body reversal reaches view");
     require(input.correction(0)==0&&input.correction(1)==0,"release rearms steering from new facing");
     input.reset();require(input.correction(1)==0,"pause/owner reset cannot retain old steering debt");
    }
    // A policy blend must remain body-relative during a fast reversal.
    ActionViewTransition transition;const Vec3 origin{10,2,5};
    transition.update(origin+Vec3{0,1.28f,0},origin,false,1000,yaw(0),true);
    for(unsigned n=1;n<=12;++n){
     const auto body=yaw(15.f*n);const Vec3 current=origin+Vec3{.02f*n,.01f*n,-.03f*n};
     const auto target=current+rotate(body,{0,1.28f,.4f});
     const auto camera=transition.update(target,current,true,1000+n*20,body,true);
     const auto local=rotate(conjugate(body),camera-current);
     require(std::abs(local.x)<.0001f&&local.z>=-.0001f&&local.z<=.4001f,"transition cannot orbit sideways or behind body during reversal");
     require(std::abs(local.y-1.28f)<.0001f,"real root height remains immediate through carried transition");
    }
    // Production Edge -> OverHeadSwing -> Edge, including the measured case
    // where the 180-degree turn starts before the Swing state becomes active.
    setFirstPersonClimbInputReady(true);
    worlds[1].p={10,3.2f,5.4f};apply(".?AVEdge@Player@@");
    Vec3 direction{};float amount{};firstPersonClimbInput(p,0,0,direction,amount);
    firstPersonClimbInput(p,0,1,direction,amount);const auto heldRay=direction;
    auto previousActor=actor;float endYaw{};
    for(unsigned n=1;n<=130;++n){
     const float degrees=180.f*std::min(n/30.f,1.f);const auto body=yaw(degrees);
     memcpy(p.rootRotation,&body,sizeof(body));worlds[1].p=origin+rotate(body,{0,1.2f,.4f});
     p.player=uintptr_t(n%2?previousActor.data():actor.data());
     Sleep(10);apply(n<8||n>=40?".?AVEdge@Player@@":".?AVOverHeadSwing@Player@@");
     Pose actual;require(firstPersonView(p,actual),"pole camera keeps published view during state changes/relocation");
     require(firstPersonClimbInput(p,0,1,direction,amount)&&same(direction,heldRay),"production held steering excludes auto-follow through both pole states");
     const auto local=rotate(conjugate(body),actual.position-origin);
     require(std::abs(local.x)<.001f,"production policy blend stays centered through body reversal");
     require(rotate(actual.orientation,{0,1,0}).y>.9999f,"pole body follow never tilts horizon");
     endYaw=angle(actual.orientation);
    }
    require(std::abs(loc::wrap(endYaw-180))<1.f,"production Edge/Swing follows a complete body reversal");
    firstPersonClimbInput(p,0,0,direction,amount);
    Pose actual;require(firstPersonView(p,actual),"pole view before new gesture");
    require(firstPersonClimbInput(p,0,-1,direction,amount)&&same(direction,rotate(actual.orientation,{0,0,1})),"new forward gesture uses new aligned view");
    const auto position=actual.position;head.orientation=yaw(50);apply(".?AVEdge@Player@@");
    require(firstPersonView(p,actual)&&length(actual.position-position)<.002f,"physical look never orbits pole anchor");
    const float looked=angle(actual.orientation);
    for(unsigned n=0;n<20;++n){Sleep(2);apply(".?AVEdge@Player@@");}
    require(firstPersonView(p,actual)&&std::abs(loc::wrap(angle(actual.orientation)-looked))<.05f,"idle pole leaves physical look free");
    auto& controls=hands::testHands;controls.focused=true;controls.session=controls.bindingsEpoch=1;
    controls.tick=GetTickCount64();++controls.sequence;XINPUT_GAMEPAD pad{};
    firstPersonMovement(controls,pad,false,&p);
    controls.tick=GetTickCount64();++controls.sequence;pad.sThumbRX=32767;
    const auto beforeStick=actual.position;firstPersonMovement(controls,pad,false,&p);
    require(firstPersonView(p,actual)&&same(actual.position,beforeStick),"right-stick look rotates orientation only at pole");
    suspendFirstPerson();require(!firstPersonClimbInput(p,0,-1,direction,amount),"pause rejects stale climbing input");
    puts("Pole camera: body reversals, Edge/Swing handoff, held-input feedback, carried anchor, relocation and free look passed (offline).");return 0;
   }
   if(!strcmp(argv[1],"--rope-camera")){
    using circlevr::Vec3;using circlevr::Quat;
    auto relocatedActor=actor;
    float maxError{};
    // Native capture: pendulum tilt moves the neck up to1 game unit from the
    // actor's vertical axis. Waiting long enough also exercises the old lock.
    for(const char* state:{".?AVFreeRope@Player@@",".?AVWallRope@Player@@",".?AVGrapple@Player@@"}){
     thief::recenterFirstPerson();worlds[1].p={10.2f,3.1f,5.15f};apply(state);
     Sleep(900);apply(state);
     for(unsigned n=0;n<36;++n){
      p.player=uintptr_t(n%2?relocatedActor.data():actor.data());
      const float t=float(n)*.21f;const auto tilt=Quat::fromAxisAngle({0,1,0},.45f*std::cos(t))*
       Quat::fromAxisAngle({1,0,0},.8f*std::sin(t))*Quat::fromAxisAngle({0,0,1},.2f*std::sin(t));
      p.root[0]=10+.4f*std::sin(t);p.root[1]=2+.3f*std::cos(t);p.root[2]=5+.5f*std::cos(t);
      memcpy(p.rootRotation,&tilt,sizeof(tilt));
      const Vec3 neck=Vec3{p.root[0],p.root[1],p.root[2]}+circlevr::rotate(tilt,{.08f,1.1f,.2f});
      worlds[1].p=neck;Sleep(3);apply(state);
      maxError=std::max(maxError,circlevr::length(Vec3{pose[0],pose[1]-.13f,pose[2]}-neck));
      const auto up=circlevr::rotate(Quat{pose[4],pose[5],pose[6],pose[7]},{0,1,0});
      require(std::abs(up.y-1)<.0001f,"pendulum body pitch/roll never tilts VR horizon");
     }
     // Rope release must continue the evaluated head path immediately,
     // not add another blend back to the old actor-centered hanging offset.
     const Vec3 delta{.17f,.23f,-.12f};const Vec3 previous{pose[0],pose[1],pose[2]};
     p.root[0]+=delta.x;p.root[1]+=delta.y;p.root[2]+=delta.z;worlds[1].p=worlds[1].p+delta;
     Sleep(3);apply(".?AVJump@Player@@");
     require(circlevr::length(Vec3{pose[0],pose[1],pose[2]}-previous-delta)<.0001f,"rope takeoff follows current neck without anchor-policy snap");
     circlevr::Pose targets[2];bool tracked[2];
     require(!thief::firstPersonArmTargets(p,targets,tracked),"rope takeoff retains native contact animation");
    }
    printf("Rope camera max neck drift=%.6f game units\n",maxError);
    require(maxError<.0001f,"rope camera follows evaluated neck through full swing rather than frozen vertical root");
    thief::TraversalViewYaw follow;
    follow.update(true,true,0,0,1000);follow.update(true,true,0,60,1020,true,.16f,360,true);
    require(std::abs(follow.update(true,true,60,60,1040,true,.16f,360,true))<.0001f,"rope body catching up to HMD turn never turns view twice");
    follow.remaining=30;follow.beginFlight();
    require(std::abs(follow.update(true,true,60,60,1060,true,.16f,360,true))<.0001f,"rope release drops old catch-alignment debt");
    puts("Rope neck, level horizon, release continuity and look-credit checks passed (production rig, offline only).");return 0;
   }
   if(!strcmp(argv[1],"--boxing-roomscale")){
    worlds[1].p={10.2f,3.1f,5.1f};apply(".?AVStrafeMelee@Player@@");
    require(closeFloat(pose[0],10)&&closeFloat(pose[2],5)&&closeFloat(pose[1],3.5225f),"boxing uses centered avatar reference height plus 13 cm, not animated hunched head");
    circlevr::Quat orientation{};
    require(thief::firstPersonStandingWalkOrientation(p,orientation),"boxing stance has ground heading despite generic classification");
    auto& sample=thief::hands::testHands;sample.focused=true;sample.tick=GetTickCount64();
    float axes[2]{};
    require(thief::firstPersonRoomscaleInput(p,axes,.02f),"boxing permits physical collision-follow input");
    head.position.x+=.10f;apply(".?AVStrafeMelee@Player@@");sample.tick=GetTickCount64();
    require(thief::firstPersonRoomscaleInput(p,axes,.02f)&&std::hypot(axes[0],axes[1])>.001f,"physical step produces boxing ground input");
    auto relocatedActor=actor;p.player=uintptr_t(relocatedActor.data());
    circlevr::Pose beforeRelocation,afterRelocation;
    require(thief::firstPersonView(p,beforeRelocation),"published roomscale view survives relocation before camera refresh");
    apply(".?AVStrafeMelee@Player@@");sample.tick=GetTickCount64();axes[0]=axes[1]=0;
    require(thief::firstPersonView(p,afterRelocation)&&circlevr::length(afterRelocation.position-beforeRelocation.position)<.0001f,"relocation cannot recenter the physical step residual");
    require(thief::firstPersonRoomscaleInput(p,axes,.02f)&&std::hypot(axes[0],axes[1])>.001f,"relocated actor retains unacknowledged roomscale motor demand");
    const circlevr::Vec3 before{pose[0],pose[1],pose[2]};
    worlds[1].p={9.8f,2.95f,5.4f};apply(".?AVStrafeMelee@Player@@");
    require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-before)<.0001f,"boxing head animation cannot bob the camera");
    head.orientation=circlevr::Quat::fromAxisAngle({0,1,0},1.57079633f);apply(".?AVStrafeMelee@Player@@");
    require(thief::firstPersonGroundOrientation(p.handle,p.generation,orientation)&&std::abs(circlevr::rotate(orientation,{0,0,1}).x)>.99f,"physical turn supplies boxing body heading");
    const circlevr::Vec3 stance{pose[0],pose[1],pose[2]};
    apply(".?AVMelee@Player@@");sample.tick=GetTickCount64();axes[0]=axes[1]=0;
    require(!thief::firstPersonRoomscaleInput(p,axes,.02f)&&!thief::firstPersonGroundOrientation(p.handle,p.generation,orientation),"paired melee owns native displacement and body heading");
    require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-stance)<.0001f,"native attack entry cannot change camera height or orbit pivot");
    p.root[0]+=.2f;p.root[1]+=.1f;apply(".?AVMelee@Player@@");
    require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-stance-circlevr::Vec3{.2f,.1f,0})<.0001f,"actual attack translation reaches camera without artificial delay");
    apply(".?AVStrafeMelee@Player@@");sample.tick=GetTickCount64();axes[0]=axes[1]=0;
    require(thief::firstPersonRoomscaleInput(p,axes,.02f)&&thief::firstPersonGroundOrientation(p.handle,p.generation,orientation),"roomscale and heading resume after attack");
    for(const char* state:{".?AVCover@Player@@",".?AVSwim@Player@@",".?AVEdge@Player@@",".?AVFreeRope@Player@@"}){
     apply(state);sample.tick=GetTickCount64();axes[0]=axes[1]=0;
     require(!thief::firstPersonRoomscaleInput(p,axes,.02f),"boxing fix preserves attached-state physical motor exclusions");
    }
    puts("Boxing: production camera height/center, head bob suppression, physical step/heading, attack handoff and exclusions passed (offline only).");return 0;
   }
   if(!strcmp(argv[1],"--cover-peek")){
    // Young actor, authored low-cover head far below standing eye height.
    std::array<unsigned char,0x680> cover{};std::array<unsigned char,0x40> state{};
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    put(actor,0x1b58,uintptr_t(cover.data()));put(cover,0,base+0x28c9eb8);
    put(cover,0x108,p.player);put(cover,0x598,uintptr_t(state.data()));
    put(state,0,base+0x28c8020);put(state,8,uintptr_t(cover.data()));put(state,0x10,p.player);
    put(state,0x18,uint32_t(0xb0c8d85d));put(state,0x1c,uint32_t(4));
    worlds[1].p={10,3.3925f,5};apply(".?AVMove@Player@@");
    head.position.y-=.3f;worlds[1].p={10,2.75f,5};apply(".?AVCover@Player@@");
    for(unsigned i=0;i<44;++i){Sleep(25);apply(".?AVCover@Player@@");}
    const float crouched=pose[1];
    require(std::abs(crouched-2.895f)<.002f,"cover entry stays at settled neck plus clearance and bounded physical crouch");
    head.position.y+=.3f;apply(".?AVCover@Player@@");
    require(std::abs(pose[1]-crouched-.05f)<.002f,"standing up raises view immediately over low cover without native aim");
    require(std::abs(pose[1]-2.945f)<.002f,"cover view returns to natural neck anchor, not standing reference height");
    head.position.y+=.12f;apply(".?AVCover@Player@@");
    require(std::abs(pose[1]-3.065f)<.002f,"physical tiptoe raises cover eye directly above neck");
    head.position.y-=.12f;apply(".?AVCover@Player@@");
    const float beforeBob=pose[1];worlds[1].p.y-=.2f;apply(".?AVCover@Player@@");
    require(std::abs(pose[1]-beforeBob)<.002f,"authored cover effort cannot lower physical eye");
    head.position.x+=.25f;apply(".?AVCover@Player@@");
    auto& sample=thief::hands::testHands;sample.focused=true;sample.tick=GetTickCount64();
    float axes[2]{};
    require(!thief::firstPersonRoomscaleInput(p,axes,.02f)&&!thief::firstPersonRoomscaleMotorActive(p),"cover peeking cannot move attached collision body");
    // Regression: physically look around a corner, then enter PeekAround
    // without a body turn. The camera must not re-align to the actor root.
    head.orientation=circlevr::Quat::fromAxisAngle({0,1,0},1.04719755f);
    apply(".?AVCover@Player@@");
    const circlevr::Quat looked{pose[4],pose[5],pose[6],pose[7]};
    const circlevr::Vec3 beforePeek{pose[0],pose[1],pose[2]};
    worlds[1].p=worlds[1].p+circlevr::Vec3{.4f,.25f,.3f};
    put(state,0,base+0x28c7470);put(state,0x18,uint32_t(0xd4524f71));
    for(unsigned i=0;i<16;++i){Sleep(20);apply(".?AVCover@Player@@");}
    auto viewDirection=[&](){return circlevr::rotate(circlevr::Quat{pose[4],pose[5],pose[6],pose[7]},{0,0,1});};
    require(circlevr::length(viewDirection()-circlevr::rotate(looked,{0,0,1}))<.002f,"PeekAround cannot reset a physical look to body heading");
    require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-beforePeek)<.002f,"preparatory animated lean cannot move the settled cover eye");
    put(state,0,base+0x28c8020);
    for(unsigned i=0;i<16;++i){Sleep(20);apply(".?AVCover@Player@@");}
    require(circlevr::length(viewDirection()-circlevr::rotate(looked,{0,0,1}))<.002f,"return from PeekAround retains physical look too");
    // Actual corner selector uses a model rotated 90 degrees from actor.
    // Preserve that native reference while removing the HMD-facing demand.
    std::array<unsigned char,0x40> metadata{},row{};
    std::array<unsigned char,0x510> baseModel{};std::array<unsigned char,0x60> model{};
    uintptr_t modelPtr=uintptr_t(model.data()),handle=uintptr_t(&modelPtr),entry=uintptr_t(&handle);
    put(actor,0x1a0,uintptr_t(metadata.data()));put(metadata,0x28,uint32_t(1));put(metadata,0x30,uintptr_t(row.data()));
    put(row,0,uint32_t(0x7339d08c));put(row,8,uintptr_t(baseModel.data()));put(row,0x14,uint8_t(1));
    put(baseModel,8,uint32_t(2));put(baseModel,0x500,uint32_t(1));put(baseModel,0x4f8,uintptr_t(&entry));
    put(model,0x30,circlevr::Quat{0,0,0,1});
    put(model,0x50,circlevr::Quat::fromAxisAngle({0,1,0},-1.57079633f));
    put(actor,0x3088,uint32_t(3));
    sample.hands[0].tracked=sample.hands[1].tracked=true;sample.tick=GetTickCount64();sample.sequence++;
    XINPUT_GAMEPAD coverPad{};
    thief::firstPersonCoverCornerControls(p,sample,coverPad,true);
    coverPad.wButtons=XINPUT_GAMEPAD_B;coverPad.sThumbLY=32767;
    thief::firstPersonCoverCornerControls(p,sample,coverPad,true);
    circlevr::Vec3 intent{0,0,1};
    require(thief::firstPersonCoverCornerInput(p,intent)&&intent.x<-.99f&&std::abs(intent.z)<.002f,"offered forward+cover uses native model +Z, not root or HMD");
    thief::ClimbInputProjection projection;float mapped[2]{};
    const auto nativeCamera=circlevr::Quat::fromAxisAngle({0,1,0},.7f);
    require(projection.map(intent,nativeCamera,1,mapped),"corner intent projects into original camera axes");
    require(circlevr::length(circlevr::rotate(nativeCamera,{-mapped[0],0,-mapped[1]})-intent)<.002f,"raw and world corner axes agree");
    coverPad={};thief::firstPersonCoverCornerControls(p,sample,coverPad,true);
    require((coverPad.wButtons&XINPUT_GAMEPAD_B)&&coverPad.sThumbLY==32767&&thief::firstPersonCoverCornerInput(p,intent),"short button tap remains a coherent action during native lean preparation");
    auto movedCover=cover;put(actor,0x1b58,uintptr_t(movedCover.data()));put(state,8,uintptr_t(movedCover.data()));
    coverPad={};thief::firstPersonCoverCornerControls(p,sample,coverPad,true);
    require((coverPad.wButtons&XINPUT_GAMEPAD_B)&&thief::firstPersonCoverCornerInput(p,intent),"relocated owned cover component cannot cancel pending corner action");
    put(actor,0x1b58,uintptr_t(cover.data()));put(state,8,uintptr_t(cover.data()));
    put(actor,0x3088,uint32_t(0));
    coverPad={};thief::firstPersonCoverCornerControls(p,sample,coverPad,true);
    require(!thief::firstPersonCoverCornerInput(p,intent)&&!coverPad.wButtons,"leaving offered corner cancels pending button and direction");
    put(state,0,base+0x28c7470);
    coverPad={};coverPad.wButtons=XINPUT_GAMEPAD_B;coverPad.sThumbLY=32767;
    thief::firstPersonCoverCornerControls(p,sample,coverPad,true);
    require(thief::firstPersonCoverCornerInput(p,intent),"native PeekAround permits deliberate corner action outside tutorial");
    coverPad={};coverPad.sThumbLY=-32767;thief::firstPersonCoverCornerControls(p,sample,coverPad,true);
    require(!thief::firstPersonCoverCornerInput(p,intent)&&!coverPad.wButtons,"deliberate backwards stick cancels the queued interaction");
    coverPad={};coverPad.wButtons=XINPUT_GAMEPAD_B;coverPad.sThumbLY=32767;sample.tick=GetTickCount64()-200;
    thief::firstPersonCoverCornerControls(p,sample,coverPad,true);
    require(!thief::firstPersonCoverCornerInput(p,intent),"stale controller state cannot request a corner");
    thief::CoverCornerRequest request;
    request.update(true,true,false,0,0,1000);
    require(request.update(true,true,true,0,1,1020)&&request.pending,"corner press begins one request");
    request.update(true,true,false,0,0,1040);
    require(request.pending,"short tap is not lost before the game finishes leaning");
    request.update(true,true,true,0,1,1200);
    request.update(true,true,true,0,1,2220);
    require(!request.pending,"held button cannot extend the deadline");
    request.update(true,true,true,0,1,2240);require(!request.pending,"timeout cannot retrigger from held controls");
    request.update(true,true,false,0,0,2260);require(request.update(true,true,true,0,1,2280),"a new deliberate tap can retry");
    request.update(false,true,true,0,1,2300);require(!request.pending,"focus or owner loss cancels immediately");
    worlds[1].p={10,3.3925f,5};apply(".?AVMove@Player@@");
    for(unsigned i=0;i<24;++i){Sleep(25);apply(".?AVMove@Player@@");}
    require(std::abs(pose[1]-3.5225f)<.002f,"leaving cover retains original standing calibration");
    puts("Production cover peek: neck/physical height, gaze continuity, native corner direction and input guards passed (offline only).");return 0;
   }
   if(!strcmp(argv[1],"--free-crouch-roomscale")){
    require(thief::alphaSettings().stableUpperBody&&thief::alphaSettings().armIK,"upright crouch fixture uses production body/arm defaults");
    thief::testFreeCrouch=thief::testCrouchButton=true;
    Local liveRoot=root;liveRoot.p={0,.55f,-.12f};put(anim,0x100,uintptr_t(&liveRoot));
    put(anim,0x110,uintptr_t(1));put(anim,0x70,uint64_t(0xe));
    worlds[1].p={10.10f,2.69f,5.37f}; // bent native neck, NOT the upright eye
    auto& sample=thief::hands::testHands;sample.focused=true;sample.session=1;
    for(unsigned h=0;h<2;++h){sample.hands[h].tracked=true;sample.hands[h].grip.orientation.w=1;
     sample.hands[h].grip.position={h?.2f:-.2f,1.45f,-.3f};}
    const char* crouch=".?AVCrouch@Player@@";
    for(auto& hand:sample.hands){hand.aimTracked=true;hand.aim=hand.grip;}
    apply(".?AVStrafeMelee@Player@@"); // preceding standing camera commit
    strcpy_s(p.state,crouch);p.body=thief::classifyNativeBody(crouch);
    circlevr::Pose entry;bool entryAnchored{};uint64_t entryEpoch{};
    require(thief::firstPersonUpperFrame(p,entry,entryAnchored,entryEpoch)&&!entryEpoch&&!entryAnchored,
     "first crouch animation already has upright carrier before the camera commits its new state");
    apply(crouch);
    require(thief::firstPersonUpperFrame(p,entry,entryAnchored,entryEpoch)&&!entryEpoch,
     "crouch entry stays live/upright rather than waiting850ms or caching a standing pose");
    require(closeFloat(pose[0],10)&&closeFloat(pose[2],5),"free crouch remains centered on the actor");
    require(closeFloat(pose[1],3.2725f),"free crouch eye uses native pelvis drop plus 13 cm, not bent neck height");
    sample.tick=GetTickCount64();circlevr::Pose weaponAim;
    require(thief::firstPersonHand(1,true,weaponAim),"crouch retains dominant weapon aim pose instead of generic-state rejection");
    require(thief::firstPersonHand(0,false,weaponAim),"crouch retains support-hand pose for two-hand contact");
    float axes[2]{};
    for(unsigned n=0;n<48;++n){Sleep(20);sample.tick=GetTickCount64();
     require(thief::firstPersonRoomscaleInput(p,axes,.02f),"free crouch accepts physical follow input");apply(crouch);}
    circlevr::Pose upper;bool anchored{};uint64_t epoch{};
    require(thief::firstPersonUpperFrame(p,upper,anchored,epoch)&&epoch&&!anchored,"free crouch has a settled low-pelvis carrier");
    // Deliberately leave native carrier yaw at identity. The visual torso must
    // follow the CURRENT head heading even if animation republishes old yaw.
    for(float angle:{.5f,1.5f,3.0f,-1.2f}){
     head.orientation=circlevr::Quat::fromAxisAngle({0,1,0},angle);apply(crouch);
     circlevr::Quat desired;
     require(thief::firstPersonGroundOrientation(p.handle,p.generation,desired),"crouch body heading available");
     require(thief::firstPersonUpperFrame(p,upper,anchored,epoch),"crouch upper heading available");
     require(circlevr::length(circlevr::rotate(upper.orientation,{0,0,1})-circlevr::rotate(desired,{0,0,1}))<.0001f,"crouched torso follows physical turn, not stale animated yaw");
     require(closeFloat(pose[0],10)&&closeFloat(pose[2],5),"physical half-turn cannot orbit centered crouch camera");
     // The native animation later rebuilds joints using its OWN carrier.
     // Verify persistent local encoding, not just a successful temporary cache.
     for(float nativeYaw:{0.f,1.2f,3.14159265f,-.7f}){
      const circlevr::Pose nativeCarrier{circlevr::Quat::fromAxisAngle({0,1,0},nativeYaw),{10,2,5}};
      const circlevr::Pose wanted{desired,{10,2.55f,5}};
      const auto local=thief::encodeVisualRoot(nativeCarrier,wanted);
      const auto rebuilt=circlevr::compose(nativeCarrier,local);
      require(circlevr::length(rebuilt.position-wanted.position)<.0001f&&
       circlevr::length(circlevr::rotate(rebuilt.orientation,{0,0,1})-circlevr::rotate(desired,{0,0,1}))<.0001f,
       "crouch yaw survives native root reevaluation including backwards-facing animation");
      const circlevr::Pose upperLocal{circlevr::Quat::fromAxisAngle({1,0,0},.2f),{0,.4f,0}};
      const auto rebuiltUpper=circlevr::compose(rebuilt,upperLocal);
      require(circlevr::length(rebuiltUpper.position-circlevr::Vec3{10,2.95f,5})<.0001f,
       "upright torso remains centered above low pelvis after native rebuild");
     }
    }
    // Reuse the production stair filter while crouched. Camera, upper body
    // and tracked hands must share the SAME accepted height in this frame.
    const float eyeHeight=pose[1]-p.root[1];float maxFloor{};
    axes[0]=0;axes[1]=-1;
    for(unsigned n=0;n<24;++n){Sleep(12);sample.tick=GetTickCount64();
     require(thief::firstPersonRoomscaleInput(p,axes,.02f),"crouch motor stays eligible on stairs");
     p.root[0]+=.015f;p.root[1]=2.f+(n<12?float(n/3):float((23-n)/3))*.06f;
     circlevr::Pose targets[2],carrier;bool tracked[2];circlevr::Vec3 floor;
     require(thief::firstPersonArmTargets(p,targets,tracked,&carrier),"crouched hands follow the floor carrier");
     require(thief::firstPersonUpperFrame(p,upper,anchored,epoch,&floor),"crouched torso shares floor carrier");apply(crouch);
     maxFloor=std::max(maxFloor,std::abs(floor.y));
     require(closeFloat(pose[1]-upper.position.y,eyeHeight),"crouch camera and torso share stair correction");
     require(closeFloat(targets[0].position.y-pose[1],-.25f),"crouch hand and camera height stay in phase");
    }
    require(maxFloor>.01f,"crouch test traversed an actually smoothed stair height");
    // Physical crouching remains a single head-height change, never native
    // pelvis lowering PLUS physical head lowering. Button release is separate.
    thief::testCrouchButton=false;head.position.y-=.4f;
    // This is a new animation frame too. Prepare its shared floor before
    // Camera::Commit, as above and in production; otherwise the old arm
    // carrier and a newly advanced stair filter differ by scheduling time.
    {sample.tick=GetTickCount64();circlevr::Pose targets[2],carrier;bool tracked[2];
     require(thief::firstPersonArmTargets(p,targets,tracked,&carrier),"physical crouch frame prepares its shared floor");}
    apply(crouch);
    require(thief::firstPersonUpperFrame(p,upper,anchored,epoch),"physical crouch keeps the shared floor carrier");
    if(!closeFloat(pose[1]-upper.position.y,1.3925f+.13f-.3f))
     std::fprintf(stderr,"Physical crouch height: eye=%.7f upper=%.7f difference=%.7f expected=%.7f\n",pose[1],upper.position.y,pose[1]-upper.position.y,1.3925f+.13f-.3f);
    require(closeFloat(pose[1]-upper.position.y,1.3925f+.13f-.3f),"physical crouch follows lowered body with at most5cm extra lowering");
    // Camera reads the already evaluated pelvis. It must use the extra leg
    // solve's38cm once, never apply another fixed drop to that same world root.
    thief::testCrouchButton=true;head.position.y+=.4f;
    thief::recenterFirstPerson();worlds[0].p={p.root[0],p.root[1]+.17f,p.root[2]};
    put(anim,0x70,uint64_t(0xf));apply(crouch);
    require(closeFloat(pose[1]-p.root[1],.8925f),"camera follows evaluated deeper pelvis by38cm exactly once");
    // Reproduce the child tunnel failure: native Crouch remains because the
    // overhead probe is blocked, but A/Toggle has already been released.
    thief::testCrouchBlocked=true;thief::testCrouchButton=false;
    const float tunnelEye=pose[1];head.position.y+=.3f;apply(crouch);
    require(closeFloat(pose[1],tunnelEye),"blocked ceiling retains lowered eye after button release and physical rise");
    require(closeFloat(thief::firstPersonCrouchViewDepth(p,.2f),.63f),"stabilized upper branch honors the same retained tunnel depth as the eye");
    auto tunnelWrongOwner=p;++tunnelWrongOwner.generation;
    require(closeFloat(thief::firstPersonCrouchViewDepth(tunnelWrongOwner,.2f),.2f),"old tunnel ceiling depth cannot leak to another actor lifetime");
    {
     sample.tick=GetTickCount64();circlevr::Pose targets[2],carrier;bool tracked[2];
     require(thief::firstPersonArmTargets(p,targets,tracked,&carrier),"tunnel still permits tracked hands");
     auto constrained=thief::firstPersonCrouchTargets(p,.63f,targets,carrier);
     require(constrained.valid&&closeFloat(carrier.position.y,tunnelEye),"arm solve and camera use the same blocked eye height");
     require(closeFloat(targets[0].position.y-carrier.position.y,-.55f),"headroom cap preserves physical hand/head relationship after user rises30cm");
     thief::commitFirstPersonCrouchEye(p,constrained);apply(crouch);
     require(closeFloat(pose[1],tunnelEye),"camera commit cannot undo blocked hand-frame correction");
    }
    // Recorded film reset briefly returns the actor to Move with a standing
    // rig, even though the same ceiling is still blocked. Preserve the eye,
    // then hand normal direction/roomscale back to the owned crouch.
    const auto lowHead=worlds[1];
    scene.kind=thief::NativeScene::Cutscene;strcpy_s(p.state,".?AVScript@Player@@");fillPose(pose);
    require(!thief::applyFirstPersonCamera(p,scene,head,true,pose),"tunnel lease never overrides a real cinematic camera");
    scene.kind=thief::NativeScene::GameplayCandidate;
    worlds[0].p={p.root[0],p.root[1]+.8f,p.root[2]};
    worlds[1].p={p.root[0],p.root[1]+1.3925f,p.root[2]};apply(".?AVMove@Player@@");
    require(pose[1]<=tunnelEye+.0001f,"post-film Move cannot put the known tunnel eye above its fitted height");
    worlds[0].p={p.root[0],p.root[1]+.17f,p.root[2]};worlds[1]=lowHead;apply(crouch);
    sample.tick=GetTickCount64();axes[0]=axes[1]=0;
    require(thief::firstPersonRoomscaleInput(p,axes,.02f),"restored tunnel crouch keeps normal VR movement input");
    require(pose[1]<=tunnelEye+.0001f,"crouch re-entry cannot reintroduce a standing eye");
    thief::testCrouchBlocked=false;head.position.y-=.3f;apply(crouch);
    require(closeFloat(pose[1]-p.root[1],1.0425f),"leaving low geometry permits15cm rise above still-crouched body");
    thief::testCrouchButton=true;apply(crouch);
    // Entry still follows the accepted lowering. Once settled, animated
    // foot reach must not lift/lower the view again on each crouched step.
    for(bool platform:{false,true}){
     ++p.generation;p.root[0]=10;p.root[1]=2;p.root[2]=-871;
     p.parent={};if(platform){p.parent.valid=true;p.parent.binding=17;p.parent.rotation[3]=1;p.parent.local[1]=2;}
     worlds[0].p={p.root[0],p.root[1]+.17f,p.root[2]};apply(crouch);
     for(unsigned n=0;n<12;++n){
      Sleep(12);sample.tick=GetTickCount64();++sample.sequence;
      p.root[0]+=.01f;p.root[1]=2+(platform?.12f*std::sin(n*.4f):.04f*float(n/3));
      if(platform)p.parent.position[1]=p.root[1]-2;
      float input[2]{0,-1};thief::firstPersonRoomscaleInput(p,input,.02f);
      circlevr::Pose targets[2],carrier,upper;bool tracked[2],anchored{};uint64_t epoch{};circlevr::Vec3 floor;
      require(thief::firstPersonArmTargets(p,targets,tracked,&carrier),"crouch eye staging follows tracked-arm carrier");
      require(thief::firstPersonUpperFrame(p,upper,anchored,epoch,&floor),"solved crouch uses same floor as body");
      const float depth=.55f+.08f*std::sin(n*.7f);
      auto adjusted=thief::firstPersonCrouchTargets(p,depth,targets,carrier);
      require(adjusted.valid,"valid crouch height prepares shared camera/controller targets");
      require(closeFloat(targets[0].position.y-carrier.position.y,-.25f),"crouch height adjustment preserves tracked hand/head separation");
      thief::commitFirstPersonCrouchEye(p,adjusted);
      worlds[0].p={p.root[0],p.root[1]+floor.y+.8f-depth,p.root[2]};apply(crouch);
      require(closeFloat(pose[1],carrier.position.y),"crouch camera uses same solved frame as hands on stairs and boat");
      require(closeFloat(pose[1]-upper.position.y,1.3925f+.13f-depth),"eye stays above upright torso, not stale settled crouch height");
     }
     float heldDepth{};bool settled=false;float minEye=1e9f,maxEye=-1e9f;
     for(unsigned n=0;n<105;++n){
      Sleep(12);sample.tick=GetTickCount64();++sample.sequence;
      p.root[0]+=.01f;p.root[1]=2+(platform?.12f*std::sin(n*.3f):.04f*float((n/4)%4));
      if(platform)p.parent.position[1]=p.root[1]-2;
      float input[2]{0,-1};thief::firstPersonRoomscaleInput(p,input,.02f);
      circlevr::Pose targets[2],carrier,upper;bool tracked[2],anchored{};uint64_t epoch{};circlevr::Vec3 floor;
      require(thief::firstPersonArmTargets(p,targets,tracked,&carrier),"walking crouch keeps tracked hand carrier");
      require(thief::firstPersonUpperFrame(p,upper,anchored,epoch,&floor),"walking crouch retains body/floor frame");
      // Recorded one-stance leg solver variation is about13cm. Exercise a
      // wider16cm cycle, with real ground/boat translation at the same time.
      const float solvedDepth=.55f+.08f*std::sin(n*.65f);
      const float viewDepth=thief::firstPersonCrouchViewDepth(p,solvedDepth);
      if(epoch){if(!settled){heldDepth=viewDepth;settled=true;}
       require(closeFloat(viewDepth,heldDepth),"settled crouch view must ignore animated foot/pelvis depth");}
      auto adjusted=thief::firstPersonCrouchTargets(p,solvedDepth,targets,carrier);
      require(adjusted.valid&&closeFloat(adjusted.depth,viewDepth),"body and hand staging choose the same crouch height");
      const circlevr::Pose solvedRoot{circlevr::Quat::fromAxisAngle({0,1,0},n*.1f),{p.root[0],p.root[1]+floor.y+.8f-solvedDepth,p.root[2]}};
      const circlevr::Pose chestLocal{circlevr::Quat::identity(),{0,.3f,0}};
      const auto stableChest=thief::crouchUpperPose(solvedRoot,chestLocal,solvedDepth,viewDepth);
      // Persisting the compensated local must survive the native rebuild.
      const auto chestInRoot=thief::encodeVisualRoot(solvedRoot,stableChest);
      const auto rebuilt=circlevr::compose(solvedRoot,chestInRoot);
      require(closeFloat(rebuilt.position.y-upper.position.y,1.1f-viewDepth),"upper body counters leg bob in persistent locals");
      require(closeFloat(carrier.position.y-rebuilt.position.y,1.3925f+.13f-1.1f),"eye remains above the stabilized chest");
      require(closeFloat(targets[0].position.y-carrier.position.y,-.25f),"crouched hand stays fixed relative to stabilized view");
      thief::commitFirstPersonCrouchEye(p,adjusted);
      worlds[0].p=solvedRoot.position;apply(crouch);
      require(closeFloat(pose[1],carrier.position.y),"camera commit cannot restore crouched head bob");
      if(epoch){minEye=std::min(minEye,pose[1]);maxEye=std::max(maxEye,pose[1]);require(closeFloat(pose[1]-upper.position.y,1.3925f+.13f-heldDepth),"stairs/boat move floor, never recalibrate duck depth");}
     }
     if(!settled||maxEye-minEye<=.003f)printf("Crouch floor fixture platform=%d settled=%d range=%f\n",platform,settled,maxEye-minEye);
     require(settled&&maxEye-minEye>.003f,"stable posture still follows real stairs/platform height");
     // Actual headset motion remains live; only authored step bob is removed.
     const float priorEye=pose[1];head.position.y+=.1f;apply(crouch);
     require(closeFloat(pose[1]-priorEye,.1f),"settled crouch retains physical tiptoe height");
     head.position.y-=.1f;apply(crouch);
     auto wrongOwner=p;++wrongOwner.generation;
     require(closeFloat(thief::firstPersonCrouchViewDepth(wrongOwner,.3f),.3f),"another actor lifetime cannot inherit settled depth");
     // A failed arm solve never calls commit; merely preparing another target
     // must leave the accepted camera frame and its depth unchanged.
     circlevr::Pose targets[2],carrier,before,after;bool tracked[2];sample.tick=GetTickCount64();
     require(thief::firstPersonArmTargets(p,targets,tracked,&carrier),"rollback fixture has current hands");
     require(thief::firstPersonView(p,before),"read committed crouch view");
     require(thief::firstPersonCrouchTargets(p,.2f,targets,carrier).valid,"prepare deliberately uncommitted body candidate");
     require(thief::firstPersonView(p,after)&&circlevr::length(after.position-before.position)<.00001f,"failed body/arm transaction cannot publish a new camera height");
    }
    p.parent={};
    // A slow camera update must not invalidate a still-active actor's held
    // button. Its physical height becomes unknown instead. Explicit suspend,
    // another avatar and traversal handoff must still reject the context.
    float crouchDrop{};apply(crouch);
    require(thief::firstPersonCrouchContext(p,crouchDrop)&&std::isfinite(crouchDrop),"active crouch has calibrated physical height");
    Sleep(180);
    require(thief::firstPersonCrouchContext(p,crouchDrop)&&!std::isfinite(crouchDrop),"stale render pose leaves digital crouch context active without stale physical height");
    auto relocated=p;relocated.player+=0x680;
    require(thief::firstPersonCrouchContext(relocated,crouchDrop),"camera crouch context follows stable handle, not relocated object");
    ++relocated.generation;
    require(!thief::firstPersonCrouchContext(relocated,crouchDrop),"old rig cannot drive newly generated actor");
    thief::suspendFirstPerson();
    require(!thief::firstPersonCrouchContext(p,crouchDrop),"disabled first-person context cancels digital crouch");
    apply(crouch);
    for(const char* state:{".?AVCover@Player@@",".?AVSwim@Player@@",".?AVEdge@Player@@",".?AVFreeRope@Player@@"}){
     apply(state);sample.tick=GetTickCount64();axes[0]=axes[1]=0;
     require(!thief::firstPersonRoomscaleInput(p,axes,.02f),"attached states retain their own movement rules");
     if(strcmp(state,".?AVCover@Player@@"))require(!thief::firstPersonHand(1,true,weaponAim),"free crouch weapon pose fix cannot grant guns to contact traversal/swimming");
    }
    thief::testFreeCrouch=false;apply(crouch);sample.tick=GetTickCount64();
    require(!thief::firstPersonRoomscaleInput(p,axes,.02f),"scripted non-owned crouch cannot gain roomscale movement");
    puts("Free crouch: stable step-independent eye/chest/hands, live stairs/platform/HMD, entry, ceiling, ownership and traversal guards passed (offline only).");return 0;
   }
   if(!strcmp(argv[1],"--stealth-roomscale")){
    // Recorded Move / Stealth profile: native crouch predicate is false,
    // reference head1.3925m but actual lowered head1.1275m above root.
    uintptr_t mode=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+0x28e2a10;
    put(actor,0x3c50,uintptr_t(&mode));
    Local liveRoot=root;liveRoot.p={0,.65f,-.12f};put(anim,0x100,uintptr_t(&liveRoot));
    // Real scene: root world-cache bit0 is absent while head/wrists are valid.
    put(anim,0x110,uintptr_t(1));put(anim,0x70,uint64_t(0xe));
    worlds[0].p={10,2.65f,4.88f};
    worlds[1].p={10.005f,3.1275f,4.93f};apply(".?AVMove@Player@@");
    require(closeFloat(pose[0],10)&&closeFloat(pose[2],5),"stealth uses centered ground pivot");
    require(closeFloat(pose[1],3.3725f),"upright stealth eye uses child reference above low pelvis plus 13 cm, not the bent head");
    circlevr::Quat directHeading{};
    require(thief::firstPersonStandingWalkOrientation(p,directHeading),"free stealth movement uses direct input speed despite retained low collision posture");
    auto& sample=thief::hands::testHands;sample.focused=true;sample.tick=GetTickCount64();
    float axes[2]{};require(thief::firstPersonRoomscaleInput(p,axes,.02f),"stealth allows physical motor");
    head.position.x+=.10f;apply(".?AVMove@Player@@");sample.tick=GetTickCount64();
    require(thief::firstPersonRoomscaleInput(p,axes,.02f)&&std::hypot(axes[0],axes[1])>.001f&&thief::firstPersonRoomscaleMotorActive(p),"physical sideways step becomes native collision command");
    axes[0]=.5f;axes[1]=0;sample.tick=GetTickCount64();
    require(thief::firstPersonRoomscaleInput(p,axes,.02f)&&!thief::firstPersonRoomscaleMotorActive(p)&&closeFloat(axes[0],.5f),"manual stealth input takes priority over physical motor");
    for(unsigned i=0;i<24;++i){Sleep(40);apply(".?AVMove@Player@@");}
    circlevr::Pose upperFrame{};bool anchored{};uint64_t postureEpoch{};
    require(thief::firstPersonUpperFrame(p,upperFrame,anchored,postureEpoch)&&postureEpoch&&!anchored,
     "upright stealth settles and enables upper-body solve without lazy root-world cache");
    head.orientation=circlevr::Quat::fromAxisAngle({0,1,0},1.57079633f);apply(".?AVMove@Player@@");
    circlevr::Quat orientation{};
    require(thief::firstPersonGroundOrientation(p.handle,p.generation,orientation)&&std::abs(circlevr::rotate(orientation,{0,0,1}).x)>.99f,"physical head turn drives stealth body heading");
    for(const char* state:{".?AVCover@Player@@",".?AVSwim@Player@@",".?AVEdge@Player@@",".?AVFreeRope@Player@@"}){
     apply(state);sample.tick=GetTickCount64();axes[0]=axes[1]=0;
     require(!thief::firstPersonRoomscaleInput(p,axes,.02f)&&!thief::firstPersonRoomscaleMotorActive(p),"attached states stay excluded even with allocated stealth mode");
    }
    puts("Stealth roomscale, upright child posture, direct movement and traversal exclusions passed (offline only).");return 0;
   }
   worlds[1].p={10,3.3925f,5};apply(".?AVMove@Player@@");
   require(closeFloat(pose[1],3.5225f),"young character uses reference height plus exactly 13 cm");
   worlds[1].p={10.2f,2.7f,5.15f};apply(".?AVEdge@Player@@");
   require(closeFloat(pose[0],10)&&closeFloat(pose[2],5),"hanging view centered despite native head XZ offset");
   require(thief::firstPersonView(p,view0),"hanging view available");
   thief::hands::Snapshot hands;hands.session=1;hands.sequence=1;hands.focused=true;hands.tick=GetTickCount64();
   XINPUT_GAMEPAD pad{};pad.sThumbRX=32767;thief::firstPersonMovement(hands,pad,false);
   require(thief::firstPersonView(p,view1)&&circlevr::length(view0.position-view1.position)<.00001f,"stick turn cannot orbit hanging camera between input and commit");
   apply(".?AVEdgeClimbUp@Player@@");p.root[1]+=.5f;worlds[1].p.y+=.5f;apply(".?AVMove@Player@@");
   circlevr::Quat orientation;
   require(!thief::firstPersonWalkOwner(p.handle,p.generation)&&!thief::firstPersonGroundOrientation(p.handle,p.generation,orientation),"final mantle bypasses direct-stop and body-turn owners");
   require(pose[1]>3.25f&&pose[1]<3.55f,"final mantle follows real root/head instead of adult standing-height jump");
   auto& sample=thief::hands::testHands;sample=hands;sample.tick=GetTickCount64();
   for(auto& h:sample.hands){h.tracked=true;h.grip.orientation.w=1;h.grip.position={0,1.4f,-.3f};}
   circlevr::Pose targets[2];bool tracked[2]{};
   require(!thief::firstPersonArmTargets(p,targets,tracked),"mantle keeps native hands until landing continuation ends");
   for(unsigned i=0;i<18;++i){Sleep(40);apply(".?AVMove@Player@@");}
   require(thief::firstPersonWalkOwner(p.handle,p.generation)&&thief::firstPersonGroundOrientation(p.handle,p.generation,orientation),"ordinary direct walking resumes after bounded handoff");
   thief::recenterFirstPerson();worlds[1].p={10.3f,4.2f,5.2f};apply(".?AVJump@Player@@");
   require(closeFloat(pose[0],10.3f)&&closeFloat(pose[1],4.33f)&&closeFloat(pose[2],5.2f),"normal jump uses full head translation above reference standing height");
   const circlevr::Vec3 beforeFlight{pose[0],pose[1],pose[2]};
   worlds[1].p=worlds[1].p+circlevr::Vec3{.2f,.3f,-.1f};Sleep(2);apply(".?AVJump@Player@@");
   require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-beforeFlight-circlevr::Vec3{.2f,.3f,-.1f})<.00001f,"visible animated jump motion reaches production camera in same update with fixed collision root");
   const circlevr::Vec3 beforeMissing{pose[0],pose[1],pose[2]};put(anim,0x110,uintptr_t(1));p.root[1]+=.4f;Sleep(2);apply(".?AVJump@Player@@");
   require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-beforeMissing-circlevr::Vec3{0,.4f,0})<.00001f,"missing joint retains previous offset and immediate actor translation");
   // Captured failure: state remains Edge while head rises from .776 to
   //1.368m above root. Root-only release left the view59cm inside the torso.
   put(anim,0x110,uintptr_t(0));thief::recenterFirstPerson();
   p.root[0]=9.103f;p.root[1]=3.555f;p.root[2]=14.615f;
   worlds[1].p={p.root[0],p.root[1]+.776f,p.root[2]};
   thief::testContactValid=true;thief::testContact.position[0]=p.root[0];
   thief::testContact.position[1]=p.root[1]+1.1f;thief::testContact.position[2]=p.root[2];
   thief::testContact.rotation[3]=1;thief::testContact.halfSpan=.075f;
   worlds[2].p={p.root[0]-.1f,p.root[1]+1.1f,p.root[2]};worlds[3].p=worlds[2].p+circlevr::Vec3{.2f,0,0};
   apply(".?AVEdge@Player@@");
   for(unsigned i=0;i<45;++i){Sleep(40);apply(".?AVEdge@Player@@");}
   // Destination is not followed, even though it is a valid native contact.
   thief::testContact.position[1]+=1.08f;
   p.root[1]=4.027f;worlds[1].p={p.root[0]-.012f,5.395f,p.root[2]-.111f};
   apply(".?AVEdge@Player@@");
   for(unsigned i=0;i<6;++i){Sleep(40);apply(".?AVEdge@Player@@");}
   require(pose[1]>5.445f&&pose[1]<5.54f,"Edge-internal transfer releases stale eye height and stays above the head");
   require(std::abs(pose[0]-worlds[1].p.x)<.03f&&std::abs(pose[2]-worlds[1].p.z)<.03f,"transfer follows real head translation instead of remaining inside centered torso");
   thief::testContactValid=false;
   thief::MantleHandoff transition;transition.update(".?AVMove@Player@@",1000);require(!transition.active(),"normal Move has no grace");
   transition.update(".?AVEdgeClimbUp@Player@@",1020);transition.update(".?AVMove@Player@@",1040);require(transition.active(),"pull-up arms handoff");
   transition.update(".?AVEdge@Player@@",1060);require(!transition.active(),"new catch cancels obsolete landing handoff");
   puts("Mantle ownership, young-avatar height and hanging turn-center checks passed (offline only).");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--climb-lateral")){
   using namespace thief;using circlevr::Vec3;using circlevr::Quat;
   constexpr float rad=3.14159265358979323846f/180.f;
   auto yaw=[&](float degrees){return Quat::fromAxisAngle({0,1,0},degrees*rad);};
   auto ray=[&](float degrees){return circlevr::rotate(yaw(degrees),{0,0,1});};
   auto same=[](Vec3 a,Vec3 b){return circlevr::length(a-b)<.0002f;};
   // Independent native-axis round trip: arbitrary authored orbit, world yaw
   // wrap and sloping carriers must still yield the body's lateral tangent.
   for(float base:{-179.f,-80.f,0.f,110.f,179.f})for(float look:{-140.f,-90.f,0.f,90.f,140.f})for(float x:{-1.f,1.f}){
    ClimbLateralIntent lateral;Vec3 requested;
    const auto body=yaw(base)*Quat::fromAxisAngle({1,0,0},.2f)*Quat::fromAxisAngle({0,0,1},.1f);
    require(lateral.map(body,ray(base+look),x,requested)&&same(requested,circlevr::rotate(yaw(base),{-x,0,0})),"sideways stays body-relative through 90-degree look and yaw wrap");
    ClimbInputProjection projection;projection.vertical=true;float axes[2]{};const auto native=yaw(base-73);
    require(projection.map(requested,native,.6f,axes)&&!projection.vertical,"body lateral clears old vertical intent");
    const auto decoded=circlevr::rotate(native,{-axes[0],0,-axes[1]});
    require(same(decoded,requested*.6f),"native remapping preserves body tangent and analog magnitude");
   }
   ClimbLateralIntent held;Vec3 requested;
   for(float corner:{0.f,45.f,90.f,135.f,179.f}){
    require(held.map(yaw(corner),ray(0),1,requested)&&same(requested,circlevr::rotate(yaw(corner),{-1,0,0})),"held lateral rotates with current body through corners without flipping");
   }
   held.release();require(held.map(yaw(0),ray(160),1,requested)&&same(requested,{1,0,0}),"deliberate rearward look reverses a new lateral command");
   held.release();require(held.map(yaw(0),ray(135),1,requested)&&same(requested,{1,0,0}),"rearward threshold hysteresis retains sign");
   held.release();require(held.map(yaw(0),ray(110),1,requested)&&same(requested,{-1,0,0}),"return below 120 degrees restores body side");
   held.release();require(held.map(yaw(0),{0,1,0},1,requested)&&same(requested,{-1,0,0}),"straight-up gaze cannot invent a rearward heading");
   require(!held.map({0,0,0,0},ray(0),1,requested),"invalid body rotation is rejected");

   // R023 adult ledge capture: correct body-lateral +640, but native +690
   // stayed zero in 549/597 strong-input samples until orbit-relative Y rose.
   // Reproduce that camera-independence with the recorded ray/analog strength.
   ClimbLateralSelection selected;NativeInputIdentity owner{{0x10d6c049e0,11398},7};
   Vec3 captured{-.446207f,0,.89493f};captured=captured*(1.f/circlevr::length(captured));
   for(float amount:{.398269f,.6f,1.f})for(float sign:{-1.f,1.f}){
    const Vec3 lateral=captured*sign;Vec3 result{};
    selected.record(owner,true,lateral,amount,1000);
    require(selected.select(owner,lateral*amount,amount,1011,result)&&same(result,lateral),"native zero selector receives captured body-lateral direction at all analog strengths");
    require(!selected.select(owner,{},amount,1011,result),"no replacement for a neutral native movement request");
    require(!selected.select(owner,lateral*(-amount),amount,1011,result),"different native direction cannot borrow previous lateral intent");
    require(!selected.select(owner,lateral*amount,amount*.5f,1011,result),"native analog magnitude must match source poll");
    require(!selected.select(owner,{0,amount,0},amount,1011,result),"upward request cannot become sideways");
    require(!selected.select(owner,lateral*amount,amount,1101,result),"stale side command expires");
    require(!selected.select(owner,lateral*amount,amount,999,result),"backwards clock rejected");
    auto changed=owner;++changed.actor.generation;
    require(!selected.select(changed,lateral*amount,amount,1011,result),"reused actor cannot borrow direction");
    changed=owner;++changed.actor.handle;
    require(!selected.select(changed,lateral*amount,amount,1011,result),"another actor cannot borrow direction");
    changed=owner;++changed.recenter;
    require(!selected.select(changed,lateral*amount,amount,1011,result),"recenter invalidates native selection");
    selected.record(owner,false,lateral,amount,1020);
    require(!selected.select(owner,lateral*amount,amount,1020,result),"forward or jump request clears pending lateral selection");
   }

   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"0");
   SetEnvironmentVariableW(L"THIEF_SNAP_TURN",L"1");SetEnvironmentVariableW(L"THIEF_SNAP_ANGLE",L"30");
   setFirstPersonClimbInputReady(true);
   for(const char* state:{".?AVEdge@Player@@",".?AVOverHeadSwing@Player@@"})for(int stick=0;stick<2;++stick){
    recenterFirstPerson();NativePlayerSample p;p.player=p.handle=100;p.generation=1;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
    strcpy_s(p.state,state);p.body=classifyNativeBody(state);SceneSample scene;scene.kind=NativeScene::GameplayCandidate;
    circlevr::Pose head{{0,0,0,1},{0,1.7f,0}},view,before;float pose[8],amount{};
    auto apply=[&](float bodyYaw){const auto body=yaw(bodyYaw);memcpy(p.rootRotation,&body,sizeof(body));fillPose(pose);
     require(applyFirstPersonCamera(p,scene,head,true,pose)&&firstPersonView(p,view),"production climbing fixture");};
    apply(0);
    for(float bodyYaw:{0.f,30.f,60.f,90.f}){
     apply(bodyYaw);before=view;
     require(firstPersonClimbInput(p,.749f,-.662f,requested,amount)&&same(requested,circlevr::rotate(yaw(bodyYaw),{-1,0,0})),"production diagonal follows corner despite unchanged HMD");
     require(closeFloat(amount,std::hypot(.749f,.662f)),"lateral analog strength retained");
     Vec3 selectedRay{};
     require(firstPersonClimbLateralSelection(p,requested*amount,amount,selectedRay)&&same(selectedRay,requested),"production selector accepts only the current lateral world ray before native contacts");
     require(firstPersonView(p,view)&&same(circlevr::rotate(view.orientation,{0,0,1}),circlevr::rotate(before.orientation,{0,0,1})),"lateral input never rotates camera");
    }
    // Relocation between native polls uses live world orientation, not a
    // cached raw actor pointer or the previous attachment's orientation.
    p.player+=0x100;const auto body=yaw(-45);memcpy(p.rootRotation,&body,sizeof(body));
    require(firstPersonClimbInput(p,-1,0,requested,amount)&&same(requested,circlevr::rotate(body,{1,0,0})),"relocated actor uses current body frame");
    Vec3 selectedRay{};
    p.player+=0x100;
    require(firstPersonClimbLateralSelection(p,requested*amount,amount,selectedRay),"selection survives relocation by stable handle and generation");
    if(!strcmp(state,".?AVEdge@Player@@")){
     for(float side:{.8f,-.8f}){
      require(!firstPersonClimbInput(p,side,.6f,requested,amount),"lower diagonal reaches the authored input poll");
      require(!firstPersonClimbLateralSelection(p,requested*amount,amount,selectedRay),"lower diagonal clears the prior horizontal selector");
      require(!firstPersonPullUpButton(p),"lower diagonal does not request a pull-up");
     }
     require(firstPersonClimbInput(p,-1,0,requested,amount),"horizontal climbing resumes after lower diagonal");
    }
    auto foreign=p;++foreign.generation;
    require(!firstPersonClimbLateralSelection(foreign,requested*amount,amount,selectedRay),"selection rejects a recycled actor before camera refresh");
    ++p.generation;require(!firstPersonClimbInput(p,1,0,requested,amount),"reused actor generation is rejected before new camera sample");
    apply(0);require(firstPersonClimbInput(p,0,0,requested,amount)&&amount==0,"neutral releases lateral gesture");
    require(!firstPersonClimbLateralSelection(p,{},amount,selectedRay),"production neutral input clears downstream selection");
    if(stick){
     circle::motor::hands::Snapshot controls;controls.focused=true;controls.session=controls.bindingsEpoch=1;
     for(int n=0;n<6;++n)for(short x:{short(0),short(32767)}){
      Sleep(2);apply(0);XINPUT_GAMEPAD pad{};pad.sThumbRX=x;controls.sequence++;controls.tick=GetTickCount64();firstPersonMovement(controls,pad,false);
     }
    }else head.orientation=yaw(180);
    apply(0);
    require(firstPersonClimbInput(p,0,-1,requested,amount)&&same(requested,circlevr::rotate(view.orientation,{0,0,1}))&&requested.z<-.99f,"head/stick turn plus forward still selects opposite ledge");
    require(!firstPersonClimbLateralSelection(p,requested*amount,amount,selectedRay),"opposite-ledge forward request retains native selection");
    require(firstPersonClimbInput(p,0,1,requested,amount)&&same(requested,circlevr::rotate(view.orientation,{0,0,-1})),"backward retains the full opposite view ray");
    require(firstPersonClimbInput(p,1,0,requested,amount)&&same(requested,{1,0,0}),"new lateral gesture after deliberate 180-degree turn reverses");
    p.rootRotationValid=false;require(!firstPersonClimbInput(p,1,0,requested,amount),"invalid current body cannot fall back to camera-relative lateral");
    p.rootRotationValid=true;suspendFirstPerson();require(!firstPersonClimbInput(p,1,0,requested,amount),"pause cannot reuse a lateral request");
    require(!firstPersonClimbLateralSelection(p,requested*amount,amount,selectedRay),"pause cannot apply pending lateral selection");
   }
   puts("Body-relative ledge lateral: corners, diagonal noise, analog strength, rear-look hysteresis, native projection, physical/stick opposite-ledge intent and ownership guards passed (offline).");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--community-climb")){
   using namespace thief;
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_EXPERIMENTAL_HAND_CLIMB",L"1");
   setFirstPersonClimbInputReady(true);
   NativePlayerSample p;p.player=p.handle=1;p.generation=1;p.rootValid=p.rootRotationValid=true;p.rootRotation[3]=1;
   strcpy_s(p.state,".?AVEdge@Player@@");p.body=classifyNativeBody(p.state);
   SceneSample scene;scene.kind=NativeScene::GameplayCandidate;
   circlevr::Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8]{};
   auto& sample=hands::testHands;sample.focused=sample.headTracked=true;sample.session=1;
   for(unsigned h=0;h<2;++h){
    sample.hands[h].tracked=true;sample.hands[h].grip.orientation.w=1;
    sample.hands[h].grip.position={h?.2f:-.2f,1.4f,-.3f};
   }
   testContactValid=true;testContact.attachment=1;testContact.rotation[3]=1;testContact.halfSpan=.2f;
   XINPUT_GAMEPAD pad{};
   auto update=[&](bool grip,SHORT stick=0){
    sample.tick=GetTickCount64();++sample.sequence;fillPose(pose);
    require(applyFirstPersonCamera(p,scene,head,true,pose),"camera accepts ledge");
    pad={};pad.sThumbLX=stick;sample.hands[0].squeeze=grip?1.f:0.f;
    return firstPersonManualClimb(p,sample,{grip,false},pad);
   };
   require(!update(false)&&!pad.wButtons,"native catch preserved until grip");
   circlevr::Pose unarmedPose;
   require(!firstPersonHand(1,true,unarmedPose),"an unarmed ledge catch keeps native contact");
   require(update(true),"grip engages");
   sample.hands[1].tracked=false;
   require(!update(false)&&!pad.wButtons,"tracking loss is not a drop");
   sample.hands[1].tracked=true;
   require(!update(false)&&!pad.wButtons,"tracking recovery needs a new grip");
   require(update(true),"re-grip");
   require(!update(true,18000)&&pad.sThumbLX==18000,"stick priority");
   require(!update(false),"stick handoff cancels drop");
   require(update(true),"re-grip after stick");
   ++sample.bindingsEpoch;require(!update(false),"binding change cancels drop");
   require(update(true),"re-grip after remapping");
   bool dropped=false;
   for(int i=0;i<10&&!dropped;++i){Sleep(40);require(update(false),"open hands retain intent");dropped=(pad.wButtons&XINPUT_GAMEPAD_B)!=0;}
   require(dropped,"releasing both grips requests a native drop");
   testContactValid=false;require(!update(true),"missing native contact");
   puts("Community ledge handoff checks passed.");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--climbing")){
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"0");
   thief::setFirstPersonClimbInputReady(true);
   thief::NativePlayerSample p;p.player=p.handle=1;p.generation=1;p.rootValid=true;
   p.rootRotationValid=true;p.rootRotation[3]=1;
   thief::SceneSample scene;scene.kind=thief::NativeScene::GameplayCandidate;
   circlevr::Pose head{{0,0,0,1},{0,1.7f,0}},viewBefore,viewAfter;float pose[8];
   auto& hands=thief::hands::testHands;hands.focused=true;
   for(unsigned h=0;h<2;++h){hands.hands[h].tracked=true;hands.hands[h].grip.orientation.w=1;hands.hands[h].grip.position={h?.2f:-.2f,1.4f,-.3f};}
   for(const char* name:{".?AVEdge@Player@@",".?AVOverHeadSwing@Player@@"}){
    strcpy_s(p.state,name);p.body=thief::classifyNativeBody(name);fillPose(pose);
    require(thief::applyFirstPersonCamera(p,scene,head,true,pose)&&thief::firstPersonView(p,viewBefore),"climbing retains first-person view");
    circlevr::Vec3 left{},right{},forward{};float magnitude{};
    require(thief::firstPersonClimbInput(p,-1,0,left,magnitude)&&closeFloat(magnitude,1),"left stick X must request lateral climb, not zero movement");
    p.player+=0x100; // same live handle/generation, new object address
    require(thief::firstPersonView(p,viewAfter),"climbing view ownership survives actor relocation before refresh");
    Sleep(2);
    require(thief::firstPersonClimbInput(p,1,0,right,magnitude)&&closeFloat(magnitude,1)&&circlevr::length(left+right)<.0001f,"opposite stick X reverses lateral movement");
    require(thief::firstPersonView(p,viewAfter)&&closeFloat(viewBefore.orientation.x,viewAfter.orientation.x)&&closeFloat(viewBefore.orientation.y,viewAfter.orientation.y)&&closeFloat(viewBefore.orientation.z,viewAfter.orientation.z)&&closeFloat(viewBefore.orientation.w,viewAfter.orientation.w),"left stick cannot turn VR camera");
    require(thief::firstPersonClimbInput(p,0,-1,forward,magnitude)&&circlevr::length(forward-circlevr::rotate(viewBefore.orientation,{0,0,1}))<.0001f,"forward climbing keeps gaze direction");
    thief::ClimbInputProjection projection;float axes[2]{};
    require(projection.map(right,viewBefore.orientation,1,axes)&&closeFloat(axes[0],1)&&closeFloat(axes[1],0),"lateral intention survives native camera-axis mapping");
    // Native log2636921: side-dominant(.749,-.662) became(0,-1) after
    // an upward input latched vertical selection. Exercise the real rig,
    // looking steeply up the wall, then move diagonally sideways without
    // releasing the stick. Both lateral signs must survive that history.
    head.orientation=circlevr::Quat::fromAxisAngle({1,0,0},1.12f);
    fillPose(pose);require(thief::applyFirstPersonCamera(p,scene,head,true,pose)&&thief::firstPersonView(p,viewAfter),"steep climbing view");
    for(float x:{-.749f,.749f}){
     require(projection.map({0,.95f,.31225f},{0,0,0,1},1,axes)&&projection.vertical,"arm vertical history");
     circlevr::Vec3 lateral;float amount{};
     require(thief::firstPersonClimbInput(p,x,-.662f,lateral,amount),"side-dominant diagonal is valid");
     require(projection.map(lateral,{0,0,0,1},amount,axes)&&!projection.vertical&&std::abs(axes[0])>.5f,
      "upward gaze/history cannot consume lateral-dominant stick input");
     require(axes[0]*x>0,"left and right retain their sign after looking up");
    }
    require(projection.map({0,.95f,.31225f},{0,0,0,1},1,axes)&&projection.vertical,"rearm vertical history");
    require(projection.map({0,.95f,.31225f},{0,0,0,1},0,axes)&&!projection.vertical&&axes[0]==0&&axes[1]==0,
     "neutral clears vertical hysteresis even while still looking up");
    head.orientation={0,0,0,1};
   }
   circlevr::Pose targets[2];bool tracked[2]{};
   for(const char* name:{".?AVFallingGrab@Player@@",".?AVEdge@Player@@",".?AVLedgeDrop@Player@@",".?AVEdgeClimbUp@Player@@",".?AVWallRope@Player@@",".?AVFreeRope@Player@@",".?AVOverHeadSwing@Player@@",".?AVZipline@Player@@"}){
    strcpy_s(p.state,name);p.body=thief::classifyNativeBody(name);fillPose(pose);hands.tick=GetTickCount64();
    require(thief::applyFirstPersonCamera(p,scene,head,true,pose),"native contact hands do not disable first-person camera");
    require(!thief::firstPersonArmTargets(p,targets,tracked)&&!tracked[0]&&!tracked[1],"contact traversal retains native hands even with fresh tracked controllers");
   }
   for(const char* name:{".?AVMove@Player@@",".?AVGunMove@Player@@",".?AVCover@Player@@",".?AVSwim@Player@@",".?AVCrouch@Player@@"}){
    strcpy_s(p.state,name);p.body=thief::classifyNativeBody(name);fillPose(pose);hands.tick=GetTickCount64();
    require(thief::applyFirstPersonCamera(p,scene,head,true,pose)&&thief::firstPersonArmTargets(p,targets,tracked)&&tracked[0]&&tracked[1],"walk/aim/cover/swim/crouch keep controller arms after traversal");
   }
   puts("VR climbing input and contact-arm ownership checks passed (offline only).");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--roomscale-feedback")){
   namespace loc=circle::motor::locomotion;
   loc::GroundFrame frame{{0,0,1},{-1,0,0},{0,1,0},1,true};
   loc::RoomscaleView view;thief::GroundRoomscaleFollow follow;
   view.update(1,1,{0,1.7f,0},{0,0,0},frame,0,true,1000);
   follow.reset(1,{0,0,0},{0,1.7f,0});
   const loc::Vec head{.1f,1.7f,0},root{-.04f,0,0};
   auto command=follow.update(1,{0,0,0},head,frame,0,frame.forward,frame.right,false,true);
   require(command.x>0,"physical right produces native right request");
   follow.acknowledge(root,head,frame,true);
   const auto camera=root+view.update(1,1,head,root,frame,0,true,1022,follow.acceptedStep);
   require(closeFloat(camera.x,-.1f)&&closeFloat(camera.z,0),"body catch-up must not add motion to physical camera");
   follow.acknowledge(root,head,frame,true);
   require(loc::length(follow.acceptedStep)==0,"feedback consumed only once across IK and camera");
   follow.useViewReference(view,1,1);
   follow.update(1,root,head,frame,0,frame.forward,frame.right,false,true);
   follow.acknowledge(root,head,frame,true);
   require(loc::length(follow.acceptedStep)==0,"blocked native motion cannot acknowledge virtual travel");
   const auto stopped=root+view.update(1,1,head,root,frame,0,true,1044,follow.acceptedStep);
   require(closeFloat(stopped.x,camera.x),"blocked follow retains same camera residual");
   for(float scale:{.5f,1.f,2.f}){
    const auto lead=thief::groundEyeLead({.5f,1.7f,.5f},scale);
    require(closeFloat(loc::length(lead)*scale,.08f)&&lead.y==0,"horizontal clearance uses collision world units");
    const loc::Vec prepared{.07f,1.7f,0},latest{.17f,1.74f,0},origin{};
    const auto reference=thief::lateGroundEyeReference(prepared,latest,origin,scale);
    for(float eye:{-.032f,.032f}){
     const float rendered=thief::groundEyeLead(prepared,scale).x+(latest.x+eye-reference.x);
     require(closeFloat(rendered,thief::groundEyeLead(latest,scale).x+eye)&&closeFloat(latest.y-reference.y,.04f),
      "late eye movement obeys wall clearance while retaining IPD and vertical delta");
    }
   }
   // Sideways sliding supplies a tangent. Only unseen motion into the
   // obstacle is retired. Legitimate delayed motion along the wall survives.
   thief::GroundRoomscaleFollow slide;
   slide.trackingDirection={.7071068f,0,.7071068f};slide.submittedMeters=.028f;
   slide.pollTravel={0,0,.02f};loc::Vec rejected{};
   for(unsigned i=0;i<5;++i)rejected=slide.rejectedLead({.4f,0,.1f},1,.02f,false);
   require(rejected.x>.30f&&std::abs(rejected.z)<.0001f,"diagonal collision retains accepted tangent");
   slide.pollTravel=slide.trackingDirection*.028f;
   require(loc::length(slide.rejectedLead({.4f,0,.1f},1,.02f,false))==0,"unobstructed body can catch up to a long step");
   printf("Roomscale camera/collision feedback invariants passed (offline only).\n");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--flight-input")){
   using namespace thief;using namespace circlevr;
   namespace loc=circle::motor::locomotion;
   const bool offhand=argc>2&&!strcmp(argv[2],"offhand");
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"1");
   SetEnvironmentVariableW(L"THIEF_OFFHAND_MOVEMENT",offhand?L"1":L"0");
   SetEnvironmentVariableW(L"THIEF_SNAP_TURN",L"1");SetEnvironmentVariableW(L"THIEF_SNAP_ANGLE",L"30");
   setFirstPersonNativeWalkReady(true);
   auto yaw=[](float d){return Quat::fromAxisAngle({0,1,0},d*loc::radians);};
   NativePlayerSample p;p.player=p.handle=100;p.generation=7;p.rootValid=p.rootRotationValid=true;
   const auto body=yaw(136.9f);memcpy(p.rootRotation,&body,sizeof(body));
   SceneSample scene;scene.kind=NativeScene::GameplayCandidate;
   Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];
   hands::Snapshot controls;controls.focused=true;controls.session=controls.bindingsEpoch=1;
   controls.hands[0].aimTracked=true;const auto hand=yaw(-24);
   controls.hands[0].aim.orientation={hand.x,hand.y,hand.z,hand.w};
   auto state=[&](const char* name){strcpy_s(p.state,name);p.body=classifyNativeBody(name);};
   auto commit=[&](float orbit){fillPose(pose,yaw(orbit));require(applyFirstPersonCamera(p,scene,head,true,pose),"flight fixture commits camera");};
   auto input=[&](SHORT x,SHORT y){XINPUT_GAMEPAD pad{};pad.sThumbLX=x;pad.sThumbLY=y;pad.wButtons=XINPUT_GAMEPAD_A;pad.bRightTrigger=180;
    controls.tick=GetTickCount64();++controls.sequence;firstPersonMovement(controls,pad,false,&p);
    require(pad.sThumbLX==x&&pad.sThumbLY==y,"takeoff/flight/landing preserve raw axes for one native conversion");
    require(pad.wButtons==XINPUT_GAMEPAD_A&&pad.bRightTrigger==180,"jump button and trigger remain native");};
   state(".?AVMove@Player@@");commit(136.9f);input(-7273,31949);
   Quat start{};require(firstPersonMovementOrientation(p.handle,p.generation,start),"ground reference basis");
   const Vec3 local{7273.f/32767,0,31949.f/32767};const auto expected=rotate(start,local);
   // Live sample 127->128: authored camera stayed -153.65 while the native
   // joypad used +136.9. The old XInput remap rotated the held direction by
   // 69.45 degrees at the state boundary, before native air control ran.
   const auto captured=yaw(136.9f);const auto desired=rotate(captured,{.221972f,0,.975053f});
   const auto old=rotate(captured,rotate(conjugate(yaw(-153.65f)),desired));
   require(dot(desired,old)<.4f,"recorded authored/joypad mismatch reproduces large steering error");
   for(const char* name:{".?AVJump@Player@@",".?AVFall@Player@@",".?AVFallingGrab@Player@@"}){
    state(name);input(-7273,31949);Quat basis{};
    require(firstPersonFlightInputOrientation(p,basis)&&length(rotate(basis,local)-expected)<.0002f,"first simulation poll ignores previous camera state");
    for(float orbit:{-153.65f,90.f,-179.f,179.f}){
     commit(orbit);input(-7273,31949);
     require(firstPersonFlightInputOrientation(p,basis)&&length(rotate(basis,local)-expected)<.0002f,"native flight world vector independent of authored orbit");
     require(!firstPersonWalkOwner(p.handle,p.generation),"air input cannot acquire ground velocity override");
     float axes[2]{};require(!firstPersonRoomscaleInput(p,axes,.02f),"air input cannot acquire roomscale motor");
    }
    input(0,0);input(8000,-17000);input(-7273,31949);
   }
   state(".?AVMove@Player@@");input(-7273,31949);Quat basis{};
   require(firstPersonFlightInputOrientation(p,basis)&&length(rotate(basis,local)-expected)<.0002f,"first landing poll retains coherent input before commit");
   commit(-153.65f);input(-7273,31949);
   require(!firstPersonFlightInputOrientation(p,basis)&&firstPersonMovementOrientation(p.handle,p.generation,basis),"committed landing returns to ordinary walking");
   state(".?AVJump@Player@@");commit(-153.65f);input(0,0);
   // A right-stick turn changes the world command exactly once, even in air.
   const auto before=rotate(start,local);XINPUT_GAMEPAD pad{};pad.sThumbLY=20000;pad.sThumbRX=32767;
   ++controls.sequence;controls.tick=GetTickCount64();firstPersonMovement(controls,pad,false,&p);
   require(pad.sThumbLX==0&&pad.sThumbLY==20000&&pad.sThumbRX==0,"flight look does not rotate raw left stick");
   require(firstPersonFlightInputOrientation(p,basis),"flight basis after deliberate turn");
   const auto delta=rotate(conjugate(start)*basis,{0,0,1});
   require(std::abs(std::abs(std::atan2(delta.x,delta.z))-30*loc::radians)<.001f,"deliberate stick turn applied once");
   auto other=p;++other.generation;require(!firstPersonFlightInputOrientation(other,basis),"reused actor rejected");
   other=p;++other.handle;require(!firstPersonFlightInputOrientation(other,basis),"other actor rejected");
   testNativeHands=true;require(!firstPersonFlightInputOrientation(p,basis),"native reach owns hands and movement");testNativeHands=false;
   for(const char* name:{".?AVEdge@Player@@",".?AVEdgeClimbUp@Player@@",".?AVLedgeDrop@Player@@",".?AVFreeRope@Player@@",".?AVSwim@Player@@",".?AVCover@Player@@"}){
    state(name);require(!firstPersonFlightInputOrientation(p,basis),"attached state cannot inherit flight mapper");
   }
   state(".?AVJump@Player@@");setFirstPersonNativeWalkReady(false);
   require(!firstPersonFlightInputOrientation(p,basis),"unavailable native hook retains fallback");setFirstPersonNativeWalkReady(true);
   suspendFirstPerson();require(!firstPersonFlightInputOrientation(p,basis),"suspended VR cannot drive input");
   printf("Flight input passed: %s, recorded69-degree mismatch, pre-commit transitions, neutral/reverse, turn, ownership and traversal guards. OFFLINE ONLY.\n",offhand?"offhand":"head");return 0;
  }
  if(argc>1&&!strcmp(argv[1],"--movement")){
   const bool offhand=argc>2&&!strcmp(argv[2],"offhand");
   SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_ALPHA_FLAT_TEST",L"0");
   SetEnvironmentVariableW(L"THIEF_OFFHAND_MOVEMENT",offhand?L"1":L"0");
   SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_ROOMSCALE",L"0");
   SetEnvironmentVariableW(L"THIEF_SNAP_TURN",L"1");SetEnvironmentVariableW(L"THIEF_SNAP_ANGLE",L"30");
   thief::setFirstPersonNativeWalkReady(true);
   thief::NativePlayerSample p;p.player=p.handle=1;p.generation=1;p.rootValid=true;
   thief::SceneSample scene;scene.kind=thief::NativeScene::GameplayCandidate;
   circlevr::Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];fillPose(pose);
   p.body=thief::BodyContext::OnFoot;strcpy_s(p.state,".?AVMove@Player@@");
   require(thief::applyFirstPersonCamera(p,scene,head,true,pose),"movement rig acquisition");
   head.orientation=circlevr::Quat::fromAxisAngle({0,1,0},1.2f);
   circle::motor::hands::Snapshot controls;controls.session=controls.bindingsEpoch=1;controls.focused=true;
   controls.hands[0].aimTracked=true;
   const auto hand=circlevr::Quat::fromAxisAngle({0,1,0},-.6f);
   controls.hands[0].aim.orientation={hand.x,hand.y,hand.z,hand.w};
   circlevr::Quat previous{};
   for(const char* name:{".?AVMove@Player@@",".?AVGunMove@Player@@",".?AVMove@Player@@"}){
    strcpy_s(p.state,name);p.body=thief::classifyNativeBody(name);
    fillPose(pose,circlevr::Quat::fromAxisAngle({0,1,0},-2.f));
    require(thief::applyFirstPersonCamera(p,scene,head,true,pose),"aim transition keeps rig");
    XINPUT_GAMEPAD pad{};pad.sThumbLY=22000;controls.sequence++;controls.tick=GetTickCount64();
    thief::firstPersonMovement(controls,pad,false);
    require(pad.sThumbLX==0&&pad.sThumbLY==22000,"Move and GunMove retain raw stick before one native basis conversion");
    circlevr::Quat direction{};require(thief::firstPersonMovementOrientation(1,1,direction),"Move and GunMove share movement basis");
    const auto f=circlevr::rotate(direction,{0,0,1});const float expected=offhand?-.6f:1.2f;
    require(std::abs(f.x-std::sin(expected))<.0001f&&std::abs(f.z-std::cos(expected))<.0001f,"head/offhand yaw ignores native orbit and aim transition");previous=direction;
   }
   XINPUT_GAMEPAD pad{};pad.sThumbRX=32767;controls.sequence++;controls.tick=GetTickCount64();
   thief::firstPersonMovement(controls,pad,false);
   circlevr::Quat moved{},body{};require(thief::firstPersonMovementOrientation(1,1,moved)&&thief::firstPersonGroundOrientation(1,1,body),"turn retains both bases");
   const auto delta=circlevr::conjugate(previous)*moved;const auto f=circlevr::rotate(delta,{0,0,1});
   require(std::abs(std::abs(std::atan2(f.x,f.z))-.5235988f)<.001f,"stick turn applies exactly once in either movement mode");
   controls.hands[0].aimTracked=false;controls.sequence++;controls.tick=GetTickCount64();pad={};
   thief::firstPersonMovement(controls,pad,false);thief::firstPersonMovementOrientation(1,1,moved);thief::firstPersonGroundOrientation(1,1,body);
   require(circlevr::length(circlevr::rotate(moved,{0,0,1})-circlevr::rotate(body,{0,0,1}))<.0001f,"lost offhand falls back to head");
   printf("Ground movement basis passed: %s, Move/GunMove transitions, single stick turn, tracking fallback. OFFLINE ONLY.\n",offhand?"offhand":"head");return 0;
  }
  // Measured Quest FOV from run20261103-192628. Exercise production sizing,
  // including the subsequent camera aspect fit, not a duplicated planner.
  XrViewConfigurationView resolutionViews[2]{};XrView resolutionFovs[2]{};
  for(auto& v:resolutionViews){v.recommendedImageRectWidth=2496;v.recommendedImageRectHeight=2688;v.maxImageRectWidth=v.maxImageRectHeight=16384;}
  resolutionFovs[0].fov={-.94248f,.69813f,.76794f,-.95993f};
  resolutionFovs[1].fov={-.69813f,.94248f,.76794f,-.95993f};
  auto plan=thief::planEyeResolution(resolutionViews,resolutionFovs);
  require(plan.width&&plan.height&&plan.width<plan.height,"centered eye sizing has no desktop aspect clamp");
  const double rasterX=std::max(plan.halfX,plan.halfY*plan.width/plan.height),rasterY=std::max(plan.halfY,rasterX*plan.height/plan.width);
  for(auto& v:resolutionFovs){auto f=v.fov;
   require(plan.width*(std::tan(double(f.angleRight))-std::tan(double(f.angleLeft)))/(2*rasterX)>=2496,"visible X density covers recommendation after aspect fit");
   require(plan.height*(std::tan(double(f.angleUp))-std::tan(double(f.angleDown)))/(2*rasterY)>=2688,"visible Y density covers recommendation after aspect fit");
  }
  require(uint64_t(plan.width)*plan.height<.65*5184*3240,"sizing avoids previous landscape oversampling cost");
  printf("Measured Quest sizing: %ux%u, centered density %.3f pixels/tangent.\n",plan.width,plan.height,plan.density);
  XrFovf raster{float(-std::atan(rasterX)),float(std::atan(rasterX)),float(std::atan(rasterY)),float(-std::atan(rasterY))};
  for(unsigned eye=0;eye<2;++eye){const auto& visible=resolutionFovs[eye].fov;
   const auto crop=thief::planEyeOutput(resolutionViews[eye],raster,visible);
   require(crop.width==2496&&crop.height==2688,"100 percent XR output equals this runtime's recommendation exactly");
   // A forward ray has the same pixel after crop as direct asymmetric projection.
   const float rayU=(.5f-crop.offsetX)/crop.scaleX,rayV=(.5f-crop.offsetY)/crop.scaleY;
   require(closeFloat(rayU,-std::tan(visible.angleLeft)/(std::tan(visible.angleRight)-std::tan(visible.angleLeft)))&&
           closeFloat(rayV,std::tan(visible.angleUp)/(std::tan(visible.angleUp)-std::tan(visible.angleDown))),"crop preserves ray direction and top-to-bottom image convention in each eye");
   auto scaled=thief::planEyeOutput(resolutionViews[eye],raster,visible,.75);
   require(scaled.width==1872&&scaled.height==2016&&closeFloat(scaled.offsetX,crop.offsetX),"user density scale changes pixels, never FOV");
  }
  const auto leftCrop=thief::planEyeOutput(resolutionViews[0],raster,resolutionFovs[0].fov);
  const auto rightCrop=thief::planEyeOutput(resolutionViews[1],raster,resolutionFovs[1].fov);
  require(leftCrop.offsetX<rightCrop.offsetX&&closeFloat(leftCrop.scaleX,rightCrop.scaleX),"asymmetric eyes require distinct crop origins");
  require(!thief::planEyeOutput(resolutionViews[0],{-.5f,.5f,.5f,-.5f},resolutionFovs[0].fov).width,"uncovered runtime FOV fails closed instead of stretching");
  resolutionViews[0].maxImageRectHeight=1024;
  require(!thief::planEyeResolution(resolutionViews,resolutionFovs).width,"runtime limits reject rather than silently undersample");
  // One traversal handoff, with player look during the blend, a paused
  // interval and a yaw wrap. Exercise the production policy directly.
  thief::TraversalViewYaw traversal;
  float view=0;
  require(traversal.update(true,true,180,view,100)==0,"ledge entry never snaps");
  for(unsigned t=116;t<=1500;t+=16){if(t==260)view+=25;view+=traversal.update(true,true,180,view,t);}
  require(std::abs(circle::motor::locomotion::wrap(view-205))<.2f,"ledge aligns to body while preserving subsequent look");
  traversal.pause();require(traversal.update(true,true,180,view,9000)==0,"pause cannot accumulate a camera turn");
  require(traversal.update(false,true,0,view,9016)==0&&!traversal.active,"walking exit keeps achieved view without following body");
  traversal.update(true,true,-179,179,9032);
  const float step=traversal.update(true,true,-179,179,9048);
  require(step>0&&step<2,"ledge turn uses short path across yaw wrap");
  require(traversal.update(true,false,0,0,9064)==0,"invalid body pose cannot turn view");
  // Closed-loop regression: native swimmer steers from the supplied view.
  // A held sideways stick must converge to90 degrees, not chase its own camera.
  thief::SwimViewYaw swimYaw;float swimBody=0,swimCamera=0;
  swimYaw.update(true,true,0,0,100);swimYaw.inputCorrection(1);
  for(uint64_t t=116;t<3200;t+=16){
   const float target=swimCamera-swimYaw.inputCorrection(1)+90;
   swimBody+=circle::motor::locomotion::wrap(target-swimBody)*.18f;
   swimCamera+=swimYaw.update(true,true,swimBody,swimCamera,t);
  }
  require(std::abs(swimBody-90)<.2f&&std::abs(swimCamera-90)<.2f,"swim body turn follows rope easing without movement feedback");
  require(swimYaw.inputCorrection(0)==0&&swimYaw.inputCorrection(1)==0,"new swim stroke starts from the newly aligned view");
  swimYaw.reset();swimBody=0;swimCamera=0;swimYaw.update(true,true,0,0,100);
  swimCamera=90;swimYaw.inputCorrection(1);
  for(uint64_t t=116;t<3200;t+=16){
   const float target=swimCamera-swimYaw.inputCorrection(1);
   swimBody+=circle::motor::locomotion::wrap(target-swimBody)*.18f;
   swimCamera+=swimYaw.update(true,true,swimBody,swimCamera,t);
  }
  require(std::abs(swimBody-90)<.2f&&std::abs(swimCamera-90)<.2f,"body catch-up to HMD look does not double head rotation");
  swimYaw.pause();require(swimYaw.update(true,true,-90,swimCamera,9000)==0,"swim resume does not replay unobserved body rotation");
  thief::SwimViewYaw coverYaw;float coverCamera=0;
  coverYaw.update(true,true,90,0,100,.10f,540.f);
  for(uint64_t t=116;t<1000;t+=16)coverCamera+=coverYaw.update(true,true,90,coverCamera,t,.10f,540.f);
  require(std::abs(coverCamera-90)<.1f,"cover entry eases to actor heading");
  coverCamera+=25;
  for(uint64_t t=1000;t<1800;t+=16)coverCamera+=coverYaw.update(true,true,115,coverCamera,t,.10f,540.f);
  require(std::abs(coverCamera-115)<.1f,"cover body catch-up cannot duplicate player look");
  thief::TraversalEyeAnchor hangingEye;
  for(uint64_t t=100;t<=1000;t+=20)hangingEye.update({.1f,1.2f+.025f*std::sin(float(t)*.02f),.3f},true,true,1,2,t);
  require(hangingEye.locked,"hanging eye settles despite idle head animation");
  const auto heldEye=hangingEye.position;
  // Recorded Edge sway exceeded18cm for longer than250ms. This previously
  // unlocked the camera repeatedly despite staying in the same hanging state.
  for(uint64_t t=1020;t<=1500;t+=20)hangingEye.update(heldEye+circlevr::Vec3{.06f,.23f,.05f},true,true,1,2,t);
  require(hangingEye.locked&&circlevr::length(hangingEye.position-heldEye)<.0001f,"large sustained hanging animation cannot unlock the view");
  hangingEye.update(heldEye+circlevr::Vec3{0,.4f,0},true,false,1,2,1520);
  require(!hangingEye.locked&&hangingEye.position.y>heldEye.y+.1f,"jump/pull-up releases hanging lock immediately and follows posture");
  hangingEye.update({0,1.5f,0},true,true,3,2,1540);
  require(!hangingEye.locked&&closeFloat(hangingEye.position.y,1.5f),"new attachment cannot inherit old frozen hanging offset");
  static_assert(thief::hangingCameraState(".?AVEdge@Player@@")&&thief::hangingCameraState(".?AVFreeRope@Player@@"));
  static_assert(!thief::hangingCameraState(".?AVJump@Player@@")&&!thief::hangingCameraState(".?AVEdgeClimbUp@Player@@"));
  thief::TraversalContactAnchor contactEye;
  const circlevr::Vec3 idleRoot{9.1f,6.2f,14.f},ledge{9.5f,7.3f,14.05f};
  const auto idleView=contactEye.update(idleRoot,ledge,{0,0,0,1},true,1,100);
  auto heldView=contactEye.update(idleRoot+circlevr::Vec3{.12f,-.14f,.11f},ledge,{0,0,0,1},true,1,120);
  require(circlevr::length(heldView-idleView)<.0001f,"physical contact removes measured actor-origin idle sway");
  auto movedView=contactEye.update(idleRoot+circlevr::Vec3{.12f,-.14f,.61f},ledge+circlevr::Vec3{0,0,.5f},{0,0,0,1},true,1,140);
  require(closeFloat(movedView.z-heldView.z,.5f),"moving ledge is followed even without movement input");
  // Two cameras with the same residual: only one actor jumps. Their output
  // difference must equal the entire jump, not a smoothed fraction of it.
  auto comparison=contactEye;
  const auto beforeRelease=contactEye.correction;
  const auto flight=contactEye.update(idleRoot+circlevr::Vec3{0,1,0}, {}, {0,0,0,1},false,0,160);
  const auto noFlight=comparison.update(idleRoot, {}, {0,0,0,1},false,0,160);
  require(!contactEye.locked&&closeFloat(flight.y-noFlight.y,1.f),"jump/pull-up translation stays immediate when contact lock releases");
  require(circlevr::length(contactEye.correction)<circlevr::length(beforeRelease),"release eases only the old camera correction");
  thief::ClimbInputProjection climbProjection;float mapped[2]{};
  require(thief::ropeClimbInput(".?AVWallRope@Player@@",0,-1)&&thief::ropeClimbInput(".?AVFreeRope@Player@@",0,1),"attached rope forward/back requests native climb modifier");
  require(!thief::ropeClimbInput(".?AVWallRope@Player@@",1,.15f)&&!thief::ropeClimbInput(".?AVFreeRope@Player@@",-1,0),"sideways rope swing does not acquire climb modifier");
  require(!thief::ropeClimbInput(".?AVWallRope@Player@@",0,0)&&!thief::ropeClimbInput(".?AVOverHeadSwing@Player@@",0,-1)&&!thief::ropeClimbInput(".?AVMove@Player@@",0,-1),"release, pole and walking exclude automatic rope climb");
  require(climbProjection.map({0,0,1},{0,0,0,1},1,mapped)&&std::abs(mapped[0])<.0001f&&closeFloat(mapped[1],-1),"same-heading climb maps to native forward");
  require(climbProjection.map({0,0,-1},{0,0,0,1},1,mapped)&&closeFloat(mapped[1],1),"physical 180 turn reverses native command without changing camera");
  require(climbProjection.map({-1,0,0},{0,0,0,1},1,mapped)&&closeFloat(mapped[0],1)&&std::abs(mapped[1])<.0001f,"side gaze maps to native lateral direction");
  require(climbProjection.map({0,.9f,.43589f},{0,0,0,1},1,mapped)&&climbProjection.vertical&&closeFloat(mapped[1],-1),"steep gaze maps direction axes (separate action required)");
  require(climbProjection.map({0,.65f,.75993f},{0,0,0,1},1,mapped)&&climbProjection.vertical,"up-action threshold has hysteresis");
  thief::ClimbPullUpIntent pullUp;
  require(!pullUp.update(1,.9f,100)&&!pullUp.pressed(100),"held forward at pole catch cannot auto-jump");
  pullUp.update(0,.9f,116);
  require(pullUp.update(1,.9f,132)&&pullUp.pressed(150)&&pullUp.consumeForward,"deliberate up/forward requests one native press instead of along-pole movement");
  require(!pullUp.update(1,.9f,250)&&!pullUp.pressed(250),"held stick never repeats a jump");
  pullUp.update(0,.9f,266);
  require(!pullUp.update(-1,.9f,282)&&!pullUp.pressed(282),"backward input cannot request pull-up");
  pullUp.update(0,0,298);
  require(!pullUp.update(1,0,314)&&!pullUp.consumeForward,"level forward remains normal pole movement");
  require(pullUp.update(1,.9f,330),"looking up during a fresh forward hold can request pull-up");
  pullUp={};require(!pullUp.pressed(346),"context reset cancels pending press");
  // A physical 180-degree look can make the attached actor turn around.
  // The view already contains that look; it must not inherit the actor turn.
  thief::TraversalViewYaw hanging;float hangingView=0;
  hanging.update(true,true,90,0,100,false);
  for(unsigned t=116;t<1800;t+=16)hangingView+=hanging.update(true,true,90,hangingView,t,false);
  hangingView+=180;
  for(unsigned t=1812;t<2500;t+=16)hangingView+=hanging.update(true,true,-90,hangingView,t,false);
  require(std::abs(circle::motor::locomotion::wrap(hangingView-270))<.1f,"hanging actor reversal never doubles physical look");
  const float worldScale=argc>1?.425f:1.f;
  SetEnvironmentVariableW(L"THIEF_ALPHA",L"1");SetEnvironmentVariableW(L"THIEF_WORLD_SCALE",argc>1?L"0.425":L"1");
  SetEnvironmentVariableW(L"THIEF_AVATAR_EYE_HEIGHT",L"1.65");SetEnvironmentVariableW(L"THIEF_AVATAR_EYE_FORWARD",L"0.12");
  SetEnvironmentVariableW(L"THIEF_EYE_HEIGHT_METRES",L"1.65");SetEnvironmentVariableW(L"THIEF_FIRST_PERSON",L"1");SetEnvironmentVariableW(L"THIEF_EYE_FORWARD",L"0.12");
  thief::NativePlayerSample player;player.player=1;player.handle=1;player.generation=1;player.rootValid=true;player.body=thief::BodyContext::OnFoot;strcpy_s(player.state,".?AVMove@Player@@");
  thief::SceneSample scene;scene.kind=thief::NativeScene::GameplayCandidate;
  circlevr::Pose head{{0,0,0,1},{0,1.7f,0}};float pose[8];
  fillPose(pose,circlevr::Quat::fromAxisAngle({0,0,1},.4f));
  require(thief::applyFirstPersonCamera(player,scene,head,true,pose),"FP acquisition");
  require(closeFloat(pose[1],1.65f)&&closeFloat(pose[2],.12f),"eye anchor");
  require(closeFloat(pose[4],0)&&closeFloat(pose[5],0)&&closeFloat(pose[6],0)&&closeFloat(pose[7],1),"native roll must not tilt horizon");
  head.position.x=.1f;fillPose(pose);thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(closeFloat(pose[0],-.1f*worldScale),"physical head lean basis/sign");
  static_assert(thief::classifyNativeBody(".?AVEvade@Player@@")==thief::BodyContext::Evade);
  static_assert(thief::firstPersonBody(thief::BodyContext::Evade));
  static_assert(thief::classifyNativeBody(".?AVUnverified@Player@@")==thief::BodyContext::GenericGameplay);
  static_assert(!thief::firstPersonBody(thief::classifyNativeBody(".?AVFrontEnd@Player@@")));
  static_assert(!thief::firstPersonBody(thief::classifyNativeBody(".?AVEntry@Player@@")));
  static_assert(!thief::firstPersonBody(thief::classifyNativeBody(".?AVState@AnotherOwner@@")));
  static_assert(!thief::firstPersonBody(thief::classifyNativeBody("")));
  // An observed Evade keeps the same view origin through entry/exit. Only
  // native root translation follows the roll, never authored camera rotation.
  player.body=thief::BodyContext::Evade;strcpy_s(player.state,".?AVEvade@Player@@");
  player.root[0]=.4f;player.root[1]=.03f;player.root[2]=.6f;
  fillPose(pose,circlevr::Quat::fromAxisAngle({0,1,0},1.2f)*circlevr::Quat::fromAxisAngle({1,0,0},2.1f));
  require(thief::applyFirstPersonCamera(player,scene,head,true,pose),"roll remains first person");
  require(closeFloat(pose[0],.4f-.1f*worldScale)&&closeFloat(pose[1],1.68f)&&closeFloat(pose[2],.72f),"roll follows root and retains roomscale origin and upright eye height");
  require(closeFloat(pose[4],0)&&closeFloat(pose[5],0)&&closeFloat(pose[6],0)&&closeFloat(pose[7],1),"roll excludes native yaw and somersault pitch");
  require(!thief::firstPersonWalkOwner(1,1),"roll must not acquire direct walking");
  player.body=thief::BodyContext::OnFoot;strcpy_s(player.state,".?AVMove@Player@@");
  fillPose(pose,circlevr::Quat::fromAxisAngle({0,1,0},-1.4f));
  thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(closeFloat(pose[0],.4f-.1f*worldScale)&&closeFloat(pose[1],1.68f)&&closeFloat(pose[2],.72f)&&closeFloat(pose[5],0)&&closeFloat(pose[7],1),"roll exit preserves position offset and independent look");
  player.root[0]=player.root[1]=player.root[2]=0;
  head.position.x=.8f;fillPose(pose);thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(closeFloat(pose[0],-.8f*worldScale),"physical head travel is not clipped while waiting for the body");
  head.position.x=0;head.position.y=1.2f;head.orientation=circlevr::Quat::fromAxisAngle({1,0,0},.5f);
  fillPose(pose);thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(closeFloat(pose[1],1.65f-.05f*worldScale),"extra lowering limited until native body actually crouches");
  require(closeFloat(pose[4],-std::sin(.25f))&&closeFloat(pose[7],std::cos(.25f)),"true HMD pitch retained in native basis");
  // Native walking consumes a shared level HMD heading, independent of the
  // authored camera. Head rotation must not be applied to the stick twice.
  thief::setFirstPersonNativeWalkReady(true);circlevr::Quat ground;
  head.orientation=circlevr::Quat::fromAxisAngle({0,1,0},1.1f)*circlevr::Quat::fromAxisAngle({1,0,0},.5f);
  fillPose(pose,circlevr::Quat::fromAxisAngle({0,1,0},-2.f));thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(thief::firstPersonGroundOrientation(1,1,ground)&&closeFloat(ground.y,std::sin(.55f))&&closeFloat(ground.x,0)&&closeFloat(ground.z,0),"native ground heading follows HMD and excludes authored camera/pitch");
  require(!thief::firstPersonGroundOrientation(1,2,ground),"stale actor generation cannot acquire native heading");
  thief::hands::Snapshot controls;controls.sequence=1;controls.tick=GetTickCount64();controls.session=1;
  XINPUT_GAMEPAD pad{};pad.sThumbLX=10000;pad.sThumbLY=20000;thief::firstPersonMovement(controls,pad,false);
  require(pad.sThumbLX==10000&&pad.sThumbLY==20000,"native heading path must retain raw stick, without second yaw transform");
  pad={};pad.sThumbRX=32767;controls.sequence++;controls.tick+=16;thief::firstPersonMovement(controls,pad,false);
  require(pad.sThumbRX==0&&thief::firstPersonGroundOrientation(1,1,ground),"stick turn consumed by VR heading");
  require(closeFloat(ground.y,std::sin((1.1f-30.f*3.14159265359f/180.f)*.5f)),"snap turn updates the same body and movement heading");
  auto& hands=thief::hands::testHands;hands.focused=true;hands.tick=GetTickCount64();
  for(unsigned h=0;h<2;++h){hands.hands[h].tracked=true;hands.hands[h].grip.orientation.w=1;
   hands.hands[h].grip.position={head.position.x+(h?.2f:-.2f),head.position.y-.25f,head.position.z-.3f};}
  circlevr::Pose armTargets[2]{};bool armTracked[2]{};
  require(thief::firstPersonArmTargets(player,armTargets,armTracked)&&armTracked[0]&&armTracked[1],"owned paired grip targets available");
  require(closeFloat(circlevr::length(armTargets[1].position-armTargets[0].position),.4f*worldScale),"hands share exactly one XR world scale");
  // Native arm animation runs between input and the next camera commit.
  // A stationary controller must have the same world target on both sides
  // of that commit, including the eye-forward anchor rotated by stick turn.
  circlevr::Pose afterCommit[2]{};bool afterTracked[2]{};
  fillPose(pose);thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(thief::firstPersonArmTargets(player,afterCommit,afterTracked),"post-turn camera retains both arm targets");
  for(unsigned h=0;h<2;++h)
   require(circlevr::length(armTargets[h].position-afterCommit[h].position)<.0001f,"stick turn cannot shift stationary hands when camera commits after animation");
  require(player.root[0]==0&&player.root[1]==0&&player.root[2]==0,"turning the view anchor cannot move the native actor");
  player.generation++;require(!thief::firstPersonArmTargets(player,armTargets,armTracked),"new character generation rejects old arm frame");player.generation--;
  hands.hands[0].tracked=false;require(thief::firstPersonArmTargets(player,armTargets,armTracked)&&!armTracked[0]&&armTracked[1],"lost hand releases independently");
  hands.tick-=1000;require(!thief::firstPersonArmTargets(player,armTargets,armTracked),"stale controllers cannot drive arms");hands.tick=GetTickCount64();
  // A live rope camera is gameplay: follow the accepted actor translation,
  // retain independent upright look and native rope physics/contact hands.
  static_assert(thief::interactiveGameplayCamera("CameraControlSpline")&&thief::interactiveGameplayCamera("CameraControlFreeRope"));
  static_assert(!thief::interactiveGameplayCamera("CameraControlAnimated")&&!thief::interactiveGameplayCamera("CameraControlManual"));
  for(const char* state:{".?AVGrapple@Player@@",".?AVWallRope@Player@@",".?AVFreeRope@Player@@"}){
   player.body=thief::classifyNativeBody(state);strcpy_s(player.state,state);
   require(player.body==thief::BodyContext::Rope&&thief::firstPersonBody(player.body),"rope state keeps first-person admission");
   fillPose(pose,circlevr::Quat::fromAxisAngle({0,0,1},1.f));pose[0]=100;pose[2]=100;
   require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&std::abs(pose[0])<1&&std::abs(pose[2])<1,"rope excludes authored third-person camera position");
   require(!thief::firstPersonArmTargets(player,armTargets,armTracked),"rope keeps native contact hands independently of first-person view");
  }
  pad={};pad.sThumbLX=-12000;pad.sThumbLY=23000;pad.bLeftTrigger=220;pad.bRightTrigger=190;pad.wButtons=XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_A;
  controls.sequence++;controls.tick=GetTickCount64();thief::firstPersonMovement(controls,pad,false);
  require(pad.sThumbLX==-12000&&pad.sThumbLY==23000&&pad.bLeftTrigger==220&&pad.bRightTrigger==190&&pad.wButtons==(XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_A),"rope preserves native action axes and prompted buttons");
  thief::setFirstPersonClimbInputReady(true);
  player.body=thief::BodyContext::Climbing;strcpy_s(player.state,".?AVEdge@Player@@");
  fillPose(pose);thief::applyFirstPersonCamera(player,scene,head,true,pose);
  circlevr::Vec3 climbForward{},climbBack{};float climbMagnitude{};circlevr::Pose climbView;
  require(thief::firstPersonView(player,climbView),"climb uses a current center view");
  require(thief::firstPersonClimbInput(player,0,-1,climbForward,climbMagnitude)&&closeFloat(climbMagnitude,1),"native negative Y is forward");
  require(circlevr::length(climbForward-circlevr::rotate(climbView.orientation,{0,0,1}))<.0001f&&climbForward.y>.1f,"forward climb retains HMD pitch, not authored orbit");
  require(thief::firstPersonClimbInput(player,0,1,climbBack,climbMagnitude)&&circlevr::length(climbForward+climbBack)<.0001f,"backward climb reverses the same full view ray");
  player.rootRotationValid=true;player.rootRotation[3]=1;
  require(thief::firstPersonClimbInput(player,1,0,climbBack,climbMagnitude)&&closeFloat(climbMagnitude,1),"VR left-stick X requests lateral climbing");
  player.rootRotationValid=false;player.rootRotation[3]=0;
  static_assert(thief::classifyNativeBody(".?AVFallingGrab@Player@@")==thief::BodyContext::OnFoot);
  head.orientation={0,0,0,1};player.body=thief::BodyContext::Vehicle;strcpy_s(player.state,".?AVDrive@Player@@");
  fillPose(pose,circlevr::Quat::fromAxisAngle({0,1,0},.9f)*circlevr::Quat::fromAxisAngle({0,0,1},.2f));pose[0]=5;pose[1]=2;pose[2]=3;
  thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(std::abs(pose[0])<1&&std::abs(pose[2])<1&&thief::firstPersonSelfView(player),"vehicle defaults to actor-relative first person, not authored camera origin");
  require(closeFloat(pose[4],0)&&closeFloat(pose[6],0),"vehicle default excludes animated pitch and roll");
  require(!thief::firstPersonArmTargets(player,armTargets,armTracked),"car driver keeps native steering wheel contacts");
  // Regression: combat -> BoatDriving captured an entry head at(.071,1.417,
  // .514), before Vehicle camera. This must never become the fixed driver eye.
  thief::BoatEyeAnchor driverEye;
  const circlevr::Vec3 entryEye{.071f,1.417f,.514f},settledEye{-.032f,1.605f,-.026f};
  for(uint64_t t=100;t<=700;t+=20)driverEye.update(entryEye,true,false,true,1,2,t);
  require(!driverEye.locked,"entry/Strafe camera cannot freeze driver anchor");
  for(uint64_t t=720;t<=1320;t+=20)driverEye.update(settledEye,true,true,false,1,2,t);
  require(!driverEye.locked,"steering lean cannot calibrate neutral driver anchor");
  for(uint64_t t=1340;t<=1840;t+=20)driverEye.update(settledEye,true,true,true,1,2,t);
  require(driverEye.locked&&circlevr::length(driverEye.position-settledEye)<.001f,"settled Vehicle pose replaces old entry offset");
  driverEye.update(entryEye,true,true,false,1,2,1860);
  require(circlevr::length(driverEye.position-settledEye)<.001f,"locked driver ignores steering animation bob");
  driverEye.update(entryEye,true,true,true,3,2,1880);
  require(!driverEye.locked&&driverEye.position==entryEye,"new attachment invalidates driver anchor");
  driverEye={};
  for(uint64_t t=100;t<=1100;t+=20)driverEye.update({float(t)*.0002f,1.6f,0},true,true,true,1,2,t);
  require(!driverEye.locked,"slow entry blend cannot pass stability test using consecutive deltas");
  // Boat follows its attached actor, never the native orbit or boat roll.
  strcpy_s(player.state,".?AVBoatDriving@Player@@");player.rootRotationValid=true;
  auto boatRotation=circlevr::Quat::fromAxisAngle({0,0,1},.3f);memcpy(player.rootRotation,&boatRotation,sizeof(boatRotation));
  fillPose(pose);pose[0]=5;pose[1]=2;pose[2]=3;
  thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(thief::firstPersonSelfView(player)&&closeFloat(pose[4],0)&&closeFloat(pose[6],0)&&closeFloat(pose[7],1),"boat FP hides head and excludes native roll");
  const auto boatAnchor=circlevr::rotate(boatRotation,{0,1.6f,0});
  require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-boatAnchor)<.0001f,"boat eye anchor follows attachment including wave tilt");
  boatRotation=circlevr::Quat::fromAxisAngle({0,1,0},.4f)*boatRotation;memcpy(player.rootRotation,&boatRotation,sizeof(boatRotation));
  fillPose(pose,circlevr::Quat::fromAxisAngle({0,1,0},-2.f));thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(closeFloat(pose[5],std::sin(.2f))&&closeFloat(pose[4],0)&&closeFloat(pose[6],0),"boat turn follows yaw delta without orbit feedback");
  pad={};pad.sThumbLX=14000;pad.bRightTrigger=200;controls.sequence++;
  thief::firstPersonMovement(controls,pad,false);
  require(pad.sThumbLX==14000&&pad.bRightTrigger==200&&!thief::firstPersonWalkOwner(1,1),"boat cannot enter head-directed walk or roomscale motor");
  thief::toggleBoatView();fillPose(pose);pose[0]=5;pose[1]=2;pose[2]=3;
  require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&!thief::firstPersonSelfView(player)&&closeFloat(pose[0],5)&&closeFloat(pose[2],3),"boat third-person keeps gameplay and restores body at native orbit origin");
  require(!thief::firstPersonArmTargets(player,armTargets,armTracked),"third-person boat releases controller arm ownership");
  thief::toggleBoatView();fillPose(pose);thief::applyFirstPersonCamera(player,scene,head,true,pose);
  require(thief::firstPersonSelfView(player),"boat toggle returns to driver view");
  static_assert(thief::classifyNativeBody(".?AVSwim@Player@@")==thief::BodyContext::Swimming);
  static_assert(thief::swimGameplayCamera("CameraControlS...SwimUnderwater"));
  static_assert(thief::swimGameplayCamera("CameraControlStrafeSurfaceSwim"));
  static_assert(!thief::swimGameplayCamera("CameraControlAnimated"));
  strcpy_s(player.state,".?AVSwim@Player@@");player.body=thief::BodyContext::Swimming;
  auto swimRotation=circlevr::Quat::fromAxisAngle({1,0,0},1.f)*circlevr::Quat::fromAxisAngle({0,0,1},.4f);
  memcpy(player.rootRotation,&swimRotation,sizeof(swimRotation));fillPose(pose);
  require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&thief::firstPersonSelfView(player),"swim remains FP and hides head");
  require(closeFloat(pose[4],0)&&closeFloat(pose[6],0),"swimmer pitch/roll cannot tilt view");
  require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]})<1.f,"swim has no standing eye-height fallback");
  head.orientation=circlevr::Quat::fromAxisAngle({1,0,0},.6f);fillPose(pose);
  thief::applyFirstPersonCamera(player,scene,head,true,pose);circlevr::Pose swimView;
  require(thief::firstPersonView(player,swimView)&&circlevr::rotate(swimView.orientation,{0,0,1}).y>.5f,"swim movement receives full HMD gaze pitch");
  pad={};pad.sThumbLX=14000;pad.sThumbLY=18000;pad.wButtons=XINPUT_GAMEPAD_A;controls.sequence++;
  thief::firstPersonMovement(controls,pad,false);
  require(pad.sThumbLX==14000&&pad.sThumbLY==18000&&pad.wButtons==XINPUT_GAMEPAD_A&&!thief::firstPersonWalkOwner(1,1),"swim preserves native axes/jump, excludes grounded motor");
  require(thief::firstPersonArmTargets(player,armTargets,armTracked),"swim replaces stroke hands with tracked targets");
  hands.hands[0].tracked=true;
  for(const char* state:{".?AVCover@Player@@",".?AVMove@Player@@"}){
   strcpy_s(player.state,state);player.body=thief::classifyNativeBody(state);fillPose(pose);
   require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&thief::firstPersonArmTargets(player,armTargets,armTracked)&&armTracked[0]&&armTracked[1],"swim-to-cover/walk transition retains both controller targets");
  }
  // Live regression: Slide + CameraControlStrafe fell through to cinema.
  // It must retain self-view and traversal look, without acquiring the walking
  // motor or inheriting the authored orbit/pitch/roll during the transition.
  static_assert(thief::classifyNativeBody(".?AVSlide@Player@@")==thief::BodyContext::Sliding);
  static_assert(thief::firstPersonBody(thief::BodyContext::Sliding));
  static_assert(thief::interactiveGameplayCamera("CameraControlStrafe"));
  thief::recenterFirstPerson();head.orientation={0,0,0,1};
  player.body=thief::BodyContext::Sliding;strcpy_s(player.state,".?AVSlide@Player@@");
  auto slideRotation=circlevr::Quat::fromAxisAngle({0,1,0},1.2f)*circlevr::Quat::fromAxisAngle({0,0,1},.4f);
  memcpy(player.rootRotation,&slideRotation,sizeof(slideRotation));
  fillPose(pose,circlevr::Quat::fromAxisAngle({1,0,0},1.f));pose[0]=pose[2]=100;
  require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&thief::firstPersonSelfView(player),"slide stays first person and retains head filtering");
  require(std::abs(pose[0])<1&&std::abs(pose[2])<1,"slide cannot retain third-person orbit position");
  require(closeFloat(pose[4],0)&&closeFloat(pose[5],0)&&closeFloat(pose[6],0)&&closeFloat(pose[7],1),"slide entry starts level without snapping to body heading");
  require(!thief::firstPersonWalkOwner(1,1)&&thief::firstPersonArmTargets(player,armTargets,armTracked),"slide retains native motion with controller hands");
  head.orientation=circlevr::Quat::fromAxisAngle({1,0,0},.3f);fillPose(pose);
  circlevr::Pose slideView;
  require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&thief::firstPersonView(player,slideView)&&
   circlevr::rotate(slideView.orientation,{0,0,1}).y>.29f,"slide keeps independent head look during body-yaw alignment");
  // Recorded ledge transfer changes the native camera to Fixed for ~250ms.
  // The helper identifies this particular traversal, while scene admission
  // now keeps all validated concrete gameplay in first person.
  static_assert(thief::fixedJumpGameplayCamera("CameraControlFixed",".?AVJump@Player@@"));
  static_assert(!thief::fixedJumpGameplayCamera("CameraControlFixed",".?AVMove@Player@@"));
  static_assert(!thief::fixedJumpGameplayCamera("CameraControlAnimated",".?AVJump@Player@@"));
  static_assert(!thief::fixedJumpGameplayCamera("CameraControlFixed",""));
  thief::recenterFirstPerson();head.orientation={0,0,0,1};
  player.rootRotation[0]=player.rootRotation[1]=player.rootRotation[2]=0;player.rootRotation[3]=1;
  player.body=thief::BodyContext::Climbing;strcpy_s(player.state,".?AVEdge@Player@@");
  strcpy_s(scene.name,"CameraControlEdge");fillPose(pose);
  thief::applyFirstPersonCamera(player,scene,head,true,pose);
  const circlevr::Vec3 beforeJump{pose[0],pose[1],pose[2]};
  player.body=thief::BodyContext::OnFoot;strcpy_s(player.state,".?AVJump@Player@@");
  player.root[0]+=.2f;player.root[1]+=.3f;player.root[2]+=.4f;
  for(const char* camera:{"CameraControlEdge","CameraControlFixed","CameraControlEdge"}){
   strcpy_s(scene.name,camera);fillPose(pose,circlevr::Quat::fromAxisAngle({1,0,0},.7f));pose[0]=pose[2]=100;
   require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&thief::firstPersonSelfView(player),"ledge jump keeps first person through native Fixed camera");
   require(circlevr::length(circlevr::Vec3{pose[0],pose[1],pose[2]}-beforeJump-circlevr::Vec3{.2f,.3f,.4f})<.0001f,"ledge jump follows accepted actor translation, never native camera position");
   require(closeFloat(pose[4],0)&&closeFloat(pose[6],0),"ledge jump excludes animated tilt");
   require(!thief::firstPersonWalkOwner(1,1)&&thief::firstPersonArmTargets(player,armTargets,armTracked),"ledge jump retains native motion and controller hands through camera changes");
  }
  player.body=thief::BodyContext::Climbing;strcpy_s(player.state,".?AVEdge@Player@@");fillPose(pose);
  require(thief::applyFirstPersonCamera(player,scene,head,true,pose),"ledge catch retains active first-person view");
  player.body=thief::BodyContext::OnFoot;strcpy_s(player.state,".?AVMove@Player@@");fillPose(pose);
  require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&thief::firstPersonWalkOwner(1,1),"ledge transfer releases back to normal walking");
  // Default presentation is independent of specialized movement support.
  // Exercise a real unmapped class and a future Player state through the
  // production scene policy/rig, including native controls and menu guards.
  for(const char* state:{".?AVProne@Player@@",".?AVMoveHeavyWeapon@Player@@",".?AVFutureTraversal@Player@@"}){
   player.body=thief::classifyNativeBody(state);strcpy_s(player.state,state);
   scene.kind=thief::classifyAlphaScene(.016f,"CameraControlFixed",true,true,player.body);
   require(scene.kind==thief::NativeScene::GameplayCandidate,"unmapped concrete gameplay cannot default to cinema");
   fillPose(pose,circlevr::Quat::fromAxisAngle({0,0,1},.8f));pose[0]=100;
   require(thief::applyFirstPersonCamera(player,scene,head,true,pose)&&thief::firstPersonSelfView(player)&&std::abs(pose[0])<2,"generic first person follows actor and keeps own-head filtering");
   require(closeFloat(pose[4],0)&&closeFloat(pose[6],0),"generic first-person horizon ignores native animation");
   require(!thief::firstPersonWalkOwner(1,1)&&thief::firstPersonArmTargets(player,armTargets,armTracked),"generic first person gets hand targets without activating walk motor");
   pad={};pad.sThumbLX=-14000;pad.sThumbLY=19000;pad.wButtons=XINPUT_GAMEPAD_A;controls.sequence++;
   thief::firstPersonMovement(controls,pad,false);
   require(pad.sThumbLX==-14000&&pad.sThumbLY==19000&&pad.wButtons==XINPUT_GAMEPAD_A,"generic state preserves native action controls");
  }
  require(thief::classifyAlphaScene(.016f,"CameraControlNewAction",true,true,player.body)==thief::NativeScene::GameplayCandidate,"new gameplay camera does not need its own whitelist entry");
  require(thief::classifyAlphaScene(0,"CameraControlFixed",true,true,player.body)==thief::NativeScene::Paused,"pause retains cinema priority");
  require(thief::classifyAlphaScene(.016f,"CameraControlAnimated",true,true,thief::BodyContext::Vehicle,".?AVBoatDriving@Player@@")==thief::NativeScene::GameplayCandidate,
          "observed animated boat look remains driver-anchored immersive gameplay");
  require(thief::classifyAlphaScene(0,"CameraControlAnimated",true,true,thief::BodyContext::Vehicle,".?AVBoatDriving@Player@@")==thief::NativeScene::Paused&&
          thief::classifyAlphaScene(.016f,"CameraControlAnimated",false,true,thief::BodyContext::Vehicle,".?AVBoatDriving@Player@@")==thief::NativeScene::Cutscene,
          "boat exception requires live actor and never hides pause");
  require(thief::classifyAlphaScene(.016f,"CameraControlAnimated",true,true,player.body)==thief::NativeScene::Cutscene&&
          thief::classifyAlphaScene(.016f,"CameraControlCinema",true,true,player.body)==thief::NativeScene::Cutscene,"actual cinematic controllers retain priority over actor state");
  require(thief::classifyAlphaScene(.016f,"CameraControlFixed",false,true,player.body)==thief::NativeScene::Unknown&&
          thief::classifyAlphaScene(.016f,"CameraControlFixed",true,false,player.body)==thief::NativeScene::Unknown&&
          thief::classifyAlphaScene(.016f,"CameraControlFixed",true,true,thief::classifyNativeBody(".?AVFrontEnd@Player@@"))==thief::NativeScene::Unknown,"title menu, absent actor and invalid root cannot become gameplay");
  scene.kind=thief::NativeScene::Paused;fillPose(pose);
  require(!thief::applyFirstPersonCamera(player,scene,head,true,pose)&&!thief::firstPersonActive(),"pause releases FP input eligibility");
  require(!thief::firstPersonArmTargets(player,armTargets,armTracked),"pause releases controller arms");
  static_assert(!thief::trackedFirstPersonArms(thief::BodyContext::Dead)&&!thief::trackedFirstPersonArms(thief::BodyContext::Unknown));
  const auto serial=thief::firstPersonRecenterSerial();thief::recenterFirstPerson();require(thief::firstPersonRecenterSerial()==serial+1,"recenter generation");
  float velocity[4]{3,-2,4,0},back[4]{0,0,-1,0};
  require(thief::directWalkVelocity(velocity,back,1,worldScale)&&closeFloat(velocity[0],0)&&closeFloat(velocity[2],-5)&&closeFloat(velocity[1],-2),"direct backward input preserves native speed and gravity independent of XR scale");
  float diagonal[4]{.70710678f,0,.70710678f,0};
  require(thief::directWalkVelocity(velocity,diagonal,1,1)&&closeFloat(std::hypot(velocity[0],velocity[2]),5),"diagonal cannot accelerate");
  require(thief::directWalkVelocity(velocity,diagonal,0,1)&&closeFloat(velocity[0],0)&&closeFloat(velocity[2],0)&&closeFloat(velocity[1],-2),"release stops horizontal animation drift only");
  velocity[0]=20;require(!thief::directWalkVelocity(velocity,back,1,1)&&closeFloat(velocity[0],20),"impulse outside walk bounds remains untouched");
  float direct[4]{0,-2,0,7};
  require(thief::directWalkVelocity(direct,back,1,worldScale,4)&&closeFloat(direct[2],-4)&&closeFloat(direct[1],-2)&&closeFloat(direct[3],7),"standing input starts without waiting for animation; vertical and fourth lane preserved");
  float forward[4]{0,0,1,0};
  require(thief::directWalkVelocity(direct,forward,.5f,worldScale,4)&&closeFloat(direct[2],2),"reversal uses current analog magnitude, not previous speed");
  require(thief::directWalkVelocity(direct,forward,0,worldScale,4)&&closeFloat(direct[2],0),"standing release stops without animation tail");
  puts("ALPHA rig and direct-walk vector invariants passed. OFFLINE ONLY; native locomotion and collision behavior still need gameplay validation.");return 0;
 }catch(const std::exception& e){fprintf(stderr,"ALPHA rig invariant failed: %s\n",e.what());return 1;}
}

#include "stereo_bridge.hpp"
#include "cinema_gamepad.hpp"
#include "cinema/cinema_projection.hpp"
#include <cstdio>
#include <limits>
#include <map>
#include "cinema_aim.hpp"
void logf(const char*,...){}
int main(int argc,char** argv){
 const bool cinema=argc>1&&!strcmp(argv[1],"--cinema");
 SetEnvironmentVariableA("THIEF_GAME_MODE",cinema?"cinema_game":"full_vr");
 SetEnvironmentVariableA("THIEF_ALPHA","1");
 SetEnvironmentVariableA("THIEF_FIRST_PERSON","1");SetEnvironmentVariableA("THIEF_CONTROLLER_TRACKING","1");
 SetEnvironmentVariableA("THIEF_MANUAL_RELOAD","1");SetEnvironmentVariableA("THIEF_BODY_VISIBILITY","hands_only");
 SetEnvironmentVariableA("THIEF_STEREOSCOPIC_CINEMA","0");SetEnvironmentVariableA("THIEF_WORLD_SCALE","1.5");
 SetEnvironmentVariableA("THIEF_3D_ROOM","1"); // Older launchers can still request it in Full VR.
 bool ok=true;unsigned checks{};auto expect=[&](bool test,const char* message){++checks;if(!test){ok=false;printf("FAIL %s\n",message);}};
 using namespace thief;const auto& s=alphaSettings();
 // Exercise the production native observer with bounded memory, including
 // read failures, aim release, native grenade states and scoped cameras.
 constexpr uintptr_t image=0x10000000;
 for(bool legacy:{false,true}){
  std::map<uintptr_t,uint64_t> memory;
  constexpr uintptr_t actor=0x1000,ctl=0x4000,grenade=0x5000,cam=0x6000,node=0x8000;
  memory[node+8]=actor;memory[actor+0xbc]=7;memory[actor+(legacy?0x1d88:0x1b28)]=ctl;
  memory[ctl]=image+(legacy?0x2a47f90:0x28fa708);memory[ctl+0x108]=actor;
  memory[ctl+0x134]=4;memory[ctl+0x13d]=1;
  memory[actor+(legacy?0x1e50:0x1bf0)]=grenade;memory[grenade]=image+(legacy?0x2a227a0:0x28d5208);
  memory[grenade+0x108]=actor;memory[grenade+0x120]=0;memory[cam]=image+(legacy?0x2992170:0x284acb0);
  const auto scopeByte=cam+(legacy?0xa38:0x978),zoomByte=cam+(legacy?0x6164:0x60a4);
  memory[cam+0x108]=node;memory[cam+0x110]=7;memory[scopeByte]=0;memory[zoomByte]=0;
  auto aim=[&]{return cinemaFirearmAim(image,{node,7},actor,ctl,cam,[&](uintptr_t at,auto& out){auto it=memory.find(at);if(it==memory.end())return false;out=static_cast<std::remove_reference_t<decltype(out)>>(it->second);return true;},legacy);};
  expect(aim(),"owned native aim admitted without requiring an LT button");
  for(unsigned mode=0;mode<=14;++mode){memory[ctl+0x134]=mode;expect(aim()==(mode==4),"idle, hipfire, draw, reload and holster never emit laser");}memory[ctl+0x134]=4;
  memory[ctl+0x13d]=0;expect(!aim(),"release immediately rejects still-held gun");memory[ctl+0x13d]=1;
  for(unsigned throwing=1;throwing<=9;++throwing){memory[grenade+0x120]=throwing;expect(!aim(),"native throws rejected without installing VR grenade control");}memory[grenade+0x120]=0;
  memory[scopeByte]=1;expect(!aim(),"automatic sniper scope keeps native reticle");memory[scopeByte]=0;
  memory[zoomByte]=1;expect(!aim(),"optional scope keeps native reticle");memory[zoomByte]=0;
  memory[cam+0x110]=8;expect(!aim(),"recycled camera target rejected");memory[cam+0x110]=7;
  memory[actor+0xbc]=8;expect(!aim(),"recycled player rejected");memory[actor+0xbc]=7;
  const auto validMemory=memory;
  for(auto [address,value]:validMemory){memory.erase(address);expect(!aim(),"incomplete native evidence preserves original aim aid");memory[address]=value;}
 }
 expect(cinemaGame()==cinema,"selected mode");
 expect(s.cinemaRoom==cinema,"native room gate rejects Full VR even with inherited request");
 expect(weaponLaserPresentation(false,false),"Full VR gameplay laser retained");
 expect(!weaponLaserPresentation(true,false),"Full VR cinematic has no weapon laser");
 expect(weaponLaserPresentation(true,true),"Cinema Game laser present in real and FrameGen seed images");
 expect(weaponLaserPresentation(false,true),"cinema mode routing tolerates world frame during transition");
 if(cinema){
  expect(!s.firstPerson&&!s.roomscale&&!s.controllers&&!s.armIK&&!s.directWalking&&!s.physicalMelee&&!s.independentAim,"no body/input/gameplay effects");
  expect(!s.blockMouse&&!s.menuPointer&&!s.fastWeaponSwitch&&!s.manualReload&&!s.virtualGunstock&&!s.stableUpperBody&&!s.forcedCoverCamera,"original gameplay even with saved VR options");
  expect(s.bodyVisibility==BodyVisibility::FullBody&&s.originalGunAccuracy&&s.forcedCover&&s.stereoscopicCinema&&s.scale==1,"native body/accuracy/cover with mandatory stereo cinema");
 }else expect(s.firstPerson&&s.controllers&&s.manualReload&&s.bodyVisibility==BodyVisibility::HandsOnly&&!s.stereoscopicCinema&&s.scale==1.5f,"Full VR preferences retained");
 SceneSample scene;scene.kind=NativeScene::GameplayCandidate;scene.dt=.016f;scene.manager=42;scene.generation=7;strcpy_s(scene.name,"CameraControlStrafe");
 expect(stereoScene(scene),"gameplay stereo eligibility");expect(stereoCinemaScene(scene)==cinema,"gameplay projection versus cinema");
 expect(stereoPresentation(scene)==(cinema?2:1),"route discriminator uses cinema even in gameplay");
 for(auto name:{"CameraControlFixed","CameraControlManual","CameraControlAnimated","CameraControlVehicle","CameraControlStrafe"}){
  strcpy_s(scene.name,name);expect(stereoCinemaScene(scene)==cinema,"gameplay camera controllers share screen route");
 }
 auto gameplayRoute=stereoRoute(scene);
 {
  auto death=scene;strcpy_s(death.name,"CameraControlExplosionDeath");
  death.controllerHandle=100;death.controllerGeneration=7;death.controller=101;
  StereoRig rig{};rig.valid=true;rig.cameraOwner=death.manager;rig.generation=death.generation;rig.presentation=stereoPresentation(death);
  expect(sameDeathCameraAfterWait(death,death,rig),"stable death camera keeps stereo");
  auto next=death;next.loading=true;
  expect(!sameDeathCameraAfterWait(death,next,rig),"checkpoint load while waiting discards death camera");
  next=death;++next.controllerGeneration;
  expect(!sameDeathCameraAfterWait(death,next,rig),"recycled controller cannot use the old eye pair");
  next=death;++next.controller;
  expect(!sameDeathCameraAfterWait(death,next,rig),"relocated controller requires a fresh render sample");
  next=death;strcpy_s(next.name,"CameraControlManual");
  expect(!sameDeathCameraAfterWait(death,next,rig),"respawn camera cannot inherit death frame");
 }
 // Chapter 12 loads a live CameraControlStrafe behind a full-screen recap.
 // Replay the native request, the observed playback phase, pause and teardown.
 std::map<uintptr_t,uint64_t> memory;
 const auto movie=image+0x357b100;
 auto movieActive=[&]{return fullscreenMoviePlaying(image,[&](uintptr_t at,auto& value){
  static_assert(sizeof(value)<=sizeof(uint64_t));
  auto it=memory.find(at);if(it==memory.end())return false;
  memcpy(&value,&it->second,sizeof(value));return true;
 });};
 auto movieRoute=[&](SceneSample sample){applyMovieScene(sample,movieActive());return sample;};
 memory[movie]=image+0x2a02c58;
 expect(!movieActive(),"missing movie state leaves native camera in control");
 memory[movie+0x654]=uint64_t{1}<<32;
 expect(movieActive()&&!stereoScene(movieRoute(scene)),"pending movie overrides an already spawned player");
 memory[movie+0x654]=5;
 auto playing=movieRoute(scene);
 expect(playing.nativeMovieOverlay&&playing.filmImage&&playing.kind==NativeScene::Cutscene&&!stereoScene(playing),"playing recap uses final movie frame");
 auto paused=scene;paused.dt=0;paused.kind=NativeScene::Paused;paused=movieRoute(paused);
 expect(paused.nativeMovieOverlay&&paused.kind==NativeScene::Paused&&!stereoScene(paused),"pause retains final frame and menu during recap");
 expect(!stereoScene(movieRoute(scene)),"unpausing cannot hand a playing recap to first person");
 memory[movie]=0;
 expect(!movieActive(),"unexpected movie player type cannot override gameplay");
 memory[movie]=image+0x2a02c58;memory[movie+0x654]=uint64_t{0xff}<<40;
 expect(!movieActive()&&stereoScene(movieRoute(scene)),"ended movie hands back to the live player; adjacent bytes are irrelevant");
 scene.kind=NativeScene::Cutscene;scene.filmImage=true;strcpy_s(scene.name,"CameraControlAnimated");
 expect(stereoCinemaScene(scene)==cinema,"authored films honor mode override");
 if(cinema)expect(stereoRoute(scene)==gameplayRoute,"gameplay to film keeps cinema presentation identity");
 scene.nativeMovieOverlay=true;expect(!stereoScene(scene),"native video remains original mono content on screen");scene.nativeMovieOverlay=false;
 scene.documentText=true;expect(!stereoScene(scene),"readable text remains native mono panel");scene.documentText=false;
 scene.kind=NativeScene::Paused;expect(!stereoScene(scene),"pause original UI capture");expect(controllerGuideScene(scene)==!cinema,"no motion-control guide in gamepad mode");
 scene.loading=true;scene.kind=NativeScene::Unknown;expect(!stereoScene(scene),"loading original canvas");
 scene.kind=NativeScene::GameplayCandidate;expect(!stereoCinemaScene(scene),"loading cannot become stereo cinema");
 // Recorded TLL title menu: animated camera, no actor, no film image.
 SceneSample menu;menu.mainMenu=true;menu.kind=NativeScene::Cutscene;menu.dt=.016f;
 strcpy_s(menu.name,"CameraControlAnimated");
 expect(stereoPresentation(menu)==(s.stereoscopicCinema?3u:0u),"animated title menu uses the menu UI and pointer plane");
 menu.loading=true;expect(!stereoScene(menu),"loading during menu entry");menu.loading=false;
 menu.nativeMovieOverlay=true;expect(!stereoScene(menu),"title video over the menu");menu.nativeMovieOverlay=false;
 menu.kind=NativeScene::Paused;expect(!stereoScene(menu),"paused menu retains its native image");
 menu.kind=NativeScene::Cutscene;strcpy_s(menu.name,"CameraControlManual");
 expect(!stereoScene(menu),"startup menu has no stereo world");
 for(float yaw:{0.f,.5f,1.57f,3.14f}){
  const float dx=.032f*std::cos(yaw),dz=.032f*std::sin(yaw);
  std::array<std::array<float,3>,2> p{{{10-dx,2,-5-dz},{10+dx,2,-5+dz}}};
  auto offsets=circle::motor::cinemaEyeOffsets(p,false);expect(offsets&&std::abs((*offsets)[0]+.032f)<1e-6f&&std::abs((*offsets)[1]-.032f)<1e-6f,"head rotation/translation never steers game camera baseline");
 }
 CinemaPadState pad;XINPUT_GAMEPAD input{};input.sThumbLX=12345;input.wButtons=XINPUT_GAMEPAD_A;XINPUT_STATE output{};
 expect(!pad.read(output,1),"no simulated gamepad without Frame profile");pad.update(input,true,true,100);expect(pad.read(output,101)&&output.Gamepad.sThumbLX==12345,"native axes forwarded unchanged");auto serial=output.dwPacketNumber;
 pad.update({},true,true,110);expect(pad.read(output,110)&&!output.Gamepad.sThumbLX&&!output.Gamepad.wButtons&&output.dwPacketNumber!=serial,"release delivered immediately");
 pad.update(input,true,true,200);expect(pad.read(output,451)&&!output.Gamepad.sThumbLX&&!output.Gamepad.wButtons,"stale actions become neutral");
 pad.update(input,true,false,500);expect(pad.read(output,500)&&!output.Gamepad.wButtons,"focus loss cannot retain buttons");pad.update({},false,false,501);expect(!pad.read(output,501),"profile removal disconnects virtual pad");
 expect(cinemaStick(-1)==-32768&&cinemaStick(1)==32767&&cinemaStick(0)==0,"Xbox full stick range");
 expect(cinemaTrigger(.5f)==128&&cinemaTrigger(2)==255&&cinemaTrigger(-1)==0,"analog triggers");
 expect(cinemaStick(std::numeric_limits<float>::quiet_NaN())==0&&cinemaTrigger(std::numeric_limits<float>::infinity())==0,"invalid inputs neutral");
 // Cinema aim observes the game's query instead of steering it. Its ray
 // origin is the native camera; its visible beam starts at the rendered gun.
 float ray[8]{1.f,2.f,3.f,12345.f,1.f,2.f,43.f,-9876.f},original[8];memcpy(original,ray,sizeof(ray));
 LaserSightRay laser;expect(nativeCinemaLaserRay(ray,laser),"native gamepad segment accepted");
 expect(!memcmp(original,ray,sizeof(ray)),"native query including packed lanes unchanged");
 expect(circlevr::length(laser.from-circlevr::Vec3{1,2,3})<1e-6f&&circlevr::length(laser.to-circlevr::Vec3{1,2,43})<1e-6f,"origin and target retain native aim");
 laser.valid=laser.hit=true;laser.to={1,2,13};laser.hitNormal={0,0,-1};laser.owner={11,2};laser.weapon={22,3};laser.serial=7;
 auto anchored=nativeCinemaLaserAnchor(laser,{2,1,4});
 expect(circlevr::length(anchored.to-laser.to)<1e-6f&&anchored.hit&&anchored.serial==7&&anchored.owner==laser.owner&&anchored.weapon==laser.weapon,"animated muzzle cannot displace native impact or change ownership");
 expect(circlevr::length(anchored.from-circlevr::Vec3{2,1,4})<1e-6f,"beam starts at rendered weapon");
 for(unsigned i:{0u,1u,2u,4u,5u,6u}){float bad[8];memcpy(bad,ray,sizeof(bad));bad[i]=std::numeric_limits<float>::quiet_NaN();expect(!nativeCinemaLaserRay(bad,laser),"invalid coordinates rejected");}
 float zero[8]{};expect(!nativeCinemaLaserRay(zero,laser),"empty segment rejected");
 float huge[8]{0,0,0,0,200000,0,0,0};expect(!nativeCinemaLaserRay(huge,laser),"unbounded segment rejected");
 expect(!nativeCinemaLaserAnchor(anchored,{std::numeric_limits<float>::infinity(),0,0}).valid,"invalid rendered muzzle rejected");
 printf("Cinema game %s: %u checks %s\n",cinema?"cinema":"Full VR",checks,ok?"passed":"FAILED");return ok?0:1;
}

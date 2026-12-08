#include "portrait_inspection.hpp"
// Headset-free checks of the production mapper, not an OpenXR runtime emulator.
#include "motion_mapping.hpp"
#include "document_input_policy.hpp"
#include "controller_prompts.hpp"
#include "menu_pointer_policy.hpp"
#include "frame_generation_route.hpp"
#include "scene_state.hpp"
#include "features/menu/panel_pointer.hpp"
#include <cstdio>
#include <stdexcept>
#include <limits>
#include <type_traits>
#include "boat_controls.hpp"
#include "two_hand.hpp"
#include "combat_gestures.hpp"
#include "grenade_control.hpp"
#include "shoulder_grab.hpp"
#include "left_hand_input.hpp"
#include "piton_input.hpp"
#include "rope_controls.hpp"
#include "gameplay_context.hpp"
#include "struggle_prompt.hpp"
#include "finger_pose_policy.hpp"
#include "free_cover_policy.hpp"
#include "weapon_choice_policy.hpp"
#include "laser_sight.hpp"
#include "melee_pose_policy.hpp"
#include "retro_game.hpp"
#include <unordered_map>
#include "reload_audio.hpp"
#include "manual_sniper.hpp"
#include "manual_reload_visual.hpp"
#include <string>
#include <cstdlib>
using namespace thief;
constexpr NativeInputIdentity testActor{{1,1},0};
void require(bool ok,const char* label){if(!ok)throw std::runtime_error(label);}
hands::Snapshot neutral(hands::Profile profile){hands::Snapshot s;s.focused=true;s.tick=100;s.session=1;s.bindingsEpoch=1;for(auto& h:s.hands){h.tracked=true;h.profile=profile;}return s;}
int main(int argc,char** argv){try{
 if(argc==5&&!strcmp(argv[1],"--catalog-prefix")){
  puts(reload_audio::legacyReloadPrefix(uint32_t(std::strtoul(argv[3],nullptr,16)),argv[2],argv[4]));
  return 0;
 }
 if(argc==9&&!strcmp(argv[1],"--catalog-weapon")){
  const auto type=uint32_t(std::strtoul(argv[3],nullptr,16));
  const std::string_view prefix=argv[4];
  const std::string events=std::string("|")+argv[8]+"|";
  const auto find=[&](const char* name){return events.find(std::string("|")+name+"|")!=std::string::npos;};
  const auto orDash=[](const char* name){return name?name:"-";};
  const auto* model=legacyGunModelByName(argv[2]);
  circlevr::Pose muzzle{{0,0,0,1},{std::stof(argv[5]),std::stof(argv[6]),std::stof(argv[7])}};
  const bool aligned=alignLegacyGunModel(model,muzzle);
  if(model&&aligned){
   using namespace circlevr;
   const Pose movingGun{Quat::fromAxisAngle({0,1,0},.42f),{1.23f,.85f,-.7f}};
   WeaponFireView left{compose(movingGun,muzzle),{{11,1},1},{12,1},123,1000};
   auto right=left;right.muzzle.position.x+=.002f;
   const auto pair=stereoWeaponFireView(left,right,123,1);
   require(pair.tick&&length(pair.muzzle.position-transformPoint(movingGun,model->tip))<.002f,"both eyes use the model rim");
   LaserSightRay laser{};laser.valid=laser.hit=true;laser.owner=left.player.actor;laser.weapon=left.weapon;
   laser.from=pair.muzzle.position;laser.to=laser.from+rotate(movingGun.orientation,{.02f,.04f,8.f});laser.sampledAt=1000;
   Vec3 direction{};
   require(aimAtLaserContact(laser,laser.owner,laser.weapon,laser.from,1040,1,direction)&&
     length(laser.from+direction*length(laser.to-laser.from)-laser.to)<.0001f,"model muzzle to rendered laser target");
  }
  const auto attachment=legacyAttachmentType(type,model);
  const auto* scope=scopeProfile(attachment,true);
  const auto* grip=legacyGripFit(attachment);
  const bool bolt=usesManualBolt(type,true);
  printf("%d %.6f %.6f %.6f",aligned,muzzle.position.x,muzzle.position.y,muzzle.position.z);
  const auto vec=[](circlevr::Vec3 v){printf(" %.6f %.6f %.6f",v.x,v.y,v.z);};
  vec(scope?scope->ocular:circlevr::Vec3{});printf(" %.6f",scope?scope->radius:0.f);
  vec(grip?grip->primary:circlevr::Vec3{});vec(grip?grip->support:circlevr::Vec3{});
  printf(" %s %s %s\n",orDash(reload_audio::legacyInsertionEvent(prefix,find)),
   orDash(reload_audio::legacyStrokeEvent(prefix,true,bolt,find)),
   orDash(reload_audio::legacyStrokeEvent(prefix,false,bolt,find)));
  return 0;
 }

 if(argc==2&&!strcmp(argv[1],"--legacy-map")){
  using Mode=LegacyJournalMode;
  using Intent=LegacyJournalIntent;
  LegacyJournalClick click;
  auto actor=testActor.actor;uint64_t session=1,epoch=1;
  LegacyJournalPromptScope cue;NativeObjectIdentity camera{2,1};
  require(legacyJournalMode(InputRoute::Vehicle,".?AVDrive@Player@@",false,false)==Mode::Driver,"R260 driving camera");
  require(!cue.update(actor,camera,session,epoch)&&!cue.observe(carHornAction),"cinematic entry waits for journal-open");
  require(legacyJournalMode(InputRoute::CinematicActions,".?AVDrive@Player@@",false,false)==Mode::Off,"driver in a movie does not acquire the horn");
  require(!cue.update({},{},session,epoch)&&!cue.observe(journalOpenAction),"movie overlay ignores HUD input");
  require(!cue.update(actor,camera,session,epoch)&&cue.observe(journalOpenAction)&&cue.update(actor,camera,session,epoch),"single scripted map prompt persists");
  require(legacyJournalMode(InputRoute::CinematicActions,".?AVScript@Player@@",false,true)==Mode::Tutorial,"map prompt after the Jeep-to-script handoff");
  require(!cue.update(actor,{2,2},session,epoch),"old prompt cannot follow a new cinematic camera");
  auto poll=[&](Mode mode,uint64_t now,bool left=false,bool right=false,bool ready=true){
   return click.update(mode,actor,session,epoch,ready,left,right,now);
  };
  for(auto mode:{Mode::OnFoot,Mode::Driver,Mode::Tutorial}){
   click={};
   require(poll(mode,10)==Intent::None&&poll(mode,20,true)==Intent::None,"neutral then press does not open or honk");
   auto tap=poll(mode,369);
   require(tap==Intent::Open&&!click.supplies(tap,carHornAction,17,369),"349 ms click requests only the journal");
   require(click.supplies(tap,journalOpenAction,17,370)&&click.supplies(tap,journalOpenAction,17,370)&&
    !click.supplies(tap,journalOpenAction,18,380),"exactly one native press frame for all consumers");
   require(poll(mode,510,true)==Intent::None,"second press arms");
   auto held=poll(mode,860,true);
   require(held==(mode==Mode::Driver?Intent::Horn:Intent::None),"350 ms hold honks exclusively in driver context");
   require(!click.supplies(held,journalOpenAction,20,860)&&click.supplies(held,carHornAction,20,860)==(mode==Mode::Driver),"native horn and journal bindings are disjoint");
   require(poll(mode,880)==Intent::None,"horn release never opens journal");
   poll(mode,900,true);require(poll(mode,1290)==Intent::None,"release after a missed hold sample cannot open journal");
   poll(mode,1400,true);poll(mode,1410,true,true);poll(mode,1420,true);require(poll(mode,1430)==Intent::None,"recenter chord cannot open or honk on staggered release");
  }
  poll(Mode::Driver,1500);poll(Mode::Driver,1510,true);poll(Mode::Tutorial,1520,true);
  require(poll(Mode::Tutorial,1530)==Intent::None,"held input cannot cross into tutorial");
  poll(Mode::Tutorial,1550,true);++session;poll(Mode::Tutorial,1560,true);
  require(poll(Mode::Tutorial,1570)==Intent::None,"new tracking session requires a fresh press");
  poll(Mode::Tutorial,1580,true);poll(Mode::Tutorial,1590,false,false,false);
  require(poll(Mode::Tutorial,1600)==Intent::None,"tracking loss clears pending click");
  auto c=ControllerPromptContext{InputRoute::CinematicActions,{hands::Profile::Touch,hands::Profile::Touch},true};
  std::array<char,128> out{};
  require(remapControllerPrompt("select_xb",c,out,journalOpenAction,true)&&!strcmp(out.data(),"ls_push"),"R260 Jeep prompt prints the correct Quest icon");
  require(!remapControllerPrompt("select_xb",c,out,journalOpenAction,false)&&!remapControllerPrompt("select_xb",c,out,carHornAction,true),"other title and unrelated cinematic cues keep their icons");
  c.swappedSticks=true;require(remapControllerPrompt("select_xb",c,out,journalOpenAction,true)&&!strcmp(out.data(),"rs_push"),"swapped layout displays the active stick");
  puts("Lost Legacy journal tap, Jeep tutorial, exclusive horn, handoffs and HUD checks passed");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--visible-muzzle")){
  using namespace circlevr;
  for(const auto& gun:legacyGunModels){
   Pose locator{{0,0,0,1},gun.tip-Vec3{0,0,.04f}};
   require(legacyGunModelByName(gun.name)==&gun&&alignLegacyGunModel(&gun,locator)&&length(locator.position-gun.tip)<1.e-6f,"installed muzzle profile resolves to its own mesh rim");
   locator.position.x+=.15f;
   require(!alignLegacyGunModel(&gun,locator),"foreign attachment frame keeps its own locator");
  }
  require(!legacyGunModelByName("uzi-pistol-spc-magazine")&&!legacyGunModelByName(nullptr),"magazine and absent model are not guns");
  const auto* suppressed=legacyGunModelByName("p99-silencer-dlc");
  require(!legacyGripFit(legacyAttachmentType(legacyF90Type,suppressed)),"visible sidearm cannot inherit previous bullpup contacts");
  Pose misplaced{{0,0,0,1},{0,-.075f,.471f}};
  auto otherModel=misplaced;
  require(!alignLegacyGunModel(legacyGunModelByName("f90-rifle-spc"),otherModel),"different model rejects P99 root locator");
  require(alignLegacyGunModel(suppressed,misplaced)&&length(misplaced.position-suppressed->tip)<1.e-6f,"P99 root locator corrected to silencer end");
  const Pose palm{Quat::fromAxisAngle({1,0,0},.64f),{.016f,.053f,.023f}};
  const Pose prop{Quat::fromAxisAngle({0,0,1},-.91f),{-.08f,.02f,.13f}};
  for(const auto& fit:legacyGripFits)for(unsigned main=0;main<2;++main){
   const auto gun=compose(palm,fit.palmToGun(prop,main));
   const auto support=fit.supportWrists(prop,gun,palm.position,1-main);
   require(length(transformPoint(inverse(gun),palm.position)-fit.palm(true,main))<1.e-5f,"F90 primary palm on rear grip");
   require(length(transformPoint(inverse(gun),transformPoint(support,palm.position))-fit.palm(false,1-main))<1.e-5f,"F90 supporting palm on fore-end");
  }
  require(!legacyGunModelByName("p99-silencer-dlc")->addFlash&&legacyGunModelByName("uzi-pistol-spc")->addFlash,"suppressed and unsuppressed model policy");
  const Vec3 muzzle{2,3,4},axis{1,0,0};
  require(legacyRetractedOrigin(muzzle-axis*.2f,muzzle,axis)&&!legacyRetractedOrigin(muzzle+axis*.2f,muzzle,axis)&&
   !legacyRetractedOrigin(muzzle,muzzle,axis)&&!legacyRetractedOrigin(muzzle-Vec3{0,0,.2f},muzzle,axis),"only the native signed free-fire setback qualifies");
  Vec3 fal{0,.067f,.560f},colt{0,.077f,.270f},variant=fal,child=fal;
  variant.z+=.005f;alignLegacyMuzzleRim(0xc14cb0b7,0,fal);alignLegacyMuzzleRim(0xb6b0dd17,0,colt);
  alignLegacyMuzzleRim(0xc14cb0b7,0,variant);alignLegacyMuzzleRim(0xc14cb0b7,1,child);
  require(std::abs(fal.z-.6573f)<.00001f&&std::abs(colt.z-.2158f)<.00001f&&
   std::abs(variant.z-.565f)<.00001f&&child.z==.560f,"model-specific rim only for the measured root locator");
  require(legacyGunModelByName("p99-silencer-dlc")->firesBullets()&&!legacyGunModelByName("p99-silencer-dlc")->addFlash&&
          legacyGunModelByName("p90")->firesBullets()&&!legacyGunModelByName("grenade-launcher-pump")->firesBullets(),
          "suppressed projectile origin is independent of muzzle-flash artwork");
  ShotPresentationClock clock;LaserSightRay shot{};shot.serial=3;shot.valid=true;shot.sampledAt=1000;shot.owner={3,1};shot.weapon={4,1};
  clock.stamp(shot,1050);clock.stamp(shot,1066);require(shot.firstPairAt==1050,"delayed display onset persists");
  ++shot.weapon.generation;clock.stamp(shot,1090);require(shot.firstPairAt==1090,"replacement weapon gets its own onset");
  const Pose local{Quat::fromAxisAngle({0,1,0},.3f),{0,.02f,.22f}};
  const auto model=Mat4::identity();Pose uploaded{};
  require(attachmentPoseFromUpload(model,local,uploaded)&&length(uploaded.position-local.position)<1.e-6f,"local muzzle on displayed mesh");
  WeaponFireView left{uploaded,{{17,2},3},{31,7},100,1000};
  auto right=left;right.muzzle.position.x+=.002f;
  const auto pair=stereoWeaponFireView(left,right,100,1);
  require(pair.tick&&std::abs(pair.muzzle.position.x-.001f)<1.e-6f&&length(rotate(pair.muzzle.orientation,{0,0,1})-rotate(local.orientation,{0,0,1}))<1.e-5f,"common visible muzzle and orientation");
  require(currentWeaponFireView(pair,left.player,left.weapon,1020,local.position,1),"fresh owner and weapon");
  require(!currentWeaponFireView(pair,left.player,{31,8},1020,local.position,1)&&!currentWeaponFireView(pair,{{17,2},4},left.weapon,1020,local.position,1)&&
    !currentWeaponFireView(pair,left.player,left.weapon,1020,{3,2,1},1)&&!currentWeaponFireView(pair,left.player,left.weapon,1100,local.position,1),"reject swap, recenter, teleport or stale display");
  right.frame++;require(!stereoWeaponFireView(left,right,100,1).tick,"never mix frames");
  right=left;right.muzzle.orientation=Quat::fromAxisAngle({0,1,0},1);require(!stereoWeaponFireView(left,right,100,1).tick,"eyes disagree on direction");
  LaserSightRay contact{};contact.valid=contact.hit=true;contact.owner=left.player.actor;contact.weapon=left.weapon;
  contact.sampledAt=1000;contact.from={0,0,0};contact.to={.5f,-.3f,40};const Vec3 origin{.06f,.1f,.03f};Vec3 direction{};
  require(aimAtLaserContact(contact,left.player.actor,left.weapon,origin,1060,1,direction)&&
   length(origin+direction*length(contact.to-origin)-contact.to)<.0001f,"launch from muzzle to presented collision point");
  require(!aimAtLaserContact(contact,left.player.actor,{31,8},origin,1060,1,direction)&&
   !aimAtLaserContact(contact,left.player.actor,left.weapon,origin,1160,1,direction),"reject swapped gun or old laser");
  auto other=contact;other.serial=contact.serial+1;other.from=origin;other.to={.3f,.1f,7};
  const auto leftOrigin=contact.from;
  shareStereoLaserContact(contact,other);
  require(contact.serial==other.serial&&length(contact.to-other.to)==0&&length(contact.from-leftOrigin)==0&&length(other.from-origin)==0,"async contact between eyes shares target and preserves both muzzle origins");
  auto swapped=other;swapped.weapon.generation++;swapped.serial++;swapped.hit=false;
  shareStereoLaserContact(contact,swapped);
  require(contact.hit&&contact.serial==other.serial,"new equipment cannot replace the other eye's hit");
  contact.hit=false;require(!aimAtLaserContact(contact,left.player.actor,left.weapon,origin,1060,1,direction),"sky is not a surface");
  puts("TLL muzzle: uploaded attachment, stereo agreement, gun direction and ownership handoff passed");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--left-hand")){
  using Layout=AlphaSettings::LeftLayout;
  for(auto game:{GameBinary::ThiefsEnd,GameBinary::LostLegacy}){
   require(leftLayoutForGame(game,true,"off")==Layout::Off && leftLayoutForGame(game,true,"full")==Layout::Full &&
           leftLayoutForGame(game,true,"sticks")==Layout::Sticks &&
           leftLayoutForGame(game,true,"standard-sticks")==Layout::StandardSticks,"both games accept the same saved layouts");
   require(leftLayoutForGame(game,false,"full")==Layout::Off && leftLayoutForGame(game,false,"sticks")==Layout::Off &&
           leftLayoutForGame(game,true,"invalid")==Layout::Off,"only Full VR accepts a valid left-hand layout");
  }
  require(leftLayoutForGame(GameBinary::Unknown,true,"full")==Layout::Off,"unknown executable");
  for(auto route:{InputRoute::Lockpick,InputRoute::Cinema,InputRoute::ScreenGame,InputRoute::Vehicle,InputRoute::Boat})
   require(!leftHandInputRoute(route,BodyContext::OnFoot),"native interaction layout");
  for(auto layout:{Layout::Full,Layout::Sticks,Layout::StandardSticks})for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   auto raw=neutral(profile);raw.headTracked=true;raw.head.orientation.w=1;
   MotionMapper mapper;ShoulderGrabs shoulders;
   auto route=InputRoute::Combat;auto body=BodyContext::OnFoot;
   auto step=[&]{
    auto s=raw;s.tick=++raw.tick;
    const bool swap=leftHandInputRoute(route,body);
    if(swap)mapLeftHandInput(s,layout);
    return mapper.update(s,route,{},s.tick,route==InputRoute::Combat);
   };
   step();
   const unsigned moveHand=layout==Layout::StandardSticks?0u:1u;
   raw.hands[moveHand].stick={0,1};raw.hands[1-moveHand].stick={-1,0};
   auto pad=step().pad;
   require(pad.sThumbLY==32767&&pad.sThumbRX==-32767&&!pad.sThumbLX&&!pad.sThumbRY,"movement and turn match selected layout");
   raw.hands[1].stick=raw.hands[0].stick={};step();raw.hands[0].trigger=1;
   require(step().pad.bRightTrigger==255,"left shoots");raw.hands[0].trigger=0;step();
   raw.hands[layout==Layout::Full?0:1].upper=true;require(step().pad.wButtons&XINPUT_GAMEPAD_A,"layout jump");
   raw.hands[0].upper=raw.hands[1].upper=false;step();
   raw.hands[moveHand].stick={0,1};step();route=InputRoute::Vehicle;body=BodyContext::Vehicle;
   auto entry=step().pad;
   require(!(moveHand?entry.sThumbRY:entry.sThumbLY),"held movement on vehicle entry");raw.hands[moveHand].stick={};step();
   raw.hands[0].stick={-.8f,0};raw.hands[1].stick={.6f,0};pad=step().pad;
   require(pad.sThumbLX<0&&pad.sThumbRX>0,"vehicle sticks");
   raw.hands[0].stick=raw.hands[1].stick={};route=InputRoute::Boat;step();
   raw.hands[1].trigger=1;raw.hands[0].stick={1,0};pad=step().pad;
   require(pad.sThumbLX==32767&&pad.bRightTrigger==255&&!pad.bLeftTrigger,"boat gas and steer");
   raw.hands[0].stick={};raw.hands[1].trigger=0;step();raw.hands[0].trigger=1;
   require(step().pad.bLeftTrigger==255,"boat brake");route=InputRoute::Combat;body=BodyContext::OnFoot;
   require(!step().pad.bRightTrigger,"no shot on exit with held brake");
   require(!leftHandInputRoute(InputRoute::Gameplay,BodyContext::MountedWeapon),"mounted gun exception");
   raw.hands[0].trigger=0;raw.hands[0].grip.position={-.22f,-.12f,.15f};
   raw.hands[1].grip.position={.22f,-.12f,-.08f};
   auto reach=[&]{
    auto mapped=step();auto s=raw;mapLeftHandInput(s,layout);
    return shoulders.update(s,mapped,testActor,true,s.tick,true,true);
   };
   reach();raw.hands[0].squeeze=raw.hands[0].squeezeForce=1;
   require(reach().pressed==2,"left shoulder draws");require(!reach().pressed,"held draw fires once");
   raw.hands[0].squeeze=raw.hands[0].squeezeForce=0;reach();
   raw.hands[1].squeeze=raw.hands[1].squeezeForce=1;
   require(reach().pressed==1,"right shoulder supplies ammunition");
   require(!nearTrackingShoulder(raw.head,{-.22f,-.12f,-.08f},0,true,true),"cheek cannot holster");
   ControllerPromptContext hints{InputRoute::Combat,{profile,profile},true};
   hints.swappedSticks=true;hints.swappedFaces=layout==Layout::Full;
   hints=unpackControllerPromptContext(packControllerPromptContext(hints,101),102);
   require(controllerPromptToken("rb_xb",hints)=="ls_push","grenade stick hint");
   if(profile!=hands::Profile::Index)require(controllerPromptFace("a_xb",hints)==(layout==Layout::Full?"y_xb":"b_xb"),"jump hint matches physical hand");
  }
  WeaponStartupSample loadout{true,2,0,{1,1},true,0};
  require(loadout.settled()&&!repairWeaponHand(loadout,handLocator(0))&&repairWeaponHand(loadout,handLocator(1)),"left checkpoint restore");
  puts("U4 left-hand layouts: movement, fire, face buttons, shoulders, prompts, vehicle handoff and checkpoint checks passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--lockpick")){
  constexpr uintptr_t base=0x140000000,hud=0x100000,camera=0x200000,object=0x300000;
  const NativeObjectIdentity player{0x400000,7},piece{0x500000,11};
  std::unordered_map<uintptr_t,uint64_t> mem{
   {base+0x3ef1f20,hud},{hud+0x2ecd,1},{hud+0x2e78,piece.handle},{hud+0x2e80,piece.generation},
   {camera+0x108,player.handle},{camera+0x110,player.generation},{piece.handle+8,object},
   {object+0xbc,piece.generation},{object,base+0x29b7400}};
  auto read=[&](uintptr_t at,auto& value){auto it=mem.find(at);if(it==mem.end())return false;value=static_cast<std::remove_reference_t<decltype(value)>>(it->second);return true;};
  require(readLockpick(base,camera,player,read)==piece,"active native widget identified");
  for(auto key:{hud+0x2ecd,camera+0x110,object+0xbc,object}){
   ++mem[key];require(!readLockpick(base,camera,player,read).valid(),"inactive or foreign interaction");--mem[key];
  }
  unsigned reads{};
  auto closing=[&](uintptr_t at,auto& value){bool ok=read(at,value);if(at==hud+0x2ecd&&++reads==2)value=0;return ok;};
  require(!readLockpick(base,camera,player,closing).valid(),"clear during observation");
  reads=0;
  auto retarget=[&](uintptr_t at,auto& value){bool ok=read(at,value);if(at==camera+0x110&&++reads==2)++value;return ok;};
  require(!readLockpick(base,camera,player,retarget).valid(),"camera changed owner during observation");
  NativePlayerSample chloe{};
  chloe.handle=player.handle;chloe.generation=player.generation;chloe.rootValid=true;
  strcpy_s(chloe.state,".?AVScript@Player@@");
  auto sceneAtLock=[&](const char* name,float dt){
   SceneSample scene{};scene.dt=dt;scene.kind=NativeScene::GameplayCandidate;scene.controller=camera;strcpy_s(scene.name,name);
   observeLegacyLockpick(scene,chloe,base,read);return scene;
  };
  auto world=sceneAtLock("CameraControlStrafe",.016f);
  require(world.lockpick==piece&&world.kind==NativeScene::GameplayCandidate&&!world.puzzle,"lock owns input with first-person world camera");
  auto closeup=sceneAtLock("CameraControlAnimated",.016f);
  require(closeup.lockpick==piece&&closeup.kind==NativeScene::Cutscene&&closeup.puzzle,"animated close-up keeps stereo presentation");
  applyMovieScene(closeup,true);
  require(!closeup.lockpick.valid(),"movie releases lock input");
  require(!sceneAtLock("CameraControlStrafe",0).lockpick.valid()&&!sceneAtLock("CameraControlFixed",.016f).lockpick.valid(),"pause and unrelated camera cannot claim the stick");
  strcpy_s(chloe.state,".?AVMove@Player@@");
  require(!sceneAtLock("CameraControlStrafe",.016f).lockpick.valid(),"ordinary locomotion owns the stick again");
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;auto sample=neutral(profile);auto owner=world.lockpick;auto route=InputRoute::Lockpick;
   auto step=[&]{return mapper.update(sample,route,{},sample.tick,false,false,false,false,false,owner);};
   sample.hands[0].stick={1,0};require(step().pad.sThumbLX==0,"entry ignores held locomotion");
   sample.hands[0].stick={};step();
   for(unsigned i=0;i<64;++i){
    const float angle=i*6.28318530718f/64;
    const XrVector2f a{.75f*std::cos(angle),.75f*std::sin(angle)},b{-.12f*a.y,.12f*a.x};
    sample.hands[0].stick=a;sample.hands[1].stick=b;const auto out=step();
    require(out.pad.sThumbLX==SHORT(a.x*32767)&&out.pad.sThumbLY==SHORT(a.y*32767)&&
            out.pad.sThumbRX==SHORT(b.x*32767)&&out.pad.sThumbRY==SHORT(b.y*32767),"native angle and strength on either configured stick");
    require(!out.pad.wButtons&&!out.focusDown&&!out.meleeArmed&&!out.nextWeapon&&!out.dpadLayer,"no gameplay actions while turning the pick");
   }
   sample.hands[0].stick={};sample.hands[1].stick={};sample.hands[1].grip.orientation={.7071f,0,0,.7071f};
   require(!step().pad.sThumbRX,"hand pose alone cannot move pick");
   sample.hands[1].stick={0,-1};sample.focused=false;require(!step().pad.sThumbRY,"focus loss neutralizes pick");
   sample.focused=true;require(!step().pad.sThumbRY,"held stick needs centering after focus loss");
   sample.hands[1].stick={};step();sample.hands[1].stick={0,-1};require(step().pad.sThumbRY==-32767,"pick reacquired");
   ++owner.generation;require(!step().pad.sThumbRY,"new lock needs neutral stick");
   route=InputRoute::Cinema;require(!step().pad.wButtons,"exiting with held stick cannot navigate menu");
  }
  puts("TLL lockpick: widget lifetime, full analog circles, input handoff and four controller profiles passed");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--sword-duel")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   auto route=InputRoute::Combat;
   MotionMapper mapper;MotionMappingOptions options;CombatSwing detector;auto s=neutral(profile);uint64_t now=100;
   SwordDuelWindow window;
   auto event=[&](uint32_t symbol){window.observe(testActor.actor,swordDuelEvent(symbol));};
   auto step=[&](bool equipped=true){
    s.tick=now+=20;++s.sequence;
    return mapper.update(s,route,options,now,false,false,false,false,false,testActor.actor,false,XINPUT_GAMEPAD_Y,false,false,equipped?window.phase:DuelPhase::Inactive);
   };
   auto attack=[&]{
    auto mapped=step();const auto swing=detector.update(s,testActor,mapped.meleeArmed,now);
    return WORD(mapped.pad.wButtons|(swing.down?XINPUT_GAMEPAD_X:0));
   };
   step();s.hands[0].lower=true;require(attack()==XINPUT_GAMEPAD_Y,"X guards left");
   event(0x6aaa6287);route=InputRoute::CinematicActions;
   require(attack()==XINPUT_GAMEPAD_Y,"a held parry cannot turn into a counter on camera or phase change");
   s.hands[0].lower=false;require(!attack(),"guard releases");
   for(uint32_t symbol:{0x6aaa6287u,0xeb1a17d8u,0x28483d98u}){
    event(symbol);s.hands[0].lower=true;require(attack()==XINPUT_GAMEPAD_X,"opening and successful attack chain use X alone");
    s.hands[0].lower=false;require(!attack(),"counter releases between presses");
   }
   event(0x03caad4d);route=InputRoute::Combat;
   for(int i=0;i<5;++i){
    s.hands[0].lower=true;require(attack()==XINPUT_GAMEPAD_Y,"each blade-lock tap requests escape only");
    s.hands[0].lower=false;require(!attack(),"each release reaches the game");
   }
   s.hands[1].lower=true;require(attack()==XINPUT_GAMEPAD_B,"A guards right alone");
   s.hands[1].lower=false;step();s.hands[0].upper=true;const auto alternate=step();
   require(alternate.pad.wButtons==XINPUT_GAMEPAD_X&&!alternate.dpadLayer,"Y remains an independent attack");
   s.hands[0].upper=false;step();
   for(auto& h:s.hands){h.squeeze=1;h.squeezeForce=.3f;h.velocityValid=true;}
   require(!attack()&&!attack(),"arming both grips cannot send a duel action");
   s.hands[1].velocity={2.4f,0,0};
   require(attack()==XINPUT_GAMEPAD_X,"gesture sends exactly the same attack button");
   s.hands[0].lower=true;require(attack()==XINPUT_GAMEPAD_Y,"guard cancels the outstanding gesture pulse");
   s.hands[0].lower=false;step();
   for(auto end:{0x70420009u,0x28483d98u,0xfab0f85eu,0x24c4e14bu,0xf1b3099eu}){
    event(0x6aaa6287);event(end);require(window.phase==DuelPhase::Guard,"window ends on authored failure/expiry/defense/struggle");
   }
   ControllerPromptContext hud{route,{profile,profile},true};hud.swordDuel=true;
   const auto decoded=unpackControllerPromptContext(packControllerPromptContext(hud,now),now);
   const std::string_view x=profile==hands::Profile::Index?"a_xb":"x_xb";
   std::array<char,128> out{};
   for(auto r:{InputRoute::Combat,InputRoute::CinematicActions}){
    hud.route=r;
    for(auto [action,icon]:{std::pair{0x87cae216u,"y_xb"},{0x83409d18u,"y_xb"},{0x83409d18u,"key_e"},{0xd7dd4c75u,"y_xb"},{0x0bb0d6c2u,"x_xb"},{0xd338e42fu,"key_f"}})
     require((remapControllerPrompt(icon,hud,out,action)?std::string_view(out.data()):std::string_view(icon))==x,"authored guard, escape and counter prompts show the contextual left button");
    require(controllerPromptFace("b_xb",hud)=="a_xb","right guard prompt");
   }
   require(decoded.swordDuel,"duel HUD context survives publication");
   event(0x6aaa6287);
   s.hands[0].lower=true;step();require(!(step(false).pad.wButtons&XINPUT_GAMEPAD_Y),"held attack cannot become interact after unequip");
   s.hands[0].lower=false;step(false);s.hands[0].lower=true;
   require(step(false).pad.wButtons&XINPUT_GAMEPAD_Y,"original prompt mapping returns after release");
  }
  puts("Duel left/right guards, native counter window, repeated escape, face priority, gesture and Quest/Index HUD passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--stealth-attack")){
  require(groundMeleeHintState(".?AVMove@Player@@")&&groundMeleeHintState(".?AVCover@Player@@"),"grounded gameplay eligible");
  require(!groundMeleeHintState(".?AVEdge@Player@@")&&!groundMeleeHintState(".?AVMelee@Player@@"),"exclude ledges and authored melee states");
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   ControllerPromptContext prompt{InputRoute::Combat,{profile,profile},true,false,false,true,17};
   const uint64_t tick=100,request=(uint64_t(prompt.meleeHintEpoch)<<32)|tick;
   const auto word=packControllerPromptContext(prompt,tick);
   prompt=unpackControllerPromptContext(word,tick);
   std::array<char,128> out{};
   const std::string_view button=profile==hands::Profile::Index?"a_xb":"x_xb";
   for(auto route:{InputRoute::Combat,InputRoute::CinematicActions}){
    prompt.route=route;
    for(auto action:{0xd338e42fu,0x1fd15fedu,0xf0ae834au,0x495bee06u,0x321fadcdu,0x2a547991u}){
     for(std::string_view icon:{"x_xb","key_f","s_ps4"}){
      const bool changed=remapControllerPrompt(icon,prompt,out,action);
      require((changed?std::string_view(out.data()):icon)==button,"melee prompt shows the left lower button");
      require(leftFacePrompt(prompt,action,icon)==XINPUT_GAMEPAD_X,"native melee cue selects only strike");
     }
    }
   }
   prompt.route=InputRoute::Combat;
   require(leftFacePrompt(prompt,0x34c6c9de,"key_e")==XINPUT_GAMEPAD_Y&&
           !leftFacePrompt(prompt,0x34c6c9de,"key_f"),"native interact cue selects only interact");
   require(freshLeftFacePrompt(prompt.meleeHintEpoch,request,0,tick)==XINPUT_GAMEPAD_X&&
           freshLeftFacePrompt(prompt.meleeHintEpoch,0,request,tick+250)==XINPUT_GAMEPAD_Y&&
           !freshLeftFacePrompt(prompt.meleeHintEpoch,request,0,tick+251)&&
           !freshLeftFacePrompt(prompt.meleeHintEpoch,request,request,tick)&&
           !freshLeftFacePrompt(prompt.meleeHintEpoch+1,request,0,tick),"ignore expired, ambiguous or previous-session cues");
   require(!remapControllerPrompt("key_f",prompt,out,0x34c6c9de),"unrelated keyboard binding preserved");
   MotionMapper buttons;MotionMappingOptions options;options.physicalMelee=false;
   auto input=neutral(profile);
   auto shaft=prompt;shaft.route=InputRoute::Gameplay;shaft.scriptedGameplay=true;
   require(shaftAction(shaft,0x0bb0d6c2,"x_xb")&&!shaftAction(shaft,0x0bb0d6c2,"y_xb"),"logged shaft prompt");
   MotionMapper vent;
   auto ventPress=[&](bool down,WORD cue){input.hands[0].lower=down;return vent.update(input,InputRoute::Gameplay,options,input.tick,false,false,false,true,true,testActor.actor,false,cue).pad.wButtons;};
   ventPress(false,0);
   for(int press=0;press<2;++press){require(ventPress(true,XINPUT_GAMEPAD_X)==XINPUT_GAMEPAD_X,"script receives isolated X");require(!ventPress(false,XINPUT_GAMEPAD_X),"script sees release");}
   require(ventPress(true,0)==XINPUT_GAMEPAD_Y,"regular interaction restored");input.hands[0].lower=false;
   MotionMapper qte;
   auto press=[&](bool down,WORD cue){
    input.hands[0].lower=down;
    return qte.update(input,InputRoute::CinematicActions,options,input.tick,false,false,false,false,false,testActor.actor,false,cue);
   };
   press(false,0);
   require(press(true,XINPUT_GAMEPAD_X).pad.wButtons==XINPUT_GAMEPAD_X,"single melee QTE gets only native X");
   require(press(true,XINPUT_GAMEPAD_Y).pad.wButtons==XINPUT_GAMEPAD_X&&
           press(true,0).pad.wButtons==XINPUT_GAMEPAD_X,"held melee survives a changing or disappearing cue");
   require(!press(false,0).pad.wButtons,"releasing melee clears native input");
   require(press(true,XINPUT_GAMEPAD_Y).pad.wButtons==XINPUT_GAMEPAD_Y&&
           press(true,XINPUT_GAMEPAD_X).pad.wButtons==XINPUT_GAMEPAD_Y,"escape QTE gets only native Y until release");
   require(!press(false,0).pad.wButtons,"releasing interact clears native input");
   for(auto route:{InputRoute::Combat,InputRoute::CinematicActions}){
    auto poll=[&]{return buttons.update(input,route,options,input.tick);};
    input.hands[0].lower=false;poll();input.hands[0].lower=true;
    for(unsigned n=0;n<40;++n){
     input.tick+=10;auto m=poll();
     require(!m.meleeArmed&&m.contextInteract&&(m.pad.wButtons&XINPUT_GAMEPAD_X),"held face supplies a continuous native strike without grips, velocity or gesture policy");
    }
    input.hands[0].lower=false;require(!(poll().pad.wButtons&XINPUT_GAMEPAD_X),"release reaches native melee action");
    input.hands[0].lower=true;require(poll().pad.wButtons&XINPUT_GAMEPAD_X,"fresh repeat reaches native melee action");
   }
   for(auto route:{InputRoute::Gameplay,InputRoute::Vehicle,InputRoute::Boat,InputRoute::Document,InputRoute::JournalPages,InputRoute::DocumentText,InputRoute::RetroGame,InputRoute::Puzzle}){
    input.hands[0].lower=false;buttons.update(input,route,options,input.tick);
    input.hands[0].lower=true;const auto m=buttons.update(input,route,options,input.tick);
    require(m.contextInteract&&!(m.pad.wButtons&XINPUT_GAMEPAD_X),"special routes retain their separate lower/upper actions");
   }
   input.hands[0].lower=false;buttons.update(input,InputRoute::Combat,options,input.tick,false,false,false,true,true);
   input.hands[0].lower=true;
   auto contact=buttons.update(input,InputRoute::Combat,options,input.tick,false,false,false,true,true);
   require(contact.contextInteract&&!(contact.pad.wButtons&XINPUT_GAMEPAD_X),"authored hand contact stays interactive");
   require(!(buttons.update(input,InputRoute::Combat,options,input.tick).pad.wButtons&XINPUT_GAMEPAD_X),"held contact cannot start melee when hand is freed");
   require(!physicalMeleeHintText(prompt,0,tick),"no gesture hint until native prompt arrives");
   const auto text=physicalMeleeHintText(prompt,request,tick+1);
   require(text&&std::string_view(text)==(profile==hands::Profile::Index?"Left A or both grips + swing":"Left X or both grips + swing"),"prompt describes button and gesture");
   require(!physicalMeleeHintText(prompt,request,tick+8000)&&!physicalMeleeHintText(unpackControllerPromptContext(word,tick+251),request,tick+251),"expired prompt and stale input cleared");
   ++prompt.meleeHintEpoch;require(!physicalMeleeHintText(prompt,request,tick+1),"old event cannot survive actor or session change");
   prompt.physicalMeleeHint=false;require(remapControllerPrompt("key_f",prompt,out,0xd338e42f)&&std::string_view(out.data())==button,"button hint is independent of gesture hint");
   prompt.physicalMeleeHint=true;prompt.route=InputRoute::CinematicActions;
   require(!physicalMeleeSymbol(prompt,0xd338e42f,"x_xb"),"cinematic QTE retains its button");
   prompt.route=InputRoute::Combat;prompt.profiles[1]=hands::Profile::Unknown;
   require(!physicalMeleeSymbol(prompt,0xd338e42f,"x_xb"),"unknown controllers keep original prompt");
  }
  puts("Melee button and gesture hints, held QTE actions, context transitions and four controller profiles passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--piton")){
  NativePlayerSample p;p.player=0x2000;p.handle=0x3000;p.generation=7;p.rootValid=true;
  for(auto state:{".?AVJump@Player@@",".?AVFall@Player@@",".?AVFallingGrab@Player@@",".?AVEdge@Player@@",".?AVMove@Player@@",".?AVGunMove@Player@@",".?AVWallRope@Player@@"}){
   strcpy_s(p.state,state);p.body=classifyNativeBody(state);
   require(pitonTraversal(p)==(airborneCameraState(state)||p.body==BodyContext::Climbing),"pick limited to jump/fall or climb");
  }
  constexpr uintptr_t base=0x10000000,controller=0x5000;
  std::unordered_map<uintptr_t,uint64_t> mem{{p.handle+8,p.player},{p.player+0xbc,7},{p.player+0x1d60,controller},{controller,base+0x28e6d70},{controller+8,p.player},{controller+0x10,1},{controller+0x14,0}};
  auto owned=[&]{return readPickContext(p,PickPhase::Traversal,base,[&](uintptr_t a,auto& out){auto it=mem.find(a);if(it==mem.end())return false;out=static_cast<std::remove_reference_t<decltype(out)>>(it->second);return true;}).phase==PickPhase::Traversal;};
  require(owned(),"owned pick");mem[controller+0x10]=0;require(!owned(),"empty piton controller");mem[controller+0x10]=1;
  mem[controller+8]=0;require(!owned(),"other player's pick");mem[controller+8]=p.player;
  ++p.generation;require(!owned(),"recycled player");--p.generation;
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   auto s=neutral(profile);MotionMappingOptions options;MotionMapper mapper;PitonGrip pick;
   s.headTracked=true;s.head.orientation.w=1;s.head.position.y=1.65f;
   s.hands[0].grip.position={-.25f,1.5f,.1f};
   ShoulderGrabs shoulders;bool ammoPickup{};
   const auto actor=playerIdentity(p);uint64_t now=100;
   PickContext traversal{PickPhase::Traversal,0},takeoff{PickPhase::Takeoff,0};
   PickContext active=traversal;
   auto step=[&](bool eligible,float press,InputRoute route){
    s.tick=++now;s.hands[0].squeeze=profile==hands::Profile::Index?0.f:press;s.hands[0].squeezeForce=press;
    auto controls=s;
    pick.update(controls,options,actor,true,eligible?active:PickContext{},now);
    auto mapped=mapper.update(controls,route,options,now,!eligible,false,false,false,false,actor);
    mapped.pad.wButtons|=pick.padButton(now);
    ammoPickup=shoulders.update(controls,mapped,{actor,0},route==InputRoute::Combat,now,true).pressed&1;
    return mapped;
   };
   step(true,0,InputRoute::Gameplay);s.hands[0].stick.y=1;s.hands[1].upper=true;
   auto mapped=step(true,1,InputRoute::Gameplay);
   require(mapped.pad.sThumbLY==32767&&mapped.pad.wButtons==(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_X)&&!mapped.grips[0],
    "jump and pick reach the pad together while moving, without reload or rope");
   require(pick.requestsPlacement(s,actor,now,traversal),"native traversal receives grip press");
   for(unsigned frame=0;frame<65;++frame){
    now+=15;mapped=step(true,1,InputRoute::Gameplay);
    require((mapped.pad.wButtons&XINPUT_GAMEPAD_X)!=0,"native X stays down from jump through fall until wall contact");
    require(pick.requestsPlacement(s,actor,now,traversal),"held grip remains available throughout approach to wall");
   }
   require(!pick.requestsPlacement(s,actor,now,{PickPhase::Traversal,1}),"native placement consumes this squeeze");
   mapped=step(true,1,InputRoute::Gameplay);
   require(!(mapped.pad.wButtons&XINPUT_GAMEPAD_X),"release native X after placement without releasing jump");
   require(!pick.requestsPlacement(s,actor,now,traversal),"removing a planted pick cannot replay the squeeze");
   s.hands[1].upper=false;
   mapped=step(false,1,InputRoute::Combat);
   require(!ammoPickup&&!mapped.grips[0]&&!pick.pending(now)&&!(mapped.pad.wButtons&XINPUT_GAMEPAD_X),"held pick cannot retrieve ammo or send X on landing or weapon draw");
   mapped=step(false,1,InputRoute::Combat);
   require(!ammoPickup&&!mapped.grips[0],"holding pick at left shoulder cannot acquire ammo later");
   step(false,0,InputRoute::Combat);mapped=step(false,1,InputRoute::Combat);
   require(mapped.grips[0]&&ammoPickup&&!pick.pending(now),"fresh left shoulder grip returns to manual reload");
   step(true,1,InputRoute::Gameplay);require(!pick.pending(now),"held firearm grip cannot set pick on takeoff");
   step(true,0,InputRoute::Gameplay);step(true,1,InputRoute::Gameplay);
   require(!pick.requestsPlacement(s,{actor.handle,actor.generation+1},now,traversal)&&!pick.requestsPlacement(s,actor,now+101,traversal),"foreign or stale press ignored");
   s.focused=false;step(true,1,InputRoute::Gameplay);s.focused=true;
   step(true,1,InputRoute::Gameplay);require(!pick.pending(now),"focus recovery requires a fresh squeeze");
   step(true,0,InputRoute::Gameplay);s.hands[1].squeeze=s.hands[1].squeezeForce=1;
   mapped=step(true,0,InputRoute::Gameplay);
   require(mapped.grips[1]&&!pick.pending(now),"right grip stays available and never requests the pick");
   s.hands[1].tracked=false;step(true,1,InputRoute::Gameplay);
   require(pick.requestsPlacement(s,actor,now,traversal),"pick tracks the left hand independently");
   s.hands[0].tracked=false;
   require(!pick.requestsPlacement(s,actor,now,traversal),"lost left tracking cancels native delivery");
   s.hands[0].tracked=true;active=takeoff;step(true,0,InputRoute::Gameplay);
   s.hands[1].tracked=true;s.hands[1].upper=true;
   mapped=step(true,1,InputRoute::Gameplay);
   require(!(mapped.pad.wButtons&XINPUT_GAMEPAD_X)&&!mapped.grips[0],"simultaneous B and grip reserved on ground, no early X");
   require(!pick.requestsPlacement(s,actor,now,takeoff),"preparing a jump does not place a pick on the ground");
   now+=75;active=traversal;mapped=step(true,1,InputRoute::Combat);
   require((mapped.pad.wButtons&XINPUT_GAMEPAD_X)!=0,"first traversal poll emits native X across route change");
   require(pick.requestsPlacement(s,actor,now,traversal),"left grip just before native takeoff survives the transition");
   auto released=s;released.hands[0].squeeze=released.hands[0].squeezeForce=0;
   require(!pick.requestsPlacement(released,actor,now,traversal),"new XR release precedes next gamepad poll");
   mapped=step(true,0,InputRoute::Combat);
   require(!pick.pending(now)&&!(mapped.pad.wButtons&XINPUT_GAMEPAD_X),"release cancels before wall contact");
   active=takeoff;step(true,1,InputRoute::Gameplay);now+=300;
   active=traversal;step(true,1,InputRoute::Gameplay);
   require(!pick.pending(now),"old ground grip cannot become a new pick press");
   step(true,0,InputRoute::Gameplay);step(true,1,InputRoute::Gameplay);
   active={PickPhase::Traversal,1};mapped=step(true,1,InputRoute::Gameplay);
   require(!(mapped.pad.wButtons&XINPUT_GAMEPAD_X)&&!mapped.grips[0],"native placement observed from pad path ends X and still reserves grip");
   active=traversal;mapped=step(true,1,InputRoute::Gameplay);
   require(!(mapped.pad.wButtons&XINPUT_GAMEPAD_X),"recovering the pick cannot replay the held button");
  }
  puts("Piton: jump + left grip, held native pad X through wall approach, placement, release and shoulder reload handoff passed (Touch/Plus/Pro and Index).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--fire-handoff")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);NativeObjectIdentity actor{123,7};
   auto route=InputRoute::Combat;uint64_t now=100;bool firearm=true;
   auto step=[&]{s.tick=now+=16;return mapper.update(s,route,options,now,firearm,false,false,false,false,actor);};
   step();s.hands[1].squeeze=s.hands[1].squeezeForce=1;step();
   route=InputRoute::Gameplay;step();route=InputRoute::Combat;step();
   s.hands[1].trigger=1;auto out=step();
   require(out.pad.bRightTrigger==255,"fresh trigger fires after traversal without releasing weapon grip");
   require(!out.handsReady[1]&&!(out.pad.wButtons&XINPUT_GAMEPAD_Y),"firing does not rearm held grip/reload alias");
   for(auto transition:{InputRoute::Gameplay,InputRoute::CinematicActions,InputRoute::Cinema,InputRoute::Vehicle,InputRoute::Puzzle}){
    route=transition;step();route=InputRoute::Combat;
    require(!step().pad.bRightTrigger,"preheld trigger cannot auto-fire on return");
    s.hands[1].trigger=0;step();s.hands[1].trigger=.7f;
    require(step().pad.bRightTrigger==BYTE(.7f*255),"new analog trigger works independently of retained grip after action/menu");
   }
   for(unsigned loss=0;loss<6;++loss){
    if(loss==0){s.focused=false;require(!step().pad.bRightTrigger,"focus loss cancels fire");s.focused=true;}
    if(loss==1){s.hands[1].tracked=false;require(!step().pad.bRightTrigger,"right tracking loss cancels fire");s.hands[1].tracked=true;}
    if(loss==2)++s.session;
    if(loss==3)++s.bindingsEpoch;
    if(loss==4)++actor.generation;
    if(loss==5){s.hands[1].trigger=NAN;require(!step().pad.bRightTrigger,"invalid trigger cancels fire");s.hands[1].trigger=.7f;}
    require(!step().pad.bRightTrigger,"loss requires trigger release before firing");
    s.hands[1].trigger=0;step();s.hands[1].trigger=.7f;require(step().pad.bRightTrigger,"fresh trigger recovers while grip stays held");
   }
   firearm=false;step();firearm=true;require(!step().pad.bRightTrigger,"drawing weapon with preheld RT cannot shoot automatically");
   s.hands[1].trigger=0;step();s.hands[0].tracked=false;s.hands[1].trigger=1;
   require(step().pad.bRightTrigger==255,"one-handed fire independent of left tracking");
  }
  puts("Fire handoff: four profiles, held-grip traversal/action/draw recovery, analog trigger, independent grip gating and loss/release guards passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--weapon-rope")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;WeaponRopeInput guard;
   auto s=neutral(profile);NativeObjectIdentity actor{123,7};uint64_t now=100;bool held=true,enabled=true;
   auto step=[&]{s.tick=now+=16;auto m=mapper.update(s,InputRoute::Combat,options,now,held,false,false,false,false,actor);
    const bool blocked=guard.update(enabled,held,actor,s,options,now);WeaponRopeInput::filter(m.pad,blocked);return m;};
   auto grip=[&](bool on){s.hands[1].squeeze=s.hands[1].squeezeForce=on?1.f:0.f;};
   step();s.hands[0].trigger=1;require(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER,"grip released: equipped firearm retains intentional rope");
   grip(true);auto m=step();require(!(m.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"right grip immediately stops active rope input");
   s.hands[1].trigger=1;s.hands[0].lower=true;m=step();
   require(m.pad.bRightTrigger==255&&(m.pad.wButtons&XINPUT_GAMEPAD_Y)&&s.hands[0].trigger==1,"firing, deliberate interaction and raw rack trigger retained");
   grip(false);require(!(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"grip release cannot replay held missed-rack trigger");
   held=false;require(!(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"holster cannot replay consumed trigger");
   s.hands[0].trigger=0;step();s.hands[0].trigger=1;require(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER,"fresh trigger restores deliberate rope");
   grip(true);require(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER,"empty hands with right grip can deploy rope");
   held=true;require(!(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"weapon pickup with preheld grip blocks rope without mapper neutral gate");
   s.hands[1].tracked=false;require(!(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"lost right tracking cannot replay consumed left trigger");
   s.hands[0].tracked=false;require(guard.update(true,true,actor,s,options,now),"lost left tracking is not a release");
   s.hands[0].tracked=s.hands[1].tracked=true;s.hands[0].trigger=0;grip(false);step();s.hands[0].trigger=1;
   require(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER,"tracked neutral releases tail");
   grip(true);step();s.focused=false;require(!guard.update(true,true,actor,s,options,now),"focus loss resets guard");s.focused=true;
   require(!guard.update(true,true,actor,s,options,now+101),"stale sample cannot reserve rope");
   s.tick=now;require(!guard.update(false,true,actor,s,options,now),"attached rope, Cinema and non-gameplay exclusion");
   XINPUT_GAMEPAD pad{};pad.wButtons=XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B|XINPUT_GAMEPAD_RIGHT_SHOULDER;pad.bLeftTrigger=123;pad.bRightTrigger=234;
   WeaponRopeInput::filter(pad,true);require(pad.wButtons==(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B|XINPUT_GAMEPAD_RIGHT_SHOULDER)&&pad.bLeftTrigger==123&&pad.bRightTrigger==234,"only deployment LB removed after physical/VR merge");
   // New identities must not inherit a consumed trigger from the old player.
   guard.update(true,true,actor,s,options,now);++actor.generation;grip(false);
   require(!guard.update(true,false,actor,s,options,now),"new owner does not inherit old suppression");
  }
  puts("Weapon rope guard: four controller profiles, missed rack, release tail, weapon/tracking/owner/focus boundaries and isolated LB filtering passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--context-cancel")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);auto route=InputRoute::Combat;NativeObjectIdentity owner{123,7};
   auto step=[&]{return mapper.update(s,route,options,100,false,false,false,false,false,owner);};
   step();for(auto& h:s.hands){h.squeeze=h.squeezeForce=1;h.trigger=.8f;}step();
   route=InputRoute::Gameplay;step();s.hands[1].lower=true;
   auto m=step();require((m.pad.wButtons&XINPUT_GAMEPAD_B)&&!m.handsReady[1],"fresh drop A works after traversal handoff despite held grip/trigger");
   for(unsigned i=0;i<300;++i)require(step().pad.wButtons&XINPUT_GAMEPAD_B,"native held-drop duration is preserved");
   s.hands[1].lower=false;require(!(step().pad.wButtons&XINPUT_GAMEPAD_B),"release immediately ends cancel/drop");
   ControllerPromptContext c{route,{profile,profile},true};
   require(controllerPromptToken("b_xb",c)=="a_xb","winch/drop prompt matches physical right A");
   s.hands[1].lower=true;step();route=InputRoute::Combat;
   require(!(step().pad.wButtons&XINPUT_GAMEPAD_B),"preheld A cannot fire across a route change");
   for(unsigned loss=0;loss<7;++loss){
    s.hands[1].lower=false;step();s.hands[1].lower=true;require(step().pad.wButtons&XINPUT_GAMEPAD_B,"fresh cancel ready before boundary");
    if(loss==0){s.focused=false;require(!(step().pad.wButtons&XINPUT_GAMEPAD_B),"focus loss releases cancel");s.focused=true;}
    if(loss==1){s.hands[1].tracked=false;require(!(step().pad.wButtons&XINPUT_GAMEPAD_B),"tracking loss releases cancel");s.hands[1].tracked=true;}
    if(loss==2)++s.session;
    if(loss==3)++s.bindingsEpoch;
    if(loss==4)++owner.generation;
    if(loss==5){s.hands[1].trigger=std::numeric_limits<float>::quiet_NaN();require(!(step().pad.wButtons&XINPUT_GAMEPAD_B),"invalid input releases cancel");s.hands[1].trigger=.8f;}
    if(loss==6){require(!(mapper.update(s,route,options,201,false,false,false,false,false,owner).pad.wButtons&XINPUT_GAMEPAD_B),"stale sample releases cancel");}
    require(!(step().pad.wButtons&XINPUT_GAMEPAD_B),"lost input cannot replay preheld drop");
   }
   route=InputRoute::Cinema;require(!(step().pad.wButtons&(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B)),"held gameplay cancel cannot confirm a menu");
   s=neutral(profile);step();s.hands[1].lower=true;
   require((step().pad.wButtons&(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B))==XINPUT_GAMEPAD_A,"menu A remains confirm");
   s.hands[1].lower=false;s.hands[1].upper=true;
   require((step().pad.wButtons&(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B))==XINPUT_GAMEPAD_B,"menu B remains back");
  }
  puts("Context cancel: fresh right A with held grips/triggers, native hold/release, prompts and route/tracking/owner safety passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--journal-pages")){
  for(unsigned phase=0;phase<40;++phase){
   require(journalPageInput(true,false,false,phase)==(phase==7||phase==8||phase==9),"only native journal page/turn phases accept LX");
   require(!journalPageInput(false,false,false,phase)&&!journalPageInput(true,true,false,phase)&&!journalPageInput(true,false,true,phase),"note, text and scripted transitions never acquire page input");
  }
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);uint64_t now=100;
   auto route=InputRoute::JournalPages;NativeObjectIdentity owner{1,2};
   auto step=[&]{s.tick=now+=16;return mapper.update(s,route,options,now,false,false,false,false,false,owner);};
   route=InputRoute::Phone;s.hands[0].stick.y=1;
   require(!step().pad.sThumbLY,"held movement requires centering on phone entry");
   s.hands[0].stick={};step();
   s.hands[0].stick={1,.4f};s.hands[1].stick={-.4f,1};
   s.hands[0].upper=true;s.hands[1].lower=true;
   const auto phone=step();
   require(phone.pad.sThumbLX>0&&phone.pad.sThumbLY>0&&phone.pad.sThumbRX<0&&phone.pad.sThumbRY>0,
    "phone retains native two-axis selection and browsing");
   require((phone.pad.wButtons&XINPUT_GAMEPAD_X)&&(phone.pad.wButtons&XINPUT_GAMEPAD_B)&&
    !phone.nextWeapon&&!phone.meleeArmed&&!phone.focusDown&&!phone.dpadLayer,"phone keeps journal faces and excludes gameplay actions");
   route=InputRoute::JournalPages;s=neutral(profile);
   s.hands[0].stick.x=1;require(!step().pad.sThumbLX,"held walking stick cannot turn page on journal entry");
   s.hands[0].stick={};step();
   for(float x:{-1.f,1.f}){
    s.hands[0].stick={x,.4f};s.hands[1].stick={.8f,1};auto m=step();
    require(m.pad.sThumbLX*x>30000&&!m.pad.sThumbLY&&m.pad.sThumbRX>0,"left/right page axis keeps native sign; no vertical motor input; right stick still turns view");
    require(!m.nextWeapon&&!m.focusDown&&!m.dpadLayer&&!m.meleeArmed&&!m.ropeTrigger,"journal has no gameplay aliases");
    const SHORT raw=m.pad.sThumbLX;auto merged=m.pad;merged.sThumbLX=123;merged.sThumbLY=456;
    finishDocumentAxes(merged,route,raw,0,m.pad.sThumbRX);
    require(merged.sThumbLX==raw&&!merged.sThumbLY&&merged.sThumbRX==m.pad.sThumbRX&&!merged.sThumbRY,"final document gate restores raw page axis after VR remapping; no orbit or movement axes");
   }
   s.hands[0].stick={0,1};require(!step().pad.sThumbLX&&!step().pad.sThumbLY,"vertical stick cannot turn pages or walk");
   s.hands[0].stick={1,0};s.hands[0].upper=true;s.hands[1].lower=true;
   for(auto& h:s.hands){h.squeeze=1;h.squeezeForce=.3f;}
   auto m=step();require(m.pad.sThumbLX>0&&(m.pad.wButtons&XINPUT_GAMEPAD_X)&&(m.pad.wButtons&XINPUT_GAMEPAD_B)&&!m.meleeArmed,"grips do not block pages, read or close; no gesture melee");
   ControllerPromptContext ctx{route,{profile,profile},true};
   const auto decoded=unpackControllerPromptContext(packControllerPromptContext(ctx,100),100);
   require(decoded.active&&decoded.route==route&&decoded.profiles==ctx.profiles,"journal route pack preserves controller profile");
   require(controllerPromptToken("x_xb",ctx)==(profile==hands::Profile::Index?"b_xb":"y_xb")&&controllerPromptToken("b_xb",ctx)=="a_xb","journal read/back prompts match physical buttons");
   require(controllerPromptToken("L_LEFTRIGHT",ctx)=="L_LEFTRIGHT","native page prompt already shows left stick");
   route=InputRoute::Document;m=step();require(!m.pad.sThumbLX&&!m.pad.sThumbLY,"inspected item never inherits page axis");
   s=neutral(profile);step();s.hands[0].stick.x=1;require(!step().pad.sThumbLX,"inspected note/entry cannot spin with left stick");
   for(SHORT x:{SHORT(-24000),SHORT(24000)}){auto pad=m.pad;finishDocumentAxes(pad,route,0,0,x,8000);require(pad.sThumbLX==x&&pad.sThumbLY==8000&&!pad.sThumbRX&&!pad.sThumbRY,"journal pointing uses native left axes");}
   route=InputRoute::DocumentText;step();s=neutral(profile);step();s.hands[0].stick.x=1;s.hands[1].stick={.5f,-.9f};m=step();
   auto merged=m.pad;finishDocumentAxes(merged,route,12345,m.pad.sThumbLY);
   require(merged.sThumbLY<0&&!merged.sThumbLX&&!merged.sThumbRX&&!merged.sThumbRY,"text keeps right-stick scrolling without pages");
   route=InputRoute::JournalPages;require(!step().pad.sThumbLX,"held inspection axis cannot turn a page on returning");
   s=neutral(profile);step();s.hands[0].stick.x=1;require(step().pad.sThumbLX>0,"pages resume after neutral");
   s.focused=false;require(!step().pad.sThumbLX,"focus loss releases page input");s.focused=true;require(!step().pad.sThumbLX,"focus return needs neutral");
   for(unsigned loss=0;loss<5;++loss){
    s=neutral(profile);step();s.hands[0].stick.x=1;require(step().pad.sThumbLX>0,"ready for loss boundary");
    if(loss==0){s.hands[0].tracked=false;require(!step().pad.sThumbLX,"tracking loss releases page input");s.hands[0].tracked=true;}
    if(loss==1)++s.session;
    if(loss==2)++s.bindingsEpoch;
    if(loss==3)++owner.generation;
    if(loss==4){s.hands[0].stick.x=std::numeric_limits<float>::quiet_NaN();require(!step().pad.sThumbLX,"invalid stick clears page input");s.hands[0].stick.x=1;}
    require(!step().pad.sThumbLX,"lifetime/tracking changes cannot inherit held page input");
   }
   s=neutral(profile);step();s.hands[0].stick.x=1;step();route=InputRoute::Combat;m=step();
   require(!m.pad.sThumbLX&&!m.nextWeapon,"closing journal does not start walking from held page stick");
   s=neutral(profile);step();s.hands[0].stick.x=1;require(step().pad.sThumbLX>0,"ordinary movement returns after neutral");
   route=InputRoute::JournalPages;step();s=neutral(profile);step();s.hands[0].stick.x=1;step();route=InputRoute::Cinema;
   require(!step().pad.wButtons,"held page input cannot navigate pause/loading menu");
  }
  puts("Journal pages: native phase guards, Touch/Plus/Pro/Index axes, final merge, inspection/text, prompts and input lifetime boundaries passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--grenade")){
  using namespace thief;GrenadeButton gate;NativeInputIdentity id{{123,7},1};
  uint64_t now=100,session=1,epoch=1;bool eligible=true,ready=true;
  auto step=[&](bool left,bool right){now+=20;return gate.update(id,session,epoch,eligible,ready,left,right,now);};
  require(!step(false,true).down,"loaded held click cannot throw");step(false,false);
  require(step(false,true).down,"press begins real native aim");
  for(int n=0;n<500;++n){auto r=step(false,true);require(r.down&&!r.released&&!r.cancel,"hold remains stable for ten seconds");}
  auto r=step(false,false);require(r.released&&!r.down&&!r.cancel,"release triggers exactly one native release");
  require(!step(false,false).released,"no release repeats");
  step(false,true);r=step(true,true);require(r.cancel&&!r.down&&!r.released&&r.cancelOwner==id.actor,"recenter cancels owned grenade instead of releasing");
  require(!step(false,true).down&&!step(true,false).released,"staggered chord release stays blocked");
  step(false,false);require(step(false,true).down,"new aim after full chord release");
  ready=false;r=step(false,true);require(r.cancel&&!r.released&&!r.down,"lost tracking cancels");
  ready=true;require(!step(false,true).down,"held recovery cannot rearm");step(false,false);
  for(unsigned cause=0;cause<6;++cause){
   require(step(false,true).down,"fresh press after previous cancellation");
   if(cause==0)++id.actor.generation;if(cause==1)++id.recenter;if(cause==2)++session;
   if(cause==3)++epoch;if(cause==4)eligible=false;if(cause==5)now+=300;
   r=step(false,true);require(r.cancel&&!r.down&&!r.released,"identity/recenter/session/bindings/menu/input gap cancels held aim");
   eligible=true;require(!step(false,true).down,"cancelled hold cannot replay");step(false,false);
  }
  puts("Grenade: held native aim/release, 500-frame hold, no repeated throw, chord order, tracking, lifetime, recenter, XR session, bindings and menu cancellation passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--puzzle")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);auto route=InputRoute::Puzzle;
   auto step=[&]{return mapper.update(s,route,options,100,false,false,false,false,false,{1,2});};
   step();s.hands[0].stick={-.7f,.4f};s.hands[1].stick={.6f,.8f};
   s.hands[0].squeeze=s.hands[1].squeeze=s.hands[0].squeezeForce=s.hands[1].squeezeForce=1;
   s.hands[0].trigger=.7f;s.hands[1].trigger=.9f;auto m=step();
   require(m.pad.sThumbLX<0&&m.pad.sThumbLY>0&&m.pad.sThumbRX>0&&m.pad.sThumbRY>0,"both analog sticks drive native puzzle axes");
   require(m.pad.bLeftTrigger>170&&m.pad.bRightTrigger>220,"both grips do not consume puzzle triggers");
   require(!m.nextWeapon&&!m.meleeArmed&&!m.ropeTrigger&&!m.focusDown&&!m.dpadLayer,"no gameplay gestures or stick aliases in puzzle");
   require((m.pad.wButtons&(XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_RIGHT_SHOULDER))==(XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_RIGHT_SHOULDER),"native shoulders stay available");
   s.hands[0].upper=true;s.hands[0].lower=true;s.hands[1].upper=true;s.hands[1].lower=true;m=step();
   require((m.pad.wButtons&0xf000)==0xf000&&m.pad.sThumbRX>0,"all four face actions work with grips; Y does not steal right stick");
   s.hands[0].click=s.hands[1].click=true;m=step();
   require((m.pad.wButtons&(XINPUT_GAMEPAD_LEFT_THUMB|XINPUT_GAMEPAD_RIGHT_THUMB))==(XINPUT_GAMEPAD_LEFT_THUMB|XINPUT_GAMEPAD_RIGHT_THUMB),"native stick clicks work without journal/grenade");
   ControllerPromptContext ctx{InputRoute::Puzzle,{profile,profile},true};
   require(controllerPromptToken("x_xb",ctx)==(profile==hands::Profile::Index?"b_xb":"y_xb"),"native X displays correct left upper");
   require(controllerPromptToken("b_xb",ctx)=="a_xb"&&controllerPromptToken("ls_push",ctx)=="ls_push","puzzle cancel and native stick prompts");
   require(unpackControllerPromptContext(packControllerPromptContext(ctx,100),100).route==InputRoute::Puzzle,"new route does not overlap profile fields");
   route=InputRoute::Cinema;m=step();require(!m.pad.wButtons&&!m.pad.sThumbLX,"held puzzle buttons cannot activate pause menu");
   s=neutral(profile);step();s.hands[1].lower=true;require(step().pad.wButtons&XINPUT_GAMEPAD_A,"pause confirm remains A");
   route=InputRoute::Puzzle;require(!step().pad.wButtons,"held menu confirm cannot leave puzzle");s=neutral(profile);step();
   s.hands[1].stick={0,-1};m=step();require(m.pad.sThumbRY<0&&!m.focusDown,"right down stays puzzle axis");
   route=InputRoute::Combat;m=step();require(!m.pad.sThumbRY&&!m.focusDown,"held puzzle axis cannot leak into focus action");
   s=neutral(profile);step();s.hands[1].stick.y=1;require(step().nextWeapon,"gameplay weapon selection returns after neutral");
   route=InputRoute::Puzzle;m=step();require(!m.nextWeapon&&!m.pad.sThumbRY,"weapon-selection axis requires release on puzzle entry");
   s=neutral(profile);step();s.hands[1].stick.y=1;require(step().pad.sThumbRY>0,"weapon latch cannot eat puzzle axis");
   s.focused=false;m=step();require(!m.valid&&!m.pad.sThumbRY,"tracking loss releases puzzle controls");
  }
  puts("Puzzle input: Touch/Index native axes/triggers/grips/clicks, face prompts, menu/gameplay transitions and no weapon/rope/melee aliases passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--manual-reload-shoulder")){
  for(bool manual:{false,true}){
   ShoulderGrabs shoulders;auto s=neutral(hands::Profile::Touch);s.headTracked=true;s.head.orientation.w=1;s.head.position.y=1.65f;
   s.hands[0].grip.position={-.25f,1.5f,.1f};MappedMotion m;m.handsReady={true,true};m.grips[1]=true;
   NativeInputIdentity id{{1,2},3};shoulders.update(s,m,id,true,100,manual);m.grips[0]=true;
   auto r=shoulders.update(s,m,id,true,100,manual);require(bool(r.pressed&1)==manual,"manual ammo pickup allows right grip held, legacy melee reservation unchanged");
   require(!shoulders.update(s,m,id,true,100,manual).pressed,"held shoulder grip cannot repeatedly retrieve ammunition");
   m.grips[0]=false;shoulders.update(s,m,id,true,100,manual);m.grips[0]=true;s.hands[1].trigger=1;
   require(!shoulders.update(s,m,id,true,100,manual).pressed,"fire takes priority over shoulder retrieval");
  }
  puts("Manual reload shoulder recognition and firing priority passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--shoulder-holster")){
  const NativeObjectIdentity pistol{0x1000,17},rifle{0x2000,23};
  require(shoulderWeaponAction({})==ShoulderWeaponAction::None,"unknown attachment must not mean empty hands");
  require(shoulderWeaponAction({true,0,1,{},false})==ShoulderWeaponAction::Draw,"native inactive state draws from shoulder");
  for(unsigned mode:{1u,5u,6u,7u})require(shoulderWeaponAction({true,mode,1,pistol,true})==ShoulderWeaponAction::None,"draw/holster/hand-switch cannot reverse through another shoulder press");
  for(auto gun:{pistol,rifle})for(unsigned mode:{2u,3u,4u}){
   WeaponStartupSample loadout{true,mode,1,gun,true};
   require(shoulderWeaponAction(loadout)==ShoulderWeaponAction::Holster,"held weapon requests holster, including aim/reload");
   WeaponChoiceDelivery request;request.holsterWeapon=gun;
   // Holster is native slot=-1, not a pistol/rifle swap. No inventory-slot
   // allowlist is needed, including native special slots and missing indices.
   for(int current:{-1,0,1,11})require(request.step(1000,1000,-1,current,loadout)==WeaponChoiceStep::Dispatch,"any owned held firearm uses native holster action");
   request.lastAttempt=1000;
   require(request.step(1000,1099,-1,0,loadout)==WeaponChoiceStep::Wait,"rejected native holster uses bounded retries");
   require(request.step(1000,1100,-1,0,loadout)==WeaponChoiceStep::Dispatch,"temporary native restriction can clear");
   request.accepted=true;
   for(uint64_t t=1100;t<2500;t+=10)require(request.step(1000,t,-1,0,loadout)==WeaponChoiceStep::Wait,"accepted holster is not repeated during delayed state publication");
   loadout={true,5,1,{},false};
   require(request.step(1000,3000,-1,-1,loadout)==WeaponChoiceStep::Wait,"native transition with cleared attachment is not completion");
   loadout.mode=0;
   require(request.step(1000,3010,-1,-1,loadout)==WeaponChoiceStep::Complete,"native inactive state acknowledges holster without redrawing");
   loadout={true,2,1,gun,true};++loadout.weapon.generation;
   require(request.step(1000,1200,-1,0,loadout)==WeaponChoiceStep::Expired,"recycled weapon cannot inherit holster intent");
   loadout.weapon=gun==pistol?rifle:pistol;
   require(request.step(1000,1200,-1,1,loadout)==WeaponChoiceStep::Expired,"native pickup/swap cancels holster for the old weapon");
   loadout={true,2,1,gun,true};
   require(request.step(1000,6001,-1,0,loadout)==WeaponChoiceStep::Expired,"accepted but incomplete holster expires");
   request.accepted=false;
   require(request.step(1000,2501,-1,0,loadout)==WeaponChoiceStep::Expired,"unaccepted request cannot fire long after the gesture");
   require(request.step(1000,1200,0,0,loadout)==WeaponChoiceStep::Expired,"holster intent never dispatches an inventory draw");
   request.lastAttempt=0;loadout.attached=false;
   require(request.step(1000,1200,-1,0,loadout)==WeaponChoiceStep::Wait,"missing attachment cannot authorize holster");
   require(shoulderWeaponAction(loadout)==ShoulderWeaponAction::None,"missing attachment cannot request another draw");
  }
  WeaponChoiceDelivery draw;
  require(draw.step(1000,1000,0,-1,{true,0,1,{},false})==WeaponChoiceStep::Dispatch,"empty-hand draw unchanged");
  require(draw.step(1000,1000,1,0,{true,2,1,pistol,true})==WeaponChoiceStep::Dispatch,"stick-up weapon cycle unchanged");
  require(draw.step(1000,1000,-1,0,{true,2,1,pistol,true})==WeaponChoiceStep::Expired,"equip request cannot accidentally holster");
  puts("Shoulder holster: empty/held/transitional decisions, native slot=-1, weapon generation, delayed acceptance, retries, expiry and unchanged draw/cycle passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--crouch-weapon-choice")){
  const NativeObjectIdentity gun{0x1234,17};
  for(unsigned mode:{2u,4u}){
   WeaponStartupSample ready{true,mode,1,gun,true};
   require(repairWeaponHand(ready,0xe446a2ce),"actual left attachment repaired even when controller says right");
   require(!repairWeaponHand(ready,0x61a48e01),"correct right attachment does not restart native action");
   ready.side=0;require(repairWeaponHand(ready,0x61a48e01),"native side and right attachment reconciled together");
   require(!repairWeaponHand(ready,0x00ad047a)&&!repairWeaponHand(ready,0xba712574),"holsters and pickup contacts cannot be stolen as hand attachments");
   ready.attached=false;require(!repairWeaponHand(ready,0xe446a2ce),"detached inventory does not authorize hand repair");
  }
  for(unsigned mode:{0u,1u,3u,5u,6u,7u}){
   require(!repairWeaponHand({true,mode,0,gun,true},0xe446a2ce),"reload and native equip/holster transitions are not interrupted");
  }
  require(!repairWeaponHand({false,2,0,gun,true},0xe446a2ce),"unknown loadout cannot initiate native hand operation");
  // Reproduce R034: Crouch is already owned, pistol in inventory, native
  // slot=-1/mode0/empty active handle. No normal select query ever runs.
  for(int target:{0,1}){
   WeaponChoiceDelivery delivery;WeaponStartupSample loadout{true,0,1,{},false};
   unsigned nativeCalls{};const uint64_t queued=1000;
   for(uint64_t now=1000;now<2400;now+=10){
    const auto step=delivery.step(queued,now,target,-1,loadout);
    if(step==WeaponChoiceStep::Dispatch){++nativeCalls;delivery.lastAttempt=now;delivery.accepted=true;}
   }
   require(nativeCalls==1,"crouch update draws without native input query, exactly once despite delayed Draw publication");
   loadout.mode=1;require(delivery.step(queued,2500,target,target,loadout)==WeaponChoiceStep::Wait,"accepted native draw can take longer than original input window");
   loadout={true,2,1,gun,false};require(delivery.step(queued,3000,target,target,loadout)==WeaponChoiceStep::Wait,"slot/mode alone cannot acknowledge missing attachment");
   loadout.attached=true;require(delivery.step(queued,3010,target,target,loadout)==WeaponChoiceStep::Complete,"acknowledge only completed native attachment");
   delivery={};require(delivery.step(4000,4000,1-target,target,loadout)==WeaponChoiceStep::Dispatch,"pistol and rifle can switch directly while remaining crouched");
   loadout.mode=3;require(delivery.step(4000,4000,1-target,target,loadout)==WeaponChoiceStep::Dispatch,"native method retains authority over switching during reload");
  }
  WeaponChoiceDelivery denied;WeaponStartupSample unarmed{true,0,1,{},false};
  require(denied.step(1000,1000,0,-1,unarmed)==WeaponChoiceStep::Dispatch,"initial request is not dependent on active firearm or support grip");
  denied.lastAttempt=1000;
  require(denied.step(1000,1050,0,-1,unarmed)==WeaponChoiceStep::Wait,"native rejection is retried at bounded cadence");
  require(denied.step(1000,1100,0,-1,unarmed)==WeaponChoiceStep::Dispatch,"temporary native rejection does not discard deliberate input");
  require(denied.step(1000,2501,0,-1,unarmed)==WeaponChoiceStep::Expired,"unaccepted request cannot fire long after intended input");
  denied.accepted=true;require(denied.step(1000,6001,0,-1,unarmed)==WeaponChoiceStep::Expired,"accepted but unfinished operation has bounded acknowledgement lifetime");
  denied={};require(denied.step(1000,1100,0,-1,{})==WeaponChoiceStep::Wait,"incomplete loadout does not dispatch");
  for(unsigned mode:{1u,5u,6u,7u}){auto transient=unarmed;transient.mode=mode;
   require(denied.step(1000,1100,0,-1,transient)==WeaponChoiceStep::Wait,"existing draw/holster/hand-switch is not restarted");}
  puts("Crouch weapon delivery: cold unarmed start, pistol/rifle, single native acceptance, rejection retry, delayed attachment, reload and transition guards passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--unarmed-trigger")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);InputRoute route=InputRoute::Combat;
   bool firearm=false,empty=true,rope=false,tether=false,nativeHands=false;NativeObjectIdentity actor{1,7};uint64_t now=100;
   auto step=[&]{s.tick=now+=16;return mapper.update(s,route,options,now,firearm,rope,tether,empty,nativeHands,actor);};
   auto release=[&]{s.hands[0].trigger=0;step();};
   step();s.hands[0].trigger=1;auto m=step();
   require(m.unarmedTrigger&&m.pad.bLeftTrigger==255&&combatLeftTrigger(m,false,false)==255,"verified empty hands pass LT through combat aim override");
   require(m.ropeTrigger&&(m.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"native rope alias remains available to unarmed player");
   require(!m.meleeArmed&&!(m.pad.wButtons&(XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_Y))&&!m.pad.bRightTrigger,"LT alone cannot punch, interact, reload or fire");
   s.hands[0].trigger=.7f;m=step();require(m.pad.bLeftTrigger==BYTE(.7f*255)&&combatLeftTrigger(m,false,false)==m.pad.bLeftTrigger,"native held trigger pressure survives combat merge");
   for(int i=0;i<50;++i)require(step().unarmedTrigger,"held interaction does not pulse");
   nativeHands=true;m=step();
   require(m.unarmedTrigger&&!m.ropeTrigger&&!(m.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"native reach owns LT without competing rope alias");
   route=InputRoute::Gameplay;
   for(int i=0;i<50;++i){m=step();require(m.unarmedTrigger&&m.pad.bLeftTrigger>0,"held LT survives GunMove to live Script without a gap");}
   s.hands[0].squeeze=s.hands[1].squeeze=1;s.hands[0].squeezeForce=s.hands[1].squeezeForce=.3f;
   route=InputRoute::Combat;m=step();
   require(m.unarmedTrigger&&!m.meleeArmed&&!m.meleeChord&&!(m.pad.wButtons&(XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_RIGHT_SHOULDER|XINPUT_GAMEPAD_Y)),"native hand action cannot become grip melee or reload during return");
   s.hands[0].squeeze=s.hands[1].squeeze=s.hands[0].squeezeForce=s.hands[1].squeezeForce=0;
   nativeHands=false;require(step().unarmedTrigger,"normal Move keeps held LT after native hand action");
   release();m=step();require(!m.unarmedTrigger&&!m.pad.bLeftTrigger,"release ends original LT");
   nativeHands=true;s.hands[0].trigger=1;step();++actor.generation;
   require(!step().unarmedTrigger,"new actor generation cannot inherit native held LT");
   release();s.hands[0].trigger=1;require(step().unarmedTrigger,"new actor can explicitly press LT");
   route=InputRoute::Cinema;require(!step().unarmedTrigger,"native task cannot preserve trigger into menu");
   route=InputRoute::Combat;require(!step().unarmedTrigger,"return from menu requires release");
   release();nativeHands=false;
   empty=false;s.hands[0].trigger=1;m=step();require(!m.unarmedTrigger&&!combatLeftTrigger(m,false,false),"failed weapon lookup is not empty-hand evidence");
   empty=true;require(!step().unarmedTrigger,"empty-hand evidence appearing mid hold cannot manufacture a press");
   release();s.hands[0].trigger=1;require(step().unarmedTrigger,"new press requalifies");
   firearm=true;empty=false;m=step();require(!m.unarmedTrigger&&!combatLeftTrigger(m,true,false),"weapon pickup stops unarmed native ADS");
   require(combatLeftTrigger(m,true,true)==255,"weapon support grip still owns ADS");
   firearm=false;empty=true;require(!step().unarmedTrigger,"holstering after pickup cannot replay held LT");
   release();s.hands[0].upper=true;s.hands[0].trigger=1;m=step();require(!m.unarmedTrigger&&(m.pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB)&&!m.ropeTrigger,"Y+LT marking has exclusive original chord intent");
   s.hands[0].upper=false;require(!step().unarmedTrigger,"releasing Y cannot change held mark into native LT");
   release();s.hands[0].trigger=1;require(step().unarmedTrigger,"plain LT after mark works");
   s.focused=false;require(!step().valid,"focus loss releases");s.focused=true;require(!step().unarmedTrigger,"focus recovery held LT gated");
   release();s.hands[0].trigger=1;step();s.hands[0].tracked=false;require(!step().unarmedTrigger,"tracking loss releases");s.hands[0].tracked=true;require(!step().unarmedTrigger,"tracking recovery needs release");
   release();s.hands[0].trigger=1;step();++s.bindingsEpoch;require(!step().unarmedTrigger,"profile epoch resets held LT");
   release();s.hands[0].trigger=1;step();++s.session;require(!step().unarmedTrigger,"session resets held LT");
   release();s.hands[0].trigger=1;step();s.hands[0].trigger=std::numeric_limits<float>::quiet_NaN();require(!step().unarmedTrigger,"invalid analog input fails closed");s.hands[0].trigger=1;require(!step().unarmedTrigger,"invalid input recovery cannot replay LT");
   release();tether=true;s.hands[0].trigger=1;m=step();require(!m.unarmedTrigger&&m.ropeTrigger&&!m.pad.bLeftTrigger,"ground rope pull remains separate");
   release();tether=false;rope=true;route=InputRoute::Gameplay;step();s.hands[0].trigger=1;m=step();require(!m.unarmedTrigger&&!m.ropeTrigger&&m.pad.bLeftTrigger==255,"attached rope retains existing native trigger route");
   for(auto other:{InputRoute::Cinema,InputRoute::CinematicActions,InputRoute::Document,InputRoute::DocumentText,InputRoute::Vehicle,InputRoute::Boat,InputRoute::RetroGame}){
    s=neutral(profile);route=other;rope=false;step();s.hands[0].trigger=1;m=step();
    require(!m.unarmedTrigger&&!m.ropeTrigger,"special routes excluded from new LT alias");
    require(other==InputRoute::RetroGame?!m.pad.bLeftTrigger:m.pad.bLeftTrigger==255,"vehicles/QTE/reading retain native LT; TV game suppresses");
   }
   s=neutral(profile);route=InputRoute::Combat;step();s.hands[0].squeeze=s.hands[1].squeeze=1;s.hands[0].squeezeForce=s.hands[1].squeezeForce=.3f;s.hands[0].trigger=1;m=step();
   require(m.meleeArmed&&m.meleeChord&&!combatLeftTrigger(m,false,false),"deliberate empty-hand melee chord keeps original trigger reservation");
   ProceduralFingerPose fingers;fingers.update(true,true,true,true,false,true,1,0);
   require(fingers.update(true,true,true,true,false,true,1,1).reserved,"cosmetic middle-finger trigger remains reserved");
  }
  puts("Unarmed LT: Quest/Index native interaction and combat merge, no synthetic melee, weapon evidence/latch, rope/QTE/vehicle/gesture and loss guards passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--focus-stick")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);auto route=InputRoute::Combat;
   auto step=[&]{return mapper.update(s,route,options,100,true);};
   s.hands[1].stick={0,-1};require(!step().focusDown,"startup held down must await neutral");
   s.hands[1].stick={};step();s.hands[0].squeeze=s.hands[1].squeeze=s.hands[0].squeezeForce=s.hands[1].squeezeForce=1;
   s.hands[1].stick={0,-1};auto out=step();
   require(out.focusDown&&(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB)&&!out.nextWeapon&&!out.pad.sThumbRX&&!out.pad.sThumbRY,"down produces L3 independently of both grips and consumes look axes");
   for(int i=0;i<100;++i)require(step().focusDown,"L3 is held, not pulsed or toggled");
   route=InputRoute::Gameplay;require(step().focusDown,"held focus survives walking/aim/climbing route handoff");
   s.hands[1].stick.y=-.45f;require(step().focusDown,"release hysteresis holds");
   s.hands[1].stick.y=-.3f;require(!step().focusDown,"release exits hold");
   s.hands[1].stick.y=-.9f;require(!step().focusDown,"threshold noise cannot re-press without neutral");
   s.hands[1].stick={};step();s.hands[1].stick={.7f,-.8f};require(!step().focusDown,"diagonal turn is not focus");
   s.hands[1].stick={0,-1};require(step().focusDown,"deliberate down after diagonal enters focus");
   s.hands[0].upper=true;require(!step().focusDown,"Y modifier releases focus");
   s.hands[0].upper=false;require(!step().focusDown,"release modifier at held down cannot trigger focus");
   s=neutral(profile);step();s.hands[1].stick={0,1};require(step().nextWeapon,"up still cycles weapons");require(!step().nextWeapon,"one weapon request per up gesture");
   s.hands[1].stick={};step();s.hands[1].stick={0,-1};require(step().focusDown,"down after weapon cycle works");
   s.focused=false;require(!step().focusDown,"focus loss releases");s.focused=true;require(!step().focusDown,"focus recovery requires neutral");
   s.hands[1].stick={};step();s.hands[1].stick={0,-1};require(step().focusDown,"rearmed after focus loss");
   s.hands[1].tracked=false;require(!step().focusDown,"tracking loss releases");s.hands[1].tracked=true;require(!step().focusDown,"tracking recovery cannot repeat a held input");
   s.hands[1].stick={};step();s.hands[1].stick={0,-1};require(step().focusDown,"rearm after tracking");
   ++s.bindingsEpoch;require(!step().focusDown,"profile change releases");s.hands[1].stick={};step();s.hands[1].stick={0,-1};require(step().focusDown,"profile rearm");
   ++s.session;require(!step().focusDown,"session change releases");
   s.hands[1].stick={};step();s.hands[1].stick={0,-1};require(step().focusDown,"session rearm");
   s.tick=300;require(!step().focusDown,"future sample rejected");s.tick=100;require(!step().focusDown,"future recovery gated");
   s.hands[1].stick={};step();s.hands[1].stick={0,-1};require(step().focusDown,"fresh sample rearm");
   s.hands[1].trigger=std::numeric_limits<float>::quiet_NaN();require(!step().focusDown,"nonfinite control releases");s.hands[1].trigger=0;require(!step().focusDown,"nonfinite recovery gated");
   s.hands[1].stick={};step();s.hands[1].stick={0,-1};step();s.hands[1].click=true;require(!step().focusDown,"right click and recenter exclude focus");
   for(auto other:{InputRoute::Cinema,InputRoute::CinematicActions,InputRoute::Document,InputRoute::DocumentText,InputRoute::RetroGame,InputRoute::Boat,InputRoute::Vehicle}){
    s=neutral(profile);route=other;step();s.hands[1].stick={0,-1};out=step();require(!out.focusDown&&!(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB),"special route keeps its own right stick");
    if(other==InputRoute::DocumentText)require(out.pad.sThumbLY<0,"right stick still scrolls document");
   }
   s=neutral(profile);route=InputRoute::Gameplay;step();s.hands[0].upper=true;step();s.hands[1].stick={0,-1};out=step();require(out.dpadLayer&&(out.pad.wButtons&XINPUT_GAMEPAD_DPAD_DOWN)&&!out.focusDown,"Y+down remains D-pad");
   GameplayClicks clicks;clicks.update(true,true,true,false,false,GameplayClickContext::OnFoot,100);
   auto click=clicks.update(true,true,true,true,false,GameplayClickContext::OnFoot,110);require(!click.nativeLeft&&!click.journal,"left press does not emit focus");
   click=clicks.update(true,true,true,false,false,GameplayClickContext::OnFoot,130);require(click.journal&&!click.nativeLeft,"left release remains Journal");
  }
  puts("Focus stick: all Quest/Index profiles, hold/release, layer/gesture isolation, route/loss gates and Journal passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--retro-game")){
  SceneSample scene{};scene.dt=.02f;scene.kind=NativeScene::GameplayCandidate;strcpy_s(scene.name,"CameraControlFixed");
  auto candidate=[&]{return retroGameScene(scene,".?AVScript@Player@@");};
  require(candidate(),"seated minigame scene can be examined");
  strcpy_s(scene.name,"CameraControlAnimated");require(!candidate(),"animated gameplay has its own input");
  scene.kind=NativeScene::Cutscene;scene.filmImage=true;require(candidate(),"epilogue film can have a playable Crash");
  require(!retroGameScene(scene,".?AVEdge@Player@@"),"traversal has its own input");
  for(auto flag:{&SceneSample::mainMenu,&SceneSample::loading,&SceneSample::nativeMovieOverlay,&SceneSample::document,&SceneSample::puzzle}){
   scene.*flag=true;require(!candidate(),"menu, loading, video, reading and puzzles retain input");scene.*flag=false;
  }
  scene.dt=0;require(!candidate(),"timer paused while film camera exists");scene.dt=.02f;
  scene.kind=NativeScene::Paused;require(!candidate(),"pause menu has priority");
  constexpr uintptr_t base=0x140000000,playerObject=0x100000,crashObject=0x200000;
  const NativeObjectIdentity player{0x300000,7},crash{0x400000,9};
  std::unordered_map<uintptr_t,uint64_t> memory{
   {base+0x3d4c4e0,player.handle},{base+0x3d4c4e8,player.generation},
   {player.handle+8,playerObject},{playerObject+0xbc,player.generation},
   {base+0x3b7c1b0,crash.handle},{base+0x3b7c1b8,crash.generation},
   {crash.handle+8,crashObject},{crashObject+0xbc,crash.generation},
   {crashObject,base+0x27af390},{crashObject+0xa8,crash.handle}};
  auto read=[&](uintptr_t address,auto& value){const auto it=memory.find(address);if(it==memory.end())return false;value=static_cast<std::remove_reference_t<decltype(value)>>(it->second);return true;};
  auto detect=[&](bool film=false){return readRetroGame(base,player,playerObject,film,read);};
  require(detect()==crash,"live typed Crash object and owned player identify minigame");
  constexpr uintptr_t machine=0x500000,active=0x600000;
  require(!detect(true).valid(),"spawned Crash alone cannot claim a cinematic");
  memory[crashObject+0xc0]=machine;memory[machine]=active;memory[active]=base+0x27af140;memory[active+8]=crashObject;
  require(detect(true)==crash,"epilogue Active state belongs to the live input consumer");
  ++memory[active];require(!detect(true).valid(),"other Crash state cannot consume film input");--memory[active];
  ++memory[active+8];require(!detect(true).valid(),"other state's owner rejected");--memory[active+8];
  unsigned stateReads{};auto stateChanged=[&](uintptr_t addr,auto& value){bool ok=read(addr,value);if(addr==machine&&++stateReads==2)++value;return ok;};
  require(!readRetroGame(base,player,playerObject,true,stateChanged).valid(),"exiting minigame during sample returns film controls");
  ++memory[crashObject+0xbc];require(!detect().valid(),"recycled Crash handle rejected");--memory[crashObject+0xbc];
  ++memory[crashObject];require(!detect().valid(),"unrelated process rejected");--memory[crashObject];
  ++memory[base+0x3d4c4e8];require(!detect().valid(),"different input player rejected");--memory[base+0x3d4c4e8];
  memory[base+0x3b7c1b0]=0;require(!detect().valid(),"Script/Fixed without live minigame rejected");memory[base+0x3b7c1b0]=crash.handle;
  memory[crash.handle+8]=crashObject+0x1000;
  for(auto off:{0u,0xa8u,0xbcu})memory[crashObject+0x1000+off]=memory[crashObject+off];
  require(detect()==crash,"relocated minigame resolves fresh without losing identity");
  unsigned reads{};auto torn=[&](uintptr_t address,auto& value){bool ok=read(address,value);if(address==base+0x3b7c1b0&&++reads==2)++value;return ok;};
  require(!readRetroGame(base,player,playerObject,false,torn).valid(),"scene replacement during observation rejected");
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);auto route=InputRoute::RetroGame;
   auto step=[&]{return mapper.update(s,route,options,100);};step();
   const XrVector2f directions[]={{0,1},{0,-1},{-1,0},{1,0},{1,1},{-1,-1}};
   const WORD buttons[]={XINPUT_GAMEPAD_DPAD_UP,XINPUT_GAMEPAD_DPAD_DOWN,XINPUT_GAMEPAD_DPAD_LEFT,XINPUT_GAMEPAD_DPAD_RIGHT,
    XINPUT_GAMEPAD_DPAD_RIGHT|XINPUT_GAMEPAD_DPAD_UP,XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_DOWN};
   for(unsigned i=0;i<std::size(directions);++i){s.hands[0].stick=directions[i];auto out=step();
    require(out.pad.wButtons==buttons[i]&&!out.pad.sThumbLX&&!out.pad.sThumbLY&&!out.pad.sThumbRX&&!out.pad.sThumbRY&&!out.dpadLayer,"left stick controls native TV directions/diagonals without modifier or actor axes");
   }
   s.hands[0].stick={.1f,.1f};require(!step().pad.wButtons,"resting stick cannot creep");
   s.hands[0].stick={0,1};s.hands[0].upper=true;s.hands[1].upper=true;
   auto out=step();require((out.pad.wButtons&(XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_A))==(XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_A)&&!out.dpadLayer,"movement, spin and jump can be held together");
   s.hands[0].upper=s.hands[1].upper=false;s.hands[0].stick={};
   s.hands[1].stick={0,1};s.hands[0].click=s.hands[1].click=true;
   for(auto& h:s.hands){h.squeeze=1;h.squeezeForce=.3f;h.trigger=1;}
   out=step();require(!out.pad.wButtons&&!out.nextWeapon&&!out.meleeArmed&&!out.ropeTrigger&&!out.pad.bLeftTrigger&&!out.pad.bRightTrigger,"right stick, clicks, triggers and grips cannot interfere with TV controls");
   s=neutral(profile);step();s.hands[0].stick={0,1};s.hands[1].tracked=false;
   require(step().pad.wButtons&XINPUT_GAMEPAD_DPAD_UP,"left movement does not require right tracking or modifier");
   s.hands[0].tracked=false;require(!step().pad.wButtons,"left tracking loss releases movement");s.hands[0].tracked=true;
   require(!step().pad.wButtons,"tracked hand must centre before movement resumes");s.hands[0].stick={};step();s.hands[0].stick={1,0};
   require(step().pad.wButtons&XINPUT_GAMEPAD_DPAD_RIGHT,"fresh stick after tracking recovery works");
   s.focused=false;require(!step().valid&&!step().pad.wButtons,"focus loss releases all input");s.focused=true;
   require(!step().pad.wButtons,"focus return with held stick cannot move");
   s=neutral(profile);step();s.hands[0].stick={0,1};route=InputRoute::Cinema;
   require(!step().pad.wButtons,"TV movement cannot select menu item during route handoff");s=neutral(profile);step();s.hands[1].lower=true;
   require(step().pad.wButtons&XINPUT_GAMEPAD_A,"pause retains A confirm");
   route=InputRoute::RetroGame;require(!step().pad.wButtons,"held menu confirm is not a minigame action");s=neutral(profile);step();
   route=InputRoute::ScreenGame;step();s.hands[0].stick={0,1};s.hands[1].stick={.8f,0};s.hands[1].trigger=.9f;
   out=step();require(out.pad.sThumbLY>30000&&out.pad.sThumbRX>18000&&out.pad.bRightTrigger>180&&!(out.pad.wButtons&15),"Lost Legacy screen controls keep native axes and trigger");
   route=InputRoute::Cinema;out=step();require(!out.pad.sThumbLY&&!(out.pad.wButtons&15),"Held movement cannot select a menu item");
   s=neutral(profile);step();
   route=InputRoute::Gameplay;step();s.hands[0].stick={0,1};out=step();
   require(out.pad.sThumbLY>30000&&!(out.pad.wButtons&15),"leaving TV restores regular locomotion");
   s.hands[0].stick={};s.hands[0].upper=true;s.hands[1].stick={0,1};out=step();
   require(out.dpadLayer&&(out.pad.wButtons&XINPUT_GAMEPAD_DPAD_UP),"ordinary Y/right-stick hint layer preserved");
  }
  for(auto route:{InputRoute::Cinema,InputRoute::Gameplay,InputRoute::Combat,InputRoute::Vehicle,InputRoute::Boat,InputRoute::CinematicActions,InputRoute::Document,InputRoute::DocumentText,InputRoute::RetroGame}){
   ControllerPromptContext c{route,{hands::Profile::TouchPlus,hands::Profile::Index},true};
   const auto word=packControllerPromptContext(c,0xfffffff0ull);
   const auto decoded=unpackControllerPromptContext(word,0x100000010ull);
   require(decoded.active&&decoded.route==c.route&&decoded.profiles==c.profiles,"four-bit route does not overlap prompt profiles; uptime wrap safe");
   require(!unpackControllerPromptContext(word,0x100000200ull).active,"stale prompts expire");
  }
  puts("Retro game: owned live object, relocation/reuse, Quest/Index stick and face controls, pause/tracking handoffs and prompt packing passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--melee-pose")){
  constexpr auto move=".?AVMove@Player@@",melee=".?AVMelee@Player@@";
  for(auto source:{move,".?AVGunMove@Player@@",".?AVStrafeMelee@Player@@",".?AVCrouch@Player@@",".?AVCover@Player@@"}){
   PhysicalMeleePose pose;auto who=testActor;
   pose.update(who,1,1,source,true,false,100);
   require(!pose.allows(who,1,1,melee,110),"grips or native attack alone cannot grant visual override");
   pose.update(who,1,1,source,true,true,120);
   require(pose.allows(who,1,1,melee,121)&&!pose.allows(who,1,1,source,121),"swing arms only an actual melee state, including animation before next poll");
   pose.update(who,1,1,melee,true,false,140);
   pose.update(who,1,1,melee,true,false,1000);
   require(pose.allows(who,1,1,melee,1001),"accepted attack stays visually stable after grip release and short input pulse");
   pose.update(who,1,1,melee,true,true,1100);
   pose.update(who,1,1,melee,true,false,2200);
   require(pose.allows(who,1,1,melee,2201),"new deliberate combo swing renews presentation");
   require(!pose.allows(who,1,2,melee,2201)&&!pose.allows(who,2,1,melee,2201),"input profile/session changes cannot inherit pose");
   ++who.actor.generation;require(!pose.allows(who,1,1,melee,2201),"actor reuse cannot inherit punch pose");--who.actor.generation;
   ++who.recenter;require(!pose.allows(who,1,1,melee,2201),"recenter invalidates old visual pose");--who.recenter;
   pose.update(who,1,1,source,true,false,2220);
   require(!pose.allows(who,1,1,melee,2221),"completed attack cannot latch onto a later native attack");
   pose.update(who,1,1,source,true,true,2300);
   pose.update(who,1,1,melee,false,false,2320);
   require(!pose.allows(who,1,1,melee,2321),"pause/cinematic/escape-QTE eligibility cancels override");
   pose.update(who,1,1,melee,true,true,2340);
   require(!pose.allows(who,1,1,melee,2341),"gesture inside an unrelated ongoing melee cannot claim the action");
  }
  for(auto denied:{".?AVEdge@Player@@",".?AVFreeRope@Player@@",".?AVSwim@Player@@",".?AVScript@Player@@",".?AVInvestigate@Player@@",".?AVDeath@Player@@",".?AVJump@Player@@"}){
   PhysicalMeleePose pose;pose.update(testActor,1,1,denied,true,true,100);
   require(!pose.allows(testActor,1,1,".?AVMelee@Player@@",110),"contact/script/airborne action cannot seed free punch presentation");
  }
  PhysicalMeleePose pose;pose.update(testActor,1,1,move,true,true,100);
  require(!pose.allows(testActor,1,1,melee,251),"no input heartbeat means no stale visual override");
  pose.update(testActor,1,1,melee,true,false,451);
  require(!pose.allows(testActor,1,1,melee,452),"unaccepted swing expires before a delayed unrelated native action");
  pose.update(testActor,1,1,move,true,true,500);pose.update(testActor,1,1,melee,true,false,520);
  pose.update(testActor,1,1,melee,true,false,2021);
  require(!pose.allows(testActor,1,1,melee,2022),"held grips alone cannot extend attack override indefinitely");
  puts("Physical melee presentation lifetime: gesture-only admission, native-state handoff, combo, timeout, QTE/contact and identity boundaries passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--identity")){
  struct Actor {uintptr_t player,handle;uint32_t generation;};
  Actor actor{0x10000,0x20000,7};
  auto id=playerIdentity(actor);auto inputId=playerInputIdentity(actor,3);
  uintptr_t object=actor.player;uint32_t generation=actor.generation;bool changeDuringRead=false;
  auto read=[&](uintptr_t address,auto& value){
   if(address==actor.handle+8){value=static_cast<std::remove_reference_t<decltype(value)>>(object);return true;}
   if(address==object+0xbc){value=static_cast<std::remove_reference_t<decltype(value)>>(generation);if(changeDuringRead)object+=0x1000;return true;}
   return false;
  };
  require(resolveNativeIdentity(id,read)==actor.player,"identity resolves initial object");
  object=actor.player=0x30000;
  require(playerIdentity(actor)==id&&playerInputIdentity(actor,3)==inputId&&resolveNativeIdentity(id,read)==object,"relocation preserves identity and resolves current object");
  ++generation;require(!resolveNativeIdentity(id,read),"recycled handle cannot resolve previous generation");--generation;
  changeDuringRead=true;require(!resolveNativeIdentity(id,read),"mid-read relocation is rejected until next fresh sample");changeDuringRead=false;
  object=0;require(!resolveNativeIdentity(id,read),"empty handle cannot resolve stale object");object=actor.player;
  require(playerInputIdentity(actor,4)!=inputId,"recenter remains a genuine input boundary");
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
   auto s=neutral(profile);s.headTracked=true;s.head.orientation.w=1;s.head.position={0,1.7f,0};
   s.hands[1].grip.position={.2f,1.5f,.08f};
   MappedMotion mapped;mapped.handsReady={true,true};ShoulderGrabs shoulder;
   auto step=[&]{s.tick+=16;++s.sequence;return shoulder.update(s,mapped,playerInputIdentity(actor,3),true,s.tick);};
   step();mapped.grips[1]=true;require(step().pressed==2,"shoulder press reserves reload grip");
   actor.player+=0x1000;
   const auto held=step();require(held.consumed[1]&&!held.pressed,"relocated actor retains shoulder consumption without swap replay");
   ++actor.generation;require(!step().consumed[1],"new actor generation drops old shoulder reservation");
   CombatSwing swing;for(auto& h:s.hands)h.velocityValid=true;
   auto punch=[&]{s.tick+=20;++s.sequence;return swing.update(s,playerInputIdentity(actor,3),true,s.tick);};
   punch();punch();actor.player+=0x1000;s.hands[0].velocity={2.4f,0,0};
   require(punch().fired==1,"armed punch survives actor relocation");
   actor.player+=0x1000;require(punch().down,"relocation preserves already accepted melee pulse");
   ++actor.generation;require(!punch().down,"respawn cannot inherit melee pulse");
  }
  LaserSightRay previous;previous.valid=true;previous.owner=playerIdentity(actor);previous.weapon={0x40000,11};
  auto current=previous;actor.player+=0x1000;current.owner=playerIdentity(actor);
  require(sameLaserSource(previous,current),"laser history survives actor relocation");
  ++current.weapon.generation;require(!sameLaserSource(previous,current),"recycled weapon node cannot mix laser histories");
  current=previous;++current.owner.generation;require(!sameLaserSource(previous,current),"respawn cannot mix laser histories");
  current=previous;current.weapon.handle+=0x10;require(!sameLaserSource(previous,current),"weapon swap cannot mix laser histories");
  FreeCrouchShot shot;auto weapon=previous.weapon;
  require(shot.take(actor.handle,actor.generation,weapon.handle,weapon.generation,100,true,0),"accepted shot ticket executes once");
  actor.player+=0x1000;
  require(!shot.take(actor.handle,actor.generation,weapon.handle,weapon.generation,100,true,0),"object relocation cannot spend accepted shot twice");
  ++weapon.generation;require(shot.take(actor.handle,actor.generation,weapon.handle,weapon.generation,100,true,0),"new weapon lifetime starts new ticket history");
  puts("Stable identity: relocation, handle reuse, torn resolution, shoulder reservation, melee pulse, laser history and shot-ticket lifetime passed (offline).");return 0;
 }
 for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
  MotionMapper reader;MotionMappingOptions options;auto sample=neutral(profile);
  reader.update(sample,InputRoute::Document,options,100);
  sample.hands[0].stick={1,1};sample.hands[1].stick={.8f,0};sample.hands[0].upper=true;
  auto out=reader.update(sample,InputRoute::Document,options,100);
  require((out.pad.wButtons&XINPUT_GAMEPAD_X)&&out.pad.sThumbRX>0&&!out.pad.sThumbLX&&!out.pad.sThumbLY&&!out.nextWeapon&&!out.dpadLayer,"document Y reads, RX turns, LX cannot rotate prop or select weapon");
  sample.hands[0].squeeze=sample.hands[1].squeeze=1;sample.hands[0].squeezeForce=sample.hands[1].squeezeForce=.3f;
  require(!reader.update(sample,InputRoute::Document,options,100).meleeArmed,"document contacts never arm physical melee");
  reader.update(sample,InputRoute::DocumentText,options,100);
  sample=neutral(profile);reader.update(sample,InputRoute::DocumentText,options,100);
  sample.hands[1].stick={.5f,-.9f};sample.hands[0].stick={0,1};
  out=reader.update(sample,InputRoute::DocumentText,options,100);
  require(out.pad.sThumbLY<0&&!out.pad.sThumbLX&&!out.pad.sThumbRX&&!out.pad.sThumbRY,"text scroll comes from right stick with no horizontal prop rotation");
  sample.hands[1].lower=true;
  require(reader.update(sample,InputRoute::DocumentText,options,100).pad.wButtons&XINPUT_GAMEPAD_B,"document A retains native close/back");
 }
 if(argc==2&&!strcmp(argv[1],"--rope-pull")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index})for(bool firearm:{false,true}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);uint64_t now=100;
   auto route=InputRoute::Combat;bool context=true,attached=false;
   auto step=[&]{s.tick=now+=16;return mapper.update(s,route,options,now,firearm,attached,context);};
   auto grip=[&](unsigned h,bool down){s.hands[h].squeeze=down?1.f:0;s.hands[h].squeezeForce=down?.3f:0;};
   step();s.hands[0].stick.y=-.8f;grip(0,true);auto out=step();
   require(out.ropePull&&(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER)&&out.pad.sThumbLY<-20000,"left grip pulls with analog backward stick");
   grip(1,true);out=step();require(out.ropePull&&!out.meleeArmed&&!(out.pad.wButtons&(XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_RIGHT_SHOULDER)),"both grips pull, never reload/grenade/melee");
   grip(0,false);require(step().ropePull,"handover to right grip keeps pull");
   route=InputRoute::Gameplay;out=step();require(out.ropePull&&out.pad.sThumbLY<-20000,"Move to DragRope keeps held pull and stick");
   for(int i=0;i<20;++i)require(step().ropePull,"native drag is held, no synthetic edge pulses");
   route=InputRoute::Combat;require(step().ropePull,"return from drag while tethered preserves hold");
   context=false;out=step();require(!out.ropePull&&!(out.pad.wButtons&XINPUT_GAMEPAD_Y),"detached object releases pull without held-grip reload");
   grip(1,false);require(!(step().pad.wButtons&XINPUT_GAMEPAD_Y),"no delayed reload on pull release");
   grip(1,true);step();for(int i=0;i<12;++i)out=step();require(out.pad.wButtons&XINPUT_GAMEPAD_Y,"new ordinary grip can reload/interact again");
   grip(1,false);step();context=true;step();grip(1,true);s.hands[1].trigger=1;s.hands[0].lower=true;out=step();
   require(out.ropePull&&out.pad.bRightTrigger==255&&(out.pad.wButtons&XINPUT_GAMEPAD_Y),"explicit firing and face interaction retained");
   s.focused=false;out=step();require(!out.ropePull&&!out.pad.wButtons,"focus loss releases pull");s.focused=true;require(!step().ropePull,"held grip cannot replay after focus regain");
   s.hands[1].trigger=0;s.hands[0].lower=false;grip(1,false);s.hands[0].stick={};step();grip(1,true);require(step().ropePull,"fresh grip restores pull");
   s.hands[1].tracked=false;require(!step().ropePull,"lost hand releases pull");s.hands[1].tracked=true;require(!step().ropePull,"reacquired held hand cannot replay pull");
   grip(1,false);step();++s.session;grip(1,true);require(!step().ropePull,"new XR session requires release");
   grip(1,false);step();attached=true;grip(1,true);require(!step().ropePull,"hanging rope never uses ground-pull modifier");
  }
  for(auto state:{".?AVMove@Player@@",".?AVGunMove@Player@@",".?AVGunMoveGrapple@Player@@",".?AVCrouch@Player@@",".?AVDragRope@Player@@"}){
   for(unsigned phase:{4u,5u,11u})require(groundRopePullContext(state,phase,false,true),"native attached ground phases");
   require(!groundRopePullContext(state,4,true,true)&&!groundRopePullContext(state,4,false,false)&&!groundRopePullContext(state,0,false,true),"stale/detached/unattached native target rejected");
  }
  for(auto state:{".?AVFreeRope@Player@@",".?AVWallRope@Player@@",".?AVEdge@Player@@",".?AVSwim@Player@@",".?AVBoatDriving@Player@@",".?AVInvestigate@Player@@"})require(!groundRopePullContext(state,4,false,true),"contacts/vehicles/cinematics excluded");
  {
   GroundRopePullInput pull;auto s=neutral(hands::Profile::Touch);MappedMotion m;m.valid=m.ropePull=true;m.grips[1]=true;
   pull.update(true,10,2,s,m);require(pull.active(10,2,s,100),"pull direction available to owned fresh native input");
   require(!pull.active(11,2,s,100)&&!pull.active(10,3,s,100)&&!pull.active(10,2,s,201),"direction cannot leak to other actor/generation/stale input");
   pull.update(false,10,2,s,m);require(!pull.active(10,2,s,100),"context exit clears pull direction");
   for(float yaw:{0.f,1.2f,3.14159265f,-2.f}){
    const auto camera=circlevr::Quat::fromAxisAngle({0,1,0},yaw);float axes[2]{};circlevr::Vec3 requested;
    require(ropeSwingAxes(0,1,circlevr::Quat{},camera,axes,requested),"backward native axes project under any authored heading");
    const auto f=circlevr::rotate(camera,{0,0,1});
    const circlevr::Vec3 world{-f.z*axes[0]-f.x*axes[1],0,f.x*axes[0]-f.z*axes[1]};
    require(std::abs(world.x)<.0001f&&std::abs(world.z+1)<.0001f&&requested.z<-.99f,"physical backward stays backward when original camera faces opposite way");
   }
  }
  puts("Ground rope pull: Quest/Index either-grip hold, drag handoff, reload/melee isolation, trigger/face priority and focus/tracking release passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--shoulder-grab")){
  using namespace circlevr;
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;ShoulderGrabs shoulder;auto s=neutral(profile);
   s.headTracked=true;s.head.orientation.w=1;s.head.position={2,1.7f,-3};
   uint64_t now=100;NativeInputIdentity owner=testActor;bool eligible=true;MappedMotion m;
   auto step=[&]{s.tick=now+=16;++s.sequence;m=mapper.update(s,InputRoute::Combat,options,now,true);
    auto result=shoulder.update(s,m,owner,eligible,now);if(result.consumed[1])mapper.consumeGripInteraction();return result;};
   auto grip=[&](unsigned h,bool down){s.hands[h].squeeze=down?1.f:0;s.hands[h].squeezeForce=down?.3f:0;};
   auto place=[&](unsigned h,Vec3 offset){auto world=Vec3{s.head.position.x,s.head.position.y,s.head.position.z}+offset;s.hands[h].grip.position={world.x,world.y,world.z};};
   place(0,{-.2f,-.2f,.08f});place(1,{.2f,-.2f,.08f});step();
   grip(1,true);auto out=step();require(out.pressed==2&&out.consumed[1],"right shoulder fresh squeeze selects once");
   require(!step().pressed&&step().consumed[1]&&!(m.pad.wButtons&XINPUT_GAMEPAD_Y),"held shoulder grip cannot repeat or reload");
   place(1,{.2f,-.3f,-.5f});require(step().consumed[1],"withdrawing weapon cannot replay held reload");
   grip(1,false);require(!step().consumed[1],"release clears reservation");
   grip(1,true);require(!step().pressed,"ordinary grip in front retains normal reload");
   place(1,{.2f,-.2f,.08f});require(!step().pressed,"moving held grip to shoulder does not grab");
   grip(1,false);step();grip(0,true);out=step();require(out.pressed==1&&!out.consumed[0],"left shoulder prepared without binding or consuming support");
   grip(1,true);require(!step().pressed&&!step().consumed[1],"both-grip melee/weapon chord cannot trigger shoulder swap");
   grip(0,false);grip(1,false);step();s.hands[1].trigger=1;grip(1,true);require(!step().pressed,"firing wins over shoulder squeeze");
   s.hands[1].trigger=0;require(!step().pressed,"trigger release does not replay rejected shoulder grab");
   grip(1,false);step();eligible=false;grip(1,true);require(!step().pressed,"traversal/menu/QTE ineligible");eligible=true;require(!step().pressed,"held grip cannot activate on return to gameplay");
   grip(1,false);step();s.focused=false;step();s.focused=true;grip(1,true);require(!step().pressed,"lost focus requires neutral rearm");
   grip(1,false);step();s.headTracked=false;step();s.headTracked=true;grip(1,true);require(!step().pressed,"head tracking recovery cannot fire held grip");
   grip(1,false);step();++owner.actor.generation;grip(1,true);require(!step().pressed,"new actor cannot inherit shoulder squeeze");
   grip(1,false);step();++s.bindingsEpoch;grip(1,true);require(!step().pressed,"new profile cannot inherit shoulder squeeze");
   grip(1,false);step();++s.session;grip(1,true);require(!step().pressed,"new session cannot inherit shoulder squeeze");
   grip(1,false);step();s.hands[1].tracked=false;step();s.hands[1].tracked=true;grip(1,true);require(!step().pressed,"occluded hand cannot grab on reacquisition");
  }
  for(float yaw:{-3.f,-1.f,0.f,1.5f})for(float pitch:{-.7f,0.f,.7f}){
   const auto turn=Quat::fromAxisAngle({0,1,0},yaw),q=turn*Quat::fromAxisAngle({1,0,0},pitch);
   XrPosef head{{q.x,q.y,q.z,q.w},{10,1.2f,-7}};
   for(auto offset:{Vec3{.47f,-.12f,.12f},Vec3{.22f,.16f,.12f},Vec3{.22f,-.12f,.43f},Vec3{.40f,.04f,.25f}}){
    const auto local=rotate(turn,offset);
    require(nearTrackingShoulder(head,{10+local.x,1.2f+local.y,-7+local.z},1),"expanded right shoulder accepts high, wide and rear reach at every physical yaw/pitch");
   }
   for(auto offset:{Vec3{.22f,-.12f,-.10f},Vec3{.22f,-.12f,.02f},Vec3{.20f,-.20f,-.30f},Vec3{.20f,-.30f,-.50f},Vec3{.03f,-.12f,.12f},Vec3{.75f,-.12f,.12f},Vec3{.22f,.60f,.12f}}){
    const auto local=rotate(turn,offset);
    require(!nearTrackingShoulder(head,{10+local.x,1.2f+local.y,-7+local.z},1),"expanded shoulder excludes front reload/aim, face centre and distant hands");
   }
   for(unsigned h=0;h<2;++h){const auto local=rotate(turn,{h?.2f:-.2f,-.2f,.08f});
    XrVector3f hand{10+local.x,1.2f+local.y,-7+local.z};
    require(nearTrackingShoulder(head,hand,h)&&!nearTrackingShoulder(head,hand,1-h),"physical yaw/translation/crouch and head pitch preserve own shoulder, never opposite side");
   }
  }
  for(const char* state:{".?AVEdge@Player@@",".?AVFreeRope@Player@@",".?AVSwim@Player@@",".?AVMelee@Player@@",".?AVScript@Player@@",".?AVBoatDriving@Player@@",".?AVJump@Player@@"})require(!shoulderGrabContext(state),"contact/vehicle/paired action cannot acquire holster");
  puts("Shoulder grabs: Quest/Index edges, reach/yaw, no held/focus/tracking replay, fire/melee priority, unassigned left side passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--portrait-inspection")){
  constexpr uintptr_t list=0x1000,link=0x2000,task=0x3000,chapter=0x4000;
  std::unordered_map<uintptr_t,uintptr_t> mem{
   {list,link},{link,list},{link+0x10,task},{task+0xf8,chapter},{chapter+8,0xef43106d}};
  auto read=[&](uintptr_t address,auto& out){
   auto field=mem.find(address);
   if(field==mem.end())return false;
   out=static_cast<std::remove_reference_t<decltype(out)>>(field->second);
   return true;
  };
  // Player standing points from the ten pos-cit-tow-bas-*-painting markers,
  // independent of the inspection polygons used by the production policy.
  struct Canvas {float root[3];uint32_t taskId;};
  constexpr Canvas canvases[]{
   {{600.304f,166.607f,-713.641f},0x0e8d15ba},{{600.595f,166.607f,-716.147f},0xf196f95f},
   {{602.757f,166.607f,-717.995f},0x5fe3eb1a},{{632.318f,166.607f,-718.042f},0xa7d49a72},
   {{634.919f,166.607f,-713.755f},0xa7d49a72},{{634.483f,166.607f,-716.283f},0xa7d49a72},
   {{616.260f,166.607f,-723.835f},0x2dbdf473},{{614.262f,166.601f,-722.662f},0x2dbdf473},
   {{618.767f,166.607f,-723.942f},0x2dbdf473},{{620.972f,166.607f,-722.646f},0x2dbdf473}};
  const float hub[]{617.5f,166.607f,-705.1f};
  const float roomApproach[][3]{{603.337f,166.721f,-715.774f},{631.183f,166.721f,-713.232f},{616.670f,166.721f,-721.250f}};
  constexpr uint32_t roomTasks[]{0x0e8d15ba,0xa7d49a72,0x2dbdf473};
  auto active=[&](const float (&root)[3]){return portraitTaskActive(portraitRoomAt(true,true,root),list,read);};
  for(unsigned i=0;i<3;++i){
   mem[task+8]=roomTasks[i];
   require(active(roomApproach[i]),"Investigate is available when standing back from the paintings");
  }
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto sample=neutral(profile);
   auto step=[&](const float (&root)[3],float trigger,bool nativeHands=false){
    const bool portrait=active(root);
    sample.hands[0].trigger=trigger;sample.tick+=16;
    return mapper.update(sample,InputRoute::Combat,options,sample.tick,false,false,false,portrait,nativeHands,
                         testActor.actor,false,0,false,false,DuelPhase::Inactive,portrait);
   };
   for(const auto& canvas:canvases){
    mem[task+8]=canvas.taskId;
    require(active(canvas.root)&&!active(hub),"current canvas accepts Investigate, hub does not");
    step(canvas.root,0);
    auto pressed=step(canvas.root,.8f);
    require(pressed.unarmedTrigger&&pressed.pad.bLeftTrigger==204&&!pressed.ropeTrigger,"analog Investigate before native zoom");
    sample.hands[0].lower=true;
    auto confirm=step(canvas.root,.8f,true);
    require(confirm.unarmedTrigger&&(confirm.pad.wButtons&XINPUT_GAMEPAD_Y),"confirm the marking during native zoom");
    sample.hands[0].lower=false;
    auto exited=step(hub,.8f);
    require(!exited.pad.bLeftTrigger&&!(exited.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"leaving mid-hold releases Investigate without deploying rope");
    step(hub,0);
    auto rope=step(hub,1);
    require(!rope.pad.bLeftTrigger&&rope.ropeTrigger,"fresh LT is rope in hub");
    step(hub,0);
   }
   const auto& last=canvases[9];
   mem[task+8]=last.taskId;
   require(step(last.root,1).unarmedTrigger,"start at the final canvas");
   mem[task+8]=0xe459cf95;
   auto finished=step(last.root,1);
   require(!finished.pad.bLeftTrigger&&!finished.ropeTrigger,"finishing while holding Investigate ends it in place");
   step(last.root,0);
   require(step(last.root,1).ropeTrigger,"fresh LT is rope even on return to a completed canvas");
  }
  for(auto id:{0x3abedfd2u,0xe459cf95u,0x3b16b371u,0u}){ // intro, final photos, exit, unknown
   mem[task+8]=id;
   for(const auto& canvas:canvases)require(!active(canvas.root),"no Investigate before/after puzzle even at a canvas");
  }
  mem[task+8]=0xa7d49a72;require(!active(canvases[0].root),"returning to a previous room");
  mem[chapter+8]=0;require(!active(canvases[3].root),"wrong chapter");
  mem[chapter+8]=0xef43106d;mem[link]=link;require(!active(canvases[3].root),"broken task list");
  mem[link]=0x5000;mem[0x5000]=list;mem[0x5010]=0x6000;mem[0x6008]=0xe459cf95;mem[0x60f8]=chapter;
  require(!active(canvases[3].root),"photo phase overrides a retiring active room");
  mem[list]=list;require(!active(canvases[3].root),"loading or empty task list");
  puts("Founders: all 10 painting markers, 3 rooms, task changes, confirmation, exit and rope passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--rope-trigger")){
  {
   MotionMapper mapper;MotionMappingOptions options;auto sample=neutral(hands::Profile::Touch);
   float ordinary[]{-57.6306f,7.0383f,-112.8138f},keycard[]{-17.2383f,4.0047f,-18.3051f},portrait[]{600.1444f,166.6027f,-716.7717f};
   auto auction=[] {return true;};auto other=[] {return false;};
   float retry[]{-14.691f,4.f,-5.781f};
   require(keycardInteractionArea(true,keycard,other)&&portraitRoomAt(true,true,keycard)==PortraitRoom::None&&portraitRoomAt(true,true,portrait)==PortraitRoom::First,"card and portrait LT routes");
   require(keycardInteractionArea(true,retry,auction)&&!keycardInteractionArea(true,retry,other)&&portraitRoomAt(true,true,retry)==PortraitRoom::None,"recorded ballroom retry requires auction outfit outside first approach");
   {MotionMapper card;for(int tick=100;tick<=164;tick+=16){
    sample.tick=tick;sample.hands[0].trigger=(tick==116||tick==148)?1.f:0.f;
    auto input=card.update(sample,InputRoute::Combat,options,tick,false,false,false,true,false,{},false,0,false,false,DuelPhase::Inactive,true);
    require(!input.ropeTrigger&&!(input.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER)&&input.pad.bLeftTrigger==(sample.hands[0].trigger?255:0),"first and repeat card presses send LT without rope LB");
   }}
   const bool interaction=keycardInteractionArea(true,ordinary,auction)||portraitRoomAt(true,true,ordinary)!=PortraitRoom::None;
   for(unsigned tick:{100u,116u,132u,148u}){
    sample.tick=tick;sample.hands[0].trigger=(tick==116||tick==132)?1.f:0.f;
    const auto m=mapper.update(sample,InputRoute::Combat,options,tick,false,false,false,interaction,false);
    require(!m.pad.bLeftTrigger&&bool(m.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER)==(sample.hands[0].trigger>0),"stationary empty-hand LT holds and releases only native rope");
   }
  }
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index})for(auto route:{InputRoute::Gameplay,InputRoute::Combat}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);uint64_t now=100;
   auto step=[&]{s.tick=now+=16;return mapper.update(s,route,options,now,true);};
   step();s.hands[0].squeeze=s.hands[1].squeeze=1;s.hands[0].squeezeForce=s.hands[1].squeezeForce=.3f;
   require(!(step().pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"grips never deploy rope or conflict with melee");
   s.hands[0].trigger=1;auto out=step();require(out.ropeTrigger&&(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER)&&!out.pad.bLeftTrigger,"LT sends native rope LB, not native ADS");
   s.hands[0].upper=true;out=step();require(out.ropeTrigger&&!(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB),"Y during held rope cannot switch action");
   s.hands[0].trigger=.4f;require(step().ropeTrigger,"rope trigger hysteresis holds");s.hands[0].trigger=.3f;require(!step().ropeTrigger,"release ends rope hold for native throw");
   s.hands[0].trigger=1;out=step();
   require(route==InputRoute::Combat?(!out.ropeTrigger&&(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB)):out.ropeTrigger,"Y plus LT marks only on combat route");
   s.hands[0].upper=false;out=step();require(route!=InputRoute::Combat||(!out.ropeTrigger&&(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB)),"modifier release cannot throw rope mid mark");
   s.focused=false;require(!step().pad.wButtons,"focus loss releases rope/mark");s.focused=true;require(!step().ropeTrigger,"focus recovery cannot deploy held trigger");
  }
  puts("Rope trigger: Quest/Index LB hold/release, Y-mark intent latch, grips independent, focus guards passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--controller-prompts")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   for(auto route:{InputRoute::Cinema,InputRoute::Gameplay,InputRoute::Combat,InputRoute::Vehicle,InputRoute::Boat,InputRoute::CinematicActions,InputRoute::Document,InputRoute::DocumentText,InputRoute::RetroGame}){
    ControllerPromptContext context{route,{profile,profile},true};
    for(auto name:{"a_xb","b_xb","x_xb","y_xb","x_ps4","c_ps4","s_ps4","t_ps4","x","c","s","t"}){
     const WORD requested=nativePromptFace(name);
     if(requested==XINPUT_GAMEPAD_X&&route!=InputRoute::Combat&&route!=InputRoute::Cinema&&route!=InputRoute::CinematicActions&&route!=InputRoute::Document&&route!=InputRoute::DocumentText&&route!=InputRoute::RetroGame){
      require(controllerPromptFace(name,context)==name,"physical melee must not advertise the Y hint modifier");continue;
     }
     const auto shown=controllerPromptFace(name,context);MotionMapper mapper;MotionMappingOptions options;
     auto sample=neutral(profile);mapper.update(sample,route,options,100);
     const unsigned hand=(requested==XINPUT_GAMEPAD_A||requested==XINPUT_GAMEPAD_B)?1:0;
     const bool upper=shown=="y_xb"||shown=="b_xb";
     if(upper)sample.hands[hand].upper=true;else sample.hands[hand].lower=true;
     const auto actual=mapper.update(sample,route,options,100);
     require((actual.pad.wButtons&requested)!=0,"displayed actual-controller button must produce the requested native action");
    }
   }
  }
  {
   float keycard[]{-17.238298f,4.004713f,-18.305122f};
   require(portraitRoomAt(true,true,keycard)==PortraitRoom::None,"recorded U4 keycard reach");
   float canvas[]{600.1444f,166.6027f,-716.7717f};
   require(portraitRoomAt(true,true,canvas)==PortraitRoom::First&&portraitRoomAt(false,true,canvas)==PortraitRoom::None&&portraitRoomAt(true,false,canvas)==PortraitRoom::None,"only the U4 Founders puzzle permits portrait zoom");
   canvas[1]+=5;require(portraitRoomAt(true,true,canvas)==PortraitRoom::None,"outside puzzle floor");
   const float dial[]{617.561f,166.607f,-705.858f};
   require(portraitRoomAt(true,true,dial)==PortraitRoom::None,"central dial at the gallery's elevation");
   require(portraitPoseMatches(3,3,100,110,120)&&!portraitPoseMatches(3,4,100,110,120)&&
    !portraitPoseMatches(3,3,100,0,120)&&!portraitPoseMatches(3,3,100,200,201),"portrait camera owner, LT release and stale pose");
   require(portraitInspectionFresh(100,200)&&!portraitInspectionFresh(100,201)&&
    !portraitInspectionFresh(0,0)&&!portraitInspectionFresh(101,100),"portrait finder expires on stale input");
  }
  ControllerPromptContext c{InputRoute::CinematicActions,{hands::Profile::Touch,hands::Profile::Index},true};
  std::array<char,128> out{};
  require(remapControllerPrompt("key_r",c,out,0xdd4416f9)&&std::string_view(out.data())=="L_UPDOWN","wheel R hint shows left stick up/down");
  require(remapControllerPrompt("x_xb",c,out,0xdd4416f9)&&std::string_view(out.data())=="L_UPDOWN","wheel gamepad hint shows left stick up/down");
  require(!remapControllerPrompt("key_r",c,out,0),"unrelated R hint remains native");
  require(remapControllerPrompt("key_e",c,out,0x0c6a7b12)&&std::string_view(out.data())=="x_xb","quest scripted E prompt shows left X");
  require(remapControllerPrompt("+a_xb y_xb",c,out)&&std::string_view(out.data())=="+b_xb x_xb","chord tokens translate once, mixed profiles retain hand identity");
  require(remapControllerPrompt("a_xb b_xb",c,out)&&std::string_view(out.data())=="b_xb a_xb","swapped pair must not translate recursively");
  for(auto other:{"ANALOG_L_UP","key_e","button_x","subtitle","file://a_xb"})require(!remapControllerPrompt(other,c,out),"unrelated symbol, key, text and asset paths unchanged");
  c.active=false;require(!remapControllerPrompt("a_xb",c,out),"inactive routing unchanged");c.active=true;
  c.profiles={hands::Profile::Unknown,hands::Profile::Unknown};require(!remapControllerPrompt("a_xb",c,out),"unknown hardware keeps native symbol");
  c.profiles={hands::Profile::Touch,hands::Profile::Touch};std::array<char,4> tiny{'s','a','f','e'};
  require(!remapControllerPrompt("x_ps4",c,tiny)&&tiny[0]=='s'&&tiny[3]=='e',"small destination remains untouched");
  std::array<char,129> oversized{};oversized.fill('x');require(!remapControllerPrompt(std::string_view(oversized.data(),128),c,out),"unbounded native input rejected");
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   c={InputRoute::Combat,{profile,profile},true};
   for(auto name:{"ls_push","l3","l3_ps4"}){
    require(controllerPromptToken(name,c)=="ANALOG_R_DOWN","all L3 platform aliases show right stick DOWN");
    MotionMapper mapper;auto sample=neutral(profile);mapper.update(sample,c.route,{},100);sample.hands[1].stick={0,-1};
    require(mapper.update(sample,c.route,{},100).pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB,"new focus glyph round trip");
   }
   require(remapControllerPrompt("select_xb+ls_push",c,out)&&std::string_view(out.data())=="ls_push+ANALOG_R_DOWN","Journal and focus translated from originals exactly once");
   for(auto name:{"lb_xb","l1","l1_ps4"})require(controllerPromptToken(name,c)=="lt_xb","rope shows physical trigger");
   for(auto name:{"rb_xb","r1","r1_ps4"})require(controllerPromptToken(name,c)=="rs_push","combat grenade shows right click");
   c.ropeContact=true;require(controllerPromptToken("lb_xb",c)=="lb_xb","rope hold does not advertise deploy trigger");
   const auto packed=packControllerPromptContext(c,100);require(unpackControllerPromptContext(packed,110).ropeContact,"rope context flag round trip");
   c.ropeContact=false;
   for(auto name:{"d_pad_up_xb","d_pad_up","d_pad_up_ps4"})require(controllerPromptToken(name,c)==(profile==hands::Profile::Index?"b_xb+ANALOG_R_UP":"y_xb+ANALOG_R_UP"),"hints show profile-specific modifier + right stick");
   require(controllerPromptToken("dpad_updown_ps4",c)==(profile==hands::Profile::Index?"b_xb+R_UPDOWN":"y_xb+R_UPDOWN"),"combined D-pad axes show modifier and stick");
   c.route=InputRoute::DocumentText;require(controllerPromptToken("L_UPDOWN",c)=="R_UPDOWN"&&controllerPromptToken("ANALOG_L_DOWN",c)=="ANALOG_R_DOWN","text scroll shows right stick");
   require(controllerPromptToken("ls_push",c)=="ls_push"&&controllerPromptToken("lb_xb",c)=="lb_xb","document actions do not inherit focus or rope");
   c.route=InputRoute::RetroGame;require(controllerPromptToken("d_pad_l_xb",c)=="ANALOG_L_LEFT","TV minigame shows left stick without Y");
   c.route=InputRoute::Boat;require(controllerPromptToken("select_xb",c)=="ls_push","vehicle horn shows left click");
   require(controllerPromptToken("lt_xb",c)=="lt_xb"&&controllerPromptToken("ls_push",c)=="ls_push","vehicle triggers/focus are not remapped");
   c.route=InputRoute::Cinema;for(auto name:{"ls_push","select_xb","lb_xb","rb_xb","d_pad_down_xb","L_UPDOWN"})require(controllerPromptToken(name,c)==name,"native menu non-face controls preserved");
   c.route=InputRoute::Gameplay;c.profiles={hands::Profile::Unknown,hands::Profile::Unknown};
   for(auto name:{"ls_push","select_xb","lb_xb","rb_xb","d_pad_down_xb"})require(controllerPromptToken(name,c)==name,"unknown hardware non-face glyphs unchanged");
  }
  puts("Controller prompt / production input round trips passed: Quest, Plus, Pro, Index, menus, gameplay and QTE.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--cinematic-actions")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);auto route=InputRoute::Combat;
   auto step=[&]{return mapper.update(s,route,options,100);};step();
   for(auto& h:s.hands){h.squeeze=1;h.squeezeForce=.3f;}
   s.hands[0].lower=true;require(step().contextInteract,"gameplay X sends native Y before authored event");
   route=InputRoute::CinematicActions;require(!step().contextInteract,"held X is not a fresh escape on cinematic entry");
   for(unsigned n=0;n<8;++n){
    s.hands[0].lower=false;require(!(step().pad.wButtons&XINPUT_GAMEPAD_Y),"escape release reaches native QTE");
    s.hands[0].lower=true;const auto out=step();
    require(out.contextInteract&&(out.pad.wButtons&XINPUT_GAMEPAD_Y)&&(out.pad.wButtons&XINPUT_GAMEPAD_X),"fresh X supplies escape and melee in authored scene despite held grips");
   }
   s.hands[0].lower=false;step();
   for(unsigned n=0;n<4;++n){
    s.hands[1].upper=true;auto out=step();require((out.pad.wButtons&XINPUT_GAMEPAD_A)&&!(out.pad.wButtons&XINPUT_GAMEPAD_B),"Quest B / Index right B preserves native A in QTE");
    s.hands[1].upper=false;require(!(step().pad.wButtons&XINPUT_GAMEPAD_A),"B release reaches native QTE");
    s.hands[1].lower=true;out=step();require((out.pad.wButtons&XINPUT_GAMEPAD_B)&&!(out.pad.wButtons&XINPUT_GAMEPAD_A),"Quest A / Index right A preserves native B in QTE despite grips");
    s.hands[1].lower=false;require(!(step().pad.wButtons&XINPUT_GAMEPAD_B),"A release reaches native QTE");
   }
   s=neutral(profile);step();s.hands[0].stick={.5f,.6f};s.hands[1].stick={0,1};auto out=step();
   require(!out.nextWeapon&&out.pad.sThumbRY>30000&&out.pad.sThumbLX>0&&out.pad.sThumbLY>0&&!(out.pad.wButtons&XINPUT_GAMEPAD_DPAD_UP),"QTE analog directions remain native, no weapon-cycle or menu navigation");
   s.hands[0].stick=s.hands[1].stick={};step();s.hands[1].trigger=.7f;
   require(step().pad.bRightTrigger>0,"QTE trigger is not reserved for menu laser");
   s.hands[1].trigger=0;s.hands[0].upper=true;s.hands[1].stick={0,1};out=step();
   require(!out.dpadLayer&&(out.pad.wButtons&XINPUT_GAMEPAD_X)&&!(out.pad.wButtons&XINPUT_GAMEPAD_DPAD_UP)&&out.pad.sThumbRY>30000&&!out.contextInteract,"QTE left Y sends native X without stealing analog direction for hints");
   // Every QTE face action must be reachable even if the whole hand cannot
   // rearm because a grip remains down at the scripted-camera transition.
   {
    MotionMapper qte;auto held=neutral(profile);auto& left=held.hands[0];
    left.squeeze=1;left.squeezeForce=.3f;
    auto lb=[&]{return qte.update(held,InputRoute::CinematicActions,options,100).pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER;};
    left.trigger=1;require(!lb(),"preheld trigger on QTE entry");
    left.trigger=0;require(!lb(),"released QTE trigger");
    left.trigger=1;require(lb(),"fresh rope QTE with grip held");
    left.trigger=0;require(!lb(),"rope QTE release");
    auto& right=held.hands[1];
    right.squeeze=1;right.squeezeForce=.3f;
    ++held.session;right.trigger=1;
    auto rotate=[&]{return qte.update(held,InputRoute::CinematicActions,options,100).pad;};
    require(!rotate().bRightTrigger,"preheld right trigger on cinematic entry");
    right.trigger=0;rotate();right.trigger=.75f;auto turn=rotate();
    require(turn.bRightTrigger==191&&(turn.wButtons&XINPUT_GAMEPAD_RIGHT_SHOULDER),"fresh right trigger supplies RT and RB with grip held");
    right.trigger=0;turn=rotate();
    require(!turn.bRightTrigger&&!(turn.wButtons&XINPUT_GAMEPAD_RIGHT_SHOULDER),"right rotation releases");
    ControllerPromptContext prompt{InputRoute::CinematicActions,{profile,profile},true};
    require(controllerPromptToken("lb_xb",prompt)=="lt_xb","rope QTE advertises trigger");
   }
   {
    MotionMapper edge;auto hand=neutral(profile);hand.hands[0].squeeze=1;hand.hands[0].squeezeForce=.3f;
    auto tick=[&]{return edge.update(hand,InputRoute::Gameplay,options,100,false,false,false,false,false,{},true);};
    hand.hands[0].upper=true;require(!(tick().pad.wButtons&XINPUT_GAMEPAD_X),"no preheld pull down");
    hand.hands[0].upper=false;tick();hand.hands[0].upper=true;auto pull=tick();
    require((pull.pad.wButtons&XINPUT_GAMEPAD_X)&&!pull.dpadLayer,"fresh ledge pull down with grip held");
   }
   for(unsigned face=0;face<4;++face){
    MotionMapper qte;auto held=neutral(profile);
    for(auto& h:held.hands){h.squeeze=1;h.squeezeForce=.3f;}
    auto press=[&](bool down){switch(face){case 0:held.hands[0].lower=down;break;case 1:held.hands[0].upper=down;break;case 2:held.hands[1].lower=down;break;case 3:held.hands[1].upper=down;break;}};
    const WORD expected[]{XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_X,XINPUT_GAMEPAD_X,XINPUT_GAMEPAD_B,XINPUT_GAMEPAD_A};
    constexpr WORD faces=XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B;
    auto tick=[&]{return qte.update(held,InputRoute::CinematicActions,options,100);};
    press(true);require(!(tick().pad.wButtons&faces),"preheld face rejected on QTE entry");
    for(unsigned n=0;n<6;++n){press(false);require(!(tick().pad.wButtons&faces),"real release reaches QTE");press(true);auto value=tick();
     require((value.pad.wButtons&faces)==expected[face]&&!value.dpadLayer&&!value.handsReady[face/2],"each fresh QTE face works independently of held grips");}
    held.focused=false;require(!(tick().pad.wButtons&faces),"QTE focus loss releases all face actions");held.focused=true;
    require(!(tick().pad.wButtons&faces),"focus recovery rejects held QTE face");press(false);tick();press(true);require(tick().pad.wButtons&expected[face],"fresh face after focus recovery");
    held.hands[face/2].tracked=false;require(!(tick().pad.wButtons&faces),"QTE tracked-hand loss releases its face action");held.hands[face/2].tracked=true;
    require(!(tick().pad.wButtons&faces),"tracking recovery rejects held QTE face");press(false);tick();press(true);require(tick().pad.wButtons&expected[face],"fresh face after tracking recovery");
    ++held.bindingsEpoch;require(!(tick().pad.wButtons&faces),"profile handoff rejects held QTE face");press(false);tick();press(true);require(tick().pad.wButtons&expected[face],"fresh face after profile handoff");
    ++held.session;require(!(tick().pad.wButtons&faces),"session handoff rejects held QTE face");press(false);tick();press(true);require(tick().pad.wButtons&expected[face],"fresh face after session handoff");
    require(!qte.update(held,InputRoute::CinematicActions,options,201).valid,"stale QTE input releases actions");
   }
   s=neutral(profile);route=InputRoute::Combat;step();s.hands[0].upper=true;s.hands[1].stick={0,1};out=step();
   require(out.dpadLayer&&(out.pad.wButtons&XINPUT_GAMEPAD_DPAD_UP)&&!(out.pad.wButtons&XINPUT_GAMEPAD_X),"normal gameplay Y still provides hints, never a punch");
   route=InputRoute::CinematicActions;
   s=neutral(profile);step();for(auto& h:s.hands){h.squeeze=1;h.squeezeForce=.3f;}
   out=step();require(out.meleeChord&&!(out.pad.wButtons&XINPUT_GAMEPAD_Y),"both grips retain physical melee reservation in QTE");
   s.hands[0].lower=true;out=step();require(out.contextInteract&&out.meleeChord,"escape face press coexists with both grips");
   s.focused=false;require(!step().pad.wButtons,"focus loss releases QTE buttons");s.focused=true;require(!step().contextInteract,"focus recovery cannot retrigger held X");
   s.hands[0].lower=false;step();s.hands[0].lower=true;require(step().contextInteract,"fresh X rearms independently after focus recovery");
   s.hands[0].tracked=false;require(!step().contextInteract,"lost tracking cannot mash escape");
   s.hands[0].tracked=true;require(!step().contextInteract,"tracking recovery needs face release");
   s.hands[0].lower=false;step();s.hands[0].lower=true;require(step().contextInteract,"fresh face press after tracking recovery");
   ++s.session;require(!step().contextInteract,"new session cannot inherit held escape");
   s=neutral(profile);step();route=InputRoute::Cinema;step();s.hands[0].lower=true;out=step();
   require((out.pad.wButtons&XINPUT_GAMEPAD_X)&&!out.contextInteract,"actual menu X remains native X");
   s.hands[0].lower=false;s.hands[0].upper=true;require(step().pad.wButtons&XINPUT_GAMEPAD_Y,"actual menu Y remains native Y");
   s.hands[0].upper=false;s.hands[1].lower=true;require(step().pad.wButtons&XINPUT_GAMEPAD_A,"pause A confirms");
   route=InputRoute::CinematicActions;require(!(step().pad.wButtons&XINPUT_GAMEPAD_B),"held pause confirm cannot become QTE evade");
   s.hands[1].lower=false;step();s.hands[1].lower=true;require(step().pad.wButtons&XINPUT_GAMEPAD_B,"fresh A after unpause uses action layout");
  }
  puts("Cinematic actions: Quest/Index escape mash, A/B action layout, held-grip release gates, analog/trigger preservation, melee and actual menu separation passed (offline).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--fingers")){
  for(const char* name:{"Move","GunMove","Crouch","Cover","Swim","StrafeMelee","Melee"}){
   const auto state=std::string(".?AV")+name+"@Player@@";
   require(proceduralFingerContext(classifyNativeBody(state),state),"free tracked gameplay permits finger poses");
  }
  for(const char* name:{"Edge","LedgeDrop","EdgeClimbUp","FallingGrab","FreeRope","WallRope","Grapple","GunMoveGrapple","OverHeadSwing","DragRope","Zipline","WallShimmy","ChimneySlide","StiffVine","DragEdge","Perch","EdgeAimNew","BoatDriving","TurretControl","Script","Death","FrontEnd","Entry"}){
   const auto state=std::string(".?AV")+name+"@Player@@";
   require(!proceduralFingerContext(classifyNativeBody(state),state),"native contacts/props/cinematics never receive finger poses");
  }
  require(!proceduralFingerContext(BodyContext::OnFoot,""),"unknown state cannot inherit gestures");
  ProceduralFingerPose left,right;
  auto step=[&](float grip,float trigger=0,bool touch=false,bool free=true,bool empty=true,bool tracked=true,bool ready=true,bool buttons=false){return left.update(free,empty,ready,tracked,buttons,touch,grip,trigger);};
  auto out=step(0);require(out.active&&out.curl==0&&!out.reserved,"empty hand starts relaxed without consuming actions");
  require(step(.45f).curl==.45f&&step(1).curl==1&&step(0).curl==0,"fist closes continuously and opens on release");
  require(step(.7f,0,false,true,true,true,false).curl==.7f,"visual grip does not wait for whole-hand action arming");
  require(right.update(true,true,true,true,false,false,.2f,0).curl==.2f&&step(.8f).curl==.8f,"hands have independent closure");
  out=step(1,0,true);require(out.active&&out.reserved&&!out.extension,"thumbrest chord arms from trigger neutral");
  out=step(1,.5f,true);require(out.curl==1&&out.extension==.5f,"trigger progressively extends middle finger inside fist");
  require(step(1,1,true).extension==1,"full trigger fully extends middle finger");
  out=step(1,1,false);require(out.active&&!out.extension&&out.reserved,"lifting thumb restores fist and keeps trigger release tail");
  require(!step(1,0,false).reserved,"trigger neutral clears cosmetic reservation");
  left={};require(!step(1,1,true).extension,"preheld trigger cannot instantly activate middle gesture");
  step(1,0,true);require(step(1,1,true).extension==1,"neutral rearms gesture");
  out=step(1,1,true,false);require(!out.active&&!out.reserved,"contact entry immediately clears pose and button reservation");
  require(!step(1,1,true).extension,"leaving contact with held trigger requires release");
  step(1,0,true);step(1,1,true);out=step(1,1,true,true,true,false);
  require(!out.active&&!out.reserved,"lost hand tracking clears pose and tail");
  step(1,0,true);step(1,1,true);out=step(1,1,true,true,false);
  require(!out.active&&out.reserved,"weapon pickup ends pose without converting cosmetic held trigger into a shot");
  require(!step(1,0,true,true,false).reserved,"weapon trigger release ends reservation");
  require(!step(1,0,true,true,true,true,true,true).extension,"other buttons cannot invoke cosmetic middle finger");
  require(!step(std::numeric_limits<float>::quiet_NaN()).active&&!step(1,std::numeric_limits<float>::infinity()).active,"invalid controls cannot write a pose");
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);mapper.update(s,InputRoute::Combat,options,100);
   for(auto& h:s.hands){h.squeeze=1;h.squeezeForce=.3f;}
   auto mapped=mapper.update(s,InputRoute::Combat,options,100);require(mapped.meleeChord,"both grips still reserve physical melee");
   ProceduralFingerPose pose;out=pose.update(true,true,mapped.handsReady[0],true,false,false,s.hands[0].squeeze,0);
   require(out.active&&out.curl==1&&!out.reserved,"both-grip physical melee retains the visible fist");
   s.hands[0].squeeze=.4f;s.hands[0].squeezeForce=.9f;
   require(pose.update(true,true,true,true,false,false,s.hands[0].squeeze,0).curl==.4f,"Index finger closure is squeeze, not pressure");
  }
  const auto reference=circlevr::normalize(circlevr::Quat{.133f,-.127f,.301f,.936f});
  auto sameRotation=[](circlevr::Quat a,circlevr::Quat b){return std::abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w)>.99999f;};
  require(sameRotation(proceduralFingerRotation(reference,.7f,0,0,false),reference),"released grip preserves character reference rotation");
  require(sameRotation(proceduralFingerRotation(reference,-1,1,1,true),reference),"metacarpal and thumb base remain unchanged");
  const auto closed=proceduralFingerRotation(reference,.7f,1,0,false);
  require(!sameRotation(closed,reference)&&sameRotation(closed,proceduralFingerRotation(reference,.7f,1,1,false)),"middle gesture never opens other fingers");
  const auto n=std::hypot(reference.x,reference.w);
  const auto lateral=reference*circlevr::Quat{-reference.x/n,0,0,reference.w/n};
  require(sameRotation(proceduralFingerRotation(reference,1.65f,1,1,true),lateral),"extended middle retains reference lateral orientation");
  for(float curl:{0.f,.25f,.5f,1.f})for(float extension:{0.f,.5f,1.f}){
   const auto q=proceduralFingerRotation(reference,1.65f,curl,extension,true);
   require(std::abs(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w-1)<.00001f,"finger rotation stays normalized");
  }
  puts("Fingers: analog independent fists, Circle middle gesture, melee coexistence, native-contact exclusions, tracking/pickup release and skeleton orientation passed (offline only).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--struggle")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::TouchPlus,hands::Profile::TouchPro,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);auto route=InputRoute::Combat;
   auto step=[&]{return mapper.update(s,route,options,100);};step();
   for(auto& h:s.hands){h.squeeze=1;h.squeezeForce=.3f;}
   auto out=step();require(out.meleeChord&&!(out.pad.wButtons&XINPUT_GAMEPAD_Y),"both grips alone reserve melee, not escape");
   s.hands[0].lower=true;out=step();
   require(out.contextInteract&&(out.pad.wButtons&XINPUT_GAMEPAD_Y)&&out.meleeChord&&!out.dpadLayer&&(out.pad.wButtons&XINPUT_GAMEPAD_X),"Quest X / Index A requests melee and retains escape while grips are held");
   require(step().contextInteract,"held face button preserves native level without auto-release pulses");
   route=InputRoute::Gameplay;require(!step().contextInteract,"held interaction cannot retrigger at route boundary");
   s.hands[0].lower=false;step();s.hands[0].lower=true;out=step();
   require(out.contextInteract&&!out.handsReady[0],"fresh X works despite grip blocking whole-hand handoff");
   s.focused=false;require(!step().contextInteract,"unfocused input releases escape");s.focused=true;
   require(!step().contextInteract,"focus recovery requires release of X itself");
   s.hands[0].lower=false;step();s.hands[0].lower=true;require(step().contextInteract,"X independently rearms while grips stay held");
   s.hands[0].tracked=false;require(!step().contextInteract,"tracking loss releases escape");s.hands[0].tracked=true;require(!step().contextInteract,"held X cannot reactivate on tracking recovery");
   s.hands[0].lower=false;step();s.hands[0].lower=true;require(step().contextInteract,"fresh X after tracking recovery");
   ++s.bindingsEpoch;require(!step().contextInteract,"controller profile handoff rejects held X");
   s.hands[0].lower=false;step();s.hands[0].lower=true;require(step().contextInteract,"fresh X after profile handoff");
   ++s.session;require(!step().contextInteract,"new session rejects held X");
   s.hands[0].lower=false;step();s.hands[0].lower=true;require(step().contextInteract,"fresh X after session handoff");
   require(!mapper.update(s,route,options,201).contextInteract,"stale tracking cannot escape");
   require(!step().contextInteract,"stale recovery rejects held X");
   s=neutral(profile);route=InputRoute::Combat;step();
   s.hands[0].upper=true;s.hands[1].stick={0,1};out=step();
   require(out.dpadLayer&&!out.contextInteract&&!out.nextWeapon&&(out.pad.wButtons&XINPUT_GAMEPAD_DPAD_UP)&&!(out.pad.wButtons&XINPUT_GAMEPAD_Y),"Quest Y / Index B is D-pad, not escape or weapon switch");
   s.hands[0].upper=false;require(!step().nextWeapon,"D-pad release cannot become weapon switch");
   s.hands[1].stick={};step();s.hands[0].lower=true;s.hands[1].stick={0,1};out=step();
   require(out.nextWeapon&&out.contextInteract&&!out.dpadLayer,"X does not reserve weapon selection as the old D-pad modifier");
   s=neutral(profile);route=InputRoute::Cinema;step();s.hands[0].lower=true;out=step();
   require((out.pad.wButtons&XINPUT_GAMEPAD_X)&&!out.contextInteract&&!out.dpadLayer,"native menu X unchanged");
   s.hands[0].lower=false;s.hands[0].upper=true;require(step().pad.wButtons&XINPUT_GAMEPAD_Y,"native menu Y unchanged");
   require(strugglePromptText(profile)!=nullptr,"supported controller has escape label");
  }
  require(!strcmp(strugglePromptText(hands::Profile::Touch),"Press X (left) to escape struggle"),"Quest label matches swapped binding");
  require(!strcmp(strugglePromptText(hands::Profile::Index),"Press A (left) to escape struggle"),"Index label matches swapped binding");
  require(!strugglePromptText(hands::Profile::Unknown),"unknown profile does not invent a button label");
  const StrugglePromptSample active{7,3,100,true};
  require(freshStrugglePrompt(active,7,3,100)&&freshStrugglePrompt(active,7,3,349),"live owned query shows escape hint");
  require(!freshStrugglePrompt(active,7,3,350)&&!freshStrugglePrompt(active,7,3,99),"stale or future query hides hint");
  require(!freshStrugglePrompt(active,8,3,110)&&!freshStrugglePrompt(active,7,4,110),"actor change or handle reuse hides hint");
  require(!freshStrugglePrompt({7,3,100,false},7,3,100)&&!freshStrugglePrompt({},7,3,100),"inactive or missing native query never shows hint");
  puts("Struggle: swapped Quest/Index X/A escape and Y/B D-pad, grip/focus/profile/session gates, native menu preservation and prompt lifetime passed (offline only).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--rope-swing")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index})for(const char* state:{".?AVFreeRope@Player@@",".?AVWallRope@Player@@"}){
   MotionMapper mapper;MotionMappingOptions options;RopeSwingInput swing;auto s=neutral(profile);uint64_t now=100;
   auto step=[&](bool enabled=true,const char* name=nullptr){
    s.tick=now+=16;auto mapped=mapper.update(s,InputRoute::Gameplay,options,now,false,attachedRope(name?name:state));auto pad=mapped.pad;
    swing.update(enabled,name?name:state,7,9,s,mapped,options,pad,now);return pad;
   };
   auto grip=[&](unsigned h,bool down){s.hands[h].squeeze=down?1.f:0.f;s.hands[h].squeezeForce=down?.3f:0.f;};
   step();s.hands[0].stick.y=1;auto pad=step();const auto forward=pad.sThumbLY;
   require(forward==32767&&!swing.active(7,9,s,now)&&ropeClimbAction(false,state,0,-1,false),"bare stick climbs attached rope");
   for(unsigned h=0;h<2;++h){
    grip(h,true);s.hands[1].upper=true;s.hands[0].trigger=.8f;pad=step();
    require(swing.active(7,9,s,now)&&pad.sThumbLY==forward,"either grip preserves full forward swing axis");
    require(!(pad.wButtons&(options.leftGrip|options.rightGrip))&&(pad.wButtons&XINPUT_GAMEPAD_A),"swing grip cannot also send LB/RB; jump retained");
    require(pad.bLeftTrigger>0&&!ropeClimbAction(true,state,0,-1,true),"swing suppresses even native LT climb without changing other actions");
    s.hands[0].stick.y=-1;pad=step();require(pad.sThumbLY==-forward&&!ropeClimbAction(false,state,0,1,true),"backward swing retains original axis");
    s.hands[0].stick={1,0};pad=step();require(pad.sThumbLX==32767&&!pad.sThumbLY,"side swing survives modifier");
    s.hands[0].stick={0,1};grip(h,false);s.hands[1].upper=false;s.hands[0].trigger=0;pad=step();
    require(!swing.active(7,9,s,now)&&pad.sThumbLY==forward&&ropeClimbAction(false,state,0,-1,false),"last grip release resumes climb without releasing stick");
   }
   grip(0,true);grip(1,true);step();grip(0,false);step();
   require(swing.active(7,9,s,now),"one remaining grip retains swing");
   require(!swing.active(8,9,s,now)&&!swing.active(7,10,s,now)&&!swing.active(7,9,s,now+101),"stale or other actor cannot inherit swing");
   auto changed=s;changed.session++;require(!swing.active(7,9,changed,now),"new XR session cannot inherit swing");
   changed=s;changed.bindingsEpoch++;require(!swing.active(7,9,changed,now),"profile changes cannot inherit swing");
   changed=s;changed.hands[1].tracked=false;require(!swing.active(7,9,changed,now),"lost held hand cannot keep swing active");
   pad=step(false);require(!swing.active(7,9,s,now)&&(pad.wButtons&options.rightGrip),"F8/native comparison does not consume grip");
   pad=step(true,".?AVEdge@Player@@");require(!swing.active(7,9,s,now)&&(pad.wButtons&options.rightGrip),"ledge contacts keep ordinary bindings");
   step();s.focused=false;step();require(!swing.active(7,9,s,now),"pause/focus loss clears modifier");
   s.focused=true;pad=step();require(!swing.active(7,9,s,now),"held grip requires neutral after lost focus");
   grip(1,false);s.hands[0].stick={};step();s.hands[0].stick.y=1;grip(1,true);step();
   require(swing.active(7,9,s,now),"fresh grip rearms after focus recovery");
   // Pressure/squeeze hysteresis comes from the production controller mapper.
   s.hands[1].squeeze=.5f;s.hands[1].squeezeForce=.15f;step();require(swing.active(7,9,s,now),"held grip survives threshold noise");
   s.hands[1].squeeze=.3f;s.hands[1].squeezeForce=.1f;step();require(!swing.active(7,9,s,now),"grip release below hysteresis returns to climb");
  }
  require(!ropeClimbAction(false,".?AVMove@Player@@",0,1,true)&&ropeClimbAction(true,".?AVMove@Player@@",0,1,true),"non-rope native results untouched");
  require(!ropeClimbAction(false,".?AVFreeRope@Player@@",1,.1f,false)&&!ropeClimbAction(false,".?AVWallRope@Player@@",0,0,false),"unmodified side swing and neutral remain native");
  // Verify requested movement independently by reconstructing the game's
  // world vector from remapped axes for unrelated authored/head headings.
  for(float yaw:{0.f,1.5707963f,-1.5707963f,3.1415926f})
   for(float oldYaw:{0.f,.73f,-2.4f})for(float pitch:{0.f,-.9f,.9f})
    for(auto stick:{circlevr::Vec3{0,-1,0},circlevr::Vec3{0,1,0},circlevr::Vec3{-1,0,0},circlevr::Vec3{1,0,0},circlevr::Vec3{.3f,-.4f,0},circlevr::Vec3{1,1,0}}){
     const auto view=circlevr::Quat::fromAxisAngle({0,1,0},yaw)*circlevr::Quat::fromAxisAngle({1,0,0},pitch)*circlevr::Quat::fromAxisAngle({0,0,1},.4f);
     const auto nativeYaw=circlevr::Quat::fromAxisAngle({0,1,0},oldYaw);
     const auto authored=nativeYaw*circlevr::Quat::fromAxisAngle({1,0,0},-.6f);
     float mapped[2]{};circlevr::Vec3 requested;
     require(ropeSwingAxes(stick.x,stick.y,view,authored,mapped,requested),"view-relative rope projection available");
     const float magnitude=std::min(std::hypot(stick.x,stick.y),1.f),len=std::hypot(stick.x,stick.y);
     const auto expected=circlevr::rotate(circlevr::Quat::fromAxisAngle({0,1,0},yaw),{-stick.x/len,0,-stick.y/len});
     const auto actual=circlevr::rotate(nativeYaw,{-mapped[0],0,-mapped[1]});
     require(std::abs(actual.x-expected.x*magnitude)<.0001f&&std::abs(actual.z-expected.z*magnitude)<.0001f,"native world swing matches current view at 90/180 degrees, including side/back");
     require(std::abs(std::hypot(mapped[0],mapped[1])-magnitude)<.0001f&&requested.y==0,"pitch/roll do not change analog swing strength or add climb");
    }
  float mapped[2]{8,9};circlevr::Vec3 requested{8,9,10};
  require(ropeSwingAxes(0,0,{},{},mapped,requested)&&!mapped[0]&&!mapped[1]&&requested==circlevr::Vec3{},"released stick cannot retain swing movement");
  require(!ropeSwingAxes(0,-1,{0,0,0,0},{},mapped,requested),"invalid view cannot remap rope");
  require(!ropeSwingAxes(std::numeric_limits<float>::quiet_NaN(),0,{},{},mapped,requested),"invalid axis cannot remap rope");
  require(!ropeSwingAxes(0,-1,{},circlevr::Quat::fromAxisAngle({1,0,0},1.5707963f),mapped,requested),"vertical authored camera cannot produce invalid axes");
  puts("Rope swing: Quest/Index grip routing, lifetime guards and view-relative native directions/analog strength passed (offline only).");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--traversal-handoff")){
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);
   mapper.update(s,InputRoute::Combat,options,100);
   s.hands[0].stick={.25f,1};s.hands[1].upper=true;
   auto out=mapper.update(s,InputRoute::Combat,options,100);const auto x=out.pad.sThumbLX,y=out.pad.sThumbLY;
   out=mapper.update(s,InputRoute::Gameplay,options,100);
   require(out.axesReady[0]&&out.pad.sThumbLX==x&&out.pad.sThumbLY==y,"held walk direction continues into climb without neutral");
   require(!(out.pad.wButtons&XINPUT_GAMEPAD_A),"held jump button cannot retrigger on route change");
     s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;
     s.hands[1].upper=false;mapper.update(s,InputRoute::Gameplay,options,100);
     s.hands[1].upper=true;out=mapper.update(s,InputRoute::Gameplay,options,100);
     require((out.pad.wButtons&XINPUT_GAMEPAD_A)&&!out.handsReady[1],"fresh B must jump despite unrelated grip blocking whole-hand rearm");
     s.focused=false;mapper.update(s,InputRoute::Gameplay,options,100);s.focused=true;
     require(!(mapper.update(s,InputRoute::Gameplay,options,100).pad.wButtons&XINPUT_GAMEPAD_A),"held B cannot jump when focus returns");
     s.hands[1].upper=false;mapper.update(s,InputRoute::Gameplay,options,100);s.hands[1].upper=true;
     require(mapper.update(s,InputRoute::Gameplay,options,100).pad.wButtons&XINPUT_GAMEPAD_A,"fresh B rearms independently after focus recovery");
     s.hands[1].upper=false;s.hands[1].squeeze=s.hands[1].squeezeForce=0;s.hands[0].stick={};
     mapper.update(s,InputRoute::Gameplay,options,100);s.hands[0].stick={.25f,1};
   s.hands[1].upper=false;mapper.update(s,InputRoute::Gameplay,options,100);
   out=mapper.update(s,InputRoute::Combat,options,100);
   require(out.axesReady[0]&&out.handsReady[0]&&out.pad.sThumbLX==x&&out.pad.sThumbLY==y,"held climb direction resumes walk and permits fresh grip without stick release");
   s.hands[0].stick={0,-1};mapper.update(s,InputRoute::Gameplay,options,100);
   out=mapper.update(s,InputRoute::Combat,options,100);require(out.pad.sThumbLY==-32767,"held backward direction survives drop/landing");
   out=mapper.update(s,InputRoute::Cinema,options,100);require(!out.axesReady[0]&&!out.pad.sThumbLY,"menus retain neutral gate");
   out=mapper.update(s,InputRoute::Combat,options,100);require(!out.axesReady[0]&&!out.pad.sThumbLY,"leaving menu with held stick cannot move");
   for(auto movie:{InputRoute::Cinema,InputRoute::CinematicActions}){
    s.hands[0].stick={0,1};s.hands[1].upper=true;
    mapper.update(s,movie,options,100,false,false,false,false,false,{},false,0,true);
    out=mapper.update(s,InputRoute::Combat,options,100);
    require(out.axesReady[0]&&out.pad.sThumbLY==32767&&!(out.pad.wButtons&XINPUT_GAMEPAD_A),"first gameplay poll resumes movement without replaying jump");
   }
   s.hands[0].stick={};mapper.update(s,InputRoute::Combat,options,100);s.hands[0].stick={0,1};
   s.focused=false;mapper.update(s,InputRoute::Combat,options,100);s.focused=true;
   require(!mapper.update(s,InputRoute::Combat,options,100).axesReady[0],"tracking loss still requires neutral direction");
   s.hands[0].stick={};mapper.update(s,InputRoute::Combat,options,100);s.hands[0].stick={0,1};
   require(!mapper.update(s,InputRoute::Boat,options,100).axesReady[0],"vehicle route cannot inherit forward locomotion");
  }
  puts("Quest/Index traversal direction continuity and button/session/vehicle neutral gates passed.");return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--combat")){
   for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
    MotionMapper mapper;MotionMappingOptions options;auto sample=neutral(profile);
    auto step=[&]{return mapper.update(sample,InputRoute::Combat,options,100,true,false,false,false,false,{},false,0,false,true);};
    step();sample.hands[1].squeeze=1;sample.hands[1].squeezeForce=1;
    require(!(step().pad.wButtons&XINPUT_GAMEPAD_Y),"right grip cannot drop carried heavy weapon");
    sample.hands[0].squeeze=1;sample.hands[0].squeezeForce=1;
    auto both=step();require(both.grips[0]&&both.grips[1]&&!(both.pad.wButtons&XINPUT_GAMEPAD_Y),"both grips retained without heavy drop");
    sample.hands[0].lower=true;require(step().pad.wButtons&XINPUT_GAMEPAD_Y,"deliberate heavy-weapon interaction remains available");
   }
   FreeCrouchShot shot;
   require(!shot.take(1,1,2,1,100,false,0),"unaccepted native trigger cannot fire");
   require(shot.take(1,1,2,1,100,true,0),"accepted crouch trigger fills empty queue once");
   require(!shot.take(1,1,2,1,100,true,0),"same accepted trigger cannot duplicate after dispatch");
   require(!shot.take(1,1,2,1,101,true,1)&&!shot.take(1,1,2,1,101,true,0),"native queued shot spends accepted ticket");
   require(shot.take(1,1,2,1,102,true,0),"next native accepted automatic-fire ticket can enqueue");
   require(shot.take(1,2,3,4,100,true,0),"new player and weapon generations cannot inherit stale ticket");
   // Equipped weapons reserve both grips for support + reload. A trigger
   // and reload pressed together must never turn into a punch or eat a shot.
   for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
    MotionMapper mapper;MotionMappingOptions options;auto s=neutral(profile);uint64_t now=100;
    auto step=[&](bool weapon=true){now+=20;s.tick=now;++s.sequence;return mapper.update(s,InputRoute::Combat,options,now,weapon);};
    step();s.hands[0].squeeze=1;s.hands[0].squeezeForce=.3f;step();
    s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;
    auto out=step();require(out.meleeArmed&&!out.meleeChord&&(out.pad.wButtons&XINPUT_GAMEPAD_Y),"armed reload is immediate with support grip held; grips only permit swing detection");
    s.hands[1].squeeze=s.hands[1].squeezeForce=0;
    require(!(step().pad.wButtons&XINPUT_GAMEPAD_Y),"armed grip release cannot send a delayed reload");
    s.hands[1].trigger=1;s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;
    out=step();require(!out.meleeChord&&out.pad.bRightTrigger==255&&!(out.pad.wButtons&XINPUT_GAMEPAD_Y),"both grips preserve fire and suppress simultaneous reload");
    s.hands[1].trigger=0;require(!(step().pad.wButtons&XINPUT_GAMEPAD_Y),"ending fire cannot convert held grip into an unexpected reload");
    s.hands[1].squeeze=s.hands[1].squeezeForce=0;step();
    s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;
    require(step().pad.wButtons&XINPUT_GAMEPAD_Y,"new right grip reloads without releasing left support");
    s.hands[1].trigger=1;require(step().pad.bRightTrigger==255,"shooting remains available during held reload grip");
    s.focused=false;require(!step().valid,"armed controls still reject focus loss");
    s.focused=true;require(!step().pad.bRightTrigger,"focus recovery rejects a held firing trigger");
   }
   // A firearm permits velocity melee without giving the grip chord control
   // of support/aim/fire. Exercise production detector cancellation/rearming
   // and mapper consumption across real press/release and tracking samples,
   // including an active cosmetic trigger on the free armed offhand.
   for(bool cosmetic:{false,true})for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
    MotionMapper mapper;MotionMappingOptions options;CombatSwing swing;
    ProceduralFingerPose offhand;ProceduralFingerOutput fingers;
    auto s=neutral(profile);uint64_t now=100;MappedMotion mapped;
    for(auto& h:s.hands)h.velocityValid=true;
    auto step=[&](){
     now+=20;s.tick=now;++s.sequence;
     mapped=mapper.update(s,InputRoute::Combat,options,now,true);
     fingers=offhand.update(true,true,mapped.handsReady[0],s.hands[0].tracked,false,
      s.hands[0].thumbRest,s.hands[0].squeeze,s.hands[0].trigger);
     return swing.update(s,testActor,mapped.meleeArmed,now,s.hands[1].trigger>=.1f);
    };
    step();s.hands[0].squeeze=1;s.hands[0].squeezeForce=.3f;s.hands[0].thumbRest=cosmetic;
    require(!step().down&&!mapped.meleeArmed,"support grip alone cannot arm an armed strike");
    s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;
    require(!step().down&&mapped.meleeArmed&&!mapped.meleeChord,"both armed grips permit detection but never trigger melee themselves");
    require(mapped.pad.wButtons&XINPUT_GAMEPAD_Y,"right grip still reloads while arming swing");
    for(int i=0;i<20;++i)require(!step().down,"quiet armed two-hand hold never punches");
    if(cosmetic){s.hands[0].trigger=1;require(!step().down&&fingers.reserved&&fingers.extension==1,"left cosmetic trigger alone never punches and does not disarm weapon melee");}
    s.hands[0].velocity={1.9f,0,0};require(!step().fired,"armed swing must exceed Circle threshold");
    s.hands[0].velocity={2.2f,0,0};
    require(step().fired==1,"left swing can request melee with firearm equipped");
    mapper.consumeGripInteraction();step();
    require(!(mapped.pad.wButtons&XINPUT_GAMEPAD_Y)&&mapped.grips[0]&&mapped.grips[1]&&!mapped.meleeChord,"velocity strike consumes reload only, never the held support grip");
    s.hands[1].trigger=1;
    require(!step().down&&mapped.pad.bRightTrigger==255,"fire immediately cancels armed melee pulse and preserves RT");
    for(int i=0;i<20;++i)require(!step().fired,"swing during firing cannot trigger melee");
    s.hands[1].trigger=0;
    for(int i=0;i<8;++i)require(!step().fired,"releasing fire with a fast hand cannot replay the blocked swing");
    s.hands[0].velocity={};step();step();s.hands[0].velocity={2.4f,0,0};
    require(step().fired==1,"slow then fresh swing rearms armed melee after firing");
    mapper.consumeGripInteraction();
    for(int i=0;i<6;++i)step();
    require(!(mapped.pad.wButtons&XINPUT_GAMEPAD_Y),"ending melee pulse cannot replay held reload");
    s.hands[1].squeeze=s.hands[1].squeezeForce=0;
    require(!step().down&&!mapped.meleeArmed,"right grip release disarms armed melee without releasing left");
    s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;step();
    require(mapped.pad.wButtons&XINPUT_GAMEPAD_Y,"fresh right grip reloads again while left support remains held");
    s.hands[0].velocity={};s.hands[1].velocity={};
    for(int i=0;i<20;++i)step();s.hands[1].velocity={0,0,-2.4f};
    require(step().fired==2,"dominant controller also requests armed melee");
    s.focused=false;require(!step().down,"tracking focus loss cancels armed melee pulse");
    s.focused=true;require(!step().down&&!mapped.meleeArmed,"held armed grips do not rearm through focus loss");
   }
  for(const char* state:{".?AVMove@Player@@",".?AVGunMove@Player@@",".?AVCover@Player@@",".?AVCrouch@Player@@"})
   require(controllerWeaponState(classifyNativeBody(state),state),"standing/cover/crouch share controller weapon and muzzle admission");
  for(const char* state:{".?AVSwim@Player@@",".?AVEdge@Player@@",".?AVFreeRope@Player@@",".?AVScript@Player@@",".?AVDeath@Player@@",".?AVStrafeMelee@Player@@"})
   require(!controllerWeaponState(classifyNativeBody(state),state),"weapon admission remains distinct from free hands and melee inputs");
  // Real boxing alternates StrafeMelee -> Melee -> StrafeMelee. A route
  // change here used to discard held grips and reset the punch recognizer.
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;CombatSwing strike;auto s=neutral(profile);uint64_t now=100;
   auto step=[&](const char* state){
    now+=20;s.tick=now;++s.sequence;
    const auto body=classifyNativeBody(state);
    const bool combat=combatInputState(body,state);
    const auto mapped=mapper.update(s,combat?InputRoute::Combat:InputRoute::Gameplay,options,now);
    if(s.hands[0].squeeze>0){
     require(mapped.meleeChord,"held boxing grips survive native stance/attack changes");
     require(!(mapped.pad.wButtons&(XINPUT_GAMEPAD_Y|XINPUT_GAMEPAD_RIGHT_SHOULDER)),"boxing chord cannot reload or throw a grenade");
    }
    return strike.update(s,testActor,combat&&mapped.meleeChord,now);
   };
   step(".?AVStrafeMelee@Player@@");
   for(auto& h:s.hands){h.squeeze=1;h.squeezeForce=.3f;h.velocityValid=true;}
   step(".?AVStrafeMelee@Player@@");step(".?AVStrafeMelee@Player@@");
   s.hands[0].velocity={2.2f,0,0};
   require(step(".?AVStrafeMelee@Player@@").fired==1,"first unarmed boxing strike is available in free stance");
   for(unsigned i=0;i<20;++i){s.hands[0].velocity={};step(".?AVMelee@Player@@");}
   s.hands[1].velocity={0,0,-2.4f};
   require(step(".?AVStrafeMelee@Player@@").fired==2,"next strike works after animation without releasing grips");
   s.hands[0].squeeze=s.hands[0].squeezeForce=0;
   require(!step(".?AVStrafeMelee@Player@@").down,"releasing one grip cancels boxing pulse");
  }
  for(const char* state:{".?AVEdge@Player@@",".?AVFreeRope@Player@@",".?AVWallRope@Player@@",".?AVSwim@Player@@",".?AVBoatDriving@Player@@",".?AVDeath@Player@@",".?AVScript@Player@@"}){
   require(!combatInputState(classifyNativeBody(state),state)&&!freeGroundPlayerState(state),"boxing routing cannot enable melee/roomscale in attached or scripted states");
  }
  require(combatInputState(BodyContext::Melee,".?AVMelee@Player@@")&&!freeGroundPlayerState(".?AVMelee@Player@@"),"native attack accepts strikes but owns its motion");
  for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
   MotionMapper mapper;MotionMappingOptions options;CombatSwing strike;auto s=neutral(profile);
   auto step=[&](uint64_t time){s.tick=time;++s.sequence;return mapper.update(s,InputRoute::Combat,options,time);};
   step(100);
   s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;
   require(!(step(110).pad.wButtons&XINPUT_GAMEPAD_Y),"chord grace prevents instant reload");
   s.hands[0].squeeze=1;s.hands[0].squeezeForce=.3f;
   auto m=step(140);require(m.meleeChord&&!(m.pad.wButtons&XINPUT_GAMEPAD_Y),"both grips reserve melee instead of reload");
   for(auto& h:s.hands)h.velocityValid=true;
   require(!strike.update(s,testActor,m.meleeChord,140).down,"no swing on initial tracking sample");
   step(160);strike.update(s,testActor,true,160);
   s.hands[0].velocity={2.1f,0,0};step(180);
   auto hit=strike.update(s,testActor,true,180);require(hit.fired==1&&hit.down,"left swing triggers Circle threshold");
   require(!strike.update(s,testActor,true,180).fired,"duplicate snapshot cannot strike twice");
   step(280);require(!strike.update(s,testActor,true,280).down,"pulse releases while hand stays fast");
   s.hands[0].velocity={};step(300);strike.update(s,testActor,true,300);
   s.hands[0].velocity={3,0,0};step(350);require(!strike.update(s,testActor,true,350).fired,"cooldown blocks another fast swing");
   for(uint64_t t=400;t<=600;t+=50){step(t);hit=strike.update(s,testActor,true,t);if(t==550)require(hit.fired==1,"held grips allow rearmed second stroke after cooldown");}
   require(!strike.update(s,testActor,false,610).down,"chord release cancels pulse");
   s.hands[0].velocity={};s.hands[1].velocity={};step(620);strike.update(s,testActor,true,620);step(640);strike.update(s,testActor,true,640);
   s.hands[1].velocity={0,0,-12};step(900);require(!strike.update(s,testActor,true,900).fired,"tracking gap cannot become a strike");
   s.hands[1].velocity={};step(920);strike.update(s,testActor,true,920);s.hands[1].velocity={0,0,-12};step(940);
   require(strike.update(s,testActor,true,940).fired==2,"right swing has no artificial high-speed ceiling");
   s.focused=false;require(!strike.update(s,testActor,true,950).down,"focus loss cancels pending melee");
   s=neutral(profile);step(1000); // neutral rearm after chord
   s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;step(1010);
   require(step(1170).pad.wButtons&XINPUT_GAMEPAD_Y,"right grip alone retains held interaction");
   s.hands[0].upper=true;s.hands[0].trigger=1;require(step(1180).pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB,"Y plus left trigger uses verified native mark bit");
   s.hands[0].upper=true;s.hands[1].stick={0,1};m=step(1190);
   require(m.dpadLayer&&!m.nextWeapon&&(m.pad.wButtons&XINPUT_GAMEPAD_DPAD_UP)&&!(m.pad.wButtons&XINPUT_GAMEPAD_X),"left Y supplies D-pad without melee");
   s.hands[0].upper=false;s.hands[1].stick={1,0};require(!step(1200).pad.sThumbRX,"leaving D-pad requires neutral before turn");
  }
  GameplayClicks clicks;
  using ClickContext=GameplayClickContext;
  clicks.update(true,true,true,false,false,ClickContext::OnFoot,100);
  clicks.update(true,true,true,false,true,ClickContext::OnFoot,110);
  require(clicks.update(true,true,true,false,false,ClickContext::OnFoot,120).grenade,"right click release requests grenade");
  clicks.update(true,true,true,false,false,ClickContext::OnFoot,300);
  clicks.update(true,true,true,true,false,ClickContext::OnFoot,310);
  require(clicks.update(true,true,true,false,false,ClickContext::OnFoot,320).journal,"left click release requests journal");
  clicks.update(true,true,true,false,false,ClickContext::OnFoot,500);
  clicks.update(true,true,true,false,true,ClickContext::OnFoot,510);
  clicks.update(true,true,true,true,true,ClickContext::OnFoot,530);
  auto r=clicks.update(true,true,true,true,false,ClickContext::OnFoot,1600);require(!r.journal&&!r.grenade,"staggered recenter release cannot throw");
  r=clicks.update(true,true,true,false,false,ClickContext::OnFoot,1620);require(!r.journal&&!r.grenade,"recenter cannot open journal");
  clicks.update(true,true,true,false,false,ClickContext::Vehicle,1790);
  require(clicks.update(true,true,true,true,false,ClickContext::Vehicle,1800).journal,"vehicle left click holds native horn");
  r=clicks.update(false,false,false,false,false,ClickContext::OnFoot,1810);require(!r.journal&&!r.grenade,"route loss clears clicks");
  clicks.update(true,true,true,false,false,ClickContext::Swimming,1900);
  r=clicks.update(true,true,true,true,false,ClickContext::Swimming,1910);
  require(r.nativeLeft&&!r.journal&&!r.grenade,"swimming forwards L3 on press without journal");
  require(clicks.update(true,true,true,true,false,ClickContext::Swimming,2410).nativeLeft,"swimming preserves L3 hold");
  r=clicks.update(true,true,true,false,false,ClickContext::Swimming,2420);
  require(!r.nativeLeft&&!r.journal,"swimming release never opens journal");
  clicks.update(true,true,true,true,false,ClickContext::Swimming,2430);
  r=clicks.update(true,true,true,true,false,ClickContext::OnFoot,2440);
  require(!r.nativeLeft&&!r.journal,"held L3 cannot cross swim-to-ground route");
  require(!clicks.update(true,true,true,false,false,ClickContext::OnFoot,2450).journal,"release after swim exit does not synthesize journal");
  clicks.update(true,true,true,true,false,ClickContext::OnFoot,2460);
  require(clicks.update(true,true,true,false,false,ClickContext::OnFoot,2470).journal,"fresh ground click still opens journal");
  r=clicks.update(true,true,true,true,false,ClickContext::Swimming,2480);
  require(!r.nativeLeft&&!r.journal,"swim entry cancels pending journal and requires click release");
  clicks.update(true,true,true,false,false,ClickContext::Swimming,2490);
  require(clicks.update(true,true,true,true,false,ClickContext::Swimming,2500).nativeLeft,"fresh swim click rearmed");
  r=clicks.update(true,true,true,true,true,ClickContext::Swimming,2510);
  require(!r.nativeLeft&&!r.journal&&!r.grenade,"recenter chord suppresses native swim click");
  r=clicks.update(true,true,true,true,false,ClickContext::Swimming,3520);
  require(!r.nativeLeft&&!r.journal&&!r.grenade,"staggered recenter release keeps L3 suppressed");
  clicks.update(true,true,true,false,false,ClickContext::Swimming,3530);
  require(clicks.update(true,true,true,true,false,ClickContext::Swimming,3540).nativeLeft,"swim click resumes after recenter release");
  r=clicks.update(true,false,true,true,false,ClickContext::Swimming,3550);
  require(!r.nativeLeft&&!r.journal,"lost left tracking releases native L3");
  require(!clicks.update(true,true,true,true,false,ClickContext::Swimming,3560).nativeLeft,"held click after tracking loss requires release");
  clicks.update(true,true,true,false,false,ClickContext::Swimming,3570);
  require(clicks.update(true,true,true,true,false,ClickContext::Swimming,3580).nativeLeft,"fresh click after tracking recovery works");
  r=clicks.update(false,false,false,true,false,ClickContext::Swimming,3590);
  require(!r.nativeLeft&&!r.journal&&!r.grenade,"focus or menu loss clears all click actions");
  puts("Combat controls: Quest/Index chord arbitration, Circle swing timing, tracking loss, D-pad and recenter/click conflicts passed. Hardware validation pending.");
  return 0;
 }
 if(argc==2&&!strcmp(argv[1],"--two-hand")){
  using namespace circlevr;
  for(float threshold:{.65f,.2f}){
   twohand::Grab g;
   require(!g.update(true,1,threshold,true),"held on entry cannot grab");
   g.update(true,0,threshold,true);
   require(!g.update(true,1,threshold,false)&&g.update(true,1,threshold,true),"held approach acquires immediately when contact becomes ready");
   g.update(true,0,threshold,true);
   require(g.update(true,1,threshold,true),"fresh near press grabs");
   auto atDistance=[&](float metres){return g.update(true,1,threshold,metres<=twohand::gripReachMetres,false,metres>twohand::gripReleaseMetres);};
   require(atDistance(.25f)&&atDistance(.3119f)&&!atDistance(.3121f)&&!atDistance(.25f)&&atDistance(.24f),"support releases at 31.2 cm and reacquires at 24 cm");
   require(g.update(true,1,threshold,false),"missing pose alone retains grip");
   require(!g.update(true,1,threshold,false,false,true)&&g.update(true,1,threshold,true),"distance releases support and held approach reattaches");
   require(!g.update(true,0,threshold,false),"release detaches regardless of distance");
   g.update(true,1,threshold,true);
   require(!g.update(false,1,threshold,true)&&!g.update(true,1,threshold,true),"tracking loss needs release");
   g.update(true,0,threshold,false);
   require(!g.update(true,1,threshold,false,true),"carried magazine owns hand temporarily");
   require(g.update(true,1,threshold,true,false),"inserted magazine immediately hands held grip to support");
  }
  const Pose primary{Quat::fromAxisAngle({0,1,0},.3f),{.2f,1.5f,-.4f}},frame{Quat::fromAxisAngle({0,1,0},1.2f),{2,.1f,-3}};
  for(Vec3 contact:{Vec3{.02f,.01f,.09f},Vec3{-.03f,.04f,.35f}}){
   const Vec3 off{.4f,1.4f,-.1f};const auto p=twohand::supportedWrist(primary,contact,off);
   require(length(p.position-primary.position)<.00001f,"support preserves primary position");
   require(dot(normalize(rotate(p.orientation,contact)),normalize(off-primary.position))>.99999f,"native support vector maps to hands");
   const auto a=compose(frame,p),b=twohand::supportedWrist(compose(frame,primary),contact,transformPoint(frame,off));
   require(length(rotate(a.orientation,contact)-rotate(b.orientation,contact))<.00001f,"stick turn and roomscale equivariance");
   const auto stock=twohand::gunstockWrist(primary,contact,off,Pose{{},{0,1.65f,-.45f}},1);
   require(length(stock.position-primary.position)<.00001f&&std::isfinite(stock.orientation.w),"gunstock keeps hand position");
   for(bool useStock:{false,true}){
    auto pistol=twohand::heldWrist(primary,contact,off,Pose{{},{0,1.65f,-.45f}},1,false,useStock);
    require(length(rotate(pistol.orientation,{0,0,1})-rotate(primary.orientation,{0,0,1}))<.00001f&&length(pistol.position-primary.position)<.00001f,"pistol follows dominant controller even with stock enabled");
   }
  }
  require(twohand::grabDistance({.2f,0,.6f},{0,0,0},{0,0,.35f},{0,0,.8f})<.24f,"barrel contact outside small grip sphere can acquire");
  require(twohand::grabDistance({.4f,0,.6f},{0,0,0},{0,0,.35f},{0,0,.8f})>.24f,"distant hand does not acquire");
  puts("two-hand: Quest/Index grip lifecycle, pistol/rifle support geometry, rigid frame transport and stock position passed");return 0;
 }
 MotionMappingOptions options;MotionMapper m;auto s=neutral(hands::Profile::Touch);
 m.update(s,InputRoute::Gameplay,options,100);
 s.hands[0].lower=s.hands[0].upper=s.hands[1].lower=s.hands[1].upper=true;s.hands[0].trigger=.5f;s.hands[1].trigger=1;
 auto out=m.update(s,InputRoute::Gameplay,options,100);
 require((out.pad.wButtons&0xf000)==0xb000&&!out.pad.bLeftTrigger&&out.pad.bRightTrigger==255,"Touch faces and right fire unchanged; LT below rope threshold cannot aim");
 s=neutral(hands::Profile::Touch);s.hands[0].upper=true;s.hands[1].stick={-1,0};out=m.update(s,InputRoute::Gameplay,options,100);
 require(out.dpadLayer&&(out.pad.wButtons&XINPUT_GAMEPAD_DPAD_LEFT)&&!out.pad.sThumbRX&&!(out.pad.wButtons&XINPUT_GAMEPAD_RIGHT_THUMB),"D-pad layer consumes turning and RS");
 s.hands[0].upper=false;require(!m.update(s,InputRoute::Gameplay,options,100).pad.sThumbRX,"leaving D-pad cannot cause an accidental turn");
 s=neutral(hands::Profile::Touch);s.hands[0].stick={.1f,.1f};out=m.update(s,InputRoute::Gameplay,options,100);require(!out.pad.sThumbLX&&!out.pad.sThumbLY,"radial deadzone");
 auto diagonal=motionDeadzone({1,1},.18f);require(std::abs(std::hypot(diagonal.x,diagonal.y)-1)<.001f,"diagonal bound");
 s=neutral(hands::Profile::Touch);s.hands[1].tracked=false;m.update(s,InputRoute::Gameplay,options,100);s.hands[1].tracked=true;s.hands[1].trigger=1;
 out=m.update(s,InputRoute::Gameplay,options,100);require(out.handsReady[0]&&!out.handsReady[1]&&!out.pad.bRightTrigger,"one-hand reacquisition cannot fire held trigger");
 s.hands[1].trigger=0;m.update(s,InputRoute::Gameplay,options,100);s.hands[1].trigger=1;require(m.update(s,InputRoute::Gameplay,options,100).pad.bRightTrigger==255,"release then press rearms");
 ++s.bindingsEpoch;require(!m.update(s,InputRoute::Gameplay,options,100).pad.bRightTrigger,"profile change neutral gate");
 require(!m.update(s,InputRoute::Gameplay,options,201).valid,"stale input gate");
 s=neutral(hands::Profile::Index);s.hands[0].squeeze=1;s.hands[1].squeeze=1;MotionMapper index;
 require(index.update(s,InputRoute::Gameplay,options,100).handsReady[0],"Index closed fingers without pressure can arm");
 s.hands[0].squeezeForce=.25f;out=index.update(s,InputRoute::Gameplay,options,100);require(out.grips[0]&&!(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER),"Index pressure grip independent of rope");
 s.hands[0].squeezeForce=.15f;require(index.update(s,InputRoute::Gameplay,options,100).grips[0],"grip hysteresis holds");
 s.hands[0].squeezeForce=.1f;require(!index.update(s,InputRoute::Gameplay,options,100).grips[0],"grip hysteresis releases");
 s.hands[0].trackpadTouch=true;s.hands[0].trackpadForce=.7f;
 require(index.update(s,InputRoute::Gameplay,options,100).pad.wButtons&XINPUT_GAMEPAD_START,"Index pause without system button");
 s=neutral(hands::Profile::Index);index.update(s,InputRoute::Cinema,options,100);s.hands[0].stick={0,1};out=index.update(s,InputRoute::Cinema,options,100);
 require((out.pad.wButtons&XINPUT_GAMEPAD_DPAD_UP)&&!out.pad.sThumbLY,"menu does not send duplicate stick navigation");
 s=neutral(hands::Profile::Index);index.update(s,InputRoute::Vehicle,options,100);s.hands[1].stick={1,0};s.hands[1].click=true;out=index.update(s,InputRoute::Vehicle,options,100);
 require(!out.dpadLayer&&out.pad.sThumbRX==32767&&(out.pad.wButtons&XINPUT_GAMEPAD_RIGHT_THUMB),"vehicle native camera and RS retained");
 for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
  MotionMapper boat;s=neutral(profile);boat.update(s,InputRoute::Boat,options,100);
  s.hands[0].stick={.8f,.5f};s.hands[0].trigger=.4f;s.hands[1].trigger=.7f;s.hands[1].click=true;
  out=boat.update(s,InputRoute::Boat,options,100);
  require(out.pad.sThumbLX>0&&!out.pad.sThumbLY&&out.pad.bLeftTrigger==102&&out.pad.bRightTrigger==178&&!out.dpadLayer,"boat steering/triggers are independent on both controller profiles");
 }
 BoatViewClick boatClick;
 for(auto profile:{hands::Profile::Touch,hands::Profile::Index}){
  MotionMapper combat;s=neutral(profile);combat.update(s,InputRoute::Combat,options,100);
  s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;s.hands[1].trigger=1;
  out=combat.update(s,InputRoute::Combat,options,100);
  require(!out.pad.bLeftTrigger&&out.pad.bRightTrigger==255&&!(out.pad.wButtons&XINPUT_GAMEPAD_Y)&&!(out.pad.wButtons&XINPUT_GAMEPAD_RIGHT_SHOULDER),"right grip chord grace, never aim or RB");
  s.hands[0].upper=true;s.hands[0].trigger=1;out=combat.update(s,InputRoute::Combat,options,100);
  require(!out.pad.bLeftTrigger&&(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB),"left trigger carries native mark LS, never aim");
  s.hands[1].squeeze=s.hands[1].squeezeForce=0;out=combat.update(s,InputRoute::Combat,options,100);
  require(!out.pad.bLeftTrigger&&(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB),"left trigger cannot hold aim after right grip release");
  s.hands[0].trigger=.4f;require(combat.update(s,InputRoute::Combat,options,100).pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB,"combat trigger hysteresis holds");
  s.hands[0].trigger=.3f;require(!(combat.update(s,InputRoute::Combat,options,100).pad.wButtons&XINPUT_GAMEPAD_LEFT_THUMB),"combat trigger hysteresis releases");
  s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;s.hands[1].tracked=false;
  require(!(combat.update(s,InputRoute::Combat,options,100).pad.wButtons&XINPUT_GAMEPAD_Y),"lost firing hand releases interact/reload");
  s.hands[1].tracked=true;require(!(combat.update(s,InputRoute::Combat,options,100).pad.wButtons&XINPUT_GAMEPAD_Y),"held grip cannot rearm after tracking loss");
  s=neutral(profile);combat.update(s,InputRoute::Combat,options,100);s.hands[1].stick={0,1};
  out=combat.update(s,InputRoute::Combat,options,100);
  require(out.nextWeapon&&!out.pad.sThumbRX&&!out.pad.sThumbRY,"up emits a single weapon cycle without view rotation");
  require(!combat.update(s,InputRoute::Combat,options,100).nextWeapon,"holding up cannot repeat weapon cycle");
  s.hands[1].stick={0,.4f};require(!combat.update(s,InputRoute::Combat,options,100).nextWeapon,"partial release cannot rearm");
  s.hands[1].stick={0,0};combat.update(s,InputRoute::Combat,options,100);s.hands[1].stick={0,1};
  require(combat.update(s,InputRoute::Combat,options,100).nextWeapon,"return to neutral rearms weapon cycle");
  for(auto route:{InputRoute::Combat,InputRoute::Gameplay,InputRoute::Vehicle,InputRoute::Boat}){
   s.hands[1].stick={0,0};s.hands[0].squeeze=s.hands[1].squeeze=1;s.hands[0].squeezeForce=s.hands[1].squeezeForce=.3f;
   combat.update(s,route,options,100);s.hands[1].stick={0,1};
   require(combat.update(s,route,options,100).nextWeapon,"weapon choice remains available with both grips held across gameplay routes");
   require(!combat.update(s,route,options,100).nextWeapon,"route handoff cannot repeat held weapon choice");
  }
  s=neutral(profile);combat.update(s,InputRoute::Combat,options,100);s.hands[0].upper=true;s.hands[1].stick={0,1};
  out=combat.update(s,InputRoute::Combat,options,100);
  require(!out.nextWeapon&&(out.pad.wButtons&XINPUT_GAMEPAD_DPAD_UP),"D-pad up cannot also cycle weapon");
  s.hands[0].upper=false;require(!combat.update(s,InputRoute::Combat,options,100).nextWeapon,"D-pad release at up cannot cycle weapon");
  s=neutral(profile);combat.update(s,InputRoute::Combat,options,100);s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;
  require(!combat.update(s,InputRoute::Gameplay,options,100).pad.wButtons,"held combat grip cannot become rope RB at handoff");
  s=neutral(profile);combat.update(s,InputRoute::Gameplay,options,100);s.hands[0].trigger=1;s.hands[1].squeeze=1;s.hands[1].squeezeForce=.3f;
  out=combat.update(s,InputRoute::Gameplay,options,100);
  require(!out.pad.bLeftTrigger&&(out.pad.wButtons&XINPUT_GAMEPAD_LEFT_SHOULDER)&&(out.pad.wButtons&XINPUT_GAMEPAD_RIGHT_SHOULDER),"unattached traversal LT deploys rope while right grip retains native action");
 }
 require(!boatClick.update(true,true,false)&&!boatClick.update(true,false,false),"held boat-view click on entry cannot toggle");
 boatClick.update(true,true,false);boatClick.update(true,true,true);
 require(!boatClick.update(true,false,false),"both-stick recenter cancels boat toggle even with staggered presses");
 boatClick.update(true,true,false);require(boatClick.update(true,false,false),"one deliberate boat view click toggles on release");
 boatClick.update(true,true,false);boatClick.update(false,false,false);
 require(!boatClick.update(true,false,false),"context loss cancels pending boat view switch");
 // A frozen cinematic camera still belongs to the pause menu. Loading and
 // active films must never acquire mouse ownership from a visible OS cursor.
 for(const char* camera:{"CameraControlAnimated","CameraControlCinema","CameraControlManual","CameraControlStrafe"}){
  SceneSample scene;strcpy_s(scene.name,camera);scene.kind=NativeScene::Paused;
  require(menuPointerContext(scene),"pause pointer survives every frozen camera type");
  scene.kind=NativeScene::GameplayCandidate;require(!menuPointerContext(scene,true),"gameplay never inherits the menu pointer");
  scene.kind=NativeScene::Cutscene;require(!menuPointerContext(scene,true),"a film is not an interactive menu");
  scene.mainMenu=true;require(menuPointerContext(scene),"verified title menu permits an animated backdrop");
  scene.loading=true;require(!menuPointerContext(scene,true),"loading cannot receive a click from the preceding menu");
 }
 SceneSample menu;menu.kind=NativeScene::Unknown;strcpy_s(menu.name,"CameraControlManual");
 menu.manager=100;menu.generation=1;menu.controller=200;menu.controllerHandle=300;menu.controllerGeneration=4;
 require(menuPointerContext(menu),"hidden Windows cursor does not disable a manual-camera menu");
 MenuPanelLease lease;require(!lease.matches(menu,7),"no pointer plane before first image");lease.set(menu,7);
 for(unsigned delayedFrame=0;delayedFrame<10;++delayedFrame)require(lease.matches(menu,7),"missing fresh images preserve the displayed plane");
 auto next=menu;next.controllerGeneration++;
 require(!lease.matches(next,7),"recycled camera address cannot reuse pointer plane");
 next=menu;next.generation++;require(!lease.matches(next,7),"recycled scene manager cannot reuse pointer plane");
 next=menu;next.kind=NativeScene::GameplayCandidate;require(!lease.matches(next,7),"menu exit invalidates the plane before next GPU image");
 next=menu;next.loading=true;require(!lease.matches(next,7),"loading invalidates the plane");
 require(!lease.matches(menu,8),"recenter invalidates old geometry");
 next=menu;next.dt=.123f;require(lease.matches(next,7),"frame delta alone does not rearm the pointer");
 lease.clear();require(!lease.matches(menu,7),"tracking/recenter can revoke retained geometry");
 require(frameGenerationInteractiveMenu(true,3)&&!frameGenerationInteractiveMenu(false,3),"only verified cinema title presentation bypasses FG");
 for(unsigned presentation:{0,1,2,4})require(!frameGenerationInteractiveMenu(true,presentation),"films, puzzles and 3D Cinema gameplay keep FG");
 require(frameGenerationCaptureForRoute(false,false),"gameplay captures guides normally");
 require(!frameGenerationCaptureForRoute(false,true),"title menu lifts the half-rate producer cap and guide copies");
 require(frameGenerationCaptureForRoute(false,false),"leaving menu re-enables guide capture before guides exist");
 require(!frameGenerationCaptureForRoute(true,false)&&!frameGenerationCaptureForRoute(true,true),"F11 bypass survives either route transition");
 circlevr::menu::Panel panel{{{0,0,0,1},{0,0,-2}},4,2};
 auto hit=circlevr::menu::intersectPanel(panel,circlevr::Pose{});
 require(hit&&std::abs(hit->u-.5f)<.0001f&&std::abs(hit->v-.5f)<.0001f,"laser hits displayed panel centre");
 require(!circlevr::menu::intersectPanel(panel,{0,0,-3},{0,0,1}),"panel cannot be clicked from behind");
 hit=circlevr::menu::intersectPanel(panel,{2,1,0},{0,0,-1});
 require(hit&&hit->u==1&&hit->v==0,"panel corner uses top-left image coordinates");
 require(circlevr::menu::cursorPixel(1,1,2496,1560)==circlevr::menu::CursorPixel{2495,1559},"cursor clamps to current dimensions");
 require(std::abs(circle::motor::imageCoordinate(.5f,100,800,1000)-.5f)<.0001f,"cropped quad maps to full image");
 MenuTrigger click;require(!click.update(true,true,1,1,1,1)&&!click.update(true,true,1,1,1,1),"held trigger cannot click on menu entry");
 click.update(true,true,0,1,1,1);require(click.update(true,true,1,1,1,1)==1,"released trigger then press clicks");
 require(click.update(true,false,1,1,1,1)==-1&&!click.update(true,true,1,1,1,1),"ray miss releases and needs neutral rearm");
 click.update(true,true,0,1,1,1);click.update(true,true,1,1,1,1);
 require(click.update(true,true,1,1,2,1)==-1&&!click.update(true,true,1,1,2,1),"profile change releases held click");
 click.update(true,true,0,1,2,1);click.update(true,true,1,1,2,1);
 require(click.update(true,true,1,1,2,2)==-1,"reanchoring releases click");
 puts("Motion mapper and Circle menu ray/trigger checks passed. No hardware/runtime test.");return 0;
}catch(const std::exception& e){fprintf(stderr,"Motion mapper FAILED: %s\n",e.what());return 1;}}

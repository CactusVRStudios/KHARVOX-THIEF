// Exercise the production scope and skinning callback with owned local buffers.
// The native cache refresh is a fixture; no game process or injection is used.
#include "../src/weapon_grip.cpp"
#include <cstdio>
#include <stdexcept>
#include <fstream>
void logf(const char*,...){}
bool lostLegacyFirstPersonActive(){return false;}
uint32_t thief::equippedLegacyAttachmentType(uintptr_t,uint32_t type){return type;}
namespace thief {
void manualReloadNativeRendererReady(bool){}
void manualCockingRendererReady(bool){}
void reloadPartSkinning(uintptr_t){}
void restoreReloadPartSkinning(uintptr_t){}
void reloadPartDeferred(uintptr_t,uintptr_t){}
void restoreReloadPartDeferred(uintptr_t){}
NativePlayerSample fixture;uintptr_t equipped{},weaponNode{};FingerGestureSample freeGesture;
NativePlayerSample observeNativePlayer(uintptr_t,bool){return fixture;}
NativePlayerSample observeNativePlayer(){return fixture;}
bool unarmedFingerGesture(const NativePlayerSample&){return false;}
FingerGestureSample fingerGesture(const NativePlayerSample&){return freeGesture;}
bool firstPersonActive(){return true;}
uintptr_t activeControllerWeapon(const NativePlayerSample&){return equipped;}
uintptr_t controllerWeaponIdentity(const NativePlayerSample&,uintptr_t w){return w==equipped?weaponNode:0;}
int slot=1;
int controllerWeaponSlot(const NativePlayerSample&,uintptr_t){return slot;}
bool rightAttached=true;
bool controllerWeaponPrimaryAttached(const NativePlayerSample&,uintptr_t){return rightAttached;}
bool firstPersonView(const NativePlayerSample&,circlevr::Pose&){return false;}
unsigned refreshCount{};std::vector<unsigned> refreshed;
void fixtureRefresh(uintptr_t,const World*,unsigned index){++refreshCount;refreshed.push_back(index);}
World nativeWrists[2]{};
const World* fixtureJoint(uintptr_t,unsigned index){return index<2?&nativeWrists[index]:nullptr;}
}
void require(bool v,const char* msg){if(!v)throw std::runtime_error(msg);}
static_assert(thief::inventoryWeaponClass(0x140000000,0x142946aa8)); // RPG
static_assert(thief::inventoryWeaponClass(0x140000000,0x14294a9e8));
static_assert(!thief::inventoryWeaponClass(0x140000000,0x142949130)); // empty-hand placeholder
thief::State checkNativePistolReference(){
 using namespace thief;
 std::ifstream file("research/cold-grip-r037/pistol-reference-fixture.bin",std::ios::binary);
 require(bool(file),"native capture fixture opens");
 auto read=[&](auto& value){file.read(reinterpret_cast<char*>(&value),sizeof(value));require(bool(file),"complete captured fixture");};
 State rig;unsigned count{};read(count);require(count==38,"captured finger count");
 read(rig.palmBind);read(rig.palmInverseBind);read(rig.referencePalms);read(rig.referenceWrists);
 std::vector<Matrix> native;rig.mirrorQualified=rig.gestureQualified=true;
 for(unsigned i=0;i<count;++i){Finger f{};read(f.nameHash);read(f.hand);read(f.partner);read(f.parent);
  read(f.reference);read(f.bind);read(f.inverseBind);Matrix expected;read(expected);native.push_back(expected);rig.fingers.push_back(f);}
 const auto originalRig=rig;
 Profile p;p.primaryReady=true;p.primaryPalm=rig.referencePalms[1];
 p.primaryProp={{1,1,1,0},Quat::identity(),{.0092f,.0243f,-.0421f},0};
 require(bootstrapPistolSupport(rig,p)&&p.referenceSupport&&p.supportReady&&!p.aimedSupport,"cold native crouch acquires usable reference without fake aimed calibration");
 float error{};
 for(unsigned i=0;i<count;++i)for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)
  error=std::max(error,std::abs(p.supportFingers[i].m[r][c]-native[i].m[r][c]));
 require(error<.002f,"rebuilt reference reproduces recorded native finger skinning, without copying avatar bind matrices");
 require(std::abs(circlevr::length(p.support.position)-.102213f)<.001f,"confirmed native pistol wrist distance");
 require(p.referencePrimary&&p.primaryReady&&p.ready,"cold reference includes primary contact and ready finger data");
 Profile leftPistol;
 require(bootstrapPistolSupport(rig,leftPistol,0),"left pistol reference fits the recorded skeleton");
 require(circlevr::length(p.support.position+leftPistol.support.position)<.001f &&
         circlevr::length(p.primaryProp.position+leftPistol.primaryProp.position)<.001f,
         "left pistol support and primary positions mirror in wrist space");
 const auto relativeRotation=circlevr::conjugate(p.primaryProp.rotation)*leftPistol.primaryProp.rotation;
 require(std::abs(relativeRotation.x)>.999f&&std::abs(relativeRotation.w)<.001f,
         "left pistol prop retains native longitudinal basis correction");
 const auto adultPrimary=p.primaryProp;
 Profile authored;authored.primaryReady=authored.primaryAuthored=true;authored.primaryProp=p.primaryProp;authored.primaryProp.position.x+=.02f;
 const auto authoredProp=authored.primaryProp;
 require(bootstrapPistolSupport(rig,authored)&&!authored.referencePrimary&&!memcmp(&authored.supportProp,&authoredProp,sizeof(Local)),"independent per-weapon primary contact takes precedence over pistol reference");
 const auto kept=p.support;require(!bootstrapPistolSupport(rig,p)&&!memcmp(&p.support,&kept,sizeof(kept)),"existing bootstrap is not recaptured every frame");
 // A smaller playable avatar must get its own hand lengths and bind space.
 for(auto& palm:rig.referencePalms)palm.position=palm.position*.8f;
 for(unsigned h=0;h<2;++h)for(unsigned row=0;row<3;++row){rig.palmBind[h].m[row][3]*=.8f;rig.palmInverseBind[h].m[row][3]*=.8f;}
 for(auto& f:rig.fingers){f.reference.position=f.reference.position*.8f;for(unsigned row=0;row<3;++row){f.bind.m[row][3]*=.8f;f.inverseBind.m[row][3]*=.8f;}}
 Profile childProfile;childProfile.primaryReady=true;childProfile.primaryProp=p.primaryProp;
 require(bootstrapPistolSupport(rig,childProfile)&&std::abs(circlevr::length(childProfile.support.position)/circlevr::length(kept.position)-.8f)<1e-5f,"child-sized rig gets scaled contact");
 require(circlevr::length(childProfile.primaryProp.position-adultPrimary.position*.8f)<1e-6f,"cold primary contact fits the current avatar size");
 rig.fingers[0].nameHash^=1;Profile rejected;rejected.primaryReady=true;rejected.primaryProp=p.primaryProp;
 require(!bootstrapPistolSupport(rig,rejected)&&!rejected.supportReady,"unknown finger layout cannot receive another rig's reference");
 printf("Native pistol fixture: finger reconstruction maximum error %.6f; cold start, avatar scale and layout rejection passed.\n",error);
 return originalRig;
}
int main(int argc,char** argv){try{
 using namespace thief;
 if(argc==2&&!strcmp(argv[1],"--layout")){
  printf("State size=%zu player=%zu handle=%zu anim=%zu skeleton=%zu asset=%zu profiles=%zu generation=%zu currentWeapon=%zu capture=%zu supportHeld=%zu\n",sizeof(State),offsetof(State,player),offsetof(State,handle),offsetof(State,anim),offsetof(State,skeleton),offsetof(State,asset),offsetof(State,profiles),offsetof(State,generation),offsetof(State,currentWeapon),offsetof(State,capture),offsetof(State,supportHeld));
  printf("Profile size=%zu handle=%zu generation=%zu prop=%zu ready=%zu palms=%zu supportCandidate=%zu support=%zu primaryToWeapon=%zu supportReady=%zu supportProp=%zu aimedCandidate=%zu aimedSince=%zu aimedLast=%zu aimedSupport=%zu primaryPalm=%zu primaryProp=%zu primaryReady=%zu\n",sizeof(Profile),offsetof(Profile,handle),offsetof(Profile,generation),offsetof(Profile,prop),offsetof(Profile,ready),offsetof(Profile,palms),offsetof(Profile,supportCandidate),offsetof(Profile,support),offsetof(Profile,primaryToWeapon),offsetof(Profile,supportReady),offsetof(Profile,supportProp),offsetof(Profile,aimedCandidate),offsetof(Profile,aimedSince),offsetof(Profile,aimedLast),offsetof(Profile,aimedSupport),offsetof(Profile,primaryPalm),offsetof(Profile,primaryProp),offsetof(Profile,primaryReady));
  return 0;
 }
 auto pistolRig=checkNativePistolReference();
 if(argc==2&&!strcmp(argv[1],"--pistol-contacts")){
  Profile p;require(bootstrapPistolSupport(pistolRig,p,1),"reference pistol support");
  const auto gun=circlevr::inverse(p.primaryToWeapon);
  const auto rear=circlevr::transformPoint(gun,p.palms[1].position);
  const auto front=circlevr::transformPoint(gun,circlevr::transformPoint(p.support,p.palms[0].position));
  printf("%.7f %.7f %.7f %.7f %.7f %.7f\n",rear.x,rear.y,rear.z,front.x,front.y,front.z);
  return 0;
 }
 for(const auto& fit:legacyGripFits)for(unsigned main=0;main<2;++main){
  Profile cold;
  require(bindLegacyGrip(fit,pistolRig,cold,main)&&cold.primaryReady&&cold.supportReady,"F90 binds without a previous grip or aimed animation");
  const auto gunFromPrimary=circlevr::inverse(cold.primaryToWeapon);
  const auto rear=circlevr::transformPoint(gunFromPrimary,cold.palms[main].position);
  const auto front=circlevr::transformPoint(gunFromPrimary,circlevr::transformPoint(cold.support,cold.palms[1-main].position));
  require(circlevr::length(rear-fit.palm(true,main))<.00001f&&circlevr::length(front-fit.palm(false,1-main))<.00001f,"both palms meet the fitted grips on first equip");
  if(fit.type==0x27617d0d){
   // Index joints measured in Chloe's right palm space. Her qualified left
   // skeleton has inverted local translations, as checked during rig setup.
   const float side=main==1?1.f:-1.f;
   const auto modelFromPalm=circlevr::conjugate(cold.primaryProp.rotation);
   const Vec3 middle=rear+circlevr::rotate(modelFromPalm,Vec3{.003982f,-.007083f,-.077779f}*side);
   const Vec3 tip=rear+circlevr::rotate(modelFromPalm,Vec3{.004099f,.010173f,-.090431f}*side);
   require(middle.x*tip.x<0,"QBZ index segment must reach across the trigger");
   const Vec3 contact=middle+(tip-middle)*(-middle.x/(tip.x-middle.x));
   // Centre of the installed trigger section at finger height (joint 9).
   require(circlevr::length(contact-Vec3{0,.044f,.304f})<.003f,"QBZ index misses the trigger on the fitted rig");
   require(circlevr::length(front-Vec3{side*.019f,.045f,.465f})<.001f,"QBZ forward contact moved");
  }
 }
 {State invalid;Profile cold;require(!bindLegacyGrip(legacyGripFits[0],invalid,cold,1)&&!cold.supportReady,"unknown hand rig cannot seed F90 contacts");}
 std::array<unsigned char,0x1ba0> actor{};
 std::array<unsigned char,0x280> animation{};
 std::array<unsigned char,0x400> controller{};
 std::array<unsigned char,0x100> weapon{};
 std::array<uintptr_t,2> actorNode{},itemNode{};
 auto put=[](auto& b,size_t n,const auto& v){memcpy(reinterpret_cast<unsigned char*>(b.data())+n,&v,sizeof(v));};
 auto local=[](Quat q,Vec3 p){return Local{{1,1,1,0},q,p,0};};
 const auto ident=Quat::identity();
 const auto palm=local(ident,{0,0,-.066f}),prop=local(Quat::fromAxisAngle({0,1,0},.6f),{.029f,.027f,-.043f});
 std::array<Local,4> locals{local(ident,{0,0,.066f}),palm,local(ident,{0,0,.2f}),prop};
 std::array<Matrix,6> matrices{};for(auto& m:matrices)m=transform(local(ident,{}));
 actorNode[1]=uintptr_t(actor.data());itemNode[1]=uintptr_t(weapon.data());
 put(actor,0xbc,uint32_t(7));put(actor,0x1a8,uintptr_t(animation.data()));put(actor,0x1b28,uintptr_t(controller.data()));
 put(weapon,0xbc,uint32_t(12));put(controller,0x134,uint32_t(2));put(controller,0x384,uint32_t(1));
 put(animation,0xf8,uintptr_t(0x123400));put(animation,0x100,uintptr_t(locals.data()));put(animation,0x230,uintptr_t(matrices.data()));
 fixture.player=uintptr_t(actor.data());fixture.handle=uintptr_t(actorNode.data());fixture.generation=7;
 fixture.weapon=uintptr_t(controller.data());fixture.body=BodyContext::OnFoot;strcpy_s(fixture.state,".?AVMove@Player@@");
 equipped=uintptr_t(weapon.data());weaponNode=uintptr_t(itemNode.data());
 installed=true;base=reinterpret_cast<uintptr_t>(&fixtureRefresh)-0x159ce30;
 auto& s=state;s={};s.player=fixture.player;s.handle=fixture.handle;s.generation=7;s.anim=uintptr_t(animation.data());s.skeleton=0x123450;s.asset=0x123400;
 s.total=6;s.primary=4;s.palm[0]=0;s.palm[1]=1;s.prop[0]=2;s.prop[1]=3;
 s.currentWeapon=equipped;s.weaponHandle=weaponNode;s.weaponGeneration=12;
 Finger left{};left.index=4;left.hand=0;Finger right{};right.index=5;right.hand=1;s.fingers={left,right};
 Profile profile{};profile.weapon=equipped;profile.handle=weaponNode;profile.generation=12;profile.prop=prop;profile.ready=true;
 profile.stableSince=GetTickCount64()-1000;
 profile.fingers={transform(local(ident,{.1f,0,0})),transform(local(ident,{.2f,0,0}))};s.profiles.push_back(profile);
 {
  // An equipped rifle offers only the left arm. Capture that palm/prop chain
  // and verify that rejecting its solve restores the original left locals.
  const auto originalLocals=locals;const auto oldState=s;
  put(controller,0x384,uint32_t(0));s.primarySide=0;
  locals[2]=prop;locals[3]=local(ident,{0,0,.24f});
  circlevr::Pose leftBinding;
  {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,false},false,0);
   require(scope.primaryBinding(leftBinding),"left-only rifle learns left attachment");
   scope.finish({true,false});}
  const auto expected=circlevr::compose(circlevr::Pose{locals[0].rotation,locals[0].position},circlevr::Pose{prop.rotation,prop.position});
  require(circlevr::length(expected.position-leftBinding.position)<1e-6f && s.gripHands[0]&&!s.gripHands[1],"left rifle binds and owns only left fingers");
  put(controller,0x134,uint32_t(3));
  locals[2].position={.15f,.12f,-.25f};const auto before=locals;
  {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,false},false,0);
   require(scope.primaryBinding(leftBinding)&&circlevr::length(locals[2].position-prop.position)<1e-6f,"reload holds left rifle");
   scope.finish({false,true});}
  require(!memcmp(before.data(),locals.data(),sizeof(locals)),"failed left solve restores both native sides");
  auto& leftProfile=*s.profile();
  leftProfile.supportReady=true;leftProfile.support={{0,0,0,1},{.05f,0,.28f}};
  leftProfile.palms[0]=originalLocals[0];leftProfile.palms[1]=originalLocals[1];
  leftProfile.supportProp=prop;leftProfile.primaryToWeapon=expected;
  circlevr::Pose supportPose;
  {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true},false,0);
   require(scope.supportBinding(supportPose,leftBinding)&&scope.holdSupport(),"left rifle supports right-hand attachment");
   require(circlevr::length(leftBinding.position-expected.position)<1e-6f&&supportPose.position.z==.28f,"two-hand alignment uses the same left weapon binding");
   scope.finish({true,true});}
  require(s.supportHeld&&s.gripHands[0]&&s.gripHands[1],"left rifle owns both solved hands");
  locals=originalLocals;s=oldState;put(controller,0x384,uint32_t(1));put(controller,0x134,uint32_t(2));
 }
 const auto nativeLeft=locals[0];circlevr::Pose binding{};
 // The left controller has never grabbed this weapon (and need not track).
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{false,true});
  require(scope.primaryBinding(binding),"one hand learns its own binding without two-hand calibration");
  circlevr::Pose unused{};require(!scope.supportBinding(unused,unused),"primary capture cannot invent an offhand pose");
  scope.finish({false,true});require(s.gripHands[1]&&!s.gripHands[0],"right-only solve owns right fingers");}
 const auto expected=circlevr::compose(circlevr::Pose{palm.rotation,palm.position},circlevr::Pose{prop.rotation,prop.position});
 require(circlevr::length(expected.position-binding.position)<1e-6f,"muzzle alignment uses the applied palm-prop chain");
 put(controller,0x134,uint32_t(3));
 // Reload animation sweeps the prop far from the hand. Each update must
 // restore the same attachment, without recapturing or touching native mode.
 for(unsigned i=0;i<90;++i){
  locals[1]=local(Quat::fromAxisAngle({1,0,0},i*.013f),{0,.001f*i,-.066f});
  locals[3]=local(Quat::fromAxisAngle({0,1,0},i*.04f),{.44f-i*.007f,.15f,-.4f});
  {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});
   require(scope.primaryBinding(binding),"reload retains primary even with no support latch");
   require(!memcmp(&locals[1],&palm,sizeof(Local))&&!memcmp(&locals[3],&prop,sizeof(Local)),"native reload cannot move the primary palm/weapon");
   require(!memcmp(&locals[0],&nativeLeft,sizeof(Local)),"free left palm must not snap to weapon");
   require(!s.capture&&!s.captureSupport,"reload cannot contaminate calibration");scope.finish({true,true});}
  require(circlevr::length(expected.position-binding.position)<1e-6f,"reload keeps weapon-to-controller offset constant");
 }
 require(*reinterpret_cast<unsigned*>(controller.data()+0x134)==3,"reload action remains native");
 safetyhook::Context skin{};skin.r14=s.anim;
 matrices[4].m[0][3]=9;matrices[5].m[0][3]=8;skinningGrip(skin);
 require(std::abs(matrices[5].m[0][3]-.2f)<1e-6f&&matrices[4].m[0][3]==9,"reload freezes firing-hand fingers only");
 // A cosmetic offhand must neither skip right-hand correction nor become
 // the learned native grip. Exercise the same locked full-copy callback.
 s.gestureQualified=true;fingerOutputInstalled=true;
 s.palmBind[0]=s.palmBind[1]=transform(local(ident,{}));
 s.fingers[0].reference=local(ident,{});s.fingers[0].inverseBind=transform(local(ident,{}));s.fingers[0].curl=1.25f;
 freeGesture.active[0]=true;freeGesture.curl[0]=1;
 matrices[4]=matrices[5]=transform(local(ident,{}));skinningGrip(skin);
 require(std::abs(matrices[4].m[1][1]-std::cos(1.25f))<1e-6f&&std::abs(matrices[5].m[0][3]-.2f)<1e-6f,"armed offhand curl and right firearm fingers are applied together during reload");
 s.supportHeld=true;matrices[4]=transform(local(ident,{}));skinningGrip(skin);
 require(std::abs(matrices[4].m[0][3]-.1f)<1e-6f&&matrices[4].m[1][1]==1,"support takeover restores authored left fingers despite stale gesture sample");
 s.supportHeld=false;s.capture=true;s.profiles[0].ready=false;put(controller,0x134,uint32_t(2));
 matrices[4]=transform(local(ident,{.31f,0,0}));matrices[5]=transform(local(ident,{.22f,0,0}));skinningGrip(skin);
 require(s.profiles[0].ready&&s.profiles[0].fingers[0].m[1][1]==1&&std::abs(s.profiles[0].fingers[0].m[0][3]-.31f)<1e-6f,"new weapon learns native left fingers before cosmetic override");
 require(std::abs(matrices[4].m[1][1]-std::cos(1.25f))<1e-6f,"capture frame still displays offhand curl");
 s.gestureQualified=false;fingerOutputInstalled=false;s.profiles[0].fingers=profile.fingers;s.capture=false;put(controller,0x134,uint32_t(3));
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});require(scope.primaryBinding(binding),"unsupported cosmetic finger layout cannot disable a valid firearm grip");scope.finish({true,true});}
 freeGesture={};
 // A pending finger recapture must not release a previously qualified prop.
 s.profiles[0].ready=false;locals[3].position={.4f,.3f,.2f};
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{false,true});require(scope.primaryBinding(binding),"finger recapture is independent of primary attachment");scope.finish({false,true});}
 s.profiles[0].ready=true;
 // When the aimed support exists, primary alignment and two-hand snap use
 // exactly the same chain. A rejected solve restores ALL original locals.
 auto& p=s.profiles[0];p.supportReady=p.aimedSupport=true;p.palms[0]=local(ident,{.01f,0,.066f});p.palms[1]=palm;p.supportProp=prop;p.supportProp.position.x+=.01f;
 p.primaryToWeapon=circlevr::compose(circlevr::Pose{palm.rotation,palm.position},circlevr::Pose{prop.rotation,p.supportProp.position});
 locals[1]=local(ident,{0,.3f,0});locals[3]=local(ident,{.5f,0,0});const auto before=locals;
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});require(scope.primaryBinding(binding),"known aimed grip available while one-handed");
  require(circlevr::length(binding.position-p.primaryToWeapon.position)<1e-6f,"primary and support use same chain");
  require(scope.holdSupport(),"left grip still attaches during reload");scope.finish({false,true});}
 require(!memcmp(before.data(),locals.data(),sizeof(locals)),"failed support solve restores pre-primary palm and prop backups");
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});require(scope.holdSupport(),"retry after rejected solve");scope.finish({true,true});}
 require(s.supportHeld&&s.primaryHeld,"reload does not consume left grip latch");
 for(unsigned mode:{0u,1u,5u,6u}){put(controller,0x134,mode);locals=before;
  {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});require(!scope.primaryBinding(binding),"holster/equip must remain native");scope.finish({true,true});}
  require(!memcmp(before.data(),locals.data(),sizeof(locals)),"inactive weapon locals untouched");}
 put(controller,0x134,uint32_t(3));fixture.body=BodyContext::Climbing;locals=before;
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});require(!scope.primaryBinding(binding),"climbing keeps native contact pose");}
 fixture.body=BodyContext::OnFoot;put(weapon,0xbc,uint32_t(13));
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});require(!scope.primaryBinding(binding),"recycled weapon pointer cannot reuse old grip");}
 put(weapon,0xbc,uint32_t(12));itemNode[1]=equipped; // same generation, relocated object
 auto movedWeapon=weapon;equipped=uintptr_t(movedWeapon.data());itemNode[1]=equipped;
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});require(scope.primaryBinding(binding),"stable handle retains grip across object relocation");scope.finish({true,true});}
 // A newly equipped firearm has no cached support or fingers at all. Walk
 // through the real constructor + skinning capture before its first reload.
 s.profiles.clear();s.supportHeld=false;put(controller,0x134,uint32_t(2));
 locals={nativeLeft,palm,local(ident,{0,0,.2f}),prop};
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{false,true});require(!scope.primaryBinding(binding),"unsettled new grip stays native");scope.finish({false,true});}
 require(s.profiles.size()==1,"new weapon creates its own calibration");s.profiles[0].stableSince=GetTickCount64()-200;
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{false,true});require(scope.primaryBinding(binding),"first stable one-hand grip requires no offhand pose");scope.finish({false,true});}
 require(s.capture&&!s.profiles[0].ready,"initial finger capture remains possible after primary hold");
 skinningGrip(skin);require(s.profiles[0].ready,"real skinning callback completes first grip calibration");
 put(controller,0x134,uint32_t(3));locals[3].position={.4f,0,-.3f};
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{false,true});require(scope.primaryBinding(binding),"first reload without ever aiming remains attached");scope.finish({false,true});}
 require(refreshCount>90,"all edits invalidate native joint cache");
 // Exercise the actual aimed-wrist capture, with native API stand-ins at
 // the two verified RVAs (the test never attaches to a game process).
 auto* fixtureCode=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x1000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
 require(fixtureCode!=nullptr,"native wrist fixture allocation");
 auto jump=[&](size_t offset,uintptr_t function){unsigned char code[]{0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0};memcpy(code+2,&function,8);memcpy(fixtureCode+offset,code,sizeof(code));};
 jump(0,uintptr_t(&fixtureJoint));jump(0x159ce30-0x159c550,uintptr_t(&fixtureRefresh));
 FlushInstructionCache(GetCurrentProcess(),fixtureCode,0x1000);base=uintptr_t(fixtureCode)-0x159c550;
 slot=0;s.wrist[0]=0;s.wrist[1]=1;s.supportHeld=false;s.profiles.clear();
 Profile cold=profile;cold.supportReady=cold.aimedSupport=cold.primaryReady=false;cold.weapon=equipped;s.profiles.push_back(cold);
 put(controller,0x134,uint32_t(4));
 auto capture=[&](float span){
  locals={nativeLeft,palm,local(ident,{0,0,.2f}),prop};
  nativeWrists[1]={{0,0,0},0,ident};nativeWrists[0]={{span,0,0},0,ident};
  WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});scope.finish({true,true});
 };
 for(float bad:{.5337f,.8116f}){
  auto& candidate=s.profiles[0];candidate.aimedCandidate={ident,{bad,0,0}};candidate.aimedSince=GetTickCount64()-500;candidate.aimedLast=GetTickCount64();
  capture(bad);require(!candidate.aimedSupport&&!candidate.aimedSince,"real constructor rejects recorded stable but impossible pistol grip");
 }
 capture(.1022f);auto& good=s.profiles[0];require(!good.aimedSupport,"new valid wrist pair must first settle");
 good.aimedSince=GetTickCount64()-200;good.aimedLast=GetTickCount64();capture(.1022f);
 require(good.aimedSupport&&std::abs(circlevr::length(good.support.position)-.1022f)<1e-5f,"valid later pose recovers without death, re-equip or new grip press");
 // A native right-side flag with a holster/left attachment is not a grip.
 rightAttached=false;const auto unchanged=locals;
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});require(!scope.primaryBinding(binding),"pickup cannot calibrate from a mismatched attachment");scope.finish({true,true});}
 require(!memcmp(unchanged.data(),locals.data(),sizeof(locals)),"pending pickup keeps authored contact locals");rightAttached=true;
 // Reproduce the cold crouched pistol: an equip pose was captured first,
 // then the native aim pose changes, while intent exists but no support IK
 // has ever attached. Qualify that later native pose without standing first.
 strcpy_s(fixture.state,".?AVCrouch@Player@@");fixture.body=BodyContext::GenericGameplay;
 s.profiles={cold};s.profiles[0].primaryReady=true;s.profiles[0].primaryPalm=palm;s.profiles[0].primaryProp=prop;
 s.supportHeld=false;
 const auto settled=local(Quat::fromAxisAngle({0,1,0},1.1f),{.0092f,.0243f,-.0421f});
 auto recapture=[&]{locals={nativeLeft,palm,local(ident,{0,0,.2f}),settled};
  nativeWrists[0]={{.5337f,0,0},0,ident}; // No valid aimed support yet.
  WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true},false);scope.finish({true,true});};
 recapture();auto& recovery=s.profiles[0];require(recovery.propSince!=0,"crouch native aim starts requalification despite initial grip");
 recovery.propSince=GetTickCount64()-350;recovery.propLast=GetTickCount64();recapture();
 require(recovery.primaryReady&&!memcmp(&recovery.primaryProp,&settled,sizeof(Local)),"requalified prop replaces the actually pinned primary binding");
 require(!memcmp(&locals[3],&settled,sizeof(Local)),"settled native grip applied in the same crouched frame");
 require(!recovery.supportReady&&!recovery.aimedSupport,"requalification does not invent pistol support");
 skinningGrip(skin);require(recovery.ready,"finger recapture completes after crouched requalification");
 // Longguns can acquire their own provisional contact while grab intent is
 // waiting; actual applied support, in contrast, blocks self-calibration.
 slot=1;put(controller,0x134,uint32_t(2));s.profiles={profile};s.supportHeld=false;
 auto pair=[&](bool applied){locals={nativeLeft,palm,local(ident,{0,0,.2f}),prop};
  WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true},applied);scope.finish({true,true});};
 pair(false);auto& supportCandidate=s.profiles[0];require(supportCandidate.supportSince!=0,"pending grab can gather native support contact");
 supportCandidate.supportSince=GetTickCount64()-250;supportCandidate.supportLast=GetTickCount64();pair(false);
 require(supportCandidate.supportReady,"cold longgun contact captured without first releasing grip");
 const auto rifleContact=supportCandidate.support;
 // Traversal may leave a close-together, pistol-like pair for multiple
 // frames. A previously qualified rifle contact must survive that blend.
 fixture.body=BodyContext::Climbing;clearWeaponGripFrame(fixture);
 require(s.captureAfter>GetTickCount64()&&!supportCandidate.supportSince,"traversal clears capture windows without forgetting weapon contact");
 fixture.body=BodyContext::OnFoot;strcpy_s(fixture.state,".?AVMove@Player@@");
 pair(false);require(!supportCandidate.supportSince&&supportCandidate.supportReady,"post-climb blend cannot calibrate over retained grip");
 s.captureAfter=0;pair(false);
 require(!memcmp(&rifleContact,&supportCandidate.support,sizeof(rifleContact))&&!supportCandidate.supportSince,"settled provisional rifle support is not continuously relearned");
 const auto retainedProp=supportCandidate.prop;
 supportCandidate.ready=true;supportCandidate.propSince=GetTickCount64()-1000;supportCandidate.propLast=GetTickCount64();
 locals={nativeLeft,palm,local(ident,{0,0,.2f}),settled};
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true});scope.finish({true,true});}
 require(supportCandidate.supportReady&&!memcmp(&retainedProp,&supportCandidate.prop,sizeof(retainedProp))&&!supportCandidate.propSince,"return blend cannot invalidate a qualified rifle pair by recapturing primary alone");
 require(!qualifiedSupportSpan(1,.08f)&&qualifiedSupportSpan(0,.08f)&&qualifiedSupportSpan(1,.25f),"rifles reject pistol spacing while sidearms retain it");
 supportCandidate.aimedSupport=false;pair(true);require(!supportCandidate.supportSince,"applied support cannot train from its own pose");
 fixture.body=BodyContext::GenericGameplay;strcpy_s(fixture.state,".?AVCrouch@Player@@");
 // The actual failed load had a settled right attachment, but Crouch never
 // produced an aimed wrist pair. Exercise the production scope using the
 // recorded rig (not a synthetic two-finger fixture), without ever standing.
 slot=0;s.profiles={profile};s.supportHeld=false;s.gestureQualified=s.mirrorQualified=true;
 s.fingers=pistolRig.fingers;
 memcpy(s.referencePalms,pistolRig.referencePalms,sizeof(s.referencePalms));
 memcpy(s.referenceWrists,pistolRig.referenceWrists,sizeof(s.referenceWrists));
 memcpy(s.palmBind,pistolRig.palmBind,sizeof(s.palmBind));memcpy(s.palmInverseBind,pistolRig.palmInverseBind,sizeof(s.palmInverseBind));
 // Replay the exact bad prop from the paused R037, before 150ms of idle
 // settling and before the offhand tracks. The first visible firing hand
 // must already use the qualified full contact; Crouch mode4 is not GunMove.
 std::ifstream coldFile("research/cold-grip-r038/primary-transition.bin",std::ios::binary);
 Local recordedBad{},recordedGood{};coldFile.read(reinterpret_cast<char*>(&recordedBad),sizeof(Local));coldFile.read(reinterpret_cast<char*>(&recordedGood),sizeof(Local));
 require(bool(coldFile),"cold-start captured locals open");
 s.profiles.clear();put(controller,0x134,uint32_t(2));
 locals={pistolRig.referencePalms[0],pistolRig.referencePalms[1],local(ident,{0,.4f,0}),recordedBad};
 {WeaponGripScope scope(fixture,s.anim,s.skeleton,{false,true});
  require(scope.primaryBinding(binding),"cold firing hand has binding on first frame without offhand tracking");scope.finish({false,true});}
 auto matches=[](const Local& a,const Local& b){const auto x=a.rotation,y=b.rotation;
  return circlevr::length(a.position-b.position)<.0001f&&std::abs(x.x*y.x+x.y*y.y+x.z*y.z+x.w*y.w)>.99999f;};
 require(matches(locals[3],recordedGood),"cold bootstrap reproduces independent successful native primary capture");
 for(unsigned mode:{2u,4u,3u}){put(controller,0x134,mode);s.supportHeld=false;
  for(unsigned frame=0;frame<8;++frame){locals[3]=recordedBad;
   s.profiles[0].propSince=GetTickCount64()-1000;s.profiles[0].propLast=GetTickCount64();
   WeaponGripScope scope(fixture,s.anim,s.skeleton,{false,true});require(scope.primaryBinding(binding),"cold crouch/aim/reload keeps primary contact");scope.finish({false,true});
   require(matches(locals[3],recordedGood)&&s.profiles[0].referencePrimary&&!s.capture,"idle crouch prop cannot overwrite or train reference even in aim mode");}}
 put(controller,0x134,uint32_t(2));s.profiles={profile};s.supportHeld=false;
 auto coldGrab=[&](bool applied){
  locals={pistolRig.referencePalms[0],pistolRig.referencePalms[1],local(ident,{0,.4f,0}),prop};
  WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true},applied);circlevr::Pose contact,gun;bool usable{};
  require(scope.supportBinding(contact,gun,&usable)&&usable,"first grab has usable pistol contact without waiting for native aim");
  require(scope.holdSupport(),"first left palm snaps immediately");scope.finish({true,true});
 };
 for(const char* pose:{".?AVMove@Player@@",".?AVGunMove@Player@@",".?AVCrouch@Player@@"}){
  strcpy_s(fixture.state,pose);s.profiles={profile};coldGrab(false);
  require(s.profiles[0].referenceSupport,"standing and crouched first grab use qualified reference in the same frame");
 }
 s.profiles={profile};
 coldGrab(false);const auto coldContact=s.profiles[0].support;
 require(s.profiles[0].referenceSupport&&!s.profiles[0].aimedSupport,"bootstrap is explicitly distinct from learned per-weapon aim");
 put(controller,0x134,uint32_t(4));nativeWrists[0]={{.1022f,0,0},0,ident};
 for(unsigned i=0;i<12;++i)coldGrab(true);
 require(s.profiles[0].referenceSupport&&!memcmp(&coldContact,&s.profiles[0].support,sizeof(coldContact)),"held bootstrap cannot learn its own tracked output or drift");
 // R038 live failure: standing corrected primaryProp, but the provisional
 // support copy still overwrote it on every frame, including one-handed use.
 std::ifstream transition("research/cold-grip-r038/primary-transition.bin",std::ios::binary);
 Local badPrimary{},goodPrimary{};transition.read(reinterpret_cast<char*>(&badPrimary),sizeof(Local));transition.read(reinterpret_cast<char*>(&goodPrimary),sizeof(Local));
 require(bool(transition),"recorded cold-start transition opens");
 auto& stale=s.profiles[0];stale.prop=stale.primaryProp=stale.supportProp=badPrimary;stale.ready=stale.primaryReady=true;
 stale.primaryToWeapon=circlevr::compose(circlevr::Pose{stale.palms[1].rotation,stale.palms[1].position},circlevr::Pose{badPrimary.rotation,badPrimary.position});
 const auto keptReferenceFingers=stale.supportFingers;const auto keptReferenceContact=stale.support;
 strcpy_s(fixture.state,".?AVMove@Player@@");put(controller,0x134,uint32_t(2));s.supportHeld=false;
 auto primaryRecovery=[&]{locals={nativeLeft,palm,local(ident,{0,.4f,0}),goodPrimary};
  WeaponGripScope scope(fixture,s.anim,s.skeleton,{false,true});require(scope.primaryBinding(binding),"reference stays available during native recovery");scope.finish({false,true});};
 primaryRecovery();stale.propSince=GetTickCount64()-350;stale.propLast=GetTickCount64();primaryRecovery();
 require(!memcmp(&stale.primaryProp,&goodPrimary,sizeof(Local)),"recorded transition requalifies primary");
 require(stale.primaryAuthored&&!stale.referencePrimary,"independent per-weapon primary replaces provisional primary provenance");
 require(!memcmp(&stale.supportProp,&goodPrimary,sizeof(Local))&&!memcmp(&locals[3],&goodPrimary,sizeof(Local)),"reference support cannot pin stale primary after requalification");
 require(!memcmp(&stale.palms[1],&stale.primaryPalm,sizeof(Local))&&!memcmp(&locals[1],&stale.primaryPalm,sizeof(Local)),"primary palm and prop refresh in the same transaction");
 require(!memcmp(&stale.support,&keptReferenceContact,sizeof(keptReferenceContact))&&stale.supportFingers.size()==keptReferenceFingers.size()&&!memcmp(stale.supportFingers.data(),keptReferenceFingers.data(),keptReferenceFingers.size()*sizeof(Matrix)),"primary correction retains fitted support contact/fingers");
 const auto coherent=circlevr::compose(circlevr::Pose{stale.palms[1].rotation,stale.palms[1].position},circlevr::Pose{goodPrimary.rotation,goodPrimary.position});
 require(circlevr::length(coherent.position-binding.position)<1e-6f,"primary render and muzzle use corrected reference chain");
 put(controller,0x134,uint32_t(4));
 strcpy_s(fixture.state,".?AVGunMove@Player@@");s.supportHeld=false;
 auto nativeAimFrame=[&]{locals={nativeLeft,palm,local(ident,{0,.4f,0}),prop};WeaponGripScope scope(fixture,s.anim,s.skeleton,{true,true},false);scope.finish({true,true});};
 nativeAimFrame();auto& promoted=s.profiles[0];require(promoted.aimedSince!=0,"later independent native aim can refine bootstrap");
 promoted.aimedSince=GetTickCount64()-200;promoted.aimedLast=GetTickCount64();nativeAimFrame();
 require(promoted.aimedSupport&&!promoted.referenceSupport&&promoted.supportFingers.empty(),"real weapon aim replaces bootstrap and requests genuine finger recapture");
 VirtualFree(fixtureCode,0,MEM_RELEASE);
 puts("Production weapon grip: recorded cold-start contact, stale-reference recovery, reload, pickup, owner relocation, support bootstrap and native promotion passed.");return 0;
 }catch(const std::exception& e){printf("Weapon grip failed: %s\n",e.what());return 1;}}

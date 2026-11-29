#include "turret_control.hpp"
#include "first_person.hpp"
#include "laser_sight.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
namespace thief {namespace {
uintptr_t base{};
struct MountedEmission {
 uintptr_t gun{},args{},origin{};
 circlevr::Vec3 aim{};
 float priorAgreement{},originDelta{};
 bool mesh{};
 NativeObjectIdentity player,turret;
 LaserSightRay shot{};
};
thread_local MountedEmission pendingEmission;
void mountedShot(safetyhook::Context& c){
 // At this call R8 holds the native shot copy, R9 its spawn position, RAX
 // the scratch pose passed as the fifth argument. All are caller-local.
 pendingEmission={};
 if(c.r8!=c.rbp-0x40||c.r9!=c.rsp+0x60||c.rax!=c.rbp-0x80||c.rcx!=c.r15)return;
 uintptr_t muzzleMethod{};
 if(!readField(c.rdi+0x8c8,muzzleMethod)||muzzleMethod!=base+0x156fe10)return;
 const auto scene=observeScene();
 if(scene.kind!=NativeScene::GameplayCandidate)return;
 const auto player=observeNativePlayer(scene.manager,false);
 if(player.body!=BodyContext::MountedWeapon||!firstPersonSelfView(player))return;
 uintptr_t controller{};OwnedTurret owned;
 if(!readField(player.player+0x1ec0,controller)||!ownedTurret(base,playerIdentity(player),player.player,controller,c.rcx,
    [](uintptr_t a,auto& v){return readField(a,v);},owned,true))return;
 circlevr::Pose muzzle;circlevr::Quat scratch;
 circlevr::Vec3 oldOrigin,point,direction;uint8_t flags;
 if(!readField(c.rcx+0x970,muzzle.position)||!readField(c.rcx+0x980,muzzle.orientation)||
    !readField(c.rax+0x10,scratch)||!readField(c.r9,oldOrigin)||!readField(c.r8,point)||
    !readField(c.r8+0x10,direction)||!readField(c.r8+0x58,flags))return;
 // Convoy MG: 38bcbb1f lies 1.13 m along the pitch joint's +Z axis.
 // The native view path repurposes rbp-80 at 1519419/1519457. In full
 // VR both spawn positions and the fifth argument must use the gun again.
 const bool mesh=readRenderedWeaponMuzzle(c.rcx,muzzle);
 if(!alignMountedShot(muzzle.orientation,muzzle.position,alphaSettings().scale,point,direction,flags))return;
 writeMountedOrigin(muzzle,reinterpret_cast<float*>(c.r9),reinterpret_cast<float*>(c.rax));
 // Preserve both vectors' fourth lanes and every unrelated native flag.
 memcpy(reinterpret_cast<void*>(c.r8),&point,sizeof(point));
 memcpy(reinterpret_cast<void*>(c.r8+0x10),&direction,sizeof(direction));
 memcpy(reinterpret_cast<void*>(c.r8+0x58),&flags,sizeof(flags));
 pendingEmission={c.rcx,c.r8,c.r9,direction,circlevr::dot(circlevr::rotate(scratch,{0,0,1}),direction),
  circlevr::length(oldOrigin-muzzle.position),mesh,playerIdentity(player),owned.gun};
}
void motorYaw(safetyhook::Context& c){
 if(alphaFlatTestEnabled()||!firstPersonActive())return;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 const auto player=observeNativePlayer(scene.manager,false);
 if(player.body!=BodyContext::MountedWeapon)return;
 uintptr_t controller{};if(!readField(player.player+gameRva(0x1c60,0x1ec0),controller))return;
 OwnedTurret turret;
 if(!ownedTurret(base,playerIdentity(player),player.player,controller,c.rdi,
   [](uintptr_t a,auto& v){return readField(a,v);},turret,lostLegacy()))return;
 float axis{},target{};
 if(!firstPersonTurretAxis(player,turret.gun,axis)||
    !turretMotorTarget(c.xmm3.f32[0],c.xmm1.f32[0],axis,target))return;
 // Both horizontal clamps use XMM3 for actual yaw, XMM1 for the allowed
 // step and XMM0 for requested yaw. TLL's preceding XMM4 clamp is pitch.
 c.xmm0.f32[0]=target;memcpy(reinterpret_cast<void*>(c.rdi+gameRva(0xc64,0xccc)),&target,4);
 static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+2000))
  logf("ALPHA turret motor actual=%.6f target=%.6f axis=%.3f step=%.6f; simulation-local steering, no animated muzzle feedback",c.xmm3.f32[0],target,axis,c.xmm1.f32[0]);
}
void targetPose(safetyhook::Context& c){
 if(alphaFlatTestEnabled()||!firstPersonActive())return;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return;
 const auto player=observeNativePlayer(scene.manager,false);
 if(player.body!=BodyContext::MountedWeapon)return;
 OwnedTurret turret;
 if(!ownedTurret(base,playerIdentity(player),player.player,c.r14,c.r15,
   [](uintptr_t address,auto& value){return readField(address,value);},turret,lostLegacy()))return;
 // This call site has just obtained the native muzzle at RSP+D0, the flat
 // camera at +70 and its reticle target at +90. Only those caller-local
 // targeting inputs change; the shared camera and actual muzzle stay native.
 float muzzle[8]{},camera[8]{},target[4]{};
 if(!readMemory(c.rsp+0xd0,muzzle,sizeof(muzzle))||!readMemory(c.rsp+0x70,camera,sizeof(camera))||
    !readMemory(c.rsp+0x90,target,sizeof(target)))return;
 const circlevr::Pose native{{muzzle[4],muzzle[5],muzzle[6],muzzle[7]},{muzzle[0],muzzle[1],muzzle[2]}};
 // SetTargetPos stores its yaw limit in C70 (radians/sec); native Update
 // clamps (C64-C5C) to that rate * simulation dt. Retain that motor/limit.
 float yawRate{};readField(c.r15+gameRva(0xc70,0xcd8),yawRate);
 circlevr::Pose aim;if(!firstPersonTurretPose(player,turret.gun,native,aim,scene.dt,yawRate))return;
 const auto direction=circlevr::rotate(aim.orientation,{0,0,1});
 const auto point=aim.position+direction*(100.f*alphaSettings().scale);
 memcpy(camera,&aim.position,12);memcpy(camera+4,&aim.orientation,16);memcpy(target,&point,12);
 memcpy(reinterpret_cast<void*>(c.rsp+0x70),camera,sizeof(camera));
 memcpy(reinterpret_cast<void*>(c.rsp+0x90),target,sizeof(target));
 // fd0c04 still calls Turret::SetTargetPos; its motor clamps authored angles
 // and fires from its real barrel. No transform, damage or ammo patching.
 static std::atomic<uint64_t> next{};const auto now=GetTickCount64();auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+2000)){
  const auto actual=circlevr::rotate(native.orientation,{0,0,1});
  const float a=std::atan2(actual.x,actual.z),b=std::atan2(direction.x,direction.z);
  logf("ALPHA turret aim player=%p turret=%p direction=(%.4f %.4f %.4f) muzzle=(%.3f %.3f %.3f) yawActual=%.3f yawLead=%.3f yawRate=%.3f dt=%.5f; bounded analog steering, native motor/fire/contacts retained",(void*)player.player,(void*)c.r15,direction.x,direction.y,direction.z,aim.position.x,aim.position.y,aim.position.z,a,std::remainder(b-a,6.283185307f),yawRate,scene.dt);
 }
}
}
void observeMountedEmission(uintptr_t weapon,uintptr_t args,uintptr_t origin,uintptr_t spreadOutput){
 if(!pendingEmission.gun||pendingEmission.gun!=weapon||pendingEmission.args!=args||pendingEmission.origin!=origin)return;
 auto& source=pendingEmission;
 circlevr::Vec3 emitted{},from{};
 if(!readField(spreadOutput,emitted)||!readField(origin,from)||
    !(std::abs(circlevr::dot(emitted,emitted)-1.f)<.01f))return;
 const auto now=GetTickCount64();
 LaserSightRay shot;shot.valid=true;shot.mounted=true;shot.owner=source.player;shot.weapon=source.turret;
 shot.from=from;shot.to=from+emitted*(40.f*alphaSettings().scale);shot.sampledAt=shot.serial=now;
 source.shot=shot;
 publishShotVisual(shot);
 static std::atomic<uint64_t> next{};auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+250))
  logf("TLL mounted shot mesh=%d formerAxisDot=%.5f formerOriginDelta=%.3f aimY=%.5f emittedY=%.5f agreement=%.5f",
   source.mesh,source.priorAgreement,source.originDelta,source.aim.y,emitted.y,circlevr::dot(source.aim,emitted));
}
void alignMountedProjectile(uintptr_t weapon,uintptr_t shotArgs,uintptr_t originSlot,uintptr_t projectileArgs){
 const auto& source=pendingEmission;
 const auto now=GetTickCount64();
 if(!source.shot.valid||source.gun!=weapon||source.args!=shotArgs||source.origin!=originSlot||
    !projectileArgs||now-source.shot.sampledAt>100)return;
 circlevr::Vec3 spawn{},previous{};
 if(!readField(projectileArgs+0x20,spawn)||!readField(projectileArgs+0x30,previous)||
    !(circlevr::length(spawn-source.shot.from)<.5f*alphaSettings().scale))return;
 const auto forward=circlevr::normalize(source.shot.to-source.shot.from);
 // The builder can copy its pre-spread input into both the current and the
 // initial flight vector. Keep the queued round and its visible streak together.
 memcpy(reinterpret_cast<void*>(projectileArgs+0x30),&forward,sizeof(forward));
 memcpy(reinterpret_cast<void*>(projectileArgs+0x40),&forward,sizeof(forward));
 auto shot=source.shot;shot.from=spawn;shot.to=spawn+forward*(40.f*alphaSettings().scale);
 publishShotVisual(shot);
 static std::atomic<uint64_t> next{};auto due=next.load();
 if(now>=due&&next.compare_exchange_strong(due,now+500))
  logf("TLL mounted projectile aimY=%.5f previousY=%.5f queuedY=%.5f",source.aim.y,previous.y,forward.y);
}
void installTurretControl(){
 if(!alphaEnabled()||alphaFlatTestEnabled()||flatGameplayProbeEnabled()||!alphaSettings().firstPerson||!alphaSettings().controllers)return;
 static std::once_flag once;std::call_once(once,[]{
  base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  struct Site{uintptr_t rva;const char* bytes;size_t size;};
  const Site checks[]{
   {gameRva(0xfd0800,0x105a5f9),lostLegacy()?"\xff\x90\xe8\x00\x00\x00":"\xff\x90\xe8\x00\x00\x00",6},
   {gameRva(0xfd0818,0x105a611),lostLegacy()?"\xe8\x9a\xd1\xba\x00":"\xe8\xd3\x7a\xb2\x00",5},
   {gameRva(0xfd0820,0x105a619),lostLegacy()?"\x48\x8d\x94\x24\xd0\x00\x00\x00\x49\x8b\xcf\xff\x90\xc8\x08\x00\x00":"\x48\x8d\x94\x24\xd0\x00\x00\x00\x49\x8b\xcf\xff\x90\x70\x08\x00\x00",17},
   {gameRva(0xfd0831,0x105a62a),lostLegacy()?"\xc5\xf8\x10\x84\x24\x80\x00\x00\x00\xc5\x78\x10\x84\x24\x90\x00\x00\x00":"\xc5\xf8\x10\x84\x24\x80\x00\x00\x00\xc5\x78\x10\x84\x24\x90\x00\x00\x00",18},
   {gameRva(0xfd0c04,0x105a9f0),lostLegacy()?"\xff\x90\x48\x09\x00\x00":"\xff\x90\xf0\x08\x00\x00",6},
   {gameRva(0x149dc43,0x156e373),lostLegacy()?"\xc5\xf8\x11\x99\xe0\x0c\x00\x00":"\xc5\xf8\x11\x99\x80\x0c\x00\x00",8},
   {gameRva(0x149bed2,0x156c502),lostLegacy()?"\xc5\xfa\x11\x81\xd8\x0c\x00\x00":"\xc5\xfa\x11\x81\x70\x0c\x00\x00",8},
   {gameRva(0x149e5d3,0x156ed00),lostLegacy()?"\xc5\xfa\x10\xb7\xd8\x0c\x00\x00":"\xc5\xfa\x10\xb7\x70\x0c\x00\x00",8},
   {gameRva(0x149e5e0,0x156ed0d),lostLegacy()?"\xc5\xfa\x10\x9f\xc4\x0c\x00\x00\xc5\xfa\x59\xce\xc5\xfa\x10\x87\xcc\x0c\x00\x00":"\xc5\xfa\x10\x9f\x5c\x0c\x00\x00\xc5\xfa\x59\xce\xc5\xfa\x10\x87\x64\x0c\x00\x00",20},
   {gameRva(0x149e5f4,0x156ed21),lostLegacy()?"\xc5\xf2\x5f\xd7\xc5\xfa\x5c\xcb\xc5":"\xc4\xc1\x72\x5f\xd1\xc5\xfa\x5c\xcb",9},
   {gameRva(0x149e615,0x156ed42),lostLegacy()?"\xc5\xfa\x11\x87\xc4\x0c\x00\x00":"\xc5\xfa\x11\x87\x5c\x0c\x00\x00",8}};
  for(const auto& site:checks){unsigned char bytes[24]{};
   if(!readMemory(base+site.rva,bytes,site.size)||memcmp(bytes,site.bytes,site.size)){
    logf("ALPHA turret aim refused: native signature %llx",site.rva);return;}}
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+gameRva(0xfd0831,0x105a62a)),targetPose,safetyhook::MidHook::StartDisabled));
  auto* motor=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+gameRva(0x149e5f4,0x156ed21)),motorYaw,safetyhook::MidHook::StartDisabled));
  const bool ok=*hook&&*motor&&bool(hook->enable())&&bool(motor->enable());
  if(!ok){(void)hook->disable();(void)motor->disable();}
  logf("ALPHA turret aim installed=%d; simulation motor yaw, fixed local eye, right-controller pitch, native hand contacts",ok);
  if(ok&&lostLegacy()&&!cinemaGame()){
   // Verify the native muzzle orientation, the shot copy and the actual
   // emission call before relying on those stack slots in this executable.
   const Site shotSites[]{
    {0x1519124,"\xc4\x41\x78\x10\x9f\x70\x09\x00\x00\xc4\xc1\x78\x10\x87\x80\x09\x00\x00",18},
    {0x1519140,"\xc5\xf8\x11\x45\x90",5},
    {0x1519744,"\x48\x8d\x4d\xc0\xc5\xf8\x28\xf0\xe8\x8f\xeb\xfd\xff",13},
    {0x1519755,"\x4c\x8d\x4c\x24\x60\x4c\x8b\xc0",8},
    {0x1519761,"\x48\x8d\x45\x80\x49\x8b\xcf",7},
    {0x151976e,"\x48\x89\x44\x24\x20\xff\x97\x20\x09\x00\x00",11}};
   for(const auto& site:shotSites){unsigned char bytes[24]{};
    if(!readMemory(base+site.rva,bytes,site.size)||memcmp(bytes,site.bytes,site.size)){
     logf("TLL turret emission signature mismatch at %llx",site.rva);return;}}
   auto* shot=new safetyhook::MidHook(safetyhook::create_mid((void*)(base+0x1519773),mountedShot));
   logf("TLL mounted barrel emission installed=%d",bool(*shot));
  }
 });
}
}

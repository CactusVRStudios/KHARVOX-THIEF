#include "laser_sight.hpp"
#include "camera_hook.hpp"
#include "cinema_aim.hpp"
#include "combat_control.hpp"
#include "first_person.hpp"
#include "turret_control.hpp"
#include "grenade_control.hpp"
#include "arm_ik.hpp"
#include "renderer_path_probe.hpp"
#include "manual_sniper.hpp"
#include "manual_reload_visual.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <mutex>
#include <cmath>

namespace thief {
namespace {
uintptr_t base(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
uintptr_t ptr(uintptr_t a){uintptr_t p{};readField(a,p);return p;}
std::mutex rayMutex;
LaserSightRay pending,completed;
uintptr_t pendingQuery{};
uint64_t nextSerial{};
safetyhook::InlineHook* kickHook{};
// Only the owned weapon's mesh updates enter the mutex/readback path. Other
// scene meshes pay a bounded pointer comparison, never a skeleton evaluation.
std::array<std::atomic<uintptr_t>,32> watchedMeshes{};
std::atomic<unsigned> watchedCount{};
std::mutex renderMutex;
LaserSightRay lastCapturedRay;
std::array<WeaponFireView,2> muzzleEyes;
WeaponFireView visibleMuzzle;
std::mutex presentationMutex;
LaserSightRay presentedLaser,latestShot;
uint64_t presentedRecenter{};
struct RenderAnchor {
 uintptr_t params{},camera{},weapon{};uint64_t frame{};unsigned eye{};
 LaserSightRay source,captured;bool active{};
 circlevr::Pose scope;bool scopeWanted{},scopeCaptured{};
 uint32_t scopeType{};
 NativeInputIdentity player{};
 NativeObjectIdentity heldWeapon{};
} renderAnchor;
bool renderAttachmentsEnabled(){return alphaEnabled()&&!alphaFlatTestEnabled()&&
 (cinemaGame()||alphaSettings().independentAim);}
bool enabled(){return renderAttachmentsEnabled()&&(cinemaGame()||alphaFlag("THIEF_LASER_SIGHT",true));}
bool cinemaAim(const SceneSample& scene,const NativePlayerSample& p,uintptr_t weapon){
 return scene.kind==NativeScene::GameplayCandidate&&!scene.loading&&!scene.puzzle&&
  !scene.document&&!scene.documentTransition&&!scene.mainMenu&&!scene.nativeMovieOverlay&&
  controllerWeaponState(p.body,p.state)&&weapon&&controllerWeaponHandAttached(p,weapon)&&
  cinemaFirearmAim(base(),playerIdentity(p),p.player,p.weapon,scene.controller,
   [](uintptr_t at,auto& value){return readField(at,value);},lostLegacy());
}
bool owner(uintptr_t aim,NativePlayerSample& p,circlevr::Pose& muzzle){
 if(!enabled()||(!cinemaGame()&&!(lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive())))return false;
 const auto scene=observeScene();if(scene.kind!=NativeScene::GameplayCandidate)return false;
 p=observeNativePlayer(scene.manager);
 if(!p.player||p.aim!=aim||ptr(aim+0x108)!=p.player)return false;
 if(!cinemaGame()&&grenadeAiming(p))return false; // HMD grenade ray owns this native query until release.
 const auto weapon=activeControllerWeapon(p);if(!weapon)return false;
 if(!cinemaGame())return nativeControllerMuzzle(muzzle);
 if(!cinemaAim(scene,p,weapon))return false;
 // TLL Cinema reads the game's target segment. The matching weapon upload
 // supplies the muzzle independently for each eye after animation evaluation.
 if(lostLegacy())return true;
 float native[8]{};if(!readMemory(weapon+0x930,native,sizeof(native)))return false;
 for(float v:native)if(!std::isfinite(v))return false;
 const float norm=native[4]*native[4]+native[5]*native[5]+native[6]*native[6]+native[7]*native[7];
 if(std::abs(norm-1.f)>.02f)return false;
 muzzle={{native[4],native[5],native[6],native[7]},{native[0],native[1],native[2]}};return true;
}
void harvest(uintptr_t aim){
 // Native KickTargetPointJob owns the query lifetime. Read only here, before
 // its next Initialize or after Kick, never from the XR/eye render threads.
 std::lock_guard lock(rayMutex);
 if(!pending.valid||pendingQuery!=aim+0x120)return;
 const auto actor=resolveNativeIdentity(pending.owner,[](uintptr_t a,auto& v){return readField(a,v);});
 if(!actor||ptr(actor+gameRva(0x1b30,0x1d90))!=aim||ptr(aim+0x108)!=actor){pending={};return;}
 if(cinemaGame()){
  NativePlayerSample p;circlevr::Pose muzzle;
  if(!owner(aim,p,muzzle)||playerIdentity(p)!=pending.owner){pending={};completed={};return;}
 }
 const auto now=GetTickCount64();if(now-pending.sampledAt>100){pending={};return;}
 uint32_t flags{};if(!readField(pendingQuery+0x44,flags)||(flags&0x280000)!=0x280000)return;
 // Do not add a blocking physics wait. Native EndJob is safe only when the
 // async counter is already retired (or its results were finalized natively).
 const auto job=ptr(pendingQuery+0xa0);uint64_t count{};
 if(!(flags&0x100000)&&job&&(!readField(job+0x30,count)||count))return;
 alignas(16) float direction[4]{pending.to.x-pending.from.x,pending.to.y-pending.from.y,pending.to.z-pending.from.z,0};
 alignas(16) std::array<unsigned char,0x50> result{};
 using Closest=float(*)(uintptr_t,const float*,void*);
 const float fraction=reinterpret_cast<Closest>(base()+gameRva(0x1df9ea0,0x1f23970))(pendingQuery,direction,result.data());
 if(!std::isfinite(fraction)||fraction>1.0001f){pending={};return;}
 auto ray=pending;ray.hit=fraction>=0&&fraction<=1;
 if(ray.hit){
  ray.to=ray.from+(ray.to-ray.from)*fraction;
  memcpy(&ray.hitNormal,result.data(),12);
  const float n=circlevr::length(ray.hitNormal);
  if(!std::isfinite(n)||n<.9f||n>1.1f){pending={};return;}
  ray.hitNormal=ray.hitNormal*(1.f/n);
 }
 // Failed/stale query is different from a valid query with zero intersections.
 // Bit19 was checked above and native completion finalized the result list.
 completed=ray;pending={};
 static uint64_t report{};
 if(now-report>5000){report=now;logf("laser native trace serial=%llu weaponHandle=%p hit=%d fraction=%.6f length=%.3fm age=%llums flags=%x; native player exclusion retained",ray.serial,(void*)ray.weapon.handle,ray.hit,fraction,circlevr::length(ray.to-ray.from)/alphaSettings().scale,now-ray.sampledAt,flags);}
}
void kick(uintptr_t aim){
 harvest(aim);
 kickHook->call<void>(aim);
 harvest(aim);
}
void submit(safetyhook::Context& c){
 // c30015: primary reticle SegmentQuery initialized and populated, immediately
 // before its native asynchronous Kick. Other aim/cover/obstruction queries
 // remain intact. Only XYZ changes; packed radii/filter/owner data stay native.
 NativePlayerSample p;circlevr::Pose muzzle;
 if(c.rcx!=c.r14+0x120||!owner(c.r14,p,muzzle)||ptr(c.rcx)!=base()+gameRva(0x27ac638,0x28ee2f0))return;
 const auto input=ptr(c.rcx+0xd0);float ray[8]{};
 if(!readMemory(input,ray,sizeof(ray)))return;
 const auto weapon=activeControllerWeapon(p),weaponHandle=controllerWeaponIdentity(p,weapon);uint32_t weaponGeneration{};
 if(!weaponHandle||!readField(weapon+0xbc,weaponGeneration)||!weaponGeneration)return;
 LaserSightRay next;
 if(cinemaGame()){
  // Read-only native camera/gamepad ray. Keep its original origin, endpoint,
  // filtering, aim assist and range. The completed intersection is the target;
  // the rendered weapon supplies ONLY the visible beam's starting point.
  if(!nativeCinemaLaserRay(ray,next))return;
 }else{
  // Physics can run while the native fire animation has temporarily rewritten
  // the skeleton. The solved support wrist already includes the stock, hand
  // reach and the weapon's calibrated attachment used by the equipped model.
  if(lostLegacy())twoHandSolvedMuzzle(p,hands::latest(),muzzle);
  const auto direction=circlevr::rotate(muzzle.orientation,{0,0,1});
  next.from=muzzle.position;next.to=muzzle.position+direction*(100.f*alphaSettings().scale);
  memcpy(reinterpret_cast<void*>(input),&next.from,12);
  memcpy(reinterpret_cast<void*>(input+0x10),&next.to,12);
 }
 next.owner=playerIdentity(p);next.weapon={weaponHandle,weaponGeneration};
 next.sampledAt=GetTickCount64();next.valid=true;
 std::lock_guard lock(rayMutex);next.serial=++nextSerial;pending=next;pendingQuery=c.rcx;
 static std::atomic<unsigned> n{};if(n++<3)logf("laser query armed ownerHandle=%p weaponHandle=%p query=%p range=%.1fm cinemaReadOnly=%d",(void*)next.owner.handle,(void*)next.weapon.handle,(void*)c.rcx,circlevr::length(next.to-next.from)/alphaSettings().scale,cinemaGame());
}
// Read the already-evaluated asset locator used by the rendered weapon.
// Unlike the simulation fire cache at+930, this follows attachment/IK updates.
// No native joint evaluation/allocation from the rendering thread.
bool renderedMuzzle(uintptr_t weapon,circlevr::Pose& pose){
 const auto loc=ptr(weapon+0x1e0),entries=ptr(loc+8),anim=ptr(loc+0x10);
 unsigned count{};if(!entries||!anim||!readField(loc+4,count)||!count||count>128)return false;
 for(unsigned i=0;i<count;++i){
  const auto entry=entries+i*48;uint32_t hash{};int16_t bone{};
  if(!readField(entry+32,hash)||hash!=0x38bcbb1f)continue;
  if(!readField(entry+36,bone)||bone< -1||bone>255)return false;
  const unsigned joint=bone<0?0:unsigned(bone);uint64_t mask{};
  if(ptr(anim+0x110)&&(!readField(anim+0x70+(joint/64)*8,mask)||!(mask&(1ull<<(joint%64)))))return false;
  float root[8]{},local[8]{};
  if(!readMemory(ptr(anim+0x108)+joint*32,root,32)||!readMemory(entry,local,32))return false;
  for(float f:root)if(!std::isfinite(f))return false;
  for(float f:local)if(!std::isfinite(f))return false;
  circlevr::Quat q{root[4],root[5],root[6],root[7]},l{local[4],local[5],local[6],local[7]};
  const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
  const float localNorm=l.x*l.x+l.y*l.y+l.z*l.z+l.w*l.w;
  if(n<.98f||n>1.02f||localNorm<.98f||localNorm>1.02f)return false;
  circlevr::Vec3 position{local[0],local[1],local[2]};
  const auto gunModel=lostLegacy()?equippedLegacyGunModel(weapon):nullptr;
  if(lostLegacy()&&!gunModel&&bone==0){uint32_t type{};if(readField(weapon+0x860,type))alignLegacyMuzzleRim(type,bone,position);}
  circlevr::Pose jointPose{q,{root[0],root[1],root[2]}};
  auto resolved=circlevr::compose(jointPose,circlevr::Pose{l,position});
  if(lostLegacy()){
   auto modelRoot=jointPose;
   if(joint){float t[8]{};
    if(!readMemory(ptr(anim+0x108),t,sizeof(t)))return false;
    modelRoot={{t[4],t[5],t[6],t[7]},{t[0],t[1],t[2]}};
    const float n=t[4]*t[4]+t[5]*t[5]+t[6]*t[6]+t[7]*t[7];if(!(n>.98f&&n<1.02f))return false;
   }
   auto localPose=circlevr::compose(circlevr::inverse(modelRoot),resolved);
   if(alignLegacyGunModel(gunModel,localPose))resolved=circlevr::compose(modelRoot,localPose);
  }
  if(circlevr::length(resolved.position-pose.position)>2.f)return false;
  pose=resolved;return true;
 }
 return false;
}
LaserSightRay anchorRay(LaserSightRay ray,circlevr::Vec3 position,circlevr::Vec3 direction){
 if(cinemaGame())return nativeCinemaLaserAnchor(ray,position);
 // The TLL dot marks the native closest hit. Re-intersecting an older
 // tangent plane with a new barrel can place it in empty space off the target.
 if(lostLegacy()&&ray.hit){ray.from=position;return ray;}
 float distance=circlevr::length(ray.to-ray.from);
 if(ray.hit){
  const float denominator=circlevr::dot(direction,ray.hitNormal);
  if(denominator<-.02f){
   const float t=circlevr::dot(ray.to-position,ray.hitNormal)/denominator;
   if(std::isfinite(t)&&t>=0&&t<=100.f*alphaSettings().scale)distance=t;
   else ray.hit=false;
  }else ray.hit=false;
 }
 if(!ray.hit)distance=100.f*alphaSettings().scale;
 ray.from=position;ray.to=position+direction*distance;return ray;
}
void meshUpload(safetyhook::Context& c){
 const unsigned count=watchedCount.load(std::memory_order_acquire);bool match=false;
 for(unsigned i=0;i<count;++i)if(watchedMeshes[i].load(std::memory_order_relaxed)==c.rbx){match=true;break;}
 if(!match)return;
 std::lock_guard lock(renderMutex);auto& a=renderAnchor;
 // MeshInstance::Update, immediately after ObjectToAltWorld's translation
 // subtraction. Capture the EXACT matrix registers about to be uploaded.
 // RDI is frame params; RAX the selected camera, RBX the MeshInstance.
 uint64_t frame{};
 const bool needMuzzle=a.heldWeapon.valid()&&!muzzleEyes[a.eye].tick;
 if(!a.active||(!needMuzzle&&(!a.source.valid||a.captured.valid)&&(!a.scopeWanted||a.scopeCaptured))||a.params!=c.rdi||a.camera!=c.rax||
    !readField(c.rdi,frame)||frame!=a.frame)return;
 float originModel[4]{};if(!readMemory(c.rax+0x380,originModel,16))return;
 circlevr::Mat4 renderedModel;
 memcpy(renderedModel.m.data(),c.xmm12.f32,16);memcpy(renderedModel.m.data()+4,c.xmm13.f32,16);memcpy(renderedModel.m.data()+8,c.xmm11.f32,16);
 for(unsigned i=0;i<3;++i)renderedModel.m[12+i]=c.xmm10.f32[i]+originModel[i];renderedModel.m[15]=1;
 for(float f:renderedModel.m)if(!std::isfinite(f))return;
 if(a.scopeWanted&&!a.scopeCaptured)if(const auto* profile=scopeProfile(a.scopeType,lostLegacy()))a.scopeCaptured=scopePoseFromUpload(renderedModel,*profile,a.scope);
 const bool needRay=a.source.valid&&!a.captured.valid&&GetTickCount64()-a.source.sampledAt<=100;
 if(!needMuzzle&&!needRay)return;
 float cached[8]{},root[8]{};
 const auto anim=ptr(ptr(a.weapon+0x1e0)+0x10);
 if(!readMemory(ptr(anim+0x108),root,32))return;
 if(lostLegacy())memcpy(cached,root,sizeof(cached));
 else if(!readMemory(a.weapon+0x930,cached,32))return;
 circlevr::Pose muzzle{{cached[4],cached[5],cached[6],cached[7]},{cached[0],cached[1],cached[2]}};
 if(!renderedMuzzle(a.weapon,muzzle))return;
 circlevr::Quat rootQ{root[4],root[5],root[6],root[7]};
 const float n=rootQ.x*rootQ.x+rootQ.y*rootQ.y+rootQ.z*rootQ.z+rootQ.w*rootQ.w;
 if(!std::isfinite(n)||n<.98f||n>1.02f)return;
 const auto local=circlevr::compose(circlevr::inverse(circlevr::Pose{rootQ,{root[0],root[1],root[2]}}),muzzle);
 const auto& model=renderedModel;
 if(needMuzzle){
  circlevr::Pose uploaded{};
  if(attachmentPoseFromUpload(model,local,uploaded))
   muzzleEyes[a.eye]={uploaded,a.player,a.heldWeapon,frame,GetTickCount64()};
 }
 if(!needRay)return;
 const auto p=model*circlevr::Vec4{local.position.x,local.position.y,local.position.z,1};
 const auto d=circlevr::rotate(local.orientation,{0,0,1});
 const auto v=model*circlevr::Vec4{d.x,d.y,d.z,0};
 const float length=circlevr::length(circlevr::Vec3{v.x,v.y,v.z});if(!std::isfinite(length)||length<.5f||length>2)return;
 a.captured=anchorRay(a.source,{p.x,p.y,p.z},circlevr::Vec3{v.x,v.y,v.z}*(1/length));
 if(legacyShotSamplingEnabled())lastCapturedRay=a.captured;
 static uint64_t report[2]{};static float peak[2]{};static unsigned samples[2]{};
 peak[a.eye]=std::max(peak[a.eye],circlevr::length(muzzle.position-a.captured.from));++samples[a.eye];
 const auto now=GetTickCount64();if(now-report[a.eye]>5000){report[a.eye]=now;
  logf("laser weapon upload frame=%llu eye=%u mesh=%p samples=%u maxSkeletonDelta=%.6fm muzzle=(%.5f %.5f %.5f); captured ObjectToAltWorld registers",a.frame,a.eye,(void*)c.rbx,samples[a.eye],peak[a.eye]/alphaSettings().scale,p.x,p.y,p.z);peak[a.eye]=0;samples[a.eye]=0;
 }
}
bool signature(uintptr_t rva,const char* bytes,size_t size){std::array<char,24> actual{};return size<=actual.size()&&readMemory(base()+rva,actual.data(),size)&&!memcmp(bytes,actual.data(),size);}
struct NpcLaserRequest { uintptr_t weapon{}; uint32_t generation{}; uint64_t tick{};NpcLaserSegment beam{}; };
std::array<NpcLaserRequest,32> npcLaserRequests{};
std::mutex npcLaserMutex;
bool npcLaserDiagnostics(){static const bool enabled=alphaFlag("THIEF_SHOT_PAIR_CAPTURE",false);return enabled;}
struct NpcTracer {
 uintptr_t object{};uint32_t generation{};uint64_t opened{};float progress{};
 NpcLaserSegment segment{};
};
std::array<NpcTracer,64> npcTracers{};
void observeTracerInit(safetyhook::Context& c){
 // Tracer::Init receives a generation-checked shooter. Use the same actor
 // class bit that the native "npc-fired-weapon" event tests.
 NativeObjectIdentity shooter{};uint32_t generation{},typeBit{};
 if(!readField(c.r14+0xbc,generation))return;
 const auto now=GetTickCount64();
 bool npc=false;
 if(readField(c.r15,shooter.handle)&&readField(c.r15+8,shooter.generation)&&shooter.valid()&&
    readField(base()+0x3d43fa4,typeBit)&&typeBit<8192){
  const auto actor=resolveNativeIdentity(shooter,[](uintptr_t a,auto& v){return readField(a,v);});
  uint64_t mask{};
  const auto traits=actor?ptr(actor+0x30):0;
  npc=traits&&readField(traits+0x20+(typeBit/64)*8,mask)&&(mask&(1ull<<(typeBit%64)));
 }
 std::lock_guard lock(npcLaserMutex);
 auto* slot=&npcTracers.front();
 for(auto& item:npcTracers){
  if(item.object==c.r14){slot=&item;break;}
  if(item.opened<slot->opened)slot=&item;
 }
 if(npc)*slot={c.r14,generation,now};
 else if(slot->object==c.r14)*slot={};
}
void observeTracerTravel(safetyhook::Context& c){
 // Native particle update: distance already travelled, normalized flight
 // direction and distance to the bound endpoint are in game-world units.
 const auto now=GetTickCount64();
 uint32_t generation{};float travel{};
 circlevr::Vec3 origin{};
 if(!readField(c.rsi+0xbc,generation)||!readField(c.rsi+0x1e0,travel)||!readField(c.rsi+0x150,origin))return;
 const circlevr::Vec3 dir{c.xmm11.f32[0],c.xmm11.f32[1],c.xmm11.f32[2]};
 const float limit=c.xmm9.f32[0];
 if(!(limit>.01f&&limit<10000.f&&travel>0&&std::abs(circlevr::dot(dir,dir)-1.f)<.01f))return;
 const float tip=std::min(travel,limit);
 std::lock_guard lock(npcLaserMutex);
 for(auto& item:npcTracers)if(item.object==c.rsi&&item.generation==generation&&now-item.opened<4000){
  if(tip<=item.progress+.001f)return;
  const float tail=std::max(0.f,tip-1.25f*alphaSettings().scale);
  item.segment={origin+dir*tail,origin+dir*tip,now,true};item.progress=tip;
  static uint64_t last{};
  if(npcLaserDiagnostics()&&now-last>750){last=now;logf("TLL NPC bullet tracer travel=%.3f endpointDistance=%.3f",travel,limit);}
  break;
 }
}
void observeNpcLaserRequest(safetyhook::Context& c){
 const bool active=static_cast<unsigned char>(c.rdi)!=0;
 const auto now=GetTickCount64();
 uint32_t generation{};if(!readField(c.rbp+0xbc,generation))return;
 std::lock_guard lock(npcLaserMutex);
 auto* slot=&npcLaserRequests.front();
 for(auto& item:npcLaserRequests){
  if(item.weapon==c.rbp){slot=&item;break;}
  if(item.tick<slot->tick)slot=&item;
 }
 if(active){
  if(slot->weapon!=c.rbp||slot->generation!=generation)*slot={c.rbp,generation,now};
  slot->tick=now;
 }
 else if(slot->weapon==c.rbp)*slot={};
 static uint64_t report[2]{};
 if(npcLaserDiagnostics()&&now-report[active]>3000){report[active]=now;
  logf("TLL NPC laser request active=%d actor=%p weapon=%p generation=%u",active,(void*)c.rbx,(void*)c.rbp,generation);}
}
void observeNpcLaserEmitter(safetyhook::Context& c){
 uint8_t active{};uint32_t generation{};
 if(!readField(c.rsi+0xa19,active)||!active||!readField(c.rsi+0xbc,generation))return;
 const auto now=GetTickCount64();
 const float distance=c.xmm12.f32[0];
 if(!(distance>0&&distance<100000.f))return;
 // The native particle setup reuses the stack slot for orientation. XMM11
 // retains the original world locator through the emitter call (Win64 ABI).
 const circlevr::Vec3 origin{c.xmm11.f32[0],c.xmm11.f32[1],c.xmm11.f32[2]};circlevr::Vec3 target{};
 if(!readField(c.rsi+0xa20,target))return;
 const float measured=circlevr::length(target-origin);
 if(!(measured>.001f&&std::abs(measured-distance)<std::max(.05f,distance*.005f)))return;
 std::lock_guard lock(npcLaserMutex);
 for(auto& item:npcLaserRequests)if(item.weapon==c.rsi&&item.generation==generation&&now-item.tick<300){
  item.beam={origin,target,now};
  static uint64_t reported{};
  if(npcLaserDiagnostics()&&now-reported>1000){reported=now;logf("TLL NPC laser emitter weapon=%p length=%.3f from=(%.3f %.3f %.3f) to=(%.3f %.3f %.3f)",
    (void*)c.rsi,distance,origin.x,origin.y,origin.z,target.x,target.y,target.z);}
  break;
 }
}
}
NpcLasers nativeNpcLasers(){
 NpcLasers result;std::lock_guard lock(npcLaserMutex);const auto now=GetTickCount64();
 for(const auto& item:npcLaserRequests)if(item.beam.sampledAt&&now-item.beam.sampledAt<100&&result.count<result.beams.size())
  result.beams[result.count++]=item.beam;
 for(const auto& item:npcTracers)if(item.segment.sampledAt&&now-item.segment.sampledAt<=40&&result.count<result.beams.size())
  result.beams[result.count++]=item.segment;
 return result;
}
bool readRenderedWeaponMuzzle(uintptr_t weapon,circlevr::Pose& nearby){return renderedMuzzle(weapon,nearby);}
const LegacyGunModel* equippedLegacyGunModel(uintptr_t weapon){
 const auto mesh=ptr(weapon+0x198),groups=ptr(mesh+8);uint32_t count{},generation{};
 if(!groups||!readField(mesh+0x14,count)||!count||count>64||!readField(weapon+0xbc,generation))return nullptr;
 struct Cache {uintptr_t weapon{},groups{},resource{};uint32_t generation{},group{};const LegacyGunModel* model{};};
 static thread_local Cache cache;
 if(cache.model&&cache.weapon==weapon&&cache.groups==groups&&cache.generation==generation&&cache.group<count&&
    ptr(ptr(groups+cache.group*0x250)+0x1b0)==cache.resource)return cache.model;
 for(unsigned g=0;g<count;++g){
  const auto fg=ptr(groups+g*0x250),res=ptr(fg+0x1b0),inst=ptr(fg+0x1d0),name=ptr(res+0x38);
  char text[96]{};
  if(!inst||!name||name!=ptr(inst+0x170)||!readMemory(name,text,sizeof(text)-1))continue;
  if(auto model=legacyGunModelByName(text)){cache={weapon,groups,res,generation,g,model};return model;}
 }
 return nullptr;
}
uint32_t equippedLegacyAttachmentType(uintptr_t weapon,uint32_t type){
 return legacyAttachmentType(type,equippedLegacyGunModel(weapon));
}
void finishWeaponFireView(uint64_t frame,bool accepted){
 std::lock_guard lock(renderMutex);
 visibleMuzzle=accepted?stereoWeaponFireView(muzzleEyes[0],muzzleEyes[1],frame,alphaSettings().scale):WeaponFireView{};
}
WeaponFireView recentWeaponFireView(){std::lock_guard lock(renderMutex);return visibleMuzzle;}
void presentWeaponLaser(const LaserSightRay& left,const LaserSightRay& right,uint64_t recenter){
 std::lock_guard lock(presentationMutex);presentedRecenter=recenter;
 presentedLaser=sameLaserSource(left,right)&&left.hit&&right.hit&&left.serial==right.serial?left:LaserSightRay{};
}
LaserSightRay presentedWeaponLaser(uint64_t recenter){
 std::lock_guard lock(presentationMutex);return recenter==presentedRecenter?presentedLaser:LaserSightRay{};
}
void publishShotVisual(const LaserSightRay& ray){std::lock_guard lock(presentationMutex);latestShot=ray;}
void attachShotFlash(LaserSightRay& shot,uint64_t frame,unsigned eye){
 if(!shot.valid||eye>1)return;
 std::lock_guard lock(renderMutex);const auto& view=muzzleEyes[eye];
 if(view.tick&&view.frame==frame&&view.player.actor==shot.owner&&view.weapon==shot.weapon){
  shot.flashAt=view.muzzle.position;shot.flashAttached=true;
 }
}
LaserSightRay shotVisualSnapshot(uint64_t frame,unsigned eye){
 if(!lostLegacy()||cinemaGame())return {};
 LaserSightRay shot;
 {std::lock_guard lock(presentationMutex);shot=latestShot;}
 if(!shot.valid||GetTickCount64()-shot.sampledAt>80)return {};
 if(shot.mounted){
  const auto player=observeNativePlayer();
  if(player.body!=BodyContext::MountedWeapon||playerIdentity(player)!=shot.owner||!firstPersonSelfView(player))return {};
  const auto read=[](uintptr_t addr,auto& v){return readField(addr,v);};
  OwnedTurret owned;
  return ownedTurret(base(),shot.owner,player.player,ptr(player.player+0x1ec0),
    resolveNativeIdentity(shot.weapon,read),read,owned,true)&&owned.gun==shot.weapon?shot:LaserSightRay{};
 }
 {std::lock_guard lock(renderMutex);const auto& a=renderAnchor;
  if(a.active&&a.frame==frame&&a.eye==eye&&a.heldWeapon.valid())
   return shot.owner==a.player.actor&&shot.weapon==a.heldWeapon?shot:LaserSightRay{};
 }
 // Hip fire can precede the mesh's first upload after drawing the gun.
 const auto player=observeNativePlayer();const auto weapon=activeControllerWeapon(player);uint32_t generation{};
 if(!lostLegacyFirstPersonActive()||shot.owner!=playerIdentity(player)||!weapon||!readField(weapon+0xbc,generation)||
    !shot.weapon.matches(controllerWeaponIdentity(player,weapon),generation))return {};
 return shot;
}
bool legacyShotSamplingEnabled(){
 static const bool enabled=lostLegacy()&&!cinemaGame()&&GetEnvironmentVariableW(L"THIEF_LOG",nullptr,0)>0;
 return enabled;
}
LaserSightRay recentWeaponMeshRay(NativeObjectIdentity owner,NativeObjectIdentity weapon){
 std::lock_guard lock(renderMutex);
 if(!lastCapturedRay.valid||lastCapturedRay.owner!=owner||lastCapturedRay.weapon!=weapon||
    GetTickCount64()-lastCapturedRay.sampledAt>100)return {};
 return lastCapturedRay;
}
void beginLaserSightEye(uintptr_t params,uint64_t frame,uintptr_t camera,unsigned eye){
 watchedCount.store(0,std::memory_order_release);
 {std::lock_guard lock(renderMutex);renderAnchor={};if(eye<2)muzzleEyes[eye]={};}
 if(!renderAttachmentsEnabled()||eye>1)return;
 LaserSightRay ray;{std::lock_guard lock(rayMutex);ray=completed;}
 std::lock_guard lock(renderMutex);renderAnchor={};
 NativePlayerSample p;circlevr::Pose muzzle;
 const auto player=observeNativePlayer();
 uint32_t scopeType{};const auto held=activeControllerWeapon(player);
 if(held&&readField(held+gameRva(0x820,0x860),scopeType)&&lostLegacy())scopeType=equippedLegacyAttachmentType(held,scopeType);
 const bool scopeWanted=!cinemaGame()&&scopeProfile(scopeType,lostLegacy())&&
  (lostLegacy()?lostLegacyFirstPersonActive():firstPersonActive())&&controllerWeaponState(player.body,player.state);
 const bool wantMuzzle=lostLegacy()&&!cinemaGame()&&held&&lostLegacyFirstPersonActive()&&controllerWeaponState(player.body,player.state);
 const bool rayReady=ray.valid&&GetTickCount64()-ray.sampledAt<=100&&owner(player.aim,p,muzzle)&&ray.owner.matches(p.handle,p.generation);
 if(!wantMuzzle&&!scopeWanted&&!rayReady)return;
 if(scopeWanted||wantMuzzle)p=player;
 const auto weapon=activeControllerWeapon(p);uint32_t generation{};
 if(!weapon||!(cinemaGame()?controllerWeaponHandAttached(p,weapon):controllerWeaponPrimaryAttached(p,weapon))||!readField(weapon+0xbc,generation))return;
 if(!rayReady||!ray.weapon.matches(controllerWeaponIdentity(p,weapon),generation))ray={};
 // Visibility alone follows the solved support grip. Keep the existing
 // muzzle/collision query intact for native one-handed aiming and shooting.
 if(!cinemaGame()&&!twoHandSupportHeld(p,hands::latest()))ray={};
 if(!wantMuzzle&&!scopeWanted&&!ray.valid)return;
 // A scoped/culled native weapon can have no mesh upload. Cinema still has
 // the current native target; show only its depth-tested point in that case.
 renderAnchor={params,camera,weapon,frame,eye,ray,{},true};
 renderAnchor.scopeWanted=scopeWanted;
 renderAnchor.scopeType=scopeType;
 if(wantMuzzle){
  renderAnchor.player=playerInputIdentity(player,firstPersonRecenterSerial());
  renderAnchor.heldWeapon={controllerWeaponIdentity(p,weapon),generation};
 }
 const auto mesh=ptr(weapon+0x198),groups=ptr(mesh+8);uint32_t groupCount{};unsigned count{};
 if(!groups||!readField(mesh+0x14,groupCount)||!groupCount||groupCount>64)return;
 for(unsigned g=0;g<groupCount;++g){const auto group=groups+g*0x250;unsigned char lods{};
  if(!readField(group+0x242,lods)||lods>12)continue;
  for(unsigned i=0;i<lods&&count<watchedMeshes.size();++i){
   const auto fg=ptr(group+i*32),instance=ptr(fg+0x1d0),resource=ptr(fg+0x1b0),name=ptr(instance+gameRva(0x178,0x170));
   if(instance&&name&&name==ptr(resource+0x38))watchedMeshes[count++].store(instance,std::memory_order_relaxed);
  }
 }
 // Only this frame's renderer keeps a concrete object address. Persistent
 // collision/FrameGen samples above keep handle + generation instead.
 watchedCount.store(count,std::memory_order_release);
}
void endLaserSightEye(){watchedCount.store(0,std::memory_order_release);std::lock_guard lock(renderMutex);renderAnchor.active=false;}
LaserSightRay laserSightWorldSnapshot(uint64_t frame,unsigned eye){
 std::lock_guard lock(renderMutex);const auto& a=renderAnchor;
 if(a.frame!=frame||a.eye!=eye)return {};
 if(!a.captured.valid){
  if(!cinemaGame()||!a.source.valid||GetTickCount64()-a.source.sampledAt>100)return {};
  auto point=a.source;point.pointOnly=true;return point;
 }
 // No fallback to another frame's pose. An unmatched weapon upload produces
 // no laser rather than a beam floating away from the visible mesh.
 return a.captured;
}
bool scopeWorldSnapshot(uint64_t frame,unsigned eye,circlevr::Pose& scope,uint32_t& type){
 std::lock_guard lock(renderMutex);const auto& a=renderAnchor;
 if(a.frame!=frame||a.eye!=eye||!a.scopeCaptured)return false;
 scope=a.scope;type=a.scopeType;return true;
}
LaserSightRay laserSightToLocal(const LaserSightRay& source,const float* view,const circlevr::Pose& eye,float scale){
 if(!source.valid||!std::isfinite(scale)||scale<=0)return {};
 auto out=source;
 auto convert=[&](circlevr::Vec3 p){
  circlevr::Vec3 v{view[0]*p.x+view[4]*p.y+view[8]*p.z+view[12],view[1]*p.x+view[5]*p.y+view[9]*p.z+view[13],view[2]*p.x+view[6]*p.y+view[10]*p.z+view[14]};
  return circlevr::transformPoint(eye,{-v.x/scale,v.y/scale,-v.z/scale});
 };
 out.from=convert(source.from);out.to=convert(source.to);
 if(out.flashAttached){
  out.flashAt=convert(source.flashAt);
  out.flashAttached=std::isfinite(out.flashAt.x)&&std::isfinite(out.flashAt.y)&&std::isfinite(out.flashAt.z);
 }
 for(float f:{out.from.x,out.from.y,out.from.z,out.to.x,out.to.y,out.to.z})if(!std::isfinite(f))return {};
 return out;
}
void installLaserSight(){
 if(!alphaEnabled()||alphaFlatTestEnabled())return;static std::once_flag once;std::call_once(once,[]{
  if(lostLegacy()&&!cinemaGame()){
   static safetyhook::MidHook requestHook,emitterHook;
   if(signature(0x1515eb1,"\xc5\x78\x10\x5d\xb0\x41\x85\xc7",8)&&
      signature(0x422e5d,"\x40\x88\xbd\x19\x0a\x00\x00\xc5\xf8\x11\xb5\x20\x0a\x00\x00",15)&&
      signature(0x1516258,"\xc4\xc1\x78\x28\xdc\x48\x8b\xd3\xc5\xf8\x77\xe8\xf8\xbb\x6c\x00",16)){
    requestHook=safetyhook::create_mid((void*)(base()+0x422e5d),observeNpcLaserRequest);
    emitterHook=safetyhook::create_mid((void*)(base()+0x1516258),observeNpcLaserEmitter);
   }
   logf("TLL NPC laser diagnostics requestHook=%d emitterHook=%d",bool(requestHook),bool(emitterHook));
   static safetyhook::MidHook init,tracing;
   if(signature(0x155c640,"\x45\x89\xa6\x94\x02\x00\x00\x41\x0f\xb6\x87\x88\x00\x00\x00",15)&&
      signature(0x155d3ad,"\xc5\x7a\x11\x4c\x24\x40\x44\x38\xa6\x90\x02\x00\x00",13)&&
      signature(0x1519a6c,"\x8b\x15\x32\xa5\x82\x02\x49\x8b\x45\x30",10)){
    init=safetyhook::create_mid((void*)(base()+0x155c640),observeTracerInit);
    if(init)tracing=safetyhook::create_mid((void*)(base()+0x155d3ad),observeTracerTravel);
   }
   logf("TLL NPC bullet tracer init=%d travel=%d",bool(init),bool(tracing));
  }
  if(!renderAttachmentsEnabled())return;
  if(!signature(gameRva(0xc2fb50,0xcb0200),"\x48\x8b\xc4\x48\x89\x58\x10\x48\x89\x70\x18",11)||
     !signature(gameRva(0xc30015,0xcb06c5),"\xff\x50\x18\x48\x8b\x87\xd0\x00\x00\x00",10)||
     !signature(gameRva(0x1df9ea0,0x1f23970),"\x40\x55\x57\x41\x56\x48\x81\xec\x90\x00\x00\x00",12)||
     (cinemaGame()&&(!signature(gameRva(0x10236e9,0x10af299),"\xc6\x86\x3d\x01\x00\x00\x01",7)||
                    !signature(gameRva(0x1023db8,0x10af968),"\xc6\x81\x3d\x01\x00\x00\x00",7)))){
   logf("laser refused: native query signature mismatch");return;
  }
  kickHook=new safetyhook::InlineHook(safetyhook::create_inline((void*)(base()+gameRva(0xc2fb50,0xcb0200)),(void*)kick,safetyhook::InlineHook::StartDisabled));
  auto submission=new safetyhook::MidHook(safetyhook::create_mid((void*)(base()+gameRva(0xc30015,0xcb06c5)),submit,safetyhook::MidHook::StartDisabled));
  const bool ok=*kickHook&&*submission&&bool(kickHook->enable())&&bool(submission->enable());
  if(!ok){(void)kickHook->disable();(void)submission->disable();}
  // The mesh hook is mandatory for attaching the beam to the actual weapon.
  // Native HUD decoration filtering is independent of laser readiness.
  bool uploadReady=false;
  if(signature(gameRva(0x178f08c,0x1885d7f),lostLegacy()?"\xc5\x78\x5c\xd1\xe8\x78\x00\xff\xff":"\xc5\x78\x5c\xd1\xe8\x7b\x02\xff\xff",9)){
   auto* upload=new safetyhook::MidHook(safetyhook::create_mid((void*)(base()+gameRva(0x178f090,0x1885d83)),meshUpload));
   uploadReady=bool(*upload);
   logf("laser owned weapon upload hook installed=%d rva=%llx; frame/eye/camera/mesh validated",bool(*upload),static_cast<unsigned long long>(gameRva(0x178f090,0x1885d83)));
  }else logf("laser weapon upload refused: MeshInstance signature mismatch");
  logf("laser native adapter installed=%d cinema=%d; %s",ok&&uploadReady,cinemaGame(),cinemaGame()?"native gamepad target observed without query changes; rendered muzzle to world impact":"two-hand support only; tracked muzzle/native collision query; no extra simulation");
 });
}
}

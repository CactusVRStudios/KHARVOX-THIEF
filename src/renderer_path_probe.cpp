#include "renderer_path_probe.hpp"
#include "scene_state.hpp"
#include "draw_probe.hpp"
#include "native_eye_camera.hpp"
#include "eye_projection_policy.hpp"
#include "view_world_reconstruction.hpp"
#include "native_color_capture.hpp"
#include "grenade_arc_buffers.hpp"
#include "native_dlss.hpp"
#include "frame_generation.hpp"
#include "exception_probe.hpp"
#include "camera_hook.hpp"
#include "particle_eye_views.hpp"
#include "water_eye_views.hpp"
#include "rain_eye_draws.hpp"
#include "rain_shadow_basis.hpp"
#include "light_pass_audit.hpp"
#include "shadow_draw_audit.hpp"
#include "shadow_map_audit.hpp"
#include "lighting_surface_audit.hpp"
#include "window_light_audit.hpp"
#include "column_reflection_comparison.hpp"
#include "local_shadow_views.hpp"
#include "volumetric_shadow_views.hpp"
#include "local_shadow_raster_views.hpp"
#include "cloud_shadow_eye_views.hpp"
#include "decal_eye_surfaces.hpp"
#include "mesh_eye_update.hpp"
#include "mesh_ray_groups.hpp"
#include "deferred_pose_eye.hpp"
#include "tower_geometry_eye.hpp"
#include "sun_shadow_views.hpp"
#include "stereo_timing.hpp"
#include "cinema_trace.hpp"
#include "stall_probe.hpp"
#include "gpu_performance.hpp"
#include "diagnostic_input.hpp"
#include "upload_lifetime_audit.hpp"
#include "recording_lifetime_audit.hpp"
#include "native_job_audit.hpp"
#include "self_visibility.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <algorithm>
namespace {
safetyhook::InlineHook* hook{};
std::atomic<bool> installed{},requested{},used{};
bool pairProbe{},continuousMode{},rainBasisReady{};
std::atomic<bool> stereoEnabled{};
std::atomic<bool> singleEyeComparison{};
std::atomic<bool> nativeTemporalComparison{};
std::atomic<bool> overlapEnabled{};bool overlapAllowed{};
std::atomic<bool> retryMissingColor{},cancelMissingRetry{};
std::atomic<unsigned> missingColorAttempts{};
std::atomic<bool> configurationRecoveryAllowed{};
std::atomic<uintptr_t> rayParams{};
std::atomic<uint64_t> rayFrame{};
std::atomic<bool> rayClaimed{};
uintptr_t rayReturn{};
std::atomic<bool> replayEye{};
uintptr_t coarseAllocationEnd{},coarseStartEnd{},rayCleanup{};
bool isReplay(uintptr_t params){uint64_t f{};return replayEye.load()&&params==rayParams.load()&&thief::readField(params,f)&&f==rayFrame.load();}
// These five jobs update shared world-space water-property maps, not an eye's
// color/depth view. Keep the first invocation's maps for its paired eye. Skip
// scheduling as a unit (including Clear), never abandon an allocated worker.
uintptr_t waterPropertiesEnd{};
struct WaterPropertyFrame {uintptr_t params{},context{};uint64_t frame{};};
WaterPropertyFrame waterPropertyFrame{};
void waterPropertiesOnce(safetyhook::Context& ctx){
 uintptr_t params{},context{};uint64_t frame{};
 if(!thief::readField(ctx.r15+8,params)||!nativeEyeSampleActive(params)||
    !thief::readField(params,frame)||!thief::readField(params+thief::gameRva(0x10a18,0x10a78),context))return;
 if(!isReplay(params)){waterPropertyFrame={params,context,frame};return;}
 if(waterPropertyFrame.params!=params||waterPropertyFrame.context!=context||waterPropertyFrame.frame!=frame)return;
 // All native branches converge here with EDI=0. MainDrawCore has already
 // joined and submitted the first eye before the paired invocation begins.
 ctx.rdi=0;ctx.rip=waterPropertiesEnd;
 static unsigned reports{};if(++reports<=4||reports%1800==0)
  logf("stereo shared water properties reused frame=%llu context=%p pairs=%u; clear/particles/mesh/flow scheduled once, eye water draws retained",frame,(void*)context,reports);
}
bool installWaterPropertiesOnce(uintptr_t base){
 wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_REPEAT_WATER_PROPERTIES",flag,2);if(flag[0]==L'1')return false;
 const std::array<unsigned char,12> start=thief::lostLegacy()?std::array<unsigned char,12>{0x49,0x8b,0x47,0x08,0x48,0x83,0xb8,0x78,0x0a,0x01,0x00,0x00}:std::array<unsigned char,12>{0x49,0x8b,0x47,0x08,0x48,0x83,0xb8,0x18,0x0a,0x01,0,0};
 const std::array<unsigned char,9> end=thief::lostLegacy()?std::array<unsigned char,9>{0x33,0xd2,0x48,0x8d,0x8d,0xf0,0x06,0x00,0x00}:std::array<unsigned char,9>{0x33,0xd2,0x48,0x8d,0x8d,0,0x07,0,0};
 std::array<unsigned char,12> a{};std::array<unsigned char,9> b{};
 if(!thief::readMemory(base+thief::gameRva(0x15773e3,0x1662bb3),a.data(),a.size())||a!=start||
    !thief::readMemory(base+thief::gameRva(0x1577601,0x1662dd1),b.data(),b.size())||b!=end)return false;
 waterPropertiesEnd=base+thief::gameRva(0x1577601,0x1662dd1);
 auto* h=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+thief::gameRva(0x15773e3,0x1662bb3)),waterPropertiesOnce));
 return bool(*h);
}
void coarseAllocateOnce(safetyhook::Context& ctx){uintptr_t p{};if(thief::readField(ctx.r15+8,p)&&isReplay(p))ctx.r9=0;}
void coarseStartOnce(safetyhook::Context& ctx){if(isReplay(ctx.rdx))ctx.rip=coarseStartEnd;}
std::array<std::atomic<uintptr_t>,32> replayJobs{};
std::atomic<unsigned> taggedJobs{},skippedJobs{};
void tagRayWorker(safetyhook::Context& ctx){
 uintptr_t params{};if(!thief::readField(ctx.r15+8,params)||!isReplay(params))return;
 for(auto& slot:replayJobs){uintptr_t empty=0;if(slot.compare_exchange_strong(empty,ctx.r8)){
  auto n=++taggedJobs;if(n<=2||n%300==0)logf("right-eye ray job tagged=%u args=%p",n,(void*)ctx.r8);return;
 }}
 logf("ERROR right-eye ray job tracking capacity exhausted");
}
void rayWorkerOnce(safetyhook::Context& ctx){
 for(auto& slot:replayJobs){uintptr_t job=ctx.rbx;if(slot.compare_exchange_strong(job,0)){
  ctx.rip=rayCleanup;auto n=++skippedJobs;if(n<=2||n%300==0)logf("right-eye ray job skipped=%u args=%p",n,(void*)ctx.rbx);return;
 }}
}
uintptr_t meshRayImage{};
void checkMeshRayGroups(safetyhook::Context& ctx){
 // This point is before the native scheduler receives the descriptors. R12D
 // counts initialized records, EDI counts jobs, and RBP owns the group array.
 const auto* jobs=*reinterpret_cast<const thief::MeshRayJob* const*>(ctx.rbp+0x18);
 const auto records=*reinterpret_cast<const uintptr_t*>(ctx.rbp+0x38);
 auto* groups=reinterpret_cast<thief::MeshRayGroup*>(ctx.rbp+0x130);
 const auto count=static_cast<uint32_t>(ctx.rdi);
 if(jobs&&count&&jobs[0].worker==meshRayImage+0x17a01f0){
  static std::atomic<bool> reported{};
  if(!reported.load(std::memory_order_relaxed)&&count==static_cast<uint32_t>(ctx.r12)&&count<=4096&&
     jobs[0].argument==records&&jobs[count-1].argument==records+(count-1)*0x50&&
     !reported.exchange(true,std::memory_order_relaxed))
   logf("TLL mesh ray submission verified: %u individual jobs for %u initialized records",count,count);
  return;
 }
 const auto repaired=thief::boundMeshRayGroups(groups,jobs,count,records,
                                               static_cast<uint32_t>(ctx.r12),meshRayImage+0x17a0450);
 if(repaired){
  static std::atomic<unsigned> batches{};
  if(batches.fetch_add(1,std::memory_order_relaxed)<4)
   logf("TLL mesh ray groups bounded before submission: groups=%u records=%u corrected=%u",
        static_cast<unsigned>(ctx.rdi),static_cast<unsigned>(ctx.r12),repaired);
 }
}
template<bool Grouped> void loadMeshRayTable(safetyhook::Context& ctx){
 const auto tree=Grouped?ctx.r15:ctx.rdi;
 uintptr_t table{};
 if(tree)memcpy(&table,reinterpret_cast<const void*>(tree),sizeof(table));
 const auto action=thief::meshRayAction(Grouped,tree,table);
 if(action==thief::MeshRayAction::Cast){
  // Exactly the displaced MOV and LEA. Keep the sampled table for dispatch.
  ctx.rax=table;
  ctx.r8=meshRayImage+0x17a0020;
  ctx.rip=meshRayImage+(Grouped?0x17a063f:0x17a034d);
  return;
 }
 if(action==thief::MeshRayAction::EndGroup){
  ctx.rip=meshRayImage+0x17a0706; // native group epilogue; no output write
 }else{
  ctx.rax=0;
  ctx.rip=meshRayImage+(Grouped?0x17a06ab:0x17a03c5); // native zero-hit result
 }
 static std::atomic<unsigned> misses{};
 if(misses.fetch_add(1,std::memory_order_relaxed)<4)
  logf("TLL mesh ray unavailable geometry: grouped=%d endedGroup=%d",Grouped,action==thief::MeshRayAction::EndGroup);
}
void installLegacyMeshRayGuards(uintptr_t base){
 const auto matches=[base](uintptr_t rva,const auto& signature){
  std::array<unsigned char,sizeof(signature)> actual{};
  return thief::readMemory(base+rva,actual.data(),actual.size()) &&
         !memcmp(actual.data(),signature,sizeof(signature));
 };
 const unsigned char makeGroup[]{0x48,0x89,0x72,0x08,0x48,0x8d,0x05,0x2c,0xdc,0xff,0xff};
 const unsigned char submit[]{0x8b,0xf7,0x48,0xc7,0x44,0x24,0x28,0xff,0xff,0xff,0x00};
 const unsigned char table[]{0x49,0x8b,0x07,0x4c,0x8d,0x05,0xe1,0xf9,0xff,0xff};
 const unsigned char singleTable[]{0x48,0x8b,0x07,0x4c,0x8d,0x05,0xd3,0xfc,0xff,0xff};
 const unsigned char singleResult[]{0xff,0x50,0x10,0xc5,0x78,0x28,0x9c,0x24,0xc0,0,0,0,0x8b,0xf8};
 const unsigned char groupReturn[]{0x48,0x8b,0x8d,0xc0,0,0,0,0x48,0x33,0xcc};
 const unsigned char groupOption[]{0x80,0x3d,0x67,0xdf,0x83,0x02,0,0x0f,0x84,0x67,0x02,0,0};
 const unsigned char singleJob[]{0x48,0x8d,0x15,0xf1,0xd7,0xff,0xff,0x48,0x89,0x95,0x80,0,0,0,
                                 0x48,0x89,0x9d,0x88,0,0,0};
 const unsigned char dispatch[]{0xc5,0xf8,0x11,0x45,0x10,0xff,0x50,0x10,0x44,0x8b,0xf0,
                                0x3d,0xff,0xff,0x00,0x00,0x72,0x42};
 const unsigned char next[]{0xff,0xc7,0x66,0x44,0x89,0x73,0x02,0x3b,0x3e,0x0f,0x82,0xda,0xfd,0xff,0xff};
 if(!matches(0x17a2819,makeGroup)||!matches(0x17a2f9a,submit)||!matches(0x17a0635,table)||
    !matches(0x17a06a3,dispatch)||!matches(0x17a06f7,next)||!matches(0x17a0706,groupReturn)||
    !matches(0x17a0343,singleTable)||!matches(0x17a03c2,singleResult)||
    !matches(0x17a2663,groupOption)||!matches(0x17a29f8,singleJob)){
  logf("TLL mesh ray guards unavailable: native signatures differ");return;
 }
 meshRayImage=base;
 using Mid=safetyhook::MidHook;
 static auto grouped=safetyhook::create_mid(reinterpret_cast<void*>(base+0x17a0635),loadMeshRayTable<true>,Mid::StartDisabled);
 static auto single=safetyhook::create_mid(reinterpret_cast<void*>(base+0x17a0343),loadMeshRayTable<false>,Mid::StartDisabled);
 if(!grouped||!single||grouped.original_bytes().size()!=sizeof(table)||single.original_bytes().size()!=sizeof(singleTable)||
    !grouped.enable()||!single.enable()){logf("TLL mesh ray worker guard unavailable");return;}
 static auto producer=safetyhook::create_mid(reinterpret_cast<void*>(base+0x17a2f9a),checkMeshRayGroups);
 // Force the engine's own "Group KdTree Raycasts" off branch at construction.
 // The native pools hold 4096 queries and 4096 single jobs. Both paths share
 // the scheduler, completion counter and hit collection.
 static auto route=safetyhook::create_inline(reinterpret_cast<void*>(base+0x17a2663),reinterpret_cast<void*>(base+0x17a28d7));
 logf("TLL mesh ray workers protected: individual route=%d submission observer=%d",bool(route),bool(producer));
}
bool installRaycastOnce(uintptr_t base){
 // Reentry must omit allocation AND submission of the coarse raycast too.
 // Otherwise ProcessRayCasts is skipped but its newly reserved pool entry leaks.
 struct Site{uintptr_t rva;std::array<unsigned char,5> bytes;void(*callback)(safetyhook::Context&);};
 Site sites[]{
  {0x1576381,{0xe8,0x2a,0x99,0xf6,0xff},coarseAllocateOnce},
  {0x15763f0,{0xe8,0xeb,0xc5,0x13,0x00},coarseStartOnce},
  {0x1570bb3,{0x45,0x33,0xc0,0x33,0xd2},rayWorkerOnce},
  {0x1576e4b,{0x48,0x8d,0x8d,0x00,0x02},tagRayWorker}};
 coarseAllocationEnd=base+thief::gameRva(0x157638d,0x1661b41);coarseStartEnd=base+thief::gameRva(0x15763f5,0x1661bb0);rayCleanup=base+thief::gameRva(0x1570bee,0x165c31e);
 if(thief::lostLegacy()){
  sites[0]={0x1661b35,{0xe8,0x56,0x25,0xf5,0xff},coarseAllocateOnce};
  sites[1]={0x1661bab,{0xe8,0xc0,0x1e,0x14,0x00},coarseStartOnce};
  sites[2]={0x165c2e3,{0x45,0x33,0xc0,0x33,0xd2},rayWorkerOnce};
  sites[3]={0x1662615,{0x48,0x8d,0x8d,0xc0,0x01},tagRayWorker};
 }
 for(auto& site:sites){std::array<unsigned char,5> bytes{};if(!thief::readMemory(base+site.rva,bytes.data(),bytes.size())||bytes!=site.bytes)return false;}
 for(auto& site:sites){auto* h=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+site.rva),site.callback));if(!*h)return false;}
 return true;
}
struct FrozenCamera {
 uintptr_t params{},camera{};uint64_t frame{};
 std::array<unsigned char,0x400> bytes{};
 bool read(uintptr_t manager){return thief::readField(manager+8,params)&&thief::readField(params,frame)&&thief::readField(params+thief::gameRva(0x108b0,0x10910),camera)&&thief::readMemory(camera,bytes.data(),bytes.size());}
 bool same(const FrozenCamera& other)const{return params==other.params&&camera==other.camera&&frame==other.frame&&bytes==other.bytes;}
 void difference(const FrozenCamera& other,const char* phase)const{
  logf("stereo state mismatch phase=%s params=%p/%p camera=%p/%p frame=%llu/%llu",phase,(void*)params,(void*)other.params,(void*)camera,(void*)other.camera,frame,other.frame);
  unsigned shown{};for(size_t i=0;i<bytes.size();i+=4)if(memcmp(bytes.data()+i,other.bytes.data()+i,4)){
   uint32_t a{},b{};memcpy(&a,bytes.data()+i,4);memcpy(&b,other.bytes.data()+i,4);
   if(shown++<12)logf("stereo camera changed offset=%zx before=%08x after=%08x",i,a,b);
  }
 }
};
bool replacePointer(uintptr_t address,uintptr_t expected,uintptr_t replacement){
 return reinterpret_cast<uintptr_t>(InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(address),reinterpret_cast<void*>(replacement),reinterpret_cast<void*>(expected)))==expected;
}
// MainDrawCore consumes secondary SceneViews prepared by 173e690 BEFORE our
// eye binding. In particular 173fd90 copies reflection projection constants
// [370,3c0) into the parent viewport block; BuildConstants does not rebuild them.
// Reuse the native preparation (camera + frustum + constants), not just its
// camera pointer. These routines allocate from the current native frame arena.
// Their allocations, like all other eye jobs, stay alive until GPU completion.
struct EffectViewBinding {
 uintptr_t view{};
 uintptr_t oldFrustum{},newFrustum{};
 static uintptr_t planeOffset(){return thief::gameRva(0x2070,0x2120);}
 struct ReflectionHistory {std::array<unsigned char,0x140> bytes{};uintptr_t root{};uint64_t frame{};bool valid{};};
 ReflectionHistory* reflectionHistory{};
 std::array<unsigned char,0x140> oldReflectionHistory{};
 uintptr_t reflectionRoot{};
 std::array<unsigned char,0xc0> oldViews{}; // rain-shadow 1440, reflection 14a0; each 60
 std::array<unsigned char,0x20> oldPlane{};
 bool bound{},emptyReflection{},restored{true};
 bool apply(uintptr_t params,uintptr_t sceneView,uintptr_t eyeCamera,unsigned eye,uintptr_t preparedCamera,bool previousEyeValid){
  static const bool enabled=[] {wchar_t value[2]{};GetEnvironmentVariableW(L"THIEF_LEGACY_EFFECT_VIEWS",value,2);return value[0]!=L'1';}();
  if(!enabled)return true;
  auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uintptr_t sceneWindow=base+thief::gameRva(0x62cc340,0x64778b0),actualView{},actualParams{},actualCamera{},constants{};
  if(!thief::readField(sceneWindow+0x18,actualView)||actualView!=sceneView||
     !thief::readField(sceneWindow+0x28,actualParams)||actualParams!=params||
     !thief::readField(sceneView+0x28,actualCamera)||actualCamera!=eyeCamera||
     !thief::readField(sceneView+0x30,constants))return false;
  std::array<unsigned char,11> waterCode{};
  std::array<unsigned char,14> reflectionCode{};
  const std::array<unsigned char,11> waterSignature{0x48,0x8b,0xc4,0x48,0x89,0x58,0x10,0x48,0x89,0x68,0x18};
  const std::array<unsigned char,14> reflectionSignature=thief::lostLegacy()?std::array<unsigned char,14>{0x40,0x56,0x57,0x41,0x56,0x48,0x81,0xec,0x90,0x00,0x00,0x00,0xc7,0x44}:std::array<unsigned char,14>{0x48,0x8b,0xc4,0x56,0x57,0x41,0x56,0x48,0x81,0xec,0xa0,0,0,0};
  unsigned char water{},reflection{};float world[16];
  if(!thief::readMemory(base+thief::gameRva(0x173fac0,0x1833350),waterCode.data(),waterCode.size())||waterCode!=waterSignature||
     !thief::readMemory(base+thief::gameRva(0x173fd90,0x1833620),reflectionCode.data(),reflectionCode.size())||reflectionCode!=reflectionSignature||
     !thief::readField(sceneView+0x1516,water)||water>1||
     !thief::readField(sceneView+0x1517,reflection)||reflection>1||
     (water&&thief::lostLegacy()&&!rainBasisReady)||
     !thief::readMemory(sceneView+0x1440,oldViews.data(),oldViews.size())||
     !thief::readMemory(sceneView+planeOffset(),oldPlane.data(),oldPlane.size())||
     !thief::readMemory(eyeCamera+0x350,world,sizeof(world)))return false;
  for(float v:world)if(!std::isfinite(v))return false;
  std::array<unsigned char,0x50> beforeReflection{};
  if(!thief::readMemory(constants+0x370,beforeReflection.data(),beforeReflection.size()))return false;
  float plane[]{world[8],world[9],world[10],-(world[8]*world[12]+world[9]*world[13]+world[10]*world[14])};
  // Exact camera-plane calculation from 163c329..163c3a6. The rest of the
  // 4b0 lighting block references already prepared shadow cascades; do NOT rerun
  // its full builder and invalidate those shared shadow cameras here.
  view=sceneView;bound=true;
  // Native CopyReflectionInfo (17401ae) shifts root70 -> b0, and
  // MainDrawCore/155d7e0..155d880 shift six more current/previous vectors.
  // Repeating those operations in one shared root mixes left/right history.
  // Isolate this CPU camera history just like the primary previous-eye matrices.
  // This does NOT isolate the reflection GPU history textures.
  static const bool isolateReflection=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LEGACY_REFLECTION_HISTORY",flag,2);return flag[0]!=L'1';}();
  if(reflection&&isolateReflection){
   uintptr_t root{};uint64_t frame{};
   if(!thief::readField(params,frame)||!thief::readField(sceneWindow,root)||!thief::readMemory(root+0x70,oldReflectionHistory.data(),oldReflectionHistory.size())){restore();return false;}
   static auto* histories=new std::array<ReflectionHistory,2>;
   reflectionRoot=root;reflectionHistory=&(*histories)[eye];
   bool reuse=previousEyeValid&&reflectionHistory->valid&&reflectionHistory->root==root&&
    (!thief::lostLegacy()||frame-reflectionHistory->frame==1);
   reflectionHistory->frame=frame;
   if(reuse)memcpy(reinterpret_cast<void*>(root+0x70),reflectionHistory->bytes.data(),reflectionHistory->bytes.size());
   static unsigned reports{};if(reports++<6)logf("eye reflection CPU history eye=%u previousEye=%d root=%p; GPU history textures still shared",eye,reuse,(void*)root);
  }
  // Primary SceneView is type3: MakeMainViewFrustum. Keep broad visibility
  // preparation, but give render-time consumers the actual eye's frustum.
  // Verify near/far expansion arguments by a prepared-camera roundtrip first.
  static const bool refreshFrustum=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LEGACY_RENDER_FRUSTUM",flag,2);return flag[0]!=L'1';}();
  if(refreshFrustum){
   const std::array<unsigned char,10> signature{0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x60};
   std::array<unsigned char,10> code{};uint32_t type{},planes{};
   struct alignas(64) Frustum{std::array<unsigned char,0x250> bytes;};
   static auto* eyeFrusta=new std::array<Frustum,2>;
   Frustum original{},roundtrip{};
   bool readable=thief::readMemory(base+thief::gameRva(0x16454d0,0x17391f0),code.data(),code.size())&&code==signature&&
    thief::readField(view+0x50,type)&&type==3&&thief::readField(view+0x48,oldFrustum)&&
    thief::readMemory(oldFrustum,original.bytes.data(),original.bytes.size())&&
    thief::readField(oldFrustum,planes)&&planes>=4&&planes<=6;
   if(readable){
    using BuildFrustum=bool(*)(void*,const void*,float,float);
    auto build=reinterpret_cast<BuildFrustum>(base+thief::gameRva(0x16454d0,0x17391f0));
    roundtrip=original;
    bool ok=build(roundtrip.bytes.data(),reinterpret_cast<void*>(preparedCamera),0,0);
    uint32_t rebuilt{};memcpy(&rebuilt,roundtrip.bytes.data(),4);float delta{};
    for(unsigned i=0;i<planes*4;++i){float a{},b{};memcpy(&a,original.bytes.data()+16+i*4,4);memcpy(&b,roundtrip.bytes.data()+16+i*4,4);if(!std::isfinite(a)||!std::isfinite(b))ok=false;delta=std::max(delta,std::abs(a-b));}
    ok=ok&&rebuilt==planes&&delta<.001f;
    if(ok){
     auto& frustum=(*eyeFrusta)[eye];frustum=original;
     ok=build(frustum.bytes.data(),reinterpret_cast<void*>(eyeCamera),0,0);
     memcpy(&rebuilt,frustum.bytes.data(),4);ok=ok&&rebuilt==planes;
     if(ok){newFrustum=reinterpret_cast<uintptr_t>(frustum.bytes.data());ok=replacePointer(view+0x48,oldFrustum,newFrustum);if(!ok)newFrustum=0;}
    }
    static unsigned reports{};if(reports++<4)logf("eye render frustum eye=%u bound=%d sourcePlanes=%u roundtripDelta=%.9g; prepared broad visibility retained",eye,ok,planes,delta);
   }
  }
  memcpy(reinterpret_cast<void*>(view+planeOffset()),plane,16);
  memcpy(reinterpret_cast<void*>(view+planeOffset()+16),plane,16);
  using PrepareView=void(*)(void*);
  if(water){thief::RainShadowBasis::Scope rainBasis(eyeCamera);reinterpret_cast<PrepareView>(base+thief::gameRva(0x173fac0,0x1833350))(reinterpret_cast<void*>(sceneWindow));}
  if(reflection)reinterpret_cast<PrepareView>(base+thief::gameRva(0x173fd90,0x1833620))(reinterpret_cast<void*>(sceneWindow));
  bool valid=true;
  for(unsigned i=0;i<2;++i){
   if(!(i?reflection:water))continue;
   uintptr_t child=view+0x1440+i*0x60,camera{},shader{},frustum{},parent{};
   unsigned char active{};float matrices[16];uint32_t type{};
   const bool readable=thief::readField(child,active)&&active&&
     thief::readField(child+0x20,parent)&&parent==view&&
     thief::readField(child+0x28,camera)&&camera&&
     thief::readField(child+0x30,shader)&&shader&&
     thief::readField(child+0x48,frustum)&&frustum&&
     thief::readField(child+0x50,type)&&
     thief::readMemory(camera+0xc0,matrices,sizeof(matrices));
   bool finite=readable;
   if(readable)for(float v:matrices)finite=finite&&std::isfinite(v);
   // Native projected reflection15a8793..884b divides by its CLIPPED
   // bounds. Outside the visible reflection these can be(-1,y0,-1,y1):
   // zero width, producing only VP column0 NaN/Inf even before our binding.
   // This is an empty auxiliary projection, not a corrupt primary eye.
   // Preserve native clipped-pass handling; do not discard every stereo pair
   // forever merely because an invisible reflection has zero area.
   bool empty=false;float bounds[4]{};unsigned emptyAxes{};
   if(readable&&!finite&&i==1&&type==4&&thief::readMemory(camera+0x3e8,bounds,sizeof(bounds))){
    bool clipped=true;for(float v:bounds)clipped=clipped&&std::isfinite(v)&&v>=-1.f&&v<=1.f;
    if(clipped){
     if(bounds[0]==bounds[2])emptyAxes|=1;
     if(bounds[1]==bounds[3])emptyAxes|=2;
     empty=emptyAxes!=0;
     for(unsigned k=0;k<16;++k)if(!std::isfinite(matrices[k])&&!(emptyAxes&(1u<<(k%4))))empty=false;
    }
   }
   valid=valid&&readable&&(finite||empty);
   if(empty){
    emptyReflection=true;
    static std::array<uint64_t,2> nextReport{};const auto now=GetTickCount64();
    if(now>=nextReport[eye]){nextReport[eye]=now+2000;
     logf("eye empty reflection accepted eye=%u clippedBounds=(%.6f %.6f %.6f %.6f) emptyAxes=%u; native zero-area auxiliary view, primary stereo continues",eye,bounds[0],bounds[1],bounds[2],bounds[3],emptyAxes);
    }
   }
  }
  static unsigned observations{};
  if(observations<6){
   ++observations;unsigned changed{};std::array<unsigned char,0x50> after{};
   if(thief::readMemory(constants+0x370,after.data(),after.size()))
    for(unsigned i=0;i<after.size();i+=4)changed+=memcmp(after.data()+i,beforeReflection.data()+i,4)!=0;
   uint64_t frame{};thief::readField(params,frame);
   logf("eye effect views frame=%llu eye=%u water=%u reflection=%u valid=%d reflectionChangedWords=%u; native camera/frustum/constants refreshed",frame,eye,water,reflection,valid,changed);
  }
  if(!valid){
   emptyReflection=true;
   memcpy(reinterpret_cast<void*>(constants+0x370),beforeReflection.data(),beforeReflection.size());
   restore();return false;
  }
  return true;
 }
 bool restore(){
  if(!bound)return true;
  bool historyOk=true;
  if(reflectionRoot){
   reflectionHistory->valid=!emptyReflection&&thief::readMemory(reflectionRoot+0x70,reflectionHistory->bytes.data(),reflectionHistory->bytes.size());
   reflectionHistory->root=reflectionRoot;
   memcpy(reinterpret_cast<void*>(reflectionRoot+0x70),oldReflectionHistory.data(),oldReflectionHistory.size());
   historyOk=memcmp(reinterpret_cast<void*>(reflectionRoot+0x70),oldReflectionHistory.data(),oldReflectionHistory.size())==0;
   reflectionRoot=0;
  }
  memcpy(reinterpret_cast<void*>(view+0x1440),oldViews.data(),oldViews.size());
  memcpy(reinterpret_cast<void*>(view+planeOffset()),oldPlane.data(),oldPlane.size());
  bool ok=!newFrustum||replacePointer(view+0x48,newFrustum,oldFrustum);newFrustum=0;
  bound=false;
  restored=ok&&historyOk;
  return restored;
 }
 ~EffectViewBinding(){restore();}
};
// Both primary eye constants are built from one immutable prepared state.
// Effect binding and native jobs remain serial until their shared references
// have separate ownership. This is joint preparation, not parallel rendering.
struct PreparedEyeConstants {
 struct alignas(64) Constants {std::array<unsigned char,0x430> bytes;};
 Constants block{},source{},screenRayBlock{};
 uintptr_t paramsIdentity{},windowIdentity{},cameraIdentity{},sourceIdentity{};
 bool ready{};
 bool prepare(uintptr_t params,uintptr_t window,uintptr_t camera,uintptr_t privateCamera,unsigned eye,const thief::NativeCameraBlock* previous){
  ready=false;
  auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uintptr_t oldConstants{};
  if(!thief::readField(window+0x30,oldConstants))return false;
  thief::NativeCameraBlock scratch;
  if(!thief::readMemory(oldConstants,block.bytes.data(),block.bytes.size())||!thief::readMemory(privateCamera,scratch.bytes.data(),scratch.bytes.size()))return false;
  source=block;
  // The native builder calls Camera::Update. These matrices are already built;
  // its 3e3 early-out preserves our asymmetric projection. Use a scratch copy
  // because Update clears its origin even on that branch. No shared camera write.
  scratch.bytes[0x3e3]=1;
  const std::array<unsigned char,11> signature{0x48,0x8b,0xc4,0x48,0x89,0x58,0x18,0x48,0x89,0x70,0x20};
  std::array<unsigned char,11> actual{};
  if(!thief::readMemory(base+thief::gameRva(0x1878470,0x19702e0),actual.data(),actual.size())||actual!=signature)return false;
  using BuildConstants=void(*)(void*,void*,void*,void*,void*,void*,bool);
  uintptr_t parent{};
  if(!thief::readField(window+0x20,parent))return false;
  // Reconstruct the SAME camera once to verify the native builder's context,
  // independently of eye offsets/FOV. Do not infer correctness from one matrix.
  static bool audited{};
  if(!audited&&eye==0){
   audited=true;Constants baseline=block;thief::NativeCameraBlock originalCamera;
   if(thief::readMemory(camera,originalCamera.bytes.data(),originalCamera.bytes.size())){
    originalCamera.bytes[0x3e3]=1;
    reinterpret_cast<BuildConstants>(base+thief::gameRva(0x1878470,0x19702e0))(baseline.bytes.data(),originalCamera.bytes.data(),reinterpret_cast<void*>(params+thief::gameRva(0x11360,0x113c0)),reinterpret_cast<void*>(params+thief::gameRva(0x113a0,0x11400)),reinterpret_cast<void*>(parent),nullptr,false);
    unsigned differences{};
    for(unsigned offset=0;offset<0x430;offset+=4){
     float native{},rebuilt{};memcpy(&native,block.bytes.data()+offset,4);memcpy(&rebuilt,baseline.bytes.data()+offset,4);
     if(memcmp(block.bytes.data()+offset,baseline.bytes.data()+offset,4)&&(!std::isfinite(native)||!std::isfinite(rebuilt)||std::abs(native-rebuilt)>0.0001f+0.00001f*std::abs(native))){
      if(differences<16)logf("camera constant roundtrip offset=%x native=%.9g rebuilt=%.9g",offset,native,rebuilt);++differences;
     }
    }
    logf("camera constant roundtrip significantWords=%u parent=%p; unchanged native camera/context",differences,(void*)parent);
   }
  }
  // Pre-TAA capture excludes only the final TAA resolve, not all earlier
  // temporal effects. Their previous transforms must describe the previous
  // view of THIS eye. Current=previous incorrectly erases camera motion.
  // Texture histories still require separate per-eye ownership; do not mark
  // them isolated merely because the matrix history is now correct.
  auto previousCamera=previous?reinterpret_cast<uintptr_t>(previous->bytes.data()):privateCamera;
  reinterpret_cast<BuildConstants>(base+thief::gameRva(0x1878470,0x19702e0))(block.bytes.data(),scratch.bytes.data(),reinterpret_cast<void*>(previousCamera+0xc0),reinterpret_cast<void*>(previousCamera+0x1c0),reinterpret_cast<void*>(parent),nullptr,false);
  // Native output c0 is the transposed finite projection; reject any rebuild.
  float p[16],gpu[16];memcpy(p,scratch.bytes.data()+0x80,64);memcpy(gpu,block.bytes.data()+0xc0,64);
  if(memcmp(scratch.bytes.data()+0x80,reinterpret_cast<void*>(privateCamera+0x80),64))return false;
  for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)if(gpu[r*4+c]!=p[c*4+r])return false;
  if(!thief::correctViewWorldReconstruction(block.bytes,scratch.bytes,&screenRayBlock.bytes))return false;
  static unsigned reconstructionReports[2]{};
  const auto report=reconstructionReports[eye&1]++;
  if(report<2||report%3600==0){
   float jitter[2]{},rows[12]{};memcpy(jitter,block.bytes.data()+0x360,sizeof(jitter));memcpy(rows,block.bytes.data()+0x320,sizeof(rows));
   logf("eye world reconstruction eye=%u opticalOffset=(%.6f %.6f) correctedZ=(%.6f %.6f %.6f) count=%u; private depth reconstruction, native jitter/origin retained",eye,p[8]-jitter[0],p[9]-jitter[1],rows[2],rows[6],rows[10],report+1);
  }
  paramsIdentity=params;windowIdentity=window;cameraIdentity=privateCamera;sourceIdentity=oldConstants;ready=true;return true;
 }
 bool matches(uintptr_t params,uintptr_t window,uintptr_t camera,uintptr_t original)const{
  return ready&&paramsIdentity==params&&windowIdentity==window&&cameraIdentity==camera&&sourceIdentity==original&&
   memcmp(reinterpret_cast<const void*>(original),source.bytes.data(),source.bytes.size())==0;
 }
};
struct EyeBinding {
 uintptr_t paramsSlot{},windowSlot{},rootSlot{},constantsSlot{},oldParams{},oldWindow{},oldRoot{},oldConstants{},replacement{},newConstants{};
 bool bound{};
 std::array<unsigned char,0x120> oldPrevious{};
 uintptr_t previousSlot{};
 EffectViewBinding effects;
 thief::ParticleEyeViews particles;
 thief::WaterEyeViews water;
 thief::LocalShadowRasterViews shadowRaster;
 thief::CloudShadowEyeViews cloudShadow;
 thief::DecalEyeSurfaces decalSurfaces;
 bool apply(uintptr_t params,uintptr_t window,uintptr_t camera,uintptr_t privateCamera,unsigned eye,const thief::NativeCameraBlock* previous=nullptr,const PreparedEyeConstants* joint=nullptr){
  paramsSlot=params+thief::gameRva(0x108b0,0x10910);windowSlot=window+0x28;replacement=privateCamera;oldParams=camera;
  if(!thief::readField(windowSlot,oldWindow)||oldWindow!=camera)return false;
  // SceneView::Initialize (1945140) caches shader constants BEFORE MainDrawCore.
  // 173e3e0 also stores a camera alias in the view root. Bind both explicitly.
  auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uintptr_t root{};
  if(!thief::readField(base+thief::gameRva(0x62cc340,0x64778b0),root))return false;
  rootSlot=root+8;constantsSlot=window+0x30;
  if(!thief::readField(rootSlot,oldRoot)||oldRoot!=camera||!thief::readField(constantsSlot,oldConstants))return false;
  previousSlot=params+thief::gameRva(0x11360,0x113c0);
  if(!thief::readMemory(previousSlot,oldPrevious.data(),oldPrevious.size()))return false;
  static auto* fallback=new std::array<PreparedEyeConstants,2>;
  const PreparedEyeConstants* prepared=joint;
  if(!prepared||!prepared->matches(params,window,privateCamera,oldConstants)){
   if(joint){static unsigned misses{};if(++misses<=4)logf("joint eye preparation invalidated eye=%u; rebuilding from native current state",eye);}
   auto& local=(*fallback)[eye];if(!local.prepare(params,window,camera,privateCamera,eye,previous))return false;prepared=&local;
  }
  auto previousCamera=previous?reinterpret_cast<uintptr_t>(previous->bytes.data()):privateCamera;
  newConstants=reinterpret_cast<uintptr_t>(prepared->block.bytes.data());
  float gpu[16];memcpy(gpu,prepared->block.bytes.data()+0xc0,sizeof(gpu));
  if(!replacePointer(paramsSlot,oldParams,replacement))return false;
  if(!replacePointer(windowSlot,oldWindow,replacement)){replacePointer(paramsSlot,replacement,oldParams);return false;}
  if(!replacePointer(rootSlot,oldRoot,replacement)){replacePointer(windowSlot,replacement,oldWindow);replacePointer(paramsSlot,replacement,oldParams);return false;}
  if(!replacePointer(constantsSlot,oldConstants,newConstants)){replacePointer(rootSlot,replacement,oldRoot);replacePointer(windowSlot,replacement,oldWindow);replacePointer(paramsSlot,replacement,oldParams);return false;}
  memcpy(reinterpret_cast<void*>(previousSlot),reinterpret_cast<void*>(previousCamera+0xc0),64);
  memcpy(reinterpret_cast<void*>(previousSlot+0x40),reinterpret_cast<void*>(previousCamera+0x1c0),64);
  memcpy(reinterpret_cast<void*>(previousSlot+0x80),reinterpret_cast<void*>(previousCamera+0x200),64);
  memcpy(reinterpret_cast<void*>(previousSlot+0xc0),reinterpret_cast<void*>(previousCamera+0x80),64);
  memcpy(reinterpret_cast<void*>(previousSlot+0x100),reinterpret_cast<void*>(previousCamera+0x240),16);
  // QuadTreeDrawable::Render 16a84d1 also consumes previous world position.
  memcpy(reinterpret_cast<void*>(previousSlot+0x110),reinterpret_cast<void*>(previousCamera+0x380),16);
  if(!continuousMode)logf("eye shader constants bound eye=%u source=%p private=%p projection=(%.6f %.6f %.6f %.6f)",eye,(void*)oldConstants,(void*)newConstants,gpu[0],gpu[5],gpu[2],gpu[6]);
  bound=true;
  if(!effects.apply(params,window,privateCamera,eye,camera,previous!=nullptr)){
   if(thief::lostLegacy()&&effects.restored){
    static unsigned reports{};
    if(reports++<6)logf("eye auxiliary view unavailable eye=%u; retaining native effect views and primary stereo",eye);
   }else{
    logf("eye effect view preparation refused eye=%u",eye);restore();return false;
   }
  }
  if(!particles.apply(params,window,oldConstants,newConstants,eye,privateCamera,previousCamera,camera,oldPrevious.data()+0x100)){
   const bool reverted=particles.restore();
   if(!thief::lostLegacy()||!reverted){logf("eye particle view preparation refused eye=%u rollback=%d",eye,reverted);restore();return false;}
   static unsigned reports{};if(reports++<6)logf("eye %u retained native particle constants after preparation rollback",eye);
  }
  if(!water.apply(params,camera,privateCamera,previousCamera,eye)){
   // apply only prepares private storage; native water is untouched until
   // a fully qualified eye is published at the end of a successful apply.
   if(!thief::lostLegacy()){logf("eye water view preparation refused eye=%u",eye);restore();return false;}
   static unsigned reports{};if(reports++<6)logf("eye %u retained native water properties for unqualified context",eye);
  }
  if(!shadowRaster.apply(params,privateCamera,eye)){logf("eye shadow raster preparation refused eye=%u",eye);restore();return false;}
  if(!cloudShadow.apply(params,newConstants,reinterpret_cast<uintptr_t>(prepared->screenRayBlock.bytes.data()),eye)){logf("eye cloud shadow preparation refused eye=%u",eye);restore();return false;}
  if(!decalSurfaces.apply(params,eye)){logf("eye decal surface preparation refused eye=%u",eye);restore();return false;}
  return true;
 }
 bool restore(bool drawRan=false){if(!bound)return true;bool decal=decalSurfaces.restore();bool cloud=cloudShadow.restore();bool s=shadowRaster.restore();bool w=water.restore();bool p=particles.restore(drawRan);bool e=effects.restore();memcpy(reinterpret_cast<void*>(previousSlot),oldPrevious.data(),oldPrevious.size());bool c=replacePointer(constantsSlot,newConstants,oldConstants);bool d=replacePointer(rootSlot,replacement,oldRoot);bool a=replacePointer(windowSlot,replacement,oldWindow);bool b=replacePointer(paramsSlot,replacement,oldParams);bound=false;
  if(!(a&&b&&c&&d&&e&&p&&w))logf("stereo binding restore failed water=%d particles=%d effects=%d constants=%d root=%d window=%d params=%d",w,p,e,c,d,a,b);
  if(!s)logf("stereo shadow raster scope restore failed");
  if(!cloud)logf("stereo cloud shadow scope restore failed");
  if(!decal)logf("stereo decal surface scope restore failed");
  return a&&b&&c&&d&&e&&p&&w&&s&&cloud&&decal;}
 ~EyeBinding(){if(bound)restore();}
};
// Native ABI confirmed: RCX=RenderMgr, stack argument 5 is an output uint32
// written at 0x1576532. Forward register arguments unchanged as well.
void render(void* manager,void* a2,void* a3,void* a4,uint32_t* output){
 thief::StereoTiming timing;
 struct TraceRender {
  thief::StereoTiming& timing;thief::CinemaEvent event;
  ~TraceRender(){event.value[0]=thief::performanceMs(thief::performanceTick()-timing.start);for(unsigned i=0;i<6;++i)event.value[i+1]=timing.stages[i];event.value[7]=thief::performanceMs(thief::performanceTick()-timing.last);thief::cinemaTrace(event);}
 } trace{timing,{}};trace.event.kind=thief::CinemaEventKind::Render;trace.event.reason=1;
 thief::AlphaSelfVisibilityPass visibilityPass;
 static auto* uploadAudit=new UploadLifetimeAudit;
 struct PreviousEyes {
  std::array<thief::NativeCameraBlock,2> camera;
  uint64_t frame{},epoch{},at{};uint32_t generation{};bool valid{};
 };
 static auto* previousEyes=new PreviousEyes;
 static const bool usePrevious=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_FREEZE_PREVIOUS_CAMERA",flag,2);return flag[0]!=L'1';}();
 static const unsigned firstEye=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_REVERSE_EYES",flag,2);unsigned eye=flag[0]==L'1';logf("native eye render order=%s; XR eye labels unchanged",eye?"right-left diagnostic":"left-right");return eye;}();
 const unsigned secondEye=1-firstEye;
 auto mgr=reinterpret_cast<uintptr_t>(manager),base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 auto scene=thief::observeScene();
 thief::StallScope stall(thief::StallLane::Render,"prepare-and-pace",thief::stereoScene(scene),true);
 bool run=(continuousMode?stereoEnabled.load():(requested.load()&&!used.load()))&&mgr==base+thief::gameRva(0x62cc330,0x64778a0)&&thief::stereoScene(scene);
  if(run&&continuousMode)thief::paceFrameGeneration();
  auto rig=run?thief::stereoRig():thief::StereoRig{};
 run=run&&thief::stereoRigMatches(rig,scene)&&GetTickCount64()-rig.locatedAt<150;
 trace.event.epoch=rig.epoch;trace.event.object=scene.controller;trace.event.related=scene.controllerHandle;trace.event.flags=unsigned(run)|(unsigned(rig.cinema)<<5);
 static uint64_t admittedEpoch{};
 if(continuousMode){
  const auto priorEpoch=admittedEpoch;
  // Readiness is established by this frame's prepared pose, camera aliases and
  // GPU retirement below. A fixed one-second delay after every cinema epoch
  // only withholds valid gameplay pairs and leaves the headset frozen.
  if(run&&admittedEpoch!=rig.epoch){admittedEpoch=rig.epoch;logf("stereo admission epoch=%llu cinema=%d; current-frame validation, no fixed warmup",rig.epoch,rig.cinema);}
  static bool interrupted{};static uint64_t interruptionAt{};
  if(!run&&admittedEpoch&&!interrupted){interrupted=true;interruptionAt=GetTickCount64();logf("stereo admission interrupted valid=%d poseAgeMs=%llu epoch=%llu admittedEpoch=%llu",rig.valid,rig.locatedAt?GetTickCount64()-rig.locatedAt:0,rig.epoch,admittedEpoch);}
  if(run&&interrupted){logf("stereo admission resumed gapMs=%llu sameEpoch=%d",GetTickCount64()-interruptionAt,rig.epoch==priorEpoch);interrupted=false;}
 }
 FrozenCamera before;
 if(run){requested=false;run=(continuousMode||!used.exchange(true))&&before.read(mgr);}
 trace.event.frame=before.frame;trace.event.reason=2;
 if(run&&rig.cinema){thief::NativeCameraBlock source;source.bytes=before.bytes;run=thief::configureNativeCinemaRig(source,rig);}
 // Check lifetime BEFORE writing persistent eye blocks. The previous frame can
 // still reference them while its command lists are pending submission.
 if(run&&continuousMode)run=beginNativeStereoFrame(rig);
 const bool captureOpened=run&&continuousMode;
 // The checkpoint loader can retire the death camera while pacing or waiting
 // for the previous GPU submissions. Validate the live native owners before
 // passing any of the previously sampled pointers to an eye preparation call.
 if(captureOpened&&thief::lostLegacy()&&!strcmp(scene.name,"CameraControlExplosionDeath")){
  const auto currentScene=thief::observeScene();
  FrozenCamera currentCamera;
  if(!thief::sameDeathCameraAfterWait(scene,currentScene,rig)||!currentCamera.read(mgr)||!before.same(currentCamera)){
   run=false;
   logf("TLL death camera retired before first eye frame=%llu; checkpoint transition uses native draw",before.frame);
  }
 }
 // One prepared-camera TAA-override reference before either private eye.
 // It advances no extra simulation and is never published as a stereo pair.
 static bool baselineDone{};
 static bool diagnosticBaseline=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_DIAGNOSTICS",flag,2);return flag[0]==L'1';}();
 if(run&&continuousMode&&diagnosticBaseline&&!baselineDone){
  baselineDone=true;setNativeBaselineCapture(true);
  beginNativeEyeSample(before.params,before.frame,before.camera,0,rig.serial);
  hook->call<void>(manager,a2,a3,a4,output);
  bool gpuDone=completeNativeEyeGpu(),captured=endNativeEyeSample();FrozenCamera after;
  bool verified=gpuDone&&captured&&after.read(mgr)&&before.same(after);
  finishNativeStereoFrame(verified);setNativeBaselineCapture(false);
  logf("native prepared-camera reference frame=%llu GPU=%d captured=%d verified=%d; original TAA policy, no stereo publication",before.frame,gpuDone,captured,verified);
  if(!verified){stereoEnabled=false;thief::clearStereoBridge();}return;
 }
 uintptr_t window{},windowCamera{};uint32_t viewCount{};
 // Keep the two blocks alive until process exit, including any delayed native jobs.
 static auto* eyes=new std::array<thief::NativeCameraBlock,2>;
 const thief::NativeCameraBlock* previous[2]{};
 if(run){
  thief::NativeCameraBlock source;source.bytes=before.bytes;
  XrPosef preparedHead=rig.head;
  bool poseMatched=rig.cinema||preparedCameraTracking(before.params,before.frame,before.camera,rig.head.position,preparedHead);
  static unsigned poseReports{};
  if(poseReports++<4){auto& a=preparedHead.orientation;auto& b=rig.head.orientation;float dot=std::abs(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w);
   logf("eye pose alignment frame=%llu preparedPoseMatched=%d angularDeltaDegrees=%.4f",before.frame,poseMatched,2*std::acos(std::min(dot,1.0f))*57.2957795f);
  }
  bool aliases=thief::readField(mgr+0x70,viewCount)&&viewCount==1&&thief::readField(mgr+0x28,window)&&thief::readField(window+0x28,windowCamera)&&windowCamera==before.camera;
  // Source already includes the head pose sampled at camera commit. Apply
  // the delta from THAT pose to this latched XR rig, not from rig.head to
  // itself; otherwise XR receives a newer pose than the image was rendered at.
  auto renderRig=rig;
  if(!rig.cinema&&thief::LightingSurfaceAudit::useSamePose())renderRig.views[1].pose=renderRig.views[0].pose;
  if(!poseMatched||!aliases||!thief::buildNativeEyeCameras(source,renderRig,preparedHead,thief::alphaEnabled()?thief::alphaSettings().scale:1,*eyes,nativeUpscalerSelected(before.params))){
   static uint64_t rejectedAt{};const auto now=GetTickCount64();
   if(now-rejectedAt>=1000){rejectedAt=now;logf("eye-pair diagnostic refused: preparedPose=%d aliases=%d views=%u prepared=%p windowCamera=%p; retry next frame",poseMatched,aliases,viewCount,(void*)before.camera,(void*)windowCamera);}run=false;
  }
  // Opt-in simulator invariant check: the two native render invocations must
  // agree for the same camera. It ends automatically after the paired audit;
  // normal stereo and shipping configurations never take this branch.
  if(run&&thief::LightingSurfaceAudit::useIdenticalEyes())(*eyes)[1]=(*eyes)[0];
  if(run&&!continuousMode)for(unsigned eye=0;eye<2;++eye){
   float p[16]{};memcpy(p,(*eyes)[eye].bytes.data()+0x80,sizeof(p));
   logf("eye projection requested eye=%u frame=%llu m0=%.6f m5=%.6f m8=%.6f m9=%.6f",eye,before.frame,p[0],p[5],p[8],p[9]);
  }
  if(run&&continuousMode){
   thief::CinemaHistoryDecision decision;decision.reason=thief::CinemaHistoryReason::NoPrevious;
   if(usePrevious&&previousEyes->valid){
    if(previousEyes->epoch!=rig.epoch||previousEyes->generation!=scene.generation)decision.reason=thief::CinemaHistoryReason::Route;
    else if(before.frame<=previousEyes->frame||before.frame-previousEyes->frame>2)decision.reason=thief::CinemaHistoryReason::FrameGap;
    else if(GetTickCount64()-previousEyes->at>=200)decision.reason=thief::CinemaHistoryReason::Age;
    else {
     decision.reuse=true;decision.reason=thief::CinemaHistoryReason::Continuous;
     for(unsigned eye=0;eye<2;++eye){
      const auto& now=(*eyes)[eye].bytes;const auto& old=previousEyes->camera[eye].bytes;
      if(rig.cinema){
       float a[16],b[16],aw[16],bw[16];memcpy(a,old.data()+0x250,64);memcpy(b,now.data()+0x250,64);memcpy(aw,old.data()+0x350,64);memcpy(bw,now.data()+0x350,64);
       const auto d=thief::cinemaHistory(a,b,aw,bw,thief::alphaEnabled()?thief::alphaSettings().scale:1);
       decision.projectionDelta=std::max(decision.projectionDelta,d.projectionDelta);decision.distance=std::max(decision.distance,d.distance);decision.angle=std::max(decision.angle,d.angle);
       if(!d.reuse){decision.reuse=false;decision.reason=d.reason;}
      }else if(memcmp(now.data()+0x250,old.data()+0x250,64)){decision.reuse=false;decision.reason=thief::CinemaHistoryReason::Projection;}
     }
    }
   }
   if(decision.reuse)for(unsigned eye=0;eye<2;++eye)previous[eye]=&previousEyes->camera[eye];
   thief::CinemaEvent e;e.kind=thief::CinemaEventKind::History;e.frame=before.frame;e.epoch=rig.epoch;e.object=scene.controller;e.related=previousEyes->frame;e.flags=unsigned(decision.reuse)|(unsigned(rig.cinema)<<1);e.reason=unsigned(decision.reason);e.value={decision.projectionDelta,decision.distance,decision.angle};thief::cinemaTrace(e);
  }
  if(run&&(nativePerEyeTaaEnabled()||nativeUpscalerSelected(before.params)))for(unsigned eye=0;eye<2;++eye){
   // The native scalar block stores current.xy then previous.xy jitter.
   // Use THIS eye's preceding phase, or current=current on a reset.
   const auto& prior=previous[eye]?*previous[eye]:(*eyes)[eye];
   memcpy((*eyes)[eye].bytes.data()+0x3d8,prior.bytes.data()+0x3d0,8);
  }
  static unsigned previousReports{};
  if(run&&previousReports<6){
   if(previous[0])++previousReports;
   if(previous[0]){float delta{};for(unsigned i=0;i<16;++i){float a{},b{};memcpy(&a,(*eyes)[0].bytes.data()+0xc0+4*i,4);memcpy(&b,previous[0]->bytes.data()+0xc0+4*i,4);delta=std::max(delta,std::abs(a-b));}
    logf("eye previous transforms frame=%llu previous=%llu epoch=%llu viewProjectionDelta=%.6g; matrix history only, effect textures not isolated",before.frame,previousEyes->frame,rig.epoch,delta);}
  }
 }
 static const bool jointEnabled=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_JOINT_EYE_PREPARATION",flag,2);return flag[0]!=L'0';}();
 static auto* jointEyes=new std::array<PreparedEyeConstants,2>;
 trace.event.reason=3;
 if(run&&jointEnabled){
  const auto started=thief::performanceTick();
  for(unsigned eye=0;eye<2;++eye)if(!(*jointEyes)[eye].prepare(before.params,window,before.camera,reinterpret_cast<uintptr_t>(&(*eyes)[eye]),eye,previous[eye])){run=false;break;}
  FrozenCamera afterPreparation;
  run=run&&afterPreparation.read(mgr)&&before.same(afterPreparation);
  static unsigned preparedPairs{};
  if(!run||++preparedPairs<=3||preparedPairs%1200==0)logf("joint eye preparation frame=%llu valid=%d constants=(%p %p) ms=%.4f; both built before native draw, shared bindings remain serial",before.frame,run,(*jointEyes)[0].block.bytes.data(),(*jointEyes)[1].block.bytes.data(),thief::performanceMs(thief::performanceTick()-started));
 }
 // Only a fully verified pair becomes history. A failed/mono/scene-transition
 // invocation invalidates it; no partial-eye state leaks across cinema.
 previousEyes->valid=false;
 struct Completion {
  bool active{},verified{},fatal{},retry{},submissionDelayed{};
  ~Completion(){
   if(!active)return;
   if(!finishDeferredNativeEyeGpu()){verified=false;fatal=true;retry=false;}
   finishNativeStereoFrame(verified);
   if(verified){missingColorAttempts=0;configurationRecoveryAllowed=false;}
   if(!fatal)return;
   stereoEnabled=false;configurationRecoveryAllowed=retry&&!submissionDelayed;thief::clearStereoBridge();
   logf("continuous stereo stopped: GPU completion or frame/binding validation failed; cinema fallback");
   if(retry&&missingColorAttempts.fetch_add(1)<3){
    cancelMissingRetry=false;retryMissingColor=true;
    logf("stereo recoverable interruption reason=%s: retry pending native Present AND every capture completion; no partial pair published",submissionDelayed?"late native submission":"missing first-eye color");
   }
  }
 } completion{captureOpened,false};
 EyeBinding firstBinding;
 trace.event.reason=4;
 if(run){
  if(pairProbe){rayFrame=before.frame;rayClaimed=false;rayParams.store(before.params,std::memory_order_release);}
  markRenderProbe(before.frame,1);
  run=firstBinding.apply(before.params,window,before.camera,reinterpret_cast<uintptr_t>(&(*eyes)[firstEye]),firstEye,previous[firstEye],jointEnabled?&(*jointEyes)[firstEye]:nullptr);
  if(!run)logf("eye-pair diagnostic refused: left camera binding changed");
 }
 if(run){markRenderProbe(before.frame,1);beginNativeEyeSample(before.params,before.frame,reinterpret_cast<uintptr_t>(&(*eyes)[firstEye]),firstEye,rig.serial,previous[firstEye]!=nullptr);if(!continuousMode)beginDrawMeasurement();}
 if(run)timing.mark(0);
 if(run&&continuousMode)RecordingLifetimeAudit::instance().begin(before.frame);
 struct RecordingAuditScope{uint64_t frame;~RecordingAuditScope(){RecordingLifetimeAudit::instance().finish(frame);}} recordingAudit{before.frame};
 if(run)thief::NativeJobAudit::begin(before.frame,firstEye,before.params,reinterpret_cast<uintptr_t>(&(*eyes)[firstEye]));
 stall.phase(run?"native-left":"native-mono");
 if(run)thief::ShadowDrawAudit::begin(before.frame,firstEye);
 const bool trackDeferredPose=run&&pairProbe&&thief::DeferredPoseEye::installed;
 if(trackDeferredPose)thief::DeferredPoseEye::poses.begin(thief::DeferredPoseEye::recordsFor(before.params));
 const bool trackTower=run&&continuousMode&&thief::TowerGeometryEye::installed&&!diagnosticBaseline&&!singleEyeComparison&&!nativeTemporalComparison;
 if(trackTower)thief::TowerGeometryEye::begin(before.frame);
 const bool watchAircraft=run&&continuousMode&&pairProbe&&rig.cinema&&
  scene.kind==thief::NativeScene::Cutscene&&scene.filmImage&&!strcmp(scene.name,"CameraControlAnimated");
 if(watchAircraft)thief::MeshEyeUpdate::cinemaAircraft.begin(before.params);
 // After an XR session goes idle, a later native crash must not be
 // attributed to the last stereo eye from minutes earlier.
 if(!run&&continuousMode&&admittedEpoch&&mgr==base+thief::gameRva(0x62cc330,0x64778a0)){
  uintptr_t params{};uint64_t monoFrame{};
  if(thief::readField(mgr+8,params)&&params)thief::readField(params,monoFrame);
  markRenderProbe(monoFrame,5);
 }
 hook->call<void>(manager,a2,a3,a4,output);
 const bool retireAircraft=watchAircraft&&thief::MeshEyeUpdate::cinemaAircraft.finish();
 if(retireAircraft){
  trace.event.flags|=1u<<6;
  static unsigned aircraftPairs{};
  if(++aircraftPairs<=2||aircraftPairs%600==0)
   logf("stereo cinema seaplane frame=%llu count=%u; retiring first GPU eye before recording second",before.frame,aircraftPairs);
 }
 const bool retireTowerGeometry=trackTower&&thief::TowerGeometryEye::finishFirst();
 if(trackDeferredPose)thief::DeferredPoseEye::poses.endEye();
 if(run)thief::ShadowDrawAudit::end();
 stall.phase("left-submit-retire");
 trace.event.reason=5;
 if(run)thief::NativeJobAudit::end(before.frame,firstEye);
 if(run)thief::LightPassAudit::end(before.frame,firstEye);
 if(run)timing.mark(1);
 if(run&&continuousMode)uploadAudit->capture(before.frame);
 // The moving cabin uses shared native instance data. In these film frames,
 // retire the first draw before restoring its bindings or recording its peer.
 const bool deferFirst=continuousMode&&overlapEnabled.load()&&!retireTowerGeometry&&!retireAircraft&&!diagnosticBaseline&&!nativePerEyeTaaEnabled()&&!singleEyeComparison&&!nativeTemporalComparison&&!thief::LightingSurfaceAudit::forceSerial();
 Microsoft::WRL::ComPtr<ID3D12CommandQueue> towerQueue;
 DrawCounts first;bool leftCaptured{},leftRestored=true,missingFirstColor{},firstSubmissionDelayed{};if(run){if(!continuousMode)first=endDrawMeasurement();bool queuedOrDone=completeNativeEyeGpu(deferFirst,&missingFirstColor,&firstSubmissionDelayed,retireTowerGeometry?towerQueue.GetAddressOf():nullptr);leftCaptured=endNativeEyeSample();if(!queuedOrDone){completion.fatal=true;logf("stereo stopped: first eye submission/completion not established");}leftRestored=firstBinding.restore(true);}
 if(run)timing.mark(2);
 if(!run)return;
 FrozenCamera after;
 const bool firstReadable=after.read(mgr);
 const bool firstStateIntact=leftRestored&&firstReadable&&before.same(after);
 if(firstReadable&&!before.same(after))before.difference(after,"left");
 completion.retry=(missingFirstColor||firstSubmissionDelayed)&&firstStateIntact;
 completion.submissionDelayed=firstSubmissionDelayed;
 if(completion.fatal||!firstStateIntact){completion.fatal=true;logf("eye-pair stopped: GPU completion or prepared frame/binding validation failed");return;}
 trace.event.flags|=unsigned(leftCaptured)<<1;
 if(continuousMode&&!leftCaptured){trace.event.reason=6;static unsigned missed{};if(++missed==1||missed%300==0)logf("stereo waiting for full-resolution native color; skipped=%u",missed);return;}
 if(continuousMode){
  auto current=thief::stereoRig();
  const auto nowScene=thief::observeScene();
  if(!thief::stereoRigMatches(current,nowScene)||current.epoch!=rig.epoch||thief::stereoRoute(current)!=thief::stereoRoute(rig)){
   // An actual route/owner change invalidates this pair. The frozen native
   // camera, not an asynchronously observed controller address, owns its eyes.
   trace.event.reason=7;trace.event.flags|=16;
   logf("stereo pair abandoned after first eye: scene/rig transition; pending GPU work drained, stereo remains armed");return;
  }
 }
 if(continuousMode&&(singleEyeComparison||nativeTemporalComparison))return; // Diagnostics never publish a pair.
 markRenderProbe(before.frame,2);
 // The paired version crashed after returning from the repeated invocation.
 // Default is single-eye only. PairProbe is an explicit crash reproduction
 // with the exception observer armed, not an automatically enabled VR mode.
 if(!continuousMode)logf("single-eye diagnostic RETURN frame=%llu captured=%d restored=1; explicitPairReproduction=%d",before.frame,leftCaptured,pairProbe);
 if(!continuousMode)logf("single-eye draw commands=(%llu %llu %llu %llu %llu); order Draw,Indexed,Dispatch,Bundle,Indirect",first.calls[0],first.calls[1],first.calls[2],first.calls[3],first.calls[4]);
 if(!pairProbe)return;
 ULONG_PTR low{},high{};GetCurrentThreadStackLimits(&low,&high);uintptr_t stack=reinterpret_cast<uintptr_t>(&after);
 if(stack<low||stack>high||stack-low<256*1024){logf("pair reproduction refused: insufficient stack");return;}
 // The native grenade arc owns only one draw's worth of mapped vertices.
 // Recycle it after first-eye retirement, including experimental GPU overlap.
 if(!thief::GrenadeArcBuffers::prepareReplay()){completion.fatal=true;logf("stereo pair stopped: grenade arc buffer retirement failed");return;}
 uint32_t secondOutput{};EyeBinding secondBinding;
 trace.event.reason=8;
 markRenderProbe(before.frame,3);
 if(!secondBinding.apply(before.params,window,before.camera,reinterpret_cast<uintptr_t>(&(*eyes)[secondEye]),secondEye,previous[secondEye],jointEnabled?&(*jointEyes)[secondEye]:nullptr)){logf("pair reproduction stopped: second camera binding changed");return;}
 if(retireTowerGeometry)thief::TowerGeometryEye::replay(towerQueue.Get());
 beginNativeEyeSample(before.params,before.frame,reinterpret_cast<uintptr_t>(&(*eyes)[secondEye]),secondEye,rig.serial,previous[secondEye]!=nullptr);
 if(!continuousMode)logf("pair reproduction second BEGIN frame=%llu camera=%p",before.frame,&(*eyes)[1]);
 replayEye=true;
 if(continuousMode)RecordingLifetimeAudit::instance().second(before.frame);
 timing.mark(3);
 thief::NativeJobAudit::begin(before.frame,secondEye,before.params,reinterpret_cast<uintptr_t>(&(*eyes)[secondEye]));
 stall.phase("native-right");
 visibilityPass.next();
 thief::ShadowDrawAudit::begin(before.frame,secondEye);
 if(trackDeferredPose)thief::DeferredPoseEye::poses.replay(thief::DeferredPoseEye::recordsFor(before.params));
 hook->call<void>(manager,a2,a3,a4,&secondOutput);
 if(retireTowerGeometry)thief::TowerGeometryEye::endRecording();
 if(trackDeferredPose)thief::DeferredPoseEye::poses.endEye();
 thief::ShadowDrawAudit::end();
 stall.phase("right-submit-retire");
 thief::NativeJobAudit::end(before.frame,secondEye);
 thief::LightPassAudit::end(before.frame,secondEye);
 timing.mark(4);
 if(continuousMode)uploadAudit->compare(before.frame);
 if(continuousMode)RecordingLifetimeAudit::instance().finish(before.frame);
 replayEye=false;
 // Normal ProcessRayCasts releases this counter; right-eye worker omits that
 // function. After the complete native render returns, retire its zero-count
 // replacement here. No raycast pool entry was reserved for this eye.
 uintptr_t rayManager{},counter{};
 if(thief::readField(base+thief::gameRva(0x6a557e0,0x6b2c638),rayManager)&&thief::readField(rayManager+0x4d6b8,counter)&&counter){
  uint64_t remaining{};
  if(thief::readField(counter+0x30,remaining)&&remaining==0&&replacePointer(rayManager+0x4d6b8,counter,0))reinterpret_cast<void(*)(void*)>(base+thief::gameRva(0x14dfe20,0x15b4200))(reinterpret_cast<void*>(counter));
 }
 bool secondSubmissionDelayed{};bool gpuDone=completeNativeEyeGpu(false,nullptr,&secondSubmissionDelayed);
 if(retireTowerGeometry)thief::TowerGeometryEye::retire(gpuDone);
 trace.event.reason=9;
 bool captured=endNativeEyeSample(),restored=secondBinding.restore(true);
 timing.mark(5);
 stall.phase("publish-restore");
 FrozenCamera repeated;const bool secondStateIntact=restored&&repeated.read(mgr)&&before.same(repeated);
 bool unchanged=gpuDone&&secondStateIntact;
 completion.retry=secondSubmissionDelayed&&secondStateIntact;completion.submissionDelayed=secondSubmissionDelayed;
 completion.verified=unchanged&&leftCaptured&&captured;
 timing.valid=continuousMode&&completion.verified;
 completion.fatal=!unchanged;
 trace.event.flags|=(unsigned(completion.verified)<<2)|(unsigned(completion.fatal)<<3);
 if(completion.verified)trace.event.reason=0;
 if(completion.verified){previousEyes->camera=*eyes;previousEyes->frame=before.frame;previousEyes->epoch=rig.epoch;previousEyes->generation=scene.generation;previousEyes->at=GetTickCount64();previousEyes->valid=true;}
 // MainDrawCore updates the native output/resources on each call. The outer
 // desktop compositor must consume the final call's output, not the first tag.
 if(unchanged&&output)*output=secondOutput;
 markRenderProbe(before.frame,4);
 if(!continuousMode)logf("pair reproduction second RETURN frame=%llu captured=%d restoredAndUnchanged=%d",before.frame,captured,unchanged);
}
}
void requestNativeStereoConfigurationRetry(){
 // A successful native DLSS recreation is concrete evidence that the settings
 // transition has finished. Only revive a missing-color stop, never a GPU or
 // binding failure, nor an explicit F7 stop. Present still fences it first.
 if(configurationRecoveryAllowed.load()&&missingColorAttempts.load()>0&&!stereoEnabled.load()&&!cancelMissingRetry.load()){
  missingColorAttempts=0;retryMissingColor=true;
  logf("Upscaler configuration rebuilt: missing-color recovery rearmed behind native Present fence");
 }
}
void retryNativeStereoAfterPresent(ID3D12CommandQueue* queue){
 if(!queue||!retryMissingColor.load())return;
 // A missing capture can occur on the first unpaused/loading frame. Keep the
 // private eye storage idle until native Present has submitted that frame and
 // this queue's fence AND all capture queues confirm completion. Late CPU
 // submission may recover; GPU completion timeout/binding failure may not.
 struct Recovery{std::mutex mutex;Microsoft::WRL::ComPtr<ID3D12Fence> fence;uint64_t started{};};
 static auto* recovery=new Recovery;std::lock_guard lock(recovery->mutex);
 if(!recovery->fence){Microsoft::WRL::ComPtr<ID3D12Device> device;
  if(FAILED(queue->GetDevice(IID_PPV_ARGS(&device)))||FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&recovery->fence)))||FAILED(queue->Signal(recovery->fence.Get(),1))){retryMissingColor=false;configurationRecoveryAllowed=false;logf("stereo recovery fence failed; stereo remains disabled");return;}
  recovery->started=GetTickCount64();return;
 }
 const auto completed=recovery->fence->GetCompletedValue();
 if(completed==UINT64_MAX||GetTickCount64()-recovery->started>2000){retryMissingColor=false;configurationRecoveryAllowed=false;logf("stereo recovery timeout/removed; stereo remains disabled, all pending storage retained");return;}
 if(completed<1||!nativeStereoRecoveryReady())return;
 recovery->fence.Reset();retryMissingColor=false;
 if(cancelMissingRetry.load())return;
 stereoEnabled=true;logf("stereo recovery: Present and all native capture fences complete; automatically rearmed, waiting fresh complete pair");
}
void pollRendererPathProbe(){
 pollGpuPerformanceToggle();
 if(!installed)return;
 thief::ShadowComparison::poll();
 pollSpatialTaaFast();
 const bool focused=diagnosticGameFocused();
 static bool overlapDown{};bool overlapNow=debugHotkeyDown(VK_F3);
 if(focused&&overlapAllowed&&overlapNow&&!overlapDown){overlapEnabled=!overlapEnabled.load();logf("native CPU/GPU eye overlap enabled=%d; F3 comparison, same stereo/FOV/resolution, both fences retained",overlapEnabled.load());}
 overlapDown=overlapNow;
 static bool temporalDown{};bool temporalNow=debugHotkeyDown(VK_F5);
 if(focused&&temporalNow&&!temporalDown&&continuousMode){nativeTemporalComparison=!nativeTemporalComparison.load();singleEyeComparison=true;thief::clearStereoBridge();logf("temporal comparison nativePolicy=%d singleEye=1; eye camera unchanged, output=cinema, no stereo publication",nativeTemporalComparison.load());}
 temporalDown=temporalNow;
 static bool compareDown{};bool compareNow=debugHotkeyDown(VK_F6);
 if(focused&&compareNow&&!compareDown&&continuousMode){singleEyeComparison=!singleEyeComparison.load();thief::clearStereoBridge();logf("render comparison singleEye=%d; same eye shader data, output=cinema when single",singleEyeComparison.load());}
 compareDown=compareNow;
 static bool down{};bool now=debugHotkeyDown(VK_F7);
 if(focused&&now&&!down&&continuousMode){if(retryMissingColor){cancelMissingRetry=true;logf("missing-color automatic retry cancelled by F7; pending GPU fence retained");}else{stereoEnabled=!stereoEnabled.load();missingColorAttempts=0;thief::clearStereoBridge();logf("continuous stereo enabled=%d",stereoEnabled.load());}}
 if(focused&&now&&!down&&!continuousMode&&!used&&!requested.exchange(true))logf("camera diagnostic requested; waiting for gameplay/XR rig; explicitPairReproduction=%d",pairProbe);
 down=now;
}
bool nativeStereoRequested(){return continuousMode&&stereoEnabled.load();}
bool nativeStereoPresentationConfigured(){return nativeStereoRequested()&&!singleEyeComparison.load()&&!nativeTemporalComparison.load();}
bool nativeStereoPresentationRequested(){
 if(!nativeStereoPresentationConfigured())return false;
 if(!thief::lostLegacy())return true;
 // Allow the startup screen until the renderer has delivered its first pair.
 // Later gaps in the producer are handled by the presenter's epoch/pose checks.
 static std::atomic<bool> receivedPair{};
 if(!receivedPair.load(std::memory_order_relaxed)&&thief::completedStereoPair())
  receivedPair.store(true,std::memory_order_relaxed);
 return receivedPair.load(std::memory_order_relaxed);
}
bool nativeTemporalComparisonActive(){return nativeTemporalComparison.load();}
void installRendererPathProbe(){
 if(!thief::installDirectEyeReconstruction())return;
 wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_CAMERA_PROBE",flag,2);if(flag[0]!=L'1')return;
 wchar_t pair[2]{};GetEnvironmentVariableW(L"THIEF_PAIR_PROBE",pair,2);pairProbe=pair[0]==L'1';
 wchar_t vr[2]{};GetEnvironmentVariableW(L"THIEF_STEREO",vr,2);continuousMode=vr[0]==L'1';if(continuousMode)pairProbe=true;
 wchar_t overlap[2]{};GetEnvironmentVariableW(L"THIEF_OVERLAP_EYE_RECORDING",overlap,2);overlapAllowed=continuousMode&&!thief::lostLegacy()&&overlap[0]==L'1';overlapEnabled=overlapAllowed;
 logf("native CPU/GPU eye overlap requested=%d; experimental, both GPU fences retained at pair completion; F3 comparison available=%d",overlapAllowed,overlapAllowed);
 auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 if(pairProbe){bool guarded=installRaycastOnce(base);logf("pair raycast once-per-prepared-frame guard installed=%d",guarded);if(!guarded){pairProbe=false;continuousMode=false;}}
 if(pairProbe&&thief::lostLegacy())installLegacyMeshRayGuards(base);
 if(pairProbe){bool guarded=thief::GrenadeArcBuffers::install(base);logf("stereo grenade arc buffer guard installed=%d",guarded);if(!guarded){pairProbe=false;continuousMode=false;}}
 if(pairProbe)thief::MeshEyeUpdate::install(base);
 if(pairProbe)logf("stereo deferred pose replay guard installed=%d",thief::DeferredPoseEye::install(base));
 rainBasisReady=pairProbe&&thief::RainShadowBasis::install(base);
 if(pairProbe)logf("rain shadow singular-basis guard installed=%d",rainBasisReady);
 if(pairProbe)thief::RainEyeDraws::install(base);
 if(pairProbe)thief::VolumetricShadowViews::install(base);
 if(pairProbe)thief::LocalShadowViews::install(base);
 if(pairProbe)thief::LocalShadowRasterViews::install(base);
 if(pairProbe)thief::CloudShadowEyeViews::install(base);
 if(pairProbe)thief::WaterEyeViews::install(base);
 if(pairProbe)thief::DecalEyeSurfaces::install(base);
 if(pairProbe)thief::SunShadowViews::install(base);
 if(pairProbe&&rainBasisReady)thief::SunCascadeStability::install(base);
 if(pairProbe)thief::ParticleEyeViews::install(base);
 if(!thief::lostLegacy()){
  if(continuousMode)thief::NativeJobAudit::install(base);
  if(pairProbe)thief::LightPassAudit::install(base);
  if(pairProbe)thief::ShadowDrawAudit::install(base);
  if(pairProbe)thief::ShadowMapAudit::install(base);
  if(pairProbe)thief::LightingSurfaceAudit::install(base);
  if(pairProbe)thief::WindowLightAudit::install(base);
  if(pairProbe)thief::ColumnReflectionComparison::install(base);
  if(pairProbe)logf("stereo tower GPU snapshot installed=%d",thief::TowerGeometryEye::install(base));
  if(pairProbe)thief::ShadowComparison::install(base);
  if(pairProbe)logf("stereo shared water property guard installed=%d; comparison build, native simulation is not replayed",installWaterPropertiesOnce(base));
 }else if(pairProbe&&!installWaterPropertiesOnce(base)){
  logf("TLL native stereo refused: water scheduling contract");return;
 }
 const std::array<unsigned char,15> expected=thief::lostLegacy()?std::array<unsigned char,15>{0x40,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0xb8,0x10,0xc1,0x00,0x00}:std::array<unsigned char,15>{0x40,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0xb8,0x20,0xc1,0,0};std::array<unsigned char,15> actual{};
 if(!thief::readMemory(base+thief::gameRva(0x15761b0,0x1661960),actual.data(),actual.size())||actual!=expected){logf("renderer reentry refused: MainDrawCore signature mismatch");return;}
 hook=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+thief::gameRva(0x15761b0,0x1661960)),reinterpret_cast<void*>(&render),safetyhook::InlineHook::StartDisabled));
 installed=bool(*hook)&&hook->enable().has_value();stereoEnabled=installed&&continuousMode;logf("continuous stereo prototype=%d; F7 toggle, automatic gameplay only",stereoEnabled.load());logf("renderer camera diagnostic installed=%d explicitPairReproduction=%d; F7 once; no stereo XR publication",installed.load(),pairProbe);
}

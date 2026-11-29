#pragma once
#include "scene_state.hpp"
#include "water_resource_check.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace thief {
// QuadTree frame preparation (16a3010) embeds its OWN current/previous camera
// in WaterProperties, outside the ordinary SceneView constant tables. Render
// (16a8ea5) copies that prepared block into a new native GPU upload allocation.
// Preserve the mesh, waves, material and simulation; scope only camera inputs.
// Water preparation can replace mesh+16e8 during MainDrawCore. Never install a
// temporary pointer there: select an immutable copy at the native draw consumer.
class WaterEyeViews {
 struct alignas(64) Slot {
  std::array<unsigned char,0x4d0> bytes;
  uintptr_t mesh{},original{};
 };
 static constexpr unsigned capacity=64;
 struct alignas(64) DrawCopy {std::array<unsigned char,0x4d0> bytes;};
 static constexpr unsigned drawCapacity=512;
 Slot* slots{};unsigned count{},eye{};uintptr_t params{};
 DrawCopy* draws{};std::atomic<unsigned> drawCount{};std::atomic<bool> failed{};
 inline static std::atomic<WaterEyeViews*> active{};
 inline static bool installed{};
 inline static std::atomic<unsigned> uploads{};
 inline static uintptr_t emptyMeshExit{},evaluateReturn{},emptyWaterPassExit{},emptyWaterDrawExit{};
 inline static uintptr_t finishWaterMesh{},nextWaterMesh{};
 static void allocationResult(safetyhook::Context& ctx,uintptr_t emptyExit){
  if(!discardFailedWaterAllocation(reinterpret_cast<unsigned char*>(ctx.rbx),static_cast<uint8_t>(ctx.rax)))return;
  ctx.rip=emptyExit;
  static std::atomic<unsigned> misses{};
  const auto n=++misses;
  if(n<=4||n%600==0)logf("water pool allocation declined: empty mesh=%p count=%u",(void*)ctx.rbx,n);
 }
 static void allocatedSingle(safetyhook::Context& ctx){allocationResult(ctx,finishWaterMesh);}
 static void allocatedInLoop(safetyhook::Context& ctx){allocationResult(ctx,nextWaterMesh);}
 static bool invalidWaterResource(uintptr_t mesh,const char* stage){
  // QuadTreeEvaluate consumes three contiguous 32-byte buffer descriptions.
  // The native builder divides by the low 16 bits of stride (+14 hex).
  // Stock descriptors take an earlier branch and do not use these fields.
  struct BufferView {uintptr_t resource;uint32_t reserved[3],stride,count,flags;};
  static_assert(sizeof(BufferView)==0x20 && offsetof(BufferView,stride)==0x14);
  std::array<BufferView,3> views{};
  if(!readField(mesh+0x17a0,views))return true;
  for(size_t i=0;i<views.size();++i){
   const auto& v=views[i];
   if(v.flags&0x300)continue;
   if((v.stride&0xffff)!=0 && plausibleWaterBuffer(v.resource))continue;
   static std::atomic<unsigned> rejected{};
   const auto n=++rejected;
   if(n<=4||n%600==0)logf("water mesh skipped: invalid QuadTreeEvaluate UAV slot=%u resource=%p stride=%u mesh=%p count=%u stage=%s",unsigned(i),(void*)v.resource,v.stride&0xffff,(void*)mesh,n,stage);
   return true;
  }
  return false;
 }
 static void checkWaterResource(safetyhook::Context& ctx){
  if(invalidWaterResource(ctx.rdi,"prepare"))ctx.rip=emptyMeshExit;
 }
 static void checkEvaluateEntry(safetyhook::Context& ctx){
  // All callers pass the mesh in R8. No stack frame or GPU work exists yet.
  if(invalidWaterResource(ctx.r8,"evaluate"))ctx.rip=evaluateReturn;
 }
 static void checkWaterPass(safetyhook::Context& ctx){
  // This pass can schedule another dispatch after Evaluate has returned.
  if(invalidWaterResource(ctx.rbx,"secondary pass"))ctx.rip=emptyWaterPassExit;
 }
 static void checkWaterDraw(safetyhook::Context& ctx){
  // The drawable uses the evaluated vertex buffer independently of the dispatch.
  if(invalidWaterResource(ctx.rax,"draw"))ctx.rip=emptyWaterDrawExit;
 }
 static void copyCamera(unsigned char* destination,const unsigned char* source){
  memcpy(destination+0x270,source+0x270,0xb0);
  memcpy(destination+0x3e0,source+0x3e0,0x20);
 }
 static void auditDraw(WaterEyeViews& self,const safetyhook::Context& ctx,const DrawCopy& draw){
  static const bool enabled=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_EFFECT_CAMERA_AUDIT",flag,2);return flag[0]==L'1';}();
  const auto pass=lostLegacy()?ctx.r12:ctx.r15;
  if(!enabled||pass>=32)return;
  struct Sample {uint64_t frame{};uintptr_t mesh{};unsigned eye{},pairs{};DrawCopy constants{};std::array<unsigned char,32> vertices{};};
  static auto* samples=new std::array<Sample,32>;static std::mutex lock;
  std::unique_lock held(lock,std::try_to_lock);if(!held)return;
  auto& saved=(*samples)[pass];if(saved.pairs>=16)return;
  uint64_t frame{};std::array<unsigned char,32> vertices{};
  if(!readField(self.params,frame)||!readMemory(ctx.rax+0x17a0,vertices.data(),vertices.size()))return;
  if(saved.frame==frame&&saved.mesh==ctx.rax&&saved.eye!=self.eye){
   unsigned changed{};std::array<size_t,6> offsets{};
   // Camera fields intentionally differ. Remaining data must describe one
   // water state. Alignment padding after frame1 is not native shader input.
   for(size_t off=0;off<0x4c8;off+=4){
    if((off>=0x270&&off<0x320)||(off>=0x3e0&&off<0x400))continue;
    if(memcmp(saved.constants.bytes.data()+off,draw.bytes.data()+off,4)){
     if(changed<offsets.size())offsets[changed]=off;++changed;
    }
   }
   float t0{},t1{};memcpy(&t0,saved.constants.bytes.data()+0x14,4);memcpy(&t1,draw.bytes.data()+0x14,4);
   logf("stereo water draw comparison frame=%llu pass=%llu mesh=%p eyes=(%u %u) nonCameraChangedWords=%u offsets=(%zx %zx %zx %zx %zx %zx) time=(%.6f %.6f) vertexDescriptorSame=%d; descriptor identity is not GPU-content proof",frame,pass,(void*)ctx.rax,saved.eye,self.eye,changed,offsets[0],offsets[1],offsets[2],offsets[3],offsets[4],offsets[5],t0,t1,saved.vertices==vertices);
   ++saved.pairs;
  }else{saved.frame=frame;saved.mesh=ctx.rax;saved.eye=self.eye;saved.constants=draw;saved.vertices=vertices;}
 }
 static void select(safetyhook::Context& ctx){
  auto* self=active.load(std::memory_order_acquire);
  // 16a7d69: RAX=QuadTree mesh, RCX=its CURRENT WaterProperties,
  // RSI=RenderParams. The three following stores retain this per-draw source
  // for ordinary and special passes, including the generated upload copy.
  if(!self||(lostLegacy()?ctx.r14:ctx.rsi)!=self->params||!nativeEyeSampleActive(self->params))return;
  for(unsigned i=0;i<self->count;++i){const auto& slot=self->slots[i];
   if(ctx.rax!=slot.mesh)continue;
   const unsigned index=self->drawCount.fetch_add(1);
   if(index>=drawCapacity){self->failed=true;return;}
   auto& draw=self->draws[index];
   if(!readMemory(ctx.rcx,draw.bytes.data(),draw.bytes.size())){self->failed=true;return;}
   copyCamera(draw.bytes.data(),slot.bytes.data());
   auditDraw(*self,ctx,draw);
   static std::array<std::atomic<unsigned>,2> reports{};
   if(reports[self->eye].fetch_add(1)<4)logf("water eye draw source eye=%u mesh=%p prepared=%p current=%p private=%p; native pointer untouched, per-draw camera copy",self->eye,(void*)slot.mesh,(void*)slot.original,(void*)ctx.rcx,draw.bytes.data());
   ctx.rcx=reinterpret_cast<uintptr_t>(draw.bytes.data());return;
  }
 }
 static bool transpose(uintptr_t camera,size_t offset,float* result){
  float m[16];if(!readMemory(camera+offset,m,sizeof(m)))return false;
  for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c){float v=m[c*4+r];if(!std::isfinite(v))return false;result[r*4+c]=v;}
  return true;
 }
 static float delta(const unsigned char* bytes,const float* values,unsigned n){
  float d{};for(unsigned i=0;i<n;++i){float v;memcpy(&v,bytes+4*i,4);if(!std::isfinite(v))return INFINITY;d=std::max(d,std::abs(v-values[i]));}return d;
 }
 static void copied(safetyhook::Context& ctx){
  auto* self=active.load();if(!self||!nativeEyeSampleActive(self->params))return;
  uintptr_t source{};if(!readField(ctx.rsp+gameRva(0x110,0x120),source))return;
  const auto nDraws=std::min(self->drawCount.load(),drawCapacity);
  for(unsigned i=0;i<nDraws;++i){auto& slot=self->draws[i];
   if(source!=reinterpret_cast<uintptr_t>(slot.bytes.data()))continue;
   std::array<unsigned char,0x4d0> uploaded{};
   // 1589270 is a generated field copy, not memcpy: its last store ends at
   // 4c8, leaving alignment padding untouched. Compare the actual camera
   // fields, never unrelated padding in the 4d0-byte allocation.
   bool ok=readMemory(ctx.rbx,uploaded.data(),uploaded.size())&&
    memcmp(uploaded.data()+0x270,slot.bytes.data()+0x270,0xb0)==0&&
    memcmp(uploaded.data()+0x3e0,slot.bytes.data()+0x3e0,0x20)==0;
   auto n=++uploads;
   static std::array<std::atomic<unsigned>,2> reports{};
   static std::atomic<unsigned> failures{};
   if(reports[self->eye].fetch_add(1)<3||(!ok&&failures.fetch_add(1)<6))logf("eye water native upload eye=%u copy=%u cameraExact=%d source=%p destination=%p; private WaterProperties copied by QuadTreeDrawable",self->eye,n,ok,(void*)source,(void*)ctx.rbx);
   return;
  }
 }
public:
 static void install(uintptr_t base){
  // At each site RBX still owns the current frame's mesh and AL is the
  // allocator result. Follow the existing empty-mesh exit for that caller.
  const std::array<unsigned char,11> singleCall{0xe8,0xbb,0xfd,0xff,0xff,0x45,0x33,0xc0,0x48,0x8b,0xd3};
  const auto loopCall=lostLegacy()?std::array<unsigned char,11>{0xe8,0xe1,0x49,0xff,0xff,0x45,0x33,0xc0,0x48,0x8b,0xd3}:std::array<unsigned char,11>{0xe8,0x51,0x4b,0xff,0xff,0x45,0x33,0xc0,0x48,0x8b,0xd3};
  const std::array<unsigned char,6> singleExit{0x48,0x83,0xc4,0x30,0x5b,0xc3};
  const std::array<unsigned char,6> loopExit{0xff,0xc6,0x48,0x83,0xc7,0x08};
  std::array<unsigned char,11> call{};
  std::array<unsigned char,6> exit{};
  if(readField(base+gameRva(0x169bfb0,0x178bb30),call)&&call==singleCall&&readField(base+gameRva(0x16a721a,0x1796f0a),call)&&call==loopCall&&
     readField(base+gameRva(0x169bfc5,0x178bb45),exit)&&exit==singleExit&&readField(base+gameRva(0x16a723e,0x1796f2e),exit)&&exit==loopExit){
   finishWaterMesh=base+gameRva(0x169bfc5,0x178bb45);nextWaterMesh=base+gameRva(0x16a723e,0x1796f2e);
   auto* single=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x169bfb5,0x178bb35)),allocatedSingle));
   auto* loop=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x16a721f,0x1796f0f)),allocatedInLoop));
   logf("water pool allocation result guards single=%d loop=%d",bool(*single),bool(*loop));
  }else logf("water pool allocation result guards skipped: unexpected native call or exit");
  const std::array<unsigned char,16> check{0x83,0xbf,0xe4,0x16,0,0,0,0x4c,0x8b,0xf8,0x0f,0x84,0x36,0x04,0,0};
  std::array<unsigned char,16> observed{};
  if(readMemory(base+gameRva(0x16a472d,0x179442d),observed.data(),observed.size())&&observed==check){
   emptyMeshExit=base+gameRva(0x16a4b73,0x1794873);
   auto* guard=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x16a472d,0x179442d)),checkWaterResource));
   logf("water mesh UAV guard installed=%d",bool(*guard));
  }else logf("water mesh UAV guard skipped: unexpected mesh entry");
  const std::array<unsigned char,5> evaluateEntry{0x48,0x89,0x5c,0x24,0x08};
  std::array<unsigned char,5> entryBytes{};unsigned char ret{};
  if(readMemory(base+gameRva(0x16a5a10,0x1795710),entryBytes.data(),entryBytes.size())&&entryBytes==evaluateEntry&&
     readField(base+gameRva(0x16a5f1c,0x1795c1c),ret)&&ret==0xc3){
   evaluateReturn=base+gameRva(0x16a5f1c,0x1795c1c);
   auto* evaluate=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x16a5a10,0x1795710)),checkEvaluateEntry));
   logf("water QuadTreeEvaluate common entry guard installed=%d",bool(*evaluate));
  }
  // Use each consumer's existing empty-mesh branch before queuing dependent work.
  const auto passEntry=lostLegacy()?std::array<unsigned char,16>{0x83,0xbb,0xe4,0x16,0x0,0x0,0x0,0x48,0x8b,0xf8,0xf,0x84,0x38,0x2,0x0,0x0}:std::array<unsigned char,16>{0x83,0xbb,0xe4,0x16,0,0,0,0x48,0x8b,0xf8,0x0f,0x84,0x49,0x02,0,0};
  if(readField(base+gameRva(0x16a6bc2,0x17968c2),observed)&&observed==passEntry){
   emptyWaterPassExit=base+gameRva(0x16a6e1b,0x1796b0a);
   auto* guard=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x16a6bc2,0x17968c2)),checkWaterPass));
   logf("water secondary pass guard installed=%d",bool(*guard));
  }else logf("water secondary pass guard skipped: unexpected instructions");
  const auto drawEntry=lostLegacy()?std::array<unsigned char,14>{0x48,0x83,0xb8,0xa0,0x17,0x0,0x0,0x0,0xf,0x84,0x6e,0x15,0x0,0x0}:std::array<unsigned char,14>{0x48,0x83,0xb8,0xa0,0x17,0,0,0,0x0f,0x84,0x25,0x15,0,0};
  std::array<unsigned char,14> drawBytes{};
  if(readField(base+gameRva(0x16a7d54,0x1797a3b),drawBytes)&&drawBytes==drawEntry){
   emptyWaterDrawExit=base+gameRva(0x16a9287,0x1798fb7);
   auto* guard=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x16a7d54,0x1797a3b)),checkWaterDraw));
   logf("water drawable guard installed=%d",bool(*guard));
  }else logf("water drawable guard skipped: unexpected instructions");
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LEGACY_WATER_VIEWS",flag,2);if(flag[0]==L'1')return;
  const auto expected=lostLegacy()?std::array<unsigned char,8>{0xe8,0xc8,0xbd,0xed,0xff,0x48,0x8b,0x44}:std::array<unsigned char,8>{0xe8,0xc6,0x03,0xee,0xff,0x48,0x8b,0x05};
  const auto selection=lostLegacy()?std::array<unsigned char,15>{0x48,0x8b,0x88,0xe8,0x16,0x0,0x0,0x48,0x89,0x8c,0x24,0x20,0x1,0x0,0x0}:std::array<unsigned char,15>{0x48,0x8b,0x88,0xe8,0x16,0,0,0x48,0x89,0x8c,0x24,0x10,0x01,0,0};
  std::array<unsigned char,8> code{};std::array<unsigned char,15> selectCode{};
  if(!readMemory(base+gameRva(0x16a8ea5,0x1798ba3),code.data(),code.size())||code!=expected||!readMemory(base+gameRva(0x16a7d62,0x1797a49),selectCode.data(),selectCode.size())||selectCode!=selection){logf("water eye binding refused: QuadTree source/upload signature");return;}
  auto* source=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x16a7d69,0x1797a50)),select));
  auto* mid=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x16a8eaa,0x1798ba8)),copied));
  installed=bool(*source)&&bool(*mid);logf("water eye binding installed=%d; private draw-consumer camera, no shared mesh pointer replacement, native upload audit",installed);
 }
 bool apply(uintptr_t frameParams,uintptr_t preparedCamera,uintptr_t eyeCamera,uintptr_t previousCamera,unsigned whichEye){
  if(!installed)return true;
  uintptr_t context{};uint32_t meshes{};
  if(!readField(frameParams+gameRva(0x10a18,0x10a78),context))return false;
  if(!context)return true;
  uintptr_t meshList[10]{};
  if(!readWaterMeshList(context,lostLegacy(),meshList,meshes,[](uintptr_t address,auto& value){return readField(address,value);}))return false;
  if(!meshes)return true;
  float preparedVp[16],eyeVp[16],previousVp[16],preparedPosition[4],eyePosition[4],previousOrigin[4],jitter[4];
  if(!transpose(preparedCamera,0x1c0,preparedVp)||!transpose(eyeCamera,0x1c0,eyeVp)||!transpose(previousCamera,0x1c0,previousVp)||
     !readMemory(preparedCamera+0x380,preparedPosition,16)||!readMemory(eyeCamera+0x380,eyePosition,16)||
     !readMemory(previousCamera+0x240,previousOrigin,16)||!readMemory(eyeCamera+0x3d0,jitter,16))return false;
  for(unsigned i=0;i<4;++i)if(!std::isfinite(preparedPosition[i])||!std::isfinite(eyePosition[i])||!std::isfinite(previousOrigin[i])||!std::isfinite(jitter[i]))return false;
  // Native 16a3214/3233/33ef/340a set the homogeneous position lane to 1.
  eyePosition[3]=previousOrigin[3]=1;
  static auto* storage=new std::array<std::array<Slot,capacity>,2>;
  slots=(*storage)[whichEye].data();count=0;eye=whichEye;params=frameParams;
  static auto* drawStorage=new std::array<std::array<DrawCopy,drawCapacity>,2>;
  draws=(*drawStorage)[whichEye].data();drawCount=0;failed=false;
  // Native per-eye preparation also rewrites the shared WaterProperties camera.
  // Qualify the mesh against the center camera once per immutable render frame,
  // then retain that ownership for its other eye. Never re-qualify eye 1 against
  // eye 0's newly written matrices, and never carry eligibility into a new frame.
  struct QualifiedMeshes {uintptr_t params{};uint64_t frame{};unsigned count{};std::array<uintptr_t,capacity> meshes{};};
  static QualifiedMeshes qualified;
  uint64_t frame{};if(!readField(frameParams,frame))return false;
  if(qualified.params!=frameParams||qualified.frame!=frame){qualified={};qualified.params=frameParams;qualified.frame=frame;}
  unsigned skipped{},reused{};float sourceDelta{},eyeDelta{};
  for(unsigned i=0;i<meshes;++i){
   const uintptr_t mesh=meshList[i];uintptr_t source{};uint32_t kind{},draws{};
   if(!mesh||!readField(mesh+8,kind)||!readField(mesh+0x16e4,draws)||!readField(mesh+0x16e8,source))return false;
   if(!draws||!source)continue;
   // Kinds 3/4 use explicitly named custom cameras in the native builder.
   if(kind==3||kind==4){++skipped;continue;}
   if(count==capacity)return false;
   auto& slot=slots[count];if(!readMemory(source,slot.bytes.data(),slot.bytes.size()))return false;
   // Offsets relative to mesh+c0. This qualification also protects unusual
   // derived views: do not reinterpret an unrelated prepared water camera.
   float d=delta(slot.bytes.data()+0x290,preparedVp,16);
   const bool known=std::find(qualified.meshes.begin(),qualified.meshes.begin()+qualified.count,mesh)!=qualified.meshes.begin()+qualified.count;
   if(!known){
    if(d>.001f||delta(slot.bytes.data()+0x270,preparedPosition,3)>.001f){++skipped;continue;}
    if(qualified.count==capacity)return false;
    qualified.meshes[qualified.count++]=mesh;
   }else ++reused;
   sourceDelta=std::max(sourceDelta,d);eyeDelta=std::max(eyeDelta,delta(slot.bytes.data()+0x290,eyeVp,16));
   memcpy(slot.bytes.data()+0x270,eyePosition,16);
   memcpy(slot.bytes.data()+0x280,previousOrigin,16);
   memcpy(slot.bytes.data()+0x290,eyeVp,64);
   memcpy(slot.bytes.data()+0x2d0,previousVp,64);
   memcpy(slot.bytes.data()+0x310,jitter,16);
   memcpy(slot.bytes.data()+0x3e0,eyePosition,16);
   memcpy(slot.bytes.data()+0x3f0,eyePosition,16);
   slot.mesh=mesh;slot.original=source;
   ++count;
  }
  static unsigned reports{};
  if(reports++<6)logf("eye water view binding eye=%u meshes=%u refreshed=%u skipped=%u sameFrameQualified=%u preparedVpDelta=%.6g eyeVpDelta=%.6g; waves/mesh unchanged",eye,meshes,count,skipped,reused,sourceDelta,eyeDelta);
  active.store(this);return true;
 }
 bool restore(){
  auto* expected=this;active.compare_exchange_strong(expected,nullptr);
  const bool ok=!failed.load();
  if(!ok)logf("water eye draw copy failed eye=%u draws=%u capacity=%u; pair rejected",eye,drawCount.load(),drawCapacity);
  count=0;return ok;
 }
 ~WaterEyeViews(){restore();}
};
}

#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include "native_eye_camera.hpp"
#include "view_world_reconstruction.hpp"
#include "particle_table_read_lock.hpp"
#include "particle_origin_layout.hpp"
#include "world_effect_capture.hpp"
#include "alpha_settings.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <mutex>
#include <vector>
#include <d3d12.h>
#include <wrl/client.h>

// ParticleRenderer::DrawPass uses viewport COPIES uploaded before MainDrawCore.
// Refresh those copies per eye using the existing native constant uploader.
namespace thief {
class ParticleEyeViews {
 struct alignas(64) Slot {std::array<unsigned char,0x430> bytes;uintptr_t address{},original{},table{};uint32_t context{},pass{},resolution{};};
 // Native MainDrawCore rebuilds global AltWorldOrigin from camera+380 for
 // each eye (15765a3 -> 19459e0). Particle instances were already built relative
 // to the prepared center. Their VS adds this GLOBAL origin before applying
 // ViewProjectionMatrix (captured MainVsGBuffer__Wrp, cb0[5], cb4[4..7]).
 // Give only those draws a private global table. Do not change mesh globals,
 // particle simulation, eye matrices, or the shader's actual CameraPos.
 struct alignas(64) Globals {
  std::array<unsigned char,0x30> table{};
  std::array<unsigned char,64*40> entries{};
  std::array<unsigned char,particleOriginLayout(true).extent> provider{};
  uint32_t count{};
  uint64_t originEntries{};
  uint64_t constantDescriptorEntries{};
  std::array<uintptr_t,64> layouts{};
  uint32_t layoutCount{};
 };
 struct DrawGlobals {
  std::array<unsigned char,0x30> table{};
  std::array<unsigned char,64*40> entries{};
  uint32_t count{};
  unsigned changedResourceTables{};
 };
 struct DescriptorScratch {
  Microsoft::WRL::ComPtr<ID3D12Device> device;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
  unsigned stride{};
  bool inUse{};
 };
 static DescriptorScratch& descriptorScratch(){static thread_local DescriptorScratch scratch;return scratch;}
 static bool snapshotTable(uintptr_t source,std::array<unsigned char,0x30>& table,
                           std::array<unsigned char,64*40>& entries,uint32_t& count){
  unsigned char kind{};if(!readField(source+0x20,kind)||kind!=0)return false;
  ParticleTableReadLock lock(reinterpret_cast<volatile LONG64*>(source));if(!lock)return false;
  uintptr_t data{};uint32_t descriptors{};
  // Other readers may enter and leave during this snapshot. Each private
  // table owns an unlocked word; copy only the header protected by the lock.
  constexpr size_t lockSize=sizeof(LONG64);
  memset(table.data(),0,lockSize);
  if(!readMemory(source+lockSize,table.data()+lockSize,table.size()-lockSize))return false;
  memcpy(&count,table.data()+0x10,4);memcpy(&descriptors,table.data()+0x14,4);
  memcpy(&data,table.data()+0x18,8);
  if(!count||count>64||descriptors<count||descriptors>64||
     !readMemory(data,entries.data(),count*40))return false;
  return true;
 }
 Globals* globals{};uintptr_t view{};float origin[4]{},previousOrigin[4]{};
 std::atomic<bool> globalsReady{};
 // These two hooks/trampolines live until process exit and are never reset or
 // disabled while render workers exist. Publish each pointer before enabling
 // its detour. The original draw must run WITHOUT InlineHook::call's recursive
 // mutex: that lock spans the entire native draw and serializes unrelated jobs.
 // Per-draw replacements are stack-local; CPU descriptor scratch is per worker.
 inline static safetyhook::InlineHook* batchHook{};
 inline static safetyhook::InlineHook* compositeBoundsHook{};
 static constexpr unsigned capacity=512;
 Slot* slots{};unsigned count{},eye{};uintptr_t params{};bool uploaded{};
 // Native render jobs can resume on another OS thread. Eye ownership is scoped
 // to the serialized native sample, not to the thread that entered MainDrawCore.
 inline static std::atomic<ParticleEyeViews*> active{};
 inline static bool installed{};
 static uintptr_t mappedUpload(uintptr_t address){
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uint32_t total{};if(!readField(base+gameRva(0x62bb110,0x6466500),total)||total>2048)return 0;
  const auto kind=address>>59;
  if(kind>=1&&kind<=14){
   const auto index=(address>>48)&0x7ff;uintptr_t pool{},memory{};
   if(index<total&&readField(base+gameRva(0x62ba110,0x6465500)+index*8,pool)&&readField(pool+0x20,memory)&&memory)return memory+(address&0xffffffffffff);
   return 0;
  }
  for(unsigned i=1;i<std::min(total,15u);++i){
   uintptr_t pool{},type{},memory{},gpu{};uint32_t bytes{};
   if(readField(base+gameRva(0x62ba110,0x6465500)+i*8,pool)&&pool&&readField(pool,type)&&readField(type+8,bytes)&&
      readField(pool+0x20,memory)&&readField(pool+0x28,gpu)&&memory){
    if(gpu&&address>=gpu&&address-gpu<bytes)return memory+address-gpu;
    if(address>=memory&&address-memory<bytes)return address;
   }
  }
  return 0;
 }
 static void auditTable(uintptr_t table,const unsigned char* reference,size_t size,unsigned provider,unsigned& checked,unsigned& different){
  uintptr_t entries{};uint32_t n{};
  if(!readField(table+0x10,n)||n>64||!readField(table+0x18,entries))return;
  for(unsigned i=0;i<n;++i){
   uintptr_t data{},layout{},fields{};uint32_t count{};
   if(!readField(entries+i*40,data)||!readField(entries+i*40+8,layout)||!readField(layout+0x14,count)||count>256||!readField(layout+0x18,fields))continue;
   auto memory=mappedUpload(data);if(!memory)continue;
   for(unsigned j=0;j<count;++j){
    uintptr_t descriptor{};uint32_t p{},off{},bytes{},group{},word{};unsigned char kind{};
    if(!readField(fields+j*24+8,descriptor)||!readField(descriptor+8,p)||p!=provider||
       !readField(descriptor+0xc,off)||!readField(descriptor+0x10,bytes)||!readField(descriptor+0x18,group)||group||
       !readField(fields+j*24+16,word)||!readField(fields+j*24+21,kind)||kind)continue;
    bytes=std::min(bytes,word&0x7fff);const auto destination=(word>>15)&0x7fff;
    if(!bytes||bytes>64||off+bytes>size)continue;
    // Camera transforms/origin only, not resolution or lighting data.
    if(provider==2&&!particleOriginLayout(lostLegacy()).isOrigin(off))continue;
    if(provider==0&&off>=0x2b0&&off!=0x2f0&&off!=0x320&&off!=0x330&&off!=0x340)continue;
    std::array<unsigned char,64> actual{};
    if(readMemory(memory+destination,actual.data(),bytes)){++checked;different+=memcmp(actual.data(),reference+off,bytes)!=0;}
   }
  }
 }
 static bool replace(uintptr_t address,uintptr_t expected,uintptr_t value){
  return reinterpret_cast<uintptr_t>(InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(address),reinterpret_cast<void*>(value),reinterpret_cast<void*>(expected)))==expected;
 }
 static void auditInstances(ParticleEyeViews& self,uintptr_t record,uint32_t material){
  // 1911de0 binds the index slice and the 224-byte ParticleInstance buffer.
  // Read at the actual draw, not from a frame-arena address after it is reused.
  uintptr_t data{},indices{},instances{},indexCpu{},instanceCpu{};uint32_t indexBase{},instanceBase{},instanceCount{};uint16_t first{},index{};
  if(!readField(record+0x10,data)||!readField(record+0xc,first)||!readField(data+0x18,indices)||
     !readField(data+0x10,instances)||!readField(data+0x2c,indexBase)||!readField(data+0x28,instanceBase)||
     !readField(data+0x24,instanceCount)||!instanceCount||instanceCount>65536||
     !readField(indices+0x18,indexCpu)||!readField(instances+0x18,instanceCpu))return;
  // These are CPU mappings in the native Buffer object, not resource VAs.
  if(!readField(indexCpu+2ull*(indexBase+first),index)||index>=instanceCount)return;
  std::array<unsigned char,224> bytes{};
  if(!readMemory(instanceCpu+instanceBase+224ull*index,bytes.data(),bytes.size()))return;
  uint64_t frame{};if(!readField(self.params,frame))return;
  struct Entry {uint32_t material{};uint16_t index{};uint64_t frame{};unsigned eye{};bool reported{};std::array<unsigned char,224> bytes;};
  static auto* entries=new std::array<Entry,512>;
  static std::mutex auditMutex;std::lock_guard lock(auditMutex);
  for(auto& e:*entries){
   if(e.material&&e.material!=material)continue;
   if(!e.material){e.material=material;e.index=index;e.frame=frame;e.eye=self.eye;e.bytes=bytes;return;}
   if(e.reported)return;
   if(e.frame!=frame){e.index=index;e.frame=frame;e.eye=self.eye;e.bytes=bytes;return;}
   if(e.eye==self.eye||e.index!=index)return;
   unsigned different{};for(unsigned i=0;i<bytes.size();i+=4)different+=memcmp(bytes.data()+i,e.bytes.data()+i,4)!=0;
   float position[3];for(unsigned i=0;i<3;++i)memcpy(position+i,bytes.data()+i*16+12,4);
   logf("particle same-state audit frame=%llu material=%08x index=%u eyes=%u/%u changedWords=%u relativePosition=(%.6f %.6f %.6f); CPU instance at native draw",frame,material,index,e.eye,self.eye,different,position[0],position[1],position[2]);
   e.reported=true;return;
  }
 }
 static bool explosionMaterial(uint32_t material){
  switch(material){
   case 0xbed9fbb9: // explosion-fireball-flipbook
   case 0x11939753: case 0x0fd4c756: case 0x1cd0b18a: // explosion-puffy-flipbook
   case 0x753f2e7d: case 0x6b787e78: case 0x7696a233:
    return true;
   default:return false;
  }
 }
 static WorldParticle legacySpriteKind(uintptr_t geometry,uint32_t material){
  // The native sprite branch loads geometry+258 then resource+1f0. Mesh
  // particles take the separate MeshInstance path and never use this slot.
  uint32_t flags{};uintptr_t resource{},library{};
  if(!readField(geometry+4,flags)||(flags&2)||!readField(geometry+0x258,resource)||!resource||
     !readField(resource+0x1f0,library)||!library)return WorldParticle::Other;
  struct Cache {uintptr_t library{};uint32_t hash{};WorldParticle kind{};};
  static thread_local std::array<Cache,256> cache{};
  auto& entry=cache[(material^(library>>5))%cache.size()];
  if(entry.library==library&&entry.hash==material)return entry.kind;
  for(unsigned index:{11u,6u,5u,10u,34u,32u,41u,0u}){
   uintptr_t technique{},name{};
   if(!readField(library+8+index*sizeof(uintptr_t),technique)||!technique||
      !readField(technique+0xe8,name)||!name)continue;
   std::array<char,128> text{};
   if(!readMemory(name,text.data(),text.size()-1)||!strchr(text.data(),':'))continue;
   entry={library,material,worldParticle(text.data())};return entry.kind;
  }
  return WorldParticle::Other;
 }
 static bool smokeOrExplosionRecord(uintptr_t record,uint32_t& material){
  uintptr_t data{},geometry{};
  if(!readField(record+0x10,data)||!data||!readField(data,geometry)||!geometry||!readField(geometry+8,material))return false;
  switch(material){
   case 0x4ab02d85: case 0x029d5ca1: case 0x10738ff6: // scattering smoke swirl
   case 0x8aa2bd3e: case 0x34c8781f: // smoke volume
   case 0x8a8b39e7: case 0xd6e6b030: // grenade smoke swirl
   case 0x55baa863: case 0xac9151a2: // pyroflow dust
   case 0x653f4928: // smoke tracer
   case 0xcd92894b: case 0x28189ae3: // depth-blended fog and mist
    return true;
   default:{
    if(explosionMaterial(material))return true;
    if(!lostLegacy())return false;
    const auto kind=legacySpriteKind(geometry,material);
    return kind==WorldParticle::Blast||kind==WorldParticle::Smoke;
   }
  }
 }
 static void drawTranslucent(uintptr_t item,uintptr_t a2,uintptr_t a3,uintptr_t frameParams,uint32_t pass,uint32_t technique,uint32_t a7,uintptr_t a8,uintptr_t a9,uintptr_t state,uintptr_t a11){
  auto* self=active.load(std::memory_order_acquire);
  alignas(16) std::array<unsigned char,0x40> local{};
  std::vector<unsigned char> fullResolutionRecords;
  uintptr_t selected=item,group{},record{},table{};unsigned char resolution{};
  // The 0x40 state flag only controls a special render-target rebind at
  // 1913f11. It does NOT guard the low-resolution draw/composite at 1913fe5.
  // Qualify the actual resolution's view table, just as 1914117 does.
  const bool lowResolution=self&&readField(item+0x18,group)&&readField(item+0x20,record)&&
   readField(record+0xf,resolution)&&resolution>0&&resolution<=2&&readField(group+0x28+resolution*8,table);
  bool primary{},worldTranslucent{};
  if(lowResolution)for(unsigned i=0;i<self->count;++i)if(self->slots[i].table==table){
   const auto& slot=self->slots[i];primary=true;
   worldTranslucent=slot.context==0xf19e22dc&&slot.pass==3&&slot.resolution==resolution;
   break;
  }
  if(self){
   static std::atomic<unsigned> reports{};
   if(reports.fetch_add(1,std::memory_order_relaxed)<12){
    uint32_t flags{};readField(state+0x28,flags);
    logf("particle composite entry eye=%u paramsMatch=%d sample=%d pass=%u technique=%u res=%u primary=%d flags=%x item=%p",
     self->eye,frameParams==self->params,nativeEyeSampleActive(frameParams),pass,technique,resolution,primary,flags,(void*)item);
   }
  }
  // ParticleRenderer's translucent item+30 contains a PREPARED screen-space
  // rectangle, not world bounds. 1914008 tests that rectangle for overlaps;
  // 1914205 appends it to the half/quarter-resolution composite list. Updating
  // the particle VP constants alone cannot make these center-view rectangles
  // valid for the eye. 1913010 uses them as the actual composite quads.
  // No depth interval is retained in this item, so use the conservative full
  // eye rectangle until world bounds can be recovered. Native depth-aware
  // upsampling, draw order, effect resolution and clear rules are unchanged.
  // The local item is consumed synchronously; never mutate a shared job record.
  // Entry RSP+28 is argument5 (return address + 32-byte shadow space).
  // Native RSP+1e0/1e8 are pass/technique after the 1b8-byte prologue.
  // These three stack enums are DWORDs, not uintptr_t: the native caller leaves
  // upper stack-slot bits uninitialized. Comparing all 64 bits rejects real draws.
  // TLL 1a0e05b checks pass 22 and techniques 6/11. U4 1913dd4
  // uses 6/10 for the same low-resolution world composite.
  if(primary&&frameParams==self->params&&nativeEyeSampleActive(frameParams)&&pass==0x16&&(technique==6||technique==(lostLegacy()?11u:10u))){
   if(primary&&readMemory(item,local.data(),local.size())){
    float old[4];memcpy(old,local.data()+0x30,16);
    if(std::all_of(old,old+4,[](float x){return std::isfinite(x);})&&old[0]<=old[2]&&old[1]<=old[3]){
     const float eyeRect[]{-1,-1,1,1};memcpy(local.data()+0x30,eyeRect,16);selected=reinterpret_cast<uintptr_t>(local.data());
     static std::atomic<unsigned> reports[2][2]{};if(reports[self->eye][technique==6].fetch_add(1)<3)
      logf("particle eye composite bounds eye=%u technique=%u res=%u prepared=(%.4f %.4f %.4f %.4f) corrected=(-1 -1 1 1); native depth upsample retained",self->eye,technique,resolution,old[0],old[1],old[2],old[3]);
    }
    static const bool fullResolution=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_FULLRES_PARTICLES",flag,2);return flag[0]==L'1';}();
    uint32_t material{};
    if(fullResolution||(worldTranslucent&&smokeOrExplosionRecord(record,material))){
     uintptr_t fullTable{};uint32_t batches{};bool fullView{};
     if(readField(group+0x28,fullTable))for(unsigned i=0;i<self->count;++i)
      if(self->slots[i].table==fullTable&&self->slots[i].resolution==0){fullView=true;break;}
     // Native 1914003 selects the target, view table, ParticleResolution constant
     // and depth sampler from record+f. Keep the batch and all instance data;
     // change only this resolution selector in a private synchronous record copy.
     if(fullView&&readField(item+0x28,batches)&&batches&&batches<=4096){
      fullResolutionRecords.resize(size_t(batches)*0x30);
      bool eligible=readMemory(record,fullResolutionRecords.data(),fullResolutionRecords.size());
      // One native target per item. Preserve the original draw order and target
      // for mixed items rather than changing the resolution of unrelated draws.
      if(eligible&&!fullResolution)for(unsigned i=1;i<batches;++i){
       const auto entry=fullResolutionRecords.data()+i*0x30;
       uint32_t nextMaterial{};
       if(entry[0xf]!=resolution||!smokeOrExplosionRecord(reinterpret_cast<uintptr_t>(entry),nextMaterial)){eligible=false;break;}
      }
      if(eligible){
       for(unsigned i=0;i<batches;++i)fullResolutionRecords[i*0x30+0xf]=0;
       const auto privateRecords=reinterpret_cast<uintptr_t>(fullResolutionRecords.data());
       memcpy(local.data()+0x20,&privateRecords,8);selected=reinterpret_cast<uintptr_t>(local.data());
       static std::atomic<unsigned> promoted[2][2]{};
       if(promoted[self->eye][explosionMaterial(material)].fetch_add(1,std::memory_order_relaxed)<8)
        logf("particle native full-resolution eye=%u sourceRes=%u batches=%u viewTable=%p material=%08x forced=%d",self->eye,resolution,batches,(void*)fullTable,material,fullResolution);
      }
     }
    }
   }
  }
  compositeBoundsHook->unsafe_call<void>(selected,a2,a3,frameParams,pass,technique,a7,a8,a9,state,a11);
 }
 bool buildGlobals(uintptr_t providersAddress){
  auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  std::array<uintptr_t,6> providers{};uintptr_t nativeTable=base+gameRva(0x6452400,0x65fc380);
  uint64_t frame{};
  const auto layoutSpec=particleOriginLayout(lostLegacy());
  if(!globals||!readMemory(providersAddress,providers.data(),sizeof(providers))||providers[2]!=view+0x1540||
     !snapshotTable(nativeTable,globals->table,globals->entries,globals->count)||
     !readMemory(providers[2],globals->provider.data(),layoutSpec.extent)||!readField(params,frame))return false;
  float oldOrigin[3];memcpy(oldOrigin,globals->provider.data()+layoutSpec.current,12);
  for(float v:oldOrigin)if(!std::isfinite(v))return false;
  layoutSpec.rebase(globals->provider.data(),origin,previousOrigin);
  auto privateEntries=reinterpret_cast<uintptr_t>(globals->entries.data());
  memcpy(globals->table.data()+0x18,&privateEntries,8);
  globals->table[0x21]=1;
  bool sameLayouts=globals->layoutCount==globals->count;
  for(unsigned i=0;i<globals->count&&sameLayouts;++i){
   uintptr_t layout{};memcpy(&layout,globals->entries.data()+i*40+8,8);sameLayouts=layout==globals->layouts[i];
  }
  if(!sameLayouts){
  globals->layoutCount=0;globals->originEntries=0;globals->constantDescriptorEntries=0;
  uint32_t resourceTableKind{};if(!readField(base+gameRva(0x6431b48,0x65dbac8),resourceTableKind))return false;
  for(unsigned i=0;i<globals->count;++i){
   uintptr_t layout{},fields{};uint32_t n{},kind{};
   memcpy(&layout,globals->entries.data()+i*40+8,8);
   if(!readField(layout+4,kind)||!readField(layout+0x14,n)||n>256||!readField(layout+0x18,fields))return false;
   globals->layouts[i]=layout;
   if(kind!=resourceTableKind)globals->constantDescriptorEntries|=1ull<<i;
   else continue;
   for(unsigned j=0;j<n;++j){
    uintptr_t descriptor{};uint32_t provider{},offset{},group{};unsigned char kind{};
    if(!readField(fields+j*24+8,descriptor)||!readField(fields+j*24+21,kind))return false;
    // Compiled layouts contain padding records without a parameter descriptor.
    if(!descriptor)continue;
    if(!readField(descriptor+8,provider)||!readField(descriptor+0xc,offset)||!readField(descriptor+0x18,group))return false;
    if(provider==2&&!group&&(kind==0||kind==255)){
     uint32_t nativeSize{},packed{};
     if(!readField(descriptor+0x10,nativeSize)||!readField(fields+j*24+16,packed))return false;
     const auto width=std::min(nativeSize,packed&0x7fffu);
     if(offset>layoutSpec.extent||width>layoutSpec.extent-offset)return false;
     if(layoutSpec.isOrigin(offset))globals->originEntries|=1ull<<i;
    }
   }
  }
  globals->layoutCount=globals->count;
  }
  for(unsigned i=0;i<globals->count;++i){
   // Only origin-containing constant buffers need a private upload. In
   // particular, do NOT freeze the global SRV tables here: CurrentDepth and
   // other texture bindings are selected later by the native render passes.
   globals->entries[i*40+0x24]=static_cast<unsigned char>((globals->entries[i*40+0x24]&~1u)|((globals->originEntries>>i)&1u));
  }
  if(!globals->originEntries)return false;
  providers[2]=reinterpret_cast<uintptr_t>(globals->provider.data());
  // Native uploader allocates NEW frame-owned buffers and descriptors. The
  // copied table/entries are persistent per eye; original metadata is untouched.
  using Upload=void(*)(void*,uint64_t,const void*,const void*,const void*,const void*,bool,const void*,bool,bool);
  reinterpret_cast<Upload>(base+gameRva(0x15a1b40,0x168d3e0))(globals->table.data(),frame,providers.data(),nullptr,nullptr,nullptr,true,nullptr,true,true);
  static unsigned reports{};if(reports++<6)logf("particle private globals eye=%u frame=%llu entries=%u origin=(%.6f %.6f %.6f) removedEyeOffset=(%.6f %.6f %.6f) table=%p originMask=%llx; origin-only native upload",eye,frame,globals->count,origin[0],origin[1],origin[2],oldOrigin[0]-origin[0],oldOrigin[1]-origin[1],oldOrigin[2]-origin[2],globals->table.data(),globals->originEntries);
  return globals->table[0x21]==0;
 }
 bool mergeDrawGlobals(uintptr_t nativeTable,DrawGlobals& draw,DescriptorScratch& scratch){
  auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  uintptr_t nativeDescriptors{},privateDescriptors{};uint64_t nativeStride{};
  ID3D12Device* device{};
  if(scratch.inUse||!snapshotTable(nativeTable,draw.table,draw.entries,draw.count)||draw.count!=globals->count||
     !readField(base+gameRva(0x36a2170,0x383ddb8),device)||!device||
     !readField(base+gameRva(0x6a83928,0x6c73db0),nativeStride))return false;
  memcpy(&nativeDescriptors,draw.table.data()+0x28,8);if(!nativeDescriptors)return false;
  memcpy(&privateDescriptors,globals->table.data()+0x28,8);if(!privateDescriptors)return false;
  if(scratch.device.Get()!=device||!scratch.heap){
   D3D12_DESCRIPTOR_HEAP_DESC desc{};desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;desc.NumDescriptors=64;
   Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
   if(FAILED(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&heap))))return false;
   scratch.heap=std::move(heap);scratch.device=device;
   scratch.stride=device->GetDescriptorHandleIncrementSize(desc.Type);
  }
  if(nativeStride!=scratch.stride)return false;
  auto destination=scratch.heap->GetCPUDescriptorHandleForHeapStart();
  std::array<D3D12_CPU_DESCRIPTOR_HANDLE,64> sources{},destinations{};
  unsigned descriptorCount{},changed{},origins{};
  for(unsigned i=0;i<draw.count;++i){
   auto* current=draw.entries.data()+i*40;const auto* frozen=globals->entries.data()+i*40;
   uint32_t type{};
   // A changed table layout requires another per-eye preparation, not a guess.
   if(memcmp(current+8,frozen+8,8)||memcmp(current+0x18,frozen+0x18,4))return false;
   memcpy(&type,current+0x1c,4);
   const bool origin=(globals->originEntries>>i)&1u;
   if(origin){memcpy(current,frozen,40);++origins;}
   else if(memcmp(current,frozen,8)){++changed;if(!((globals->constantDescriptorEntries>>i)&1u))++draw.changedResourceTables;}
   // Resource-table layouts use entry.data directly (19ea9e0); their CPU
   // descriptor slots are uninitialized. Constant buffers use table+28 (19ea990 /
   // 19eb100). Merge BOTH representations, never mix new CBVs with old SRVs.
   if(type&&((globals->constantDescriptorEntries>>i)&1u)){
    sources[descriptorCount]={(origin?privateDescriptors:nativeDescriptors)+size_t(i)*scratch.stride};
    destinations[descriptorCount]={destination.ptr+size_t(i)*scratch.stride};++descriptorCount;
   }
  }
  if(!descriptorCount)return false;
  device->CopyDescriptors(descriptorCount,destinations.data(),nullptr,descriptorCount,sources.data(),nullptr,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  auto privateEntries=reinterpret_cast<uintptr_t>(draw.entries.data());
  memcpy(draw.table.data()+0x18,&privateEntries,8);memcpy(draw.table.data()+0x28,&destination.ptr,8);
  // Only CPU descriptors are reused per render worker. Native 19ebe20/19eb100
  // copy them synchronously into frame-owned GPU heaps before this call returns.
  // No shared game table, GPU-visible descriptor or upload buffer is mutated.
  static std::atomic<unsigned> reports{};
  if(reports.fetch_add(1,std::memory_order_relaxed)<12)
   logf("particle live globals eye=%u entries=%u privateOrigin=%u nativeOther=%u changedSincePrepare=%u descriptors=%u; current-pass resource bindings",eye,draw.count,origins,draw.count-origins,changed,descriptorCount);
  return true;
 }
 static uint32_t drawBatch(uintptr_t a1,uintptr_t a2,uintptr_t a3,uintptr_t a4,uintptr_t a5,uintptr_t setup,uintptr_t a7,uintptr_t a8,uintptr_t a9,uintptr_t a10,uintptr_t a11,uintptr_t a12,uintptr_t a13){
  auto* self=active.load(std::memory_order_acquire);
  alignas(16) std::array<unsigned char,0xd0> local{};
  DrawGlobals drawGlobals;DescriptorScratch* scratch{};
  uintptr_t selected=setup,globalTable{},viewTable{};
  Slot* matchedSlot{};
  const bool globalsPrepared=self&&self->globalsReady.load(std::memory_order_acquire);
  if(self&&
     readField(setup,globalTable)&&globalTable==reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))+gameRva(0x6452400,0x65fc380)&&readField(setup+0x18,viewTable)){
   for(unsigned i=0;i<self->count;++i)if(self->slots[i].table==viewTable){matchedSlot=&self->slots[i];break;}
   uint32_t materialHash{};
   if(matchedSlot&&matchedSlot->context==0xf19e22dc&&matchedSlot->pass==3){
    uintptr_t data{},geometry{};
    if(readField(a10+0x10,data)&&readField(data,geometry))readField(geometry+8,materialHash);
    // City chase: both glass impact sprites project without glass depth.
    if(globalsPrepared&&(materialHash==0x3663b5d3||materialHash==0xc7e4b095)){
     const auto scene=observeScene();
     if(scene.kind==NativeScene::GameplayCandidate&&!strcmp(scene.name,"CameraControlVehicle")&&
        !strcmp(observeNativePlayer(scene.manager,false).state,".?AVDrive@Player@@")){
      static std::array<std::atomic<unsigned>,2> reports{};
      if(reports[self->eye].fetch_add(1,std::memory_order_relaxed)<4)
       logf("driver windshield impact projection skipped eye=%u material=%08x",self->eye,materialHash);
      return uint32_t(a11); // Native batch return is its submitted record count.
     }
    }
   }
   if(globalsPrepared&&matchedSlot&&readMemory(setup,local.data(),local.size())&&self->mergeDrawGlobals(globalTable,drawGlobals,descriptorScratch())){
    scratch=&descriptorScratch();scratch->inUse=true;
    auto table=reinterpret_cast<uintptr_t>(drawGlobals.table.data()),entries=reinterpret_cast<uintptr_t>(drawGlobals.entries.data());
    memcpy(local.data(),&table,8);memcpy(local.data()+8,&entries,8);memcpy(local.data()+0x10,&drawGlobals.count,4);
    local[0xc8]|=1;selected=reinterpret_cast<uintptr_t>(local.data());
    static std::atomic<unsigned> reports{};if(reports.fetch_add(1)<8)logf("particle origin draw bound eye=%u viewTable=%p globalTable=%p resolution=%u",self->eye,(void*)viewTable,(void*)table,unsigned(static_cast<unsigned char>(a12)));
   }
   if(materialHash==0x72b2f651){
    static std::array<std::atomic<unsigned>,2> draws{},fallbacks{};
    const unsigned eye=self->eye;
    const bool fallback=selected==setup;
    const auto missed=fallback?fallbacks[eye].fetch_add(1,std::memory_order_relaxed)+1:fallbacks[eye].load(std::memory_order_relaxed);
    const auto total=draws[eye].fetch_add(1,std::memory_order_relaxed)+1;
    if(total==1||total%2048==0||(fallback&&missed<=3))
     logf("stone impact origin eye=%u draws=%u nativeFallbacks=%u prepared=%d private=%d",eye,total,missed,globalsPrepared,!fallback);
   }
  }
  static const bool audit=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_EFFECT_CAMERA_AUDIT",flag,2);return flag[0]==L'1';}();
  if(audit&&self){
   uintptr_t data{},geometry{};uint32_t hash{};
   if(readField(a10+0x10,data)&&readField(data,geometry)&&readField(geometry+8,hash)&&hash){
    auditInstances(*self,a10,hash);
    const uint64_t key=(uint64_t(hash)<<8)|(self->eye<<4)|(a12&3)|1ull<<6;
    static std::array<std::atomic<uint64_t>,256> seen{};
    bool report{};for(auto& entry:seen){uint64_t old=entry.load();if(old==key)break;if(!old&&entry.compare_exchange_strong(old,key)){report=true;break;}}
    if(report){
     unsigned checked{},different{},globalsChecked{},globalsDifferent{};
     if(matchedSlot)auditTable(viewTable,matchedSlot->bytes.data(),matchedSlot->bytes.size(),0,checked,different);
     if(selected!=setup)auditTable(reinterpret_cast<uintptr_t>(drawGlobals.table.data()),self->globals->provider.data(),self->globals->provider.size(),2,globalsChecked,globalsDifferent);
     logf("particle draw camera audit eye=%u material=%08x context=%08x pass=%u res=%u private=%d viewportFields=%u mismatches=%u originFields=%u originMismatches=%u viewTable=%p global=%p liveResourceTablesChanged=%u",
      self->eye,hash,matchedSlot?matchedSlot->context:0,matchedSlot?matchedSlot->pass:99,unsigned(a12&255),selected!=setup,checked,different,globalsChecked,globalsDifferent,(void*)viewTable,(void*)globalTable,drawGlobals.changedResourceTables);
    }
   }
  }
  // Both native callers (19126a8 / 1914196) use this 13-integer-argument ABI.
  // Argument6 is CBufferSetup. Copy it locally so concurrent unrelated draws
  // keep their bindings; native draw/descriptor creation consumes it synchronously.
  static const bool sampleEffects=lostLegacy()&&alphaFlag("THIEF_SHOT_PAIR_CAPTURE",false);
  if(sampleEffects&&matchedSlot&&(matchedSlot->context==0xf19e22dc||matchedSlot->context==0x17d9b6f6)){
   uintptr_t data{},geometry{};uint32_t material{};
   if(readField(a10+0x10,data)&&readField(data,geometry)&&readField(geometry+8,material)){
    const auto kind=legacySpriteKind(geometry,material);
    if(kind==WorldParticle::Blast||kind==WorldParticle::WaterImpact){
     uint64_t frame{};
     if(readField(self->params,frame)){
      (kind==WorldParticle::Blast?blastDrawFrames:waterImpactDrawFrames).observe(frame,self->eye);
      static std::atomic<unsigned> hits[2][2]{};
      if(hits[kind==WorldParticle::Blast][self->eye].fetch_add(1,std::memory_order_relaxed)<3)
       logf("TLL native %s batch frame=%llu eye=%u material=%08x context=%08x privateOrigin=%d",
        kind==WorldParticle::Blast?"blast":"water impact",frame,self->eye,material,matchedSlot->context,selected!=setup);
     }
    }
   }
  }
  const auto result=batchHook->unsafe_call<uint32_t>(a1,a2,a3,a4,a5,selected,a7,a8,a9,a10,a11,a12,a13);
  if(scratch)scratch->inUse=false;
  return result;
 }
 static void upload(safetyhook::Context& ctx){
  auto* self=active.load();uintptr_t params{};
  if(!self||!self->count||self->uploaded||!readField(ctx.r15+8,params)||params!=self->params||!nativeEyeSampleActive(params))return;
  auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  // The SAME BuildPerDraw (1574470) provider3 block passed by outer 157ac8f.
  // No particle simulation or build jobs. GPU completion between eyes remains
  // mandatory before reusing the native tables and upload allocator.
  reinterpret_cast<void(*)(void*,const void*)>(base+gameRva(0x1674ba0,0x17633b0))(nullptr,reinterpret_cast<void*>(ctx.rbp+gameRva(0x310,0x2e0)));
  if(batchHook&&batchHook->enabled()){
   const bool ready=self->buildGlobals(ctx.rbp+gameRva(0x68,0x60));self->globalsReady.store(ready,std::memory_order_release);
   static unsigned failures{};if(!ready&&failures++<4)logf("particle private globals unavailable eye=%u; original binding retained",self->eye);
  }
  self->uploaded=true;
  static unsigned reports{};if(reports++<6)logf("eye particle constants uploaded eye=%u tables=%u; native upload only, no simulation",self->eye,self->count);
 }
public:
 static void install(uintptr_t base){
  wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_LEGACY_PARTICLE_VIEWS",flag,2);if(flag[0]==L'1')return;
  const std::array<unsigned char,9> point=lostLegacy()?std::array<unsigned char,9>{0x90,0x48,0x8d,0x8d,0x70,0x2,0x0,0x0,0xe8}:std::array<unsigned char,9>{0x90,0x48,0x8d,0x8d,0xa0,0x02,0,0,0xe8};
  const std::array<unsigned char,11> entry{0x4c,0x8b,0xdc,0x41,0x54,0x48,0x81,0xec,0,0x01,0};
  std::array<unsigned char,9> ap{};std::array<unsigned char,11> ae{};
  if(!readMemory(base+gameRva(0x1576b8a,0x1662344),ap.data(),ap.size())||ap!=point||!readMemory(base+gameRva(0x1674ba0,0x17633b0),ae.data(),ae.size())||ae!=entry){logf("particle eye upload refused: native signatures");return;}
  auto* mid=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1576b8a,0x1662344)),upload));
  installed=bool(*mid);logf("particle eye upload installed=%d; viewport copies refreshed before native eye draw jobs",installed);
  const std::array<unsigned char,15> batchSignature{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x18,0x48,0x89,0x74,0x24,0x20};
  const std::array<unsigned char,15> uploadSignature{0x4c,0x89,0x4c,0x24,0x20,0x4c,0x89,0x44,0x24,0x18,0x48,0x89,0x54,0x24,0x10};
  std::array<unsigned char,15> b{},u{};
  bool batchEnabled{};
  if(installed&&readMemory(base+gameRva(0x1912140,0x1a0c0e0),b.data(),b.size())&&b==batchSignature&&readMemory(base+gameRva(0x15a1b40,0x168d3e0),u.data(),u.size())&&u==uploadSignature){
   batchHook=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+gameRva(0x1912140,0x1a0c0e0)),reinterpret_cast<void*>(&drawBatch),safetyhook::InlineHook::StartDisabled));
   batchEnabled=*batchHook&&bool(batchHook->enable());
  }
  logf("particle origin draw hook installed=%d; shared table readers, independent private lock, both native batch paths; concurrent original calls, process-lifetime trampoline",batchEnabled);
  const std::array<unsigned char,18> compositeSignature{0x40,0x53,0x56,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0x88,0x01,0,0};
  std::array<unsigned char,18> cs{};
  bool compositeEnabled{};
  if(installed&&readMemory(base+gameRva(0x1913db0,0x1a0dfe0),cs.data(),cs.size())&&cs==compositeSignature){
   compositeBoundsHook=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+gameRva(0x1913db0,0x1a0dfe0)),reinterpret_cast<void*>(&drawTranslucent),safetyhook::InlineHook::StartDisabled));
   compositeEnabled=*compositeBoundsHook&&bool(compositeBoundsHook->enable());
  }
  logf("particle eye composite bounds hook installed=%d; private full-eye bounds for world-space low-resolution particles; concurrent original calls, process-lifetime trampoline",compositeEnabled);
 }
 bool apply(uintptr_t frameParams,uintptr_t sceneView,uintptr_t oldConstants,uintptr_t newConstants,unsigned whichEye,uintptr_t eyeCamera,uintptr_t previousEyeCamera,uintptr_t preparedCamera,const void* preparedPreviousOrigin){
  if(!installed)return true;
  auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uintptr_t renderer{},gp{},contexts{},defaultWindow{};uint32_t contextsCount{};
  if(!readField(base+gameRva(0x6518ab0,0x66c41c8),renderer)||!renderer||!readField(renderer+0x18,gp)||
     !readField(gp+0x78,contexts)||!readField(gp+0x1c,contextsCount)||contextsCount>128||
     !readField(renderer+0x60,defaultWindow))return false;
  static auto* storage=new std::array<std::array<Slot,capacity>,2>;
  slots=(*storage)[whichEye].data();eye=whichEye;params=frameParams;count=0;uploaded=false;
  static auto* globalStorage=new std::array<Globals,2>;
  globals=&(*globalStorage)[whichEye];view=sceneView;globalsReady=false;
  if(!readMemory(preparedCamera+0x240,origin,sizeof(origin))||!readMemory(reinterpret_cast<uintptr_t>(preparedPreviousOrigin),previousOrigin,sizeof(previousOrigin)))return false;
  for(float v:origin)if(!std::isfinite(v))return false;
  for(float v:previousOrigin)if(!std::isfinite(v))return false;
  std::array<unsigned char,0x430> originalView{},eyeView{};
  if(!readMemory(oldConstants,originalView.data(),originalView.size())||!readMemory(newConstants,eyeView.data(),eyeView.size()))return false;
  // Particle instance buffers retain the simulation's center-relative basis.
  // Sprite shaders add our private global origin and use full VP; mesh
  // particles (shell-group physical VS) directly use AltWorldToScreen.
  // Both must project the SAME world point as eye-relative native meshes.
  NativeCameraBlock particleCamera,previousParticleCamera;uintptr_t parent{};
  if(!readMemory(eyeCamera,particleCamera.bytes.data(),particleCamera.bytes.size())||
     !readMemory(previousEyeCamera,previousParticleCamera.bytes.data(),previousParticleCamera.bytes.size())||
     !rebaseNativeCameraOrigin(particleCamera,origin)||!rebaseNativeCameraOrigin(previousParticleCamera,previousOrigin)||
     !readField(sceneView+0x20,parent))return false;
  particleCamera.bytes[0x3e3]=previousParticleCamera.bytes[0x3e3]=1;
  using BuildConstants=void(*)(void*,void*,void*,void*,void*,void*,bool);
  reinterpret_cast<BuildConstants>(base+gameRva(0x1878470,0x19702e0))(eyeView.data(),particleCamera.bytes.data(),previousParticleCamera.bytes.data()+0xc0,previousParticleCamera.bytes.data()+0x1c0,reinterpret_cast<void*>(parent),nullptr,false);
  if(!correctViewWorldReconstruction(eyeView,particleCamera.bytes))return false;
  alignas(64) std::array<unsigned char,0x430> resolvedView{};bool resolvedReady{};
  unsigned otherViews{},nonmatching{},activeTables{},resolvedTables{};
  for(unsigned i=0;i<contextsCount;++i){
   uintptr_t context=contexts+i*0x100,window{},view{},info{};uint32_t resolutions{},contextHash{},infoHash{};
   if(!readField(context+0x10,window))return false;
   if(!window)window=defaultWindow;
   if(!readField(window+0x18,view)||view!=sceneView){++otherViews;continue;}
   if(!readField(context+8,info)||!readField(info+0x93c,resolutions)||resolutions>3||
      !readField(context+4,contextHash)||!readField(info,infoHash)||contextHash!=infoHash)return false;
   // Native named context (not a fixed context index): 191b421 draws after-aa
   // using its OWN camera copy. It intentionally differs from the prepared
   // primary projection, so the old byte-equality gate silently excluded it.
   const bool afterAa=contextHash==0x17d9b6f6;
   for(unsigned pass=0;pass<11;++pass){
    uintptr_t group{};if(!readField(context+0x18+pass*8,group))return false;
    if(!group)continue;
    for(unsigned res=0;res<resolutions;++res){
     uintptr_t table{},source{},address=group+0x10+res*8;uint32_t entries{};
     if(!readField(group+0x28+res*8,table)||!table||!readField(table+0x10,entries))return false;
     if(!entries)continue;
     if(entries>1024||count==capacity||!readField(address,source))return false;
     ++activeTables;auto& slot=slots[count];
     if(!readMemory(source,slot.bytes.data(),slot.bytes.size()))return false;
     // Custom/reflection/HUD contexts retain the strict original-camera gate.
     // Only the identified after-aa world pass may use its separate projection.
     if(!afterAa&&(memcmp(slot.bytes.data()+0x80,originalView.data()+0x80,0xc0)||memcmp(slot.bytes.data(),originalView.data(),0x30))){++nonmatching;continue;}
     if(afterAa&&!resolvedReady){
      NativeCameraBlock camera=particleCamera,previous=previousParticleCamera;
      if(!removeNativeCameraJitter(camera)||!removeNativeCameraJitter(previous))return false;
      resolvedView=eyeView;
      reinterpret_cast<BuildConstants>(base+gameRva(0x1878470,0x19702e0))(resolvedView.data(),camera.bytes.data(),previous.bytes.data()+0xc0,previous.bytes.data()+0x1c0,reinterpret_cast<void*>(parent),nullptr,false);
      if(!correctViewWorldReconstruction(resolvedView,camera.bytes))return false;
      resolvedReady=true;
     }
     const auto& replacement=afterAa?resolvedView:eyeView;
     static const bool audit=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_COMBAT_AUDIT",flag,2);return flag[0]==L'1';}();
     static unsigned audited{};
     if(audit&&audited<12){
      uintptr_t job{};float jobNear{},contextNear{},eyeNear{},sourceDepth[2]{},targetDepth[2]{},jobOrigin[3]{};
      if(readField(group,job)&&readField(job+0x150,jobNear)&&readField(info+0x30+0x39c,contextNear)&&readField(eyeCamera+0x39c,eyeNear)){
       memcpy(sourceDepth,slot.bytes.data()+0x2f0,8);memcpy(targetDepth,replacement.data()+0x2f0,8);
       ++audited;
       logf("particle depth audit eye=%u context=%08x pass=%u res=%u jobNear=%.6f contextNear=%.6f eyeNear=%.6f sourceDepth=(%.9g %.9g) targetDepth=(%.9g %.9g)",eye,contextHash,pass,res,jobNear,contextNear,eyeNear,sourceDepth[0],sourceDepth[1],targetDepth[0],targetDepth[1]);
       if(readMemory(job,jobOrigin,sizeof(jobOrigin)))logf("particle prepared origin eye=%u context=%08x pass=%u res=%u job=(%.6f %.6f %.6f) center=(%.6f %.6f %.6f)",eye,contextHash,pass,res,jobOrigin[0],jobOrigin[1],jobOrigin[2],origin[0],origin[1],origin[2]);
      }
     }
     // Preserve resolution-specific dimensions/scales and ParticleResolution.
     memcpy(slot.bytes.data(),replacement.data(),0x2b0);
     memcpy(slot.bytes.data()+0x2f0,replacement.data()+0x2f0,0x130);
     slot.address=address;slot.original=source;slot.table=table;
     slot.context=contextHash;slot.pass=pass;slot.resolution=res;
     if(!replace(address,source,reinterpret_cast<uintptr_t>(slot.bytes.data())))return false;
     if(afterAa)++resolvedTables;
     ++count;
    }
   }
  }
  static unsigned reports{};
  if(reports++<6)logf("eye particle view binding eye=%u contexts=%u activeTables=%u refreshed=%u afterAa=%u otherViews=%u nonmatching=%u; per-resolution extents retained, after-aa unjittered",eye,contextsCount,activeTables,count,resolvedTables,otherViews,nonmatching);
  active.store(this);return true;
 }
 bool restore(bool drawRan=false){
  auto* expected=this;active.compare_exchange_strong(expected,nullptr);
  bool ok=!drawRan||!count||uploaded;
  while(count){auto& s=slots[--count];ok=replace(s.address,reinterpret_cast<uintptr_t>(s.bytes.data()),s.original)&&ok;}
  return ok;
 }
 ~ParticleEyeViews(){restore();}
};
}

#pragma once
#include "scene_state.hpp"
#include "native_color_capture.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>

namespace thief {
// CloudShadow PS uses ScreenViewXyParameters * depth before ViewWorld rows.
// The ordinary viewport's decal fix must not be applied a second time here.
// Replace only this worker's stack-local provider, before table compilation.
// The prepared per-eye blocks live through the native jobs and GPU retire,
// just like the existing main-eye constants; no shared viewport mutation.
class CloudShadowEyeViews {
 struct alignas(64) Table {
  std::array<unsigned char,0x30> bytes{};
  std::array<unsigned char,64*40> entries{};
  uintptr_t job{},original{};uint64_t frame{};uint32_t count{};
 };
 inline static std::array<Table,8>* tables[2]{};
 inline static std::atomic<CloudShadowEyeViews*> active{};
 inline static bool installed{};
 uintptr_t params{},source{},replacement{};
 unsigned eye{};
 std::atomic<unsigned> count{};
 bool bound{};
 static bool copyTable(uintptr_t source,Table& out){
  unsigned char kind{};if(!readField(source+0x20,kind)||!(kind==0||kind==1||kind==3||kind==4||kind==7))return false;
  // Same ownership rule as native 15a1b40: shared kinds0/1 are protected;
  // worker-owned kinds3/4/7 do not use a table lock. Never copy a live lock.
  volatile LONG64* held=nullptr;
  if(kind==0||kind==1){held=reinterpret_cast<volatile LONG64*>(source);if(InterlockedCompareExchange64(held,static_cast<LONG64>(1ull<<63),0)!=0)return false;}
  bool ok=readField(source,out.bytes);uintptr_t entries{};uint32_t descriptors{};
  if(ok){memcpy(&out.count,out.bytes.data()+0x10,4);memcpy(&descriptors,out.bytes.data()+0x14,4);memcpy(&entries,out.bytes.data()+0x18,8);
   ok=out.count&&out.count<=64&&descriptors>=out.count&&descriptors<=64&&readMemory(entries,out.entries.data(),out.count*40);}
  if(held)InterlockedExchange64(held,0);
  if(!ok)return false;
  memset(out.bytes.data(),0,8);const auto privateEntries=reinterpret_cast<uintptr_t>(out.entries.data());
  memcpy(out.bytes.data()+0x18,&privateEntries,8);out.bytes[0x21]=1;
  // A provider pointer change does not invalidate a native cached upload.
  // Compile a private table, including all of its CPU descriptor slots.
  for(unsigned i=0;i<out.count;++i)out.entries[i*40+0x24]|=1;
  return true;
 }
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
   if(readField(base+gameRva(0x62ba110,0x6465500)+i*8,pool)&&pool&&readField(pool,type)&&readField(type+8,bytes)&&readField(pool+0x20,memory)&&readField(pool+0x28,gpu)&&memory){
    if(gpu&&address>=gpu&&address-gpu<bytes)return memory+address-gpu;
    if(address>=memory&&address-memory<bytes)return address;
   }
  }return 0;
 }
 static void audit(const Table& t,uintptr_t reference,unsigned eye,uint64_t frame){
  unsigned checked{},mismatches{};
  for(unsigned i=0;i<t.count;++i){
   uintptr_t data{},layout{},fields{};uint32_t n{};
   memcpy(&data,t.entries.data()+i*40,8);memcpy(&layout,t.entries.data()+i*40+8,8);
   if(!readField(layout+0x14,n)||n>256||!readField(layout+0x18,fields))continue;
   const auto memory=mappedUpload(data);if(!memory)continue;
   for(unsigned j=0;j<n;++j){
    uintptr_t desc{};uint32_t provider{},offset{},bytes{},group{},word{};unsigned char kind{};
    if(!readField(fields+j*24+8,desc)||!desc||!readField(desc+8,provider)||provider!=0||!readField(desc+0xc,offset)||
       (offset!=0x2f0&&offset!=0x300&&offset!=0x310&&offset!=0x320)||!readField(desc+0x10,bytes)||!readField(desc+0x18,group)||group||
       !readField(fields+j*24+16,word)||!readField(fields+j*24+21,kind)||kind)continue;
    bytes=std::min(bytes,word&0x7fff);if(!bytes||bytes>64)continue;
    std::array<unsigned char,64> actual{},expected{};
    if(readMemory(memory+((word>>15)&0x7fff),actual.data(),bytes)&&readMemory(reference+offset,expected.data(),bytes)){++checked;mismatches+=memcmp(actual.data(),expected.data(),bytes)!=0;}
   }
  }
  logf("cloud shadow uploaded camera frame=%llu eye=%u fields=%u mismatches=%u table=%p entries=%u dirty=%u",frame,eye,checked,mismatches,t.bytes.data(),t.count,t.bytes[0x21]);
 }
 static void upload(safetyhook::Context& c){
  auto* self=active.load(std::memory_order_acquire);if(!self)return;
  uintptr_t jobParams{},provider{};NativeTemporalSample sample{};
  if(!readField(c.rbx+0xa8,jobParams)||jobParams!=self->params||
     !nativeEyeTemporalSample(jobParams,sample)||sample.eye!=self->eye)return;
  if(!readField(c.r8,provider)||provider!=self->source){
   static std::atomic<unsigned> reports{};
   if(++reports<=4)logf("cloud shadow viewport declined eye=%u provider=%p expected=%p",self->eye,(void*)provider,(void*)self->source);
   return;
  }
  const auto index=self->count.fetch_add(1);if(index>=tables[self->eye]->size())return;
  auto& table=(*tables[self->eye])[index];table.job=0;
  if(!copyTable(c.rcx,table)){static std::atomic<unsigned> refused{};if(++refused<=4)logf("cloud shadow private table declined source=%p",(void*)c.rcx);return;}
  table.job=c.rbx;table.original=c.rcx;table.frame=sample.frame;
  memcpy(reinterpret_cast<void*>(c.r8),&self->replacement,sizeof(self->replacement));
  c.rcx=reinterpret_cast<uintptr_t>(table.bytes.data());
  static std::array<std::atomic<unsigned>,2> reports{};
  const auto n=++reports[self->eye];
  if(n<=3||n%7200==0)logf("cloud shadow screen-ray viewport frame=%llu eye=%u source=%p private=%p count=%u; optical center applied once, native cloud shadow retained",
   sample.frame,self->eye,(void*)provider,(void*)self->replacement,n);
 }
 static void draw(safetyhook::Context& c){
  auto* self=active.load(std::memory_order_acquire);if(!self)return;
  NativeTemporalSample sample{};uintptr_t original{};
  if(c.r8!=self->params||!nativeEyeTemporalSample(c.r8,sample)||sample.eye!=self->eye||!readField(c.rsp+0x30,original))return;
  for(unsigned i=0;i<std::min(self->count.load(),unsigned(tables[self->eye]->size()));++i){
   auto& table=(*tables[self->eye])[i];
   if(table.job!=c.rbx||table.original!=original||table.frame!=sample.frame||table.bytes[0x21])continue;
   const auto replacement=reinterpret_cast<uintptr_t>(table.bytes.data());
   memcpy(reinterpret_cast<void*>(c.rsp+0x30),&replacement,8);
   static std::array<std::atomic<unsigned>,2> reports{};
   if(++reports[self->eye]<=3)audit(table,self->replacement,self->eye,sample.frame);
   return;
  }
 }
public:
 bool apply(uintptr_t p,uintptr_t from,uintptr_t to,unsigned e){
  if(!installed)return true;
  if(e>=2||!p||!from||!to||from==to)return false;
  if(!tables[e])tables[e]=new std::array<Table,8>;
  params=p;source=from;replacement=to;eye=e;
  count=0;
  CloudShadowEyeViews* empty=nullptr;
  bound=active.compare_exchange_strong(empty,this,std::memory_order_release);return bound;
 }
 bool restore(){
  if(!bound)return true;
  auto* expected=this;const bool ok=active.compare_exchange_strong(expected,nullptr,std::memory_order_acq_rel);
  bound=false;return ok;
 }
 ~CloudShadowEyeViews(){restore();}
 static void install(uintptr_t base){
  const auto expected=lostLegacy()?std::array<unsigned char,5>{0xe8,0xc5,0x9d,0x3,0x0}:std::array<unsigned char,5>{0xe8,0x5a,0x96,0x03,0};
  const auto drawExpected=lostLegacy()?std::array<unsigned char,5>{0xe8,0x0,0x93,0x38,0x0}:std::array<unsigned char,5>{0xe8,0x55,0x90,0x37,0};
  std::array<unsigned char,5> actual{},drawActual{};
  if(!readField(base+gameRva(0x15684e1,0x1653616),actual)||actual!=expected||!readField(base+gameRva(0x1568506,0x165363b),drawActual)||drawActual!=drawExpected){logf("cloud shadow viewport hook refused: worker call signature");return;}
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x15684e1,0x1653616)),upload));
  auto* drawHook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+gameRva(0x1568506,0x165363b)),draw));
  installed=bool(*hook)&&bool(*drawHook);if(!installed){hook->reset();drawHook->reset();}
  logf("cloud shadow viewport hook installed=%d; private uploaded table and screen-ray reconstruction, no shadow removal",installed);
 }
};
}

#pragma once
#include "engine_probe.hpp"
#include <vector>
#include <set>
#include <algorithm>

// One bounded, read-only comparison. Reuses the native GPU-heap address map
// already verified by tools/inspect-constant-table.py. It does NOT establish
// lifetime safety for descriptors, vertices or every native allocation.
class UploadLifetimeAudit {
 struct Copy {uintptr_t table{},gpu{},cpu{};std::vector<unsigned char> bytes;};
 struct Heap {uintptr_t cpu{},gpu{};uint32_t size{};};
 std::vector<Copy> copies;bool captured{};uint64_t frame{};unsigned unresolved{};
public:
 void capture(uint64_t currentFrame){
  if(captured)return;captured=true;frame=currentFrame;
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  std::vector<Heap> heaps;uint32_t n{};
  if(!thief::readField(base+0x62bb110,n)||n>512)return;
  for(unsigned i=0;i<n;++i){uintptr_t heap{},type{};Heap h;
   if(thief::readField(base+0x62ba110+i*8,heap)&&heap&&thief::readField(heap,type)&&thief::readField(type+8,h.size)&&
      thief::readField(heap+0x20,h.cpu)&&thief::readField(heap+0x28,h.gpu)&&h.size&&h.cpu&&h.gpu)heaps.push_back(h);
  }
  uintptr_t tableList{};uint32_t count{};
  if(!thief::readField(base+0x6452468,count)||count>256||!thief::readField(base+0x6452460,tableList))return;
  std::vector<uintptr_t> tables{base+0x6452400,base+0x6452430};
  for(unsigned i=0;i<count;++i){uintptr_t table{};if(thief::readField(tableList+i*8,table)&&table)tables.push_back(table);}
  std::set<uintptr_t> seen;size_t bytes{};
  for(auto table:tables){uintptr_t entries{};uint32_t num{};
   if(!thief::readField(table+0x10,num)||num>1024||!thief::readField(table+0x18,entries))continue;
   for(unsigned i=0;i<num&&copies.size()<512&&bytes<2*1024*1024;++i){Copy c;c.table=table;uintptr_t layout{};uint32_t size{};
    if(!thief::readField(entries+i*40,c.gpu)||!c.gpu||!seen.insert(c.gpu).second||!thief::readField(entries+i*40+8,layout)||!thief::readField(layout+0xc,size)||!size||size>65536)continue;
    for(auto& heap:heaps)if(c.gpu>=heap.gpu&&c.gpu-heap.gpu+size<=heap.size){c.cpu=heap.cpu+c.gpu-heap.gpu;break;}
    if(!c.cpu){++unresolved;continue;}c.bytes.resize(size);
    if(thief::readMemory(c.cpu,c.bytes.data(),size)){bytes+=size;copies.push_back(std::move(c));}
   }
  }
  logf("upload lifetime audit left frame=%llu captured=%zu bytes=%zu unresolved=%u; native constant tables only",frame,copies.size(),bytes,unresolved);
 }
 void compare(uint64_t currentFrame){
  if(!captured||frame!=currentFrame||copies.empty())return;
  unsigned changed{},unreadable{};size_t changedBytes{};
  for(auto& c:copies){std::vector<unsigned char> now(c.bytes.size());if(!thief::readMemory(c.cpu,now.data(),now.size())){++unreadable;continue;}
   size_t n{};for(size_t i=0;i<now.size();++i)n+=now[i]!=c.bytes[i];
   if(n){++changed;changedBytes+=n;if(changed<=8)logf("upload lifetime overwritten frame=%llu tableRva=%llx gpu=%p cpu=%p bytes=%zu changed=%zu",frame,c.table-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),(void*)c.gpu,(void*)c.cpu,c.bytes.size(),n);}
  }
  logf("upload lifetime audit after right frame=%llu captured=%zu overwritten=%u changedBytes=%zu unreadable=%u; CPU comparison with existing GPU waits, descriptors/vertices NOT covered",frame,copies.size(),changed,changedBytes,unreadable);
  copies.clear();
 }
};

#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace thief {
// The native registration and draw loops use an inline array of ten meshes.
// TLL extended the context before this array. An unrelated U4-slot value
// can resemble a very large count even in an entirely dry scene.
template<class Read>
inline bool readWaterMeshList(uintptr_t context,bool legacy,uintptr_t (&meshes)[10],uint32_t& count,Read read){
 const uintptr_t sizeField=context+(legacy?0xf90:0xf30);
 if(!read(sizeField,count)||count>10)return false;
 for(uint32_t i=0;i<count;++i)
  if(!read(sizeField+8+i*sizeof(uintptr_t),meshes[i]))return false;
 return true;
}
// Both callers of SharedPoolResources::AllocateBlocksForQuadtree receive
// a byte-sized bool. The failure path writes only the first two output views.
inline bool discardFailedWaterAllocation(unsigned char* mesh,uint8_t allocated){
 if(allocated)return false;
 std::memset(mesh+0x16e4,0,sizeof(uint32_t)); // Empty mesh for subsequent compute passes.
 std::memset(mesh+0x17a0,0,3*0x20);           // Empty drawable, including the stale third view.
 return true;
}
// Never invoke COM on suspect native data. Check the two pointer indirections
// separately: the first entry of a real interface table is executable code.
inline bool plausibleWaterBuffer(uintptr_t object){
 if(!object)return true; // A null UAV is a supported descriptor.
 auto readWord=[](uintptr_t at,uintptr_t& value){
  SIZE_T n{};
  return at && !(at%alignof(uintptr_t)) &&
   ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n) && n==sizeof(value);
 };
 uintptr_t table{},method{};
 if(!readWord(object,table)||!table)return false;
 static std::atomic<uintptr_t> lastTable{};
 if(table==lastTable.load(std::memory_order_relaxed))return true;
 if(!readWord(table,method))return false;
 MEMORY_BASIC_INFORMATION info{};
 if(!VirtualQuery(reinterpret_cast<void*>(method),&info,sizeof(info))||info.State!=MEM_COMMIT||(info.Protect&PAGE_GUARD))return false;
 const DWORD prot=info.Protect&0xff;
 if(prot!=PAGE_EXECUTE && prot!=PAGE_EXECUTE_READ && prot!=PAGE_EXECUTE_READWRITE && prot!=PAGE_EXECUTE_WRITECOPY)return false;
 lastTable.store(table,std::memory_order_relaxed);
 return true;
}
}

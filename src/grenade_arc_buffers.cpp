#include "grenade_arc_buffers.hpp"
#include "transport.hpp"
#include "game_binary.hpp"
#include <safetyhook.hpp>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>

bool finishDeferredNativeEyeGpu();

namespace thief::GrenadeArcBuffers {
namespace {
// Dedicated native GrenadeArcVertexBuffer{Pos,Uv0,Color}. Each is sized for
// exactly 196 vertices, prepared once before MainDrawCore. RenderGrenadeArc
// allocates another 196 on every invocation and never checks for exhaustion.
struct Buffer {
 uint8_t atomicCursor;uint8_t padding[7];
 uint64_t used,atomicUsed,reserved,capacity,stride;
 uintptr_t name,data,handle,reservedHandle;
};
static_assert(sizeof(Buffer)==0x50 && offsetof(Buffer,data)==0x38);
static_assert(offsetof(Buffer,capacity)==0x20 && offsetof(Buffer,atomicUsed)==0x10);
using Buffers=std::array<Buffer,3>;
constexpr uintptr_t buffersRva=0x3d76c00,drawRva=0x147e150;
constexpr std::array<unsigned char,12> drawEntry{0x40,0x53,0x57,0x41,0x55,0x48,0x81,0xec,0x40,0x0c,0x00,0x00};
struct BufferReference {uintptr_t rva;std::array<unsigned char,7> bytes;};
constexpr BufferReference bufferReferences[]{
 {0x147e860,{0x48,0x3b,0x15,0xb9,0x83,0x8f,0x02}},
 {0x147e930,{0x48,0x3b,0x15,0x39,0x83,0x8f,0x02}},
 {0x147ea00,{0x48,0x3b,0x15,0xb9,0x82,0x8f,0x02}}
};
Buffers* buffers{};
safetyhook::InlineHook* drawHook{};
std::atomic<unsigned> skipped{},replayed{};

bool valid(const Buffers& b){
 constexpr uint64_t strides[]{12,4,8};
 for(unsigned i=0;i<b.size();++i){const auto& v=b[i];
  if(v.atomicCursor>1||v.stride!=strides[i]||v.capacity!=196*strides[i]||
     !v.data||!v.handle||v.used>v.capacity||v.atomicUsed>v.capacity)return false;
 }
 return true;
}
bool empty(const Buffers& b){
 for(const auto& v:b)if(v.used||v.atomicUsed)return false;
 return true;
}
void draw(uintptr_t context,unsigned screen,uintptr_t viewport){
 const auto state=*buffers;
 // An offset other than zero also violates the native draw's index-buffer
 // contract. On invalid/missing storage omit only this visual helper, never
 // grenade input, simulation, trajectory computation or damage.
 if(screen!=0||!valid(state)||!empty(state)){
  const auto n=++skipped;
  if(n<=3||n%1800==0)logf("grenade arc draw guarded count=%u screen=%u used=(%llu,%llu,%llu) capacity=(%llu,%llu,%llu); visual only",n,screen,state[0].used,state[1].used,state[2].used,state[0].capacity,state[1].capacity,state[2].capacity);
  return;
 }
 drawHook->call<void>(context,screen,viewport);
}
}

bool prepareReplay(){
 if(!drawHook||!buffers)return false;
 const auto before=*buffers;
 // No active arc: no fence wait or mutation. Uninitialized/invalid buffers
 // are rejected by the draw guard; do not invent native resource state.
 if(!valid(before)||empty(before))return true;
 // The first eye may still read these exact mapped vertex bytes. Resetting
 // cursors alone before retirement would replace its arc with the other eye's.
 if(!finishDeferredNativeEyeGpu())return false;
 if(std::memcmp(&before,buffers,sizeof(before))!=0){
  logf("grenade arc replay refused: native buffers changed across GPU retirement");return false;
 }
 for(auto& v:*buffers){
  InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&v.atomicUsed),0);
  v.used=0;
 }
 const auto n=++replayed;
 if(n<=3||n%1800==0)logf("grenade arc stereo buffers recycled after first-eye GPU retirement count=%u; all three vertex streams available to second eye",n);
 return true;
}

bool install(uintptr_t base){
 if(drawHook)return true;
 std::array<unsigned char,drawEntry.size()> actual{};SIZE_T read{};
 if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(base+gameRva(drawRva,0x154c9d0)),actual.data(),actual.size(),&read)||read!=actual.size()||actual!=drawEntry)return false;
 // Verify each RIP-relative capacity reference too, not just a generic
 // function prologue, before trusting these native global buffer addresses.
 constexpr BufferReference legacyReferences[]{
  {0x154d0e0,{0x48,0x3b,0x15,0x09,0x37,0x9d,0x02}},
  {0x154d1b0,{0x48,0x3b,0x15,0x89,0x36,0x9d,0x02}},
  {0x154d280,{0x48,0x3b,0x15,0x09,0x36,0x9d,0x02}}
 };
 const auto& references=lostLegacy()?legacyReferences:bufferReferences;
 for(const auto& site:references){std::array<unsigned char,7> bytes{};
  if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(base+site.rva),bytes.data(),bytes.size(),&read)||read!=bytes.size()||bytes!=site.bytes)return false;
 }
 auto* candidate=new safetyhook::InlineHook(safetyhook::create_inline(reinterpret_cast<void*>(base+gameRva(drawRva,0x154c9d0)),reinterpret_cast<void*>(&draw),safetyhook::InlineHook::StartDisabled));
 if(!*candidate){delete candidate;return false;}
 buffers=reinterpret_cast<Buffers*>(base+gameRva(buffersRva,0x3f207d0));drawHook=candidate;
 if(!candidate->enable().has_value()){drawHook=nullptr;buffers=nullptr;delete candidate;return false;}
 return true;
}
}

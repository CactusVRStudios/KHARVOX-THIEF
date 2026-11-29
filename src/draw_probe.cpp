#include "draw_probe.hpp"
#include "native_color_capture.hpp"
#include "recording_lifetime_audit.hpp"
#include "game_hud.hpp"
#include "shadow_draw_audit.hpp"
#include <atomic>
#include <mutex>
#include <wrl/client.h>
#include <intrin.h>
namespace {
struct Table {void** vtable{};void* original[9]{};};
Table tables[8];std::atomic<unsigned> tableCount{};
std::atomic<void*> excluded[8]{};
std::mutex mutex;
std::atomic<bool> measuring{};std::atomic<uint64_t> counters[5]{};
constexpr int slots[]{12,13,14,27,59,26,10,46,25}; // Windows SDK ID3D12GraphicsCommandListVtbl.
struct AllocTable{void** vtable{};void* reset{};};
AllocTable allocTables[16];std::atomic<unsigned> allocTableCount{};std::mutex allocMutex;
AllocTable* findAllocator(ID3D12CommandAllocator* object){auto table=*reinterpret_cast<void***>(object);for(unsigned i=0;i<allocTableCount.load(std::memory_order_acquire);++i)if(allocTables[i].vtable==table)return &allocTables[i];return nullptr;}
bool nativeCaller(void* caller){static auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));return reinterpret_cast<uintptr_t>(caller)-base<0x8000000;}
HRESULT STDMETHODCALLTYPE resetAllocator(ID3D12CommandAllocator* object){auto hr=reinterpret_cast<decltype(&resetAllocator)>(findAllocator(object)->reset)(object);if(nativeCaller(_ReturnAddress()))RecordingLifetimeAudit::instance().allocatorReset(object,hr);return hr;}
void attachAllocator(ID3D12CommandAllocator* object){
 if(!object||findAllocator(object))return;std::lock_guard lock(allocMutex);if(findAllocator(object))return;
 auto n=allocTableCount.load();if(n==16)return;auto& t=allocTables[n];t.vtable=*reinterpret_cast<void***>(object);t.reset=t.vtable[8];
 DWORD old{},ignored{};auto cell=&t.vtable[8];if(!VirtualProtect(cell,sizeof(void*),PAGE_READWRITE,&old))return;
 allocTableCount.store(n+1,std::memory_order_release);InterlockedExchangePointer(cell,reinterpret_cast<void*>(&resetAllocator));VirtualProtect(cell,sizeof(void*),old,&ignored);
 logf("D3D12 recording lifetime observer allocatorTable=%p",t.vtable);
}
Table* find(void* object){auto table=*reinterpret_cast<void***>(object);for(unsigned i=0;i<tableCount.load(std::memory_order_acquire);++i)if(tables[i].vtable==table)return &tables[i];return nullptr;}
void count(void* object,unsigned index){if(!measuring.load(std::memory_order_relaxed))return;for(auto& p:excluded)if(p.load(std::memory_order_relaxed)==object)return;++counters[index];}
void STDMETHODCALLTYPE draw(ID3D12GraphicsCommandList* s,UINT a,UINT b,UINT c,UINT d){count(s,0);thief::ShadowDrawAudit::draw(s,a,b);const bool hud=thief::beginHudDraw(s);reinterpret_cast<decltype(&draw)>(find(s)->original[0])(s,a,b,c,d);if(hud)thief::endHudDraw(s);}
void STDMETHODCALLTYPE indexed(ID3D12GraphicsCommandList* s,UINT a,UINT b,UINT c,INT d,UINT e){count(s,1);thief::ShadowDrawAudit::draw(s,a,b);const bool hud=thief::beginHudDraw(s);reinterpret_cast<decltype(&indexed)>(find(s)->original[1])(s,a,b,c,d,e);if(hud)thief::endHudDraw(s);}
void STDMETHODCALLTYPE pipeline(ID3D12GraphicsCommandList* s,ID3D12PipelineState* p){thief::ShadowDrawAudit::pipeline(s,p);reinterpret_cast<decltype(&pipeline)>(find(s)->original[8])(s,p);}
void STDMETHODCALLTYPE renderTargets(ID3D12GraphicsCommandList* s,UINT n,const D3D12_CPU_DESCRIPTOR_HANDLE* rt,BOOL contiguous,const D3D12_CPU_DESCRIPTOR_HANDLE* depth){thief::hudRenderTargets(s,n,rt,contiguous,depth);reinterpret_cast<decltype(&renderTargets)>(find(s)->original[7])(s,n,rt,contiguous,depth);}
void STDMETHODCALLTYPE dispatch(ID3D12GraphicsCommandList* s,UINT a,UINT b,UINT c){count(s,2);observeNativeColorDispatch(s,a,b,c);reinterpret_cast<decltype(&dispatch)>(find(s)->original[2])(s,a,b,c);}
void STDMETHODCALLTYPE bundle(ID3D12GraphicsCommandList* s,ID3D12GraphicsCommandList* b){count(s,3);reinterpret_cast<decltype(&bundle)>(find(s)->original[3])(s,b);}
void STDMETHODCALLTYPE indirect(ID3D12GraphicsCommandList* s,ID3D12CommandSignature* sig,UINT n,ID3D12Resource* args,UINT64 offset,ID3D12Resource* number,UINT64 numberOffset){count(s,4);reinterpret_cast<decltype(&indirect)>(find(s)->original[4])(s,sig,n,args,offset,number,numberOffset);}
void STDMETHODCALLTYPE barriers(ID3D12GraphicsCommandList* s,UINT n,const D3D12_RESOURCE_BARRIER* b){reinterpret_cast<decltype(&barriers)>(find(s)->original[5])(s,n,b);observeNativeColorBarriers(s,n,b);}
HRESULT STDMETHODCALLTYPE resetList(ID3D12GraphicsCommandList* s,ID3D12CommandAllocator* a,ID3D12PipelineState* p){auto hr=reinterpret_cast<decltype(&resetList)>(find(s)->original[6])(s,a,p);if(nativeCaller(_ReturnAddress())&&RecordingLifetimeAudit::instance().active()){attachAllocator(a);RecordingLifetimeAudit::instance().listReset(a,hr);}return hr;}
void attach(ID3D12GraphicsCommandList* list){
 static bool enabled=[] {wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_CAMERA_PROBE",flag,2);return flag[0]==L'1';}();
 if(!enabled)return;
 if(find(list))return;
 std::lock_guard lock(mutex);if(find(list))return;
 unsigned n=tableCount.load();if(n==8)return;
 auto& t=tables[n];t.vtable=*reinterpret_cast<void***>(list);
 for(unsigned i=0;i<9;++i)t.original[i]=t.vtable[slots[i]];
 tableCount.store(n+1,std::memory_order_release); // Publish originals BEFORE patching.
 void* hooks[]{reinterpret_cast<void*>(&draw),reinterpret_cast<void*>(&indexed),reinterpret_cast<void*>(&dispatch),reinterpret_cast<void*>(&bundle),reinterpret_cast<void*>(&indirect),reinterpret_cast<void*>(&barriers),reinterpret_cast<void*>(&resetList),reinterpret_cast<void*>(&renderTargets),reinterpret_cast<void*>(&pipeline)};
 unsigned patched{};
 wchar_t stereo[2]{},diagnostic[2]{};GetEnvironmentVariableW(L"THIEF_STEREO",stereo,2);GetEnvironmentVariableW(L"THIEF_DIAGNOSTICS",diagnostic,2);
 const bool countersNeeded=stereo[0]!=L'1';
 wchar_t shadowAudit[2]{};GetEnvironmentVariableW(L"THIEF_LIGHT_PASS_AUDIT",shadowAudit,2);
 for(unsigned i=0;i<9;++i){
  // First command-list attachment precedes the native renderer hooks.
  if(i==8&&shadowAudit[0]!=L'1')continue;
  if(i==6&&!RecordingLifetimeAudit::requested())continue;
  // Production uses resource barriers for spatial capture and scoped draws /
  // target bindings for the native HUD. Outside Iggy the draw hook returns
  // immediately. Dispatch remains a diagnostic-only producer probe.
  if(i>=2&&i<5&&!countersNeeded&&!(i==2&&diagnostic[0]==L'1'))continue;
  auto cell=&t.vtable[slots[i]];DWORD old{},ignored{};if(!VirtualProtect(cell,sizeof(void*),PAGE_READWRITE,&old))continue;InterlockedExchangePointer(cell,hooks[i]);VirtualProtect(cell,sizeof(void*),old,&ignored);++patched;
 }
 logf("D3D12 observer table=%p patched=%u/9 counters=%d diagnostics=%d allocatorAudit=%d; production spatial state has no global barrier lock",t.vtable,patched,countersNeeded,diagnostic[0]==L'1',RecordingLifetimeAudit::requested());
}
}
void observeDrawLists(UINT n,ID3D12CommandList* const* lists){
 for(UINT i=0;i<n;++i){if(find(lists[i]))continue;Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> graphics;if(SUCCEEDED(lists[i]->QueryInterface(IID_PPV_ARGS(&graphics))))attach(graphics.Get());}
}
void excludeDrawList(ID3D12GraphicsCommandList* list){
 for(auto& p:excluded){void* expected=nullptr;if(p.load()==list||p.compare_exchange_strong(expected,list)){attach(list);return;}}
}
void beginDrawMeasurement(){for(auto& c:counters)c=0;measuring=true;}
DrawCounts endDrawMeasurement(){measuring=false;DrawCounts result;for(unsigned i=0;i<5;++i)result.calls[i]=counters[i].load();return result;}

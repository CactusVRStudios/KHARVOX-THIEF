#include "internal_graphics.hpp"
#include "game_hud.hpp"
#include "hud_display_filter.hpp"
#include "struggle_prompt.hpp"
#include "controller_prompts.hpp"
#include "alpha_settings.hpp"
#include "scene_state.hpp"
#include "renderer_path_probe.hpp"
#include "laser_sight.hpp"
#include <safetyhook.hpp>
#include <mutex>
#include <unordered_map>
#include <array>
namespace thief {namespace {
using CreateRtv=void(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_RENDER_TARGET_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using IggyDraw=uintptr_t(*)(uintptr_t,uintptr_t,uintptr_t,uintptr_t);
CreateRtv originalRtv{};IggyDraw originalIggy{};
struct Target {ID3D12Resource* resource{};D3D12_RENDER_TARGET_VIEW_DESC view{};};
struct Bound {ID3D12GraphicsCommandList* list{};UINT count{};D3D12_CPU_DESCRIPTOR_HANDLE target{},depth{};};
struct Entry {std::shared_ptr<GameHudImage> image;ID3D12GraphicsCommandList* list{};uint64_t frame{};bool submitted{},cleared{};unsigned draws{};};
struct State {
 std::mutex mutex;std::unordered_map<SIZE_T,Target> targets;
 Microsoft::WRL::ComPtr<ID3D12Device> device;Microsoft::WRL::ComPtr<ID3D12Fence> fence;
 std::array<Entry,8> pool;uint64_t fenceValue{},serial{};
};
State& state(){static auto* s=new State;return *s;}
thread_local std::array<Bound,16> bindings{};
thread_local bool internal{};
struct Scope {uint64_t frame{};bool active{},cinema{},mainMenu{};std::shared_ptr<GameHudImage> image;Bound restore{};};
thread_local Scope* current{};
void installAimHudFilters(uintptr_t base){
 const auto& gates=lostLegacy()?legacyHudDisplayGates:hudDisplayGates;
 for(const auto& g:gates){
  if(!g.enabled(cinemaGame()))continue;
  unsigned char bytes[16]{};if(!readMemory(base+g.before,bytes,g.length)||memcmp(bytes,g.bytes,g.length)){logf("HUD %s display gate signature mismatch",g.name);continue;}
  auto* hook=new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base+g.branch),suppressAimHud));logf("HUD %s display filter installed=%d",g.name,bool(*hook));
 }
}
D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};return b;}
void STDMETHODCALLTYPE createRtv(ID3D12Device* d,ID3D12Resource* r,const D3D12_RENDER_TARGET_VIEW_DESC* v,D3D12_CPU_DESCRIPTOR_HANDLE h){
 originalRtv(d,r,v,h);if(internal||internalGraphicsWork())return;
 auto& s=state();std::lock_guard lock(s.mutex);if(!r){s.targets.erase(h.ptr);return;}
 Target t{r};if(v)t.view=*v;else{t.view.Format=r->GetDesc().Format;t.view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;}s.targets[h.ptr]=t;
}
uintptr_t drawIggy(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d){
 Scope scope;
 // Iggy draws once after the world, including film subtitles. Stereo cinema
 // places these and the animated title menu's UI on a fixed screen, outside
 // FG. Other menus/titles stay native. Gameplay HUD preference doesn't hide UI.
 const auto scene=observeScene();scope.cinema=stereoCinemaScene(scene);scope.mainMenu=scene.mainMenu;
 static const bool gameplayHud=alphaFlag("THIEF_HUD",true);
 if(nativeStereoPresentationRequested()&&stereoScene(scene)&&(scope.cinema||gameplayHud)){
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  auto params=reinterpret_cast<uintptr_t(*)()>(base+gameRva(0x1520fc0,0x160c120))();
  scope.active=readField(params,scope.frame)&&scope.frame;
 }
 auto* previous=current;current=&scope;const auto result=originalIggy(a,b,c,d);current=previous;return result;
}
}
void hudRenderTargets(ID3D12GraphicsCommandList* list,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* rt,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE* depth){
 if(internal)return;Bound value{list,count,count&&rt?rt[0]:D3D12_CPU_DESCRIPTOR_HANDLE{},depth?*depth:D3D12_CPU_DESCRIPTOR_HANDLE{}};
 for(auto& b:bindings)if(b.list==list||!b.list){b=value;return;}
 bindings[reinterpret_cast<uintptr_t>(list)%bindings.size()]=value;
}
bool beginHudDraw(ID3D12GraphicsCommandList* list){
 if(!current||!current->active||internal)return false;
 Bound bound{};for(const auto& b:bindings)if(b.list==list){bound=b;break;}
 if(bound.count!=1)return false;
 auto& s=state();std::lock_guard lock(s.mutex);auto found=s.targets.find(bound.target.ptr);if(found==s.targets.end())return false;
 const auto& target=found->second;const auto desc=target.resource->GetDesc();
 // Verified final SDR target. Intermediate Flash surfaces keep their bindings.
 // Preserve native viewport, scissor and stencil.
 if(target.view.ViewDimension!=D3D12_RTV_DIMENSION_TEXTURE2D||desc.Format!=DXGI_FORMAT_R10G10B10A2_UNORM||desc.Width<512||desc.Height<512||desc.SampleDesc.Count!=1)return false;
 Entry* selected=nullptr;
 for(auto& e:s.pool)if(e.image&&e.frame==current->frame&&!e.submitted){if(e.list!=list)return false;selected=&e;break;}
 if(!selected){
  for(auto& e:s.pool)if(!e.image||(e.submitted&&e.image.use_count()==1&&e.image->fence->GetCompletedValue()>=e.image->ready)){selected=&e;break;}
  if(!selected)return false;auto& e=*selected;
  if(!e.image||e.image->width!=desc.Width||e.image->height!=desc.Height){
   auto image=std::make_shared<GameHudImage>();image->width=UINT(desc.Width);image->height=desc.Height;image->fence=s.fence;
   D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
   auto hd=desc;hd.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;hd.MipLevels=hd.DepthOrArraySize=1;
   D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;
   D3D12_DESCRIPTOR_HEAP_DESC rh{};rh.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;rh.NumDescriptors=1;
   if(FAILED(s.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&hd,D3D12_RESOURCE_STATE_COMMON,&clear,IID_PPV_ARGS(&image->color)))||FAILED(s.device->CreateDescriptorHeap(&rh,IID_PPV_ARGS(&image->rtvHeap))))return false;
   D3D12_RENDER_TARGET_VIEW_DESC view=target.view;view.Texture2D.MipSlice=0;view.Texture2D.PlaneSlice=0;
   originalRtv(s.device.Get(),image->color.Get(),&view,image->rtvHeap->GetCPUDescriptorHandleForHeapStart());e.image=std::move(image);
   logf("HUD transparent target allocated %ux%u format=%u; original Iggy geometry",e.image->width,e.image->height,desc.Format);
  }
  e.list=list;e.frame=current->frame;e.submitted=e.cleared=false;e.draws=0;e.image->serial=++s.serial;e.image->ready=0;e.image->cinema=current->cinema;e.image->mainMenu=current->mainMenu;
 }
 auto& e=*selected;current->image=e.image;current->restore=bound;
 internal=true;auto barrier=transition(e.image->color.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);list->ResourceBarrier(1,&barrier);
 const auto handle=e.image->rtvHeap->GetCPUDescriptorHandleForHeapStart();
 if(!e.cleared){float transparent[4]{};list->ClearRenderTargetView(handle,transparent,0,nullptr);e.cleared=true;}
 list->OMSetRenderTargets(1,&handle,FALSE,bound.depth.ptr?&bound.depth:nullptr);internal=false;++e.draws;return true;
}
void endHudDraw(ID3D12GraphicsCommandList* list){
 if(!current||!current->image)return;internal=true;
 const auto b=current->restore;list->OMSetRenderTargets(1,&b.target,FALSE,b.depth.ptr?&b.depth:nullptr);
 auto barrier=transition(current->image->color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COMMON);list->ResourceBarrier(1,&barrier);
 internal=false;current->image.reset();
}
void hudListsSubmitted(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists){
 auto& s=state();std::lock_guard lock(s.mutex);if(!s.fence)return;
 for(auto& e:s.pool){if(!e.image||e.submitted||!e.draws)continue;bool present=false;for(UINT i=0;i<count;++i)present|=lists[i]==e.list;if(!present)continue;
  const auto value=++s.fenceValue;if(FAILED(queue->Signal(s.fence.Get(),value)))continue;
  e.submitted=true;e.image->ready=value;e.image->capturedAt=GetTickCount64();
  if(e.image->serial<=6||e.image->serial%600==0)logf("HUD captured serial=%llu nativeFrame=%llu draws=%u size=%ux%u fence=%llu",e.image->serial,e.frame,e.draws,e.image->width,e.image->height,value);
 }
}
std::shared_ptr<const GameHudImage> completedGameHud(){
 auto& s=state();std::unique_lock lock(s.mutex,std::try_to_lock);if(!lock.owns_lock())return {};
 std::shared_ptr<const GameHudImage> result;
 const auto completed=s.fence?s.fence->GetCompletedValue():0;if(completed==UINT64_MAX)return {};
 for(auto& e:s.pool)if(e.submitted&&e.image&&e.image->ready<=completed&&(!result||e.image->serial>result->serial))result=e.image;
 return result;
}
void installGameHud(ID3D12Device* device){
 if(!alphaEnabled()||alphaFlatTestEnabled())return;
 static std::once_flag once;std::call_once(once,[&]{
  const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));auto** iggy=reinterpret_cast<void**>(base+gameRva(0x24935b8,0x25d7558));
  if(cinemaGame())installLaserSight();
  installAimHudFilters(base);
  if(!cinemaGame()){
   installStrugglePrompt();
   installControllerPrompts();
  }
  auto expected=GetProcAddress(GetModuleHandleW(L"iggy_w64_final.dll"),"IggyPlayerDraw");
  if(!expected||*iggy!=reinterpret_cast<void*>(expected)){logf("HUD Iggy import mismatch; capture skipped");return;}
  auto& s=state();s.device=device;if(FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&s.fence))))return;
  auto** table=*reinterpret_cast<void***>(device);auto* cell=&table[20];DWORD old{},ignored{};
  if(!VirtualProtect(cell,sizeof(void*),PAGE_READWRITE,&old))return;
  originalRtv=reinterpret_cast<CreateRtv>(*cell);InterlockedExchangePointer(cell,reinterpret_cast<void*>(createRtv));VirtualProtect(cell,sizeof(void*),old,&ignored);
  if(!VirtualProtect(iggy,sizeof(void*),PAGE_READWRITE,&old))return;
  originalIggy=reinterpret_cast<IggyDraw>(*iggy);InterlockedExchangePointer(iggy,reinterpret_cast<void*>(drawIggy));VirtualProtect(iggy,sizeof(void*),old,&ignored);
  logf("HUD Iggy capture installed; gameplay/film/title-menu UI, transparent target, no movie replay");
 });
}
}

#include "internal_graphics.hpp"
#include "cheats.hpp"
#include "framegen_discovery.hpp"
#include "transport.hpp"
#include "draw_probe.hpp"
#include "native_color_capture.hpp"
#include "scene_state.hpp"
#include "native_resolution.hpp"
#include "gpu_diagnostic.hpp"
#include "gpu_performance.hpp"
#include "renderer_path_probe.hpp"
#include <intrin.h>
#include "gameplay_observer.hpp"
#include "first_person.hpp"
#include "camera_hook.hpp"
#include "stall_probe.hpp"
#include <wrl/client.h>
#include <mutex>
#include <map>
#include <cstdarg>
#include <cstdio>
#include <atomic>
#include <d3d12sdklayers.h>
#include <psapi.h>
#include "game_hud.hpp"
#include <set>
using Microsoft::WRL::ComPtr;
static std::mutex logMutex, hookMutex;
static std::map<void**,void*> originals;
static std::map<IDXGISwapChain*,ComPtr<ID3D12CommandQueue>> queues;
static bool graphicsDebugRequested(){wchar_t flag[2]{};GetEnvironmentVariableW(L"THIEF_GRAPHICS_DEBUG",flag,2);return flag[0]==L'1';}
static void enableGraphicsDebug(){
 if(thief::gameBinary()==thief::GameBinary::Unknown||thief::flatGameplayProbeEnabled()||thief::alphaFlatTestEnabled())return;
 initializeGpuDiagnostic();
 installNativeResolutionAdapter();
 static std::once_flag once;std::call_once(once,[]{
  if(!graphicsDebugRequested())return;
  ComPtr<ID3D12Debug> debug;auto hr=D3D12GetDebugInterface(IID_PPV_ARGS(&debug));
  if(SUCCEEDED(hr))debug->EnableDebugLayer();
  logf("D3D12 CPU validation enable hr=%08lx; GPU validation not enabled",hr);
 });
}
static void CALLBACK graphicsMessage(D3D12_MESSAGE_CATEGORY,D3D12_MESSAGE_SEVERITY severity,D3D12_MESSAGE_ID id,LPCSTR text,void*){
 if(severity>D3D12_MESSAGE_SEVERITY_WARNING)return;
 static std::mutex mutex;static std::set<int> seen;static unsigned errors[2]{},warnings[2]{};
 std::lock_guard lock(mutex);
 auto scene=thief::observeScene();unsigned gameplay=scene.kind==thief::NativeScene::GameplayCandidate;
 auto& count=severity==D3D12_MESSAGE_SEVERITY_WARNING?warnings[gameplay]:errors[gameplay];
 if(count>=32||!seen.insert(static_cast<int>(id)+1000000*gameplay).second)return;
 ++count;logf("D3D12 validation scene=%s severity=%d id=%d: %s",thief::sceneName(scene.kind),severity,id,text);
}
static void attachGraphicsDebug(ID3D12CommandQueue* q){
 if(!graphicsDebugRequested())return;
 static std::once_flag once;std::call_once(once,[q]{
  ComPtr<ID3D12Device> device;ComPtr<ID3D12InfoQueue1> info;DWORD cookie{};
  auto hr=q->GetDevice(IID_PPV_ARGS(&device));
  if(SUCCEEDED(hr))hr=device.As(&info);
  if(SUCCEEDED(hr)){info->SetMessageCountLimit(256);hr=info->RegisterMessageCallback(graphicsMessage,D3D12_MESSAGE_CALLBACK_FLAG_NONE,nullptr,&cookie);}
  logf("D3D12 validation callback hr=%08lx cookie=%lu; first 32 unique errors/warnings",hr,cookie);
 });
}
void auditGraphicsHooks() {
 std::lock_guard lock(hookMutex);
 for(auto& [cell,prior]:originals)logf("hook audit cell=%p current=%p original=%p",cell,*cell,prior);
}
void logf(const char* fmt,...) {
 std::lock_guard lock(logMutex); wchar_t path[32768]{};
 GetEnvironmentVariableW(L"THIEF_LOG",path,32768);
 if(!*path) return;
 FILE* f{}; _wfopen_s(&f,path,L"a"); if(!f)return;
 fprintf(f,"[%llu] ",GetTickCount64()); va_list args; va_start(args,fmt); vfprintf(f,fmt,args); va_end(args); fputc('\n',f); fclose(f);
}
static HMODULE realDxgi() { static HMODULE mod=[] { wchar_t p[MAX_PATH]; GetSystemDirectoryW(p,MAX_PATH); wcscat_s(p,L"\\dxgi.dll"); return LoadLibraryW(p); }(); return mod; }
static void sampleMemoryBudget(ID3D12CommandQueue* queue){
 // Correlate stalls with residency/streaming pressure instead of guessing
 // from resolution or total board capacity. Query at most once per5seconds.
 static uint64_t next{};auto now=GetTickCount64();if(now<next)return;next=now+5000;
 static ComPtr<IDXGIAdapter3> adapter;static bool attempted{};
 if(!attempted){attempted=true;ComPtr<ID3D12Device> device;ComPtr<IDXGIFactory4> factory;
  auto create=reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(GetProcAddress(realDxgi(),"CreateDXGIFactory1"));
  if(create&&SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&device)))&&SUCCEEDED(create(IID_PPV_ARGS(&factory))))factory->EnumAdapterByLuid(device->GetAdapterLuid(),IID_PPV_ARGS(&adapter));
 }
 if(!adapter)return;DXGI_QUERY_VIDEO_MEMORY_INFO local{},shared{};IO_COUNTERS io{};
 if(FAILED(adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&local)))return;
 adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL,&shared);GetProcessIoCounters(GetCurrentProcess(),&io);
 const double mb=1.0/(1024*1024);
 logf("GPU residency localMiB=%.1f budgetMiB=%.1f sharedMiB=%.1f processReadMiB=%.1f processWriteMiB=%.1f; process budget, cumulative IO",local.CurrentUsage*mb,local.Budget*mb,shared.CurrentUsage*mb,io.ReadTransferCount*mb,io.WriteTransferCount*mb);
 PROCESS_MEMORY_COUNTERS_EX process{sizeof(process)};
 PERFORMANCE_INFORMATION system{sizeof(system)};
 if(K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process),sizeof(process)) &&
    K32GetPerformanceInfo(&system,sizeof(system))){
  logf("CPU memory processPrivateMiB=%.1f systemCommittedMiB=%.1f systemCommitLimitMiB=%.1f",
       process.PrivateUsage*mb,system.CommitTotal*double(system.PageSize)*mb,system.CommitLimit*double(system.PageSize)*mb);
 }
}
static void patch(void* obj,int slot,void* fn) {
 auto cell=&(*reinterpret_cast<void***>(obj))[slot];
 if(originals.contains(cell))return;
 DWORD old; if(!VirtualProtect(cell,sizeof(void*),PAGE_READWRITE,&old))return;
 originals[cell]=*cell; InterlockedExchangePointer(cell,fn); DWORD ignored; VirtualProtect(cell,sizeof(void*),old,&ignored);
 logf("vtable slot=%d original=%p hook=%p",slot,originals[cell],fn);
}
template<class T> static T original(void* obj,int slot) { std::lock_guard lock(hookMutex); return reinterpret_cast<T>(originals.at(&(*reinterpret_cast<void***>(obj))[slot])); }
static void beforePresent(IDXGISwapChain* s,UINT flags) {
 if(flags & DXGI_PRESENT_TEST)return;
 thief::cheats::poll();
 if(thief::alphaFlatTestEnabled()){
  static std::once_flag once;std::call_once(once,[]{installCameraHook();logf("ALPHA FLAT TEST active: production FP anchor, independent mouse/stick look; no XR, stereo, mouse gate or roomscale injection. F8 toggles FP.");});
  pollCameraToggle();
  static thief::SceneTransitions transitions;static uint64_t next{};static thief::BodyContext body{};
  const auto now=GetTickCount64();if(now>=next){next=now+250;auto scene=thief::observeScene();transitions.update(scene);auto player=thief::observeNativePlayer(scene.manager,false);if(player.body!=body){body=player.body;logf("ALPHA flat body=%s state=%s camera=%s",thief::bodyContextName(body),player.state,scene.name);}}
  return;
 }
 if(thief::flatGameplayProbeEnabled()){thief::pollGameplayProbe();return;}
 pollNativeColorCapture();
 ComPtr<ID3D12CommandQueue> q; { std::lock_guard lock(hookMutex); auto it=queues.find(s); if(it!=queues.end())q=it->second; }
 if(q)sampleMemoryBudget(q.Get());
 if(q)capture(s,q.Get());
 if(q&&gpuDiagnosticEnabled()){ComPtr<ID3D12Device> device;DXGI_SWAP_CHAIN_DESC desc{};
  if(SUCCEEDED(q->GetDevice(IID_PPV_ARGS(&device)))&&SUCCEEDED(s->GetDesc(&desc)))pollGpuDiagnostic(device.Get(),desc.OutputWindow);
 }
}
static void afterPresent(IDXGISwapChain* swap,HRESULT result,UINT flags){
 if(FAILED(result)||(flags&DXGI_PRESENT_TEST))return;
 ComPtr<ID3D12CommandQueue> queue;{std::lock_guard lock(hookMutex);auto found=queues.find(swap);if(found!=queues.end())queue=found->second;}
 if(queue)retryNativeStereoAfterPresent(queue.Get());
}
static HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* s,UINT interval,UINT flags) {
 thief::StallScope stall(thief::StallLane::Present,"mod-capture",!(flags&DXGI_PRESENT_TEST));
 beforePresent(s,flags);stall.phase("native-Present");auto r=original<decltype(&present)>(s,8)(s,interval,flags);stall.phase("after-Present");afterPresent(s,r,flags);static std::atomic<unsigned> frames{};auto n=++frames;if(n==1||n%600==0)logf("desktop Present count=%u hr=%08lx",n,r);return r;
}
static HRESULT STDMETHODCALLTYPE present1(IDXGISwapChain1* s,UINT interval,UINT flags,const DXGI_PRESENT_PARAMETERS* p) {
 thief::StallScope stall(thief::StallLane::Present,"mod-capture",!(flags&DXGI_PRESENT_TEST));
 beforePresent(s,flags);stall.phase("native-Present1");auto r=original<decltype(&present1)>(s,22)(s,interval,flags,p);stall.phase("after-Present");afterPresent(s,r,flags);return r;
}
static HRESULT STDMETHODCALLTYPE setColorSpace(IDXGISwapChain3* s,DXGI_COLOR_SPACE_TYPE space) {
 auto r=original<decltype(&setColorSpace)>(s,38)(s,space);if(SUCCEEDED(r))observeColorSpace(space);return r;
}
static void STDMETHODCALLTYPE executeLists(ID3D12CommandQueue* q,UINT count,ID3D12CommandList* const* lists){
 if(thief::internalGraphicsWork()){
  // Cache only the original COM function per vtable, never a game object.
  static thread_local void** table{};static thread_local decltype(&executeLists) execute{};
  auto current=*reinterpret_cast<void***>(q);
  if(current!=table){execute=original<decltype(&executeLists)>(q,10);table=current;}
  execute(q,count,lists);return;
 }
 observeDrawLists(count,lists);auto execute=original<decltype(&executeLists)>(q,10);
 const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress())-reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uint64_t frame{};unsigned eye{};
 // Only the confirmed native PerformPlatformSubmission; exclude XR, mirror
 // and overlay lists. Native list contents, order and batch boundaries remain.
 if(caller>=thief::gameRva(0x18cf5a0,0x19cc390)&&caller<thief::gameRva(0x18cfa00,0x19cc7f0)&&nativeEyeProfilingTag(frame,eye)){orderDeferredNativeEyeSubmission(q);profileNativeSubmission(q,count,lists,execute,frame,eye);}
 else execute(q,count,lists);
 nativeColorListsSubmitted(q,count,lists);
 thief::hudListsSubmitted(q,count,lists);
}
static void attach(IUnknown* device,IDXGISwapChain* s) {
 ComPtr<ID3D12CommandQueue> q; if(FAILED(device->QueryInterface(IID_PPV_ARGS(&q))) || q->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT)return;
 ComPtr<ID3D12Device> hudDevice;if(SUCCEEDED(q->GetDevice(IID_PPV_ARGS(&hudDevice))))thief::installGameHud(hudDevice.Get());
 std::lock_guard lock(hookMutex); queues[s]=q; patch(s,8,(void*)present);
 wchar_t probe[2]{};GetEnvironmentVariableW(L"THIEF_CAMERA_PROBE",probe,2);if(probe[0]==L'1'&&!thief::alphaFlatTestEnabled())patch(q.Get(),10,(void*)executeLists);
 ComPtr<IDXGISwapChain1> s1; if(SUCCEEDED(s->QueryInterface(IID_PPV_ARGS(&s1))))patch(s1.Get(),22,(void*)present1);
 ComPtr<IDXGISwapChain3> s3; if(SUCCEEDED(s->QueryInterface(IID_PPV_ARGS(&s3))))patch(s3.Get(),38,(void*)setColorSpace);
 logf("D3D12 swapchain=%p directQueue=%p",s,q.Get());
 attachGraphicsDebug(q.Get());
}
static HRESULT STDMETHODCALLTYPE createSwap(IDXGIFactory* f,IUnknown* d,DXGI_SWAP_CHAIN_DESC* desc,IDXGISwapChain** out) {
 auto r=original<decltype(&createSwap)>(f,10)(f,d,desc,out); if(SUCCEEDED(r))attach(d,*out); return r;
}
static HRESULT STDMETHODCALLTYPE createHwnd(IDXGIFactory2* f,IUnknown* d,HWND w,const DXGI_SWAP_CHAIN_DESC1* desc,const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* full,IDXGIOutput* restrictOutput,IDXGISwapChain1** out) {
 auto r=original<decltype(&createHwnd)>(f,15)(f,d,w,desc,full,restrictOutput,out); if(SUCCEEDED(r))attach(d,*out); return r;
}
static void factory(IUnknown* obj) {
 if(thief::gameBinary()==thief::GameBinary::Unknown)return;
 static std::once_flag titleReport;std::call_once(titleReport,[]{logf("Collection title=%s mode=%s",thief::lostLegacy()?"tll":"u4",thief::cinemaGame()?"cinema_game":"full_vr");});
 // NGX selects its runtime at the first game initialization in both titles.
 thief::installFramegenDiscovery(obj);
 if(!thief::lostLegacy())thief::installGameplayProbe();
 thief::installAlphaInput();
 ComPtr<IDXGIFactory> f; if(FAILED(obj->QueryInterface(IID_PPV_ARGS(&f))))return;
 std::lock_guard lock(hookMutex); patch(f.Get(),10,(void*)createSwap);
 ComPtr<IDXGIFactory2> f2; if(SUCCEEDED(obj->QueryInterface(IID_PPV_ARGS(&f2))))patch(f2.Get(),15,(void*)createHwnd);
}
extern "C" HRESULT WINAPI ThiefCreateDXGIFactory(REFIID iid,void** out) { enableGraphicsDebug(); auto fn=(HRESULT(WINAPI*)(REFIID,void**))GetProcAddress(realDxgi(),"CreateDXGIFactory"); auto r=fn(iid,out); if(SUCCEEDED(r))factory((IUnknown*)*out); return r; }
extern "C" HRESULT WINAPI ThiefCreateDXGIFactory1(REFIID iid,void** out) { enableGraphicsDebug(); auto fn=(HRESULT(WINAPI*)(REFIID,void**))GetProcAddress(realDxgi(),"CreateDXGIFactory1"); auto r=fn(iid,out); if(SUCCEEDED(r))factory((IUnknown*)*out); return r; }
extern "C" HRESULT WINAPI ThiefCreateDXGIFactory2(UINT flags,REFIID iid,void** out) { enableGraphicsDebug(); auto fn=(HRESULT(WINAPI*)(UINT,REFIID,void**))GetProcAddress(realDxgi(),"CreateDXGIFactory2"); auto r=fn(flags,iid,out); logf("CreateDXGIFactory2 hr=%08lx",r); if(SUCCEEDED(r))factory((IUnknown*)*out); return r; }
extern "C" HRESULT WINAPI ThiefDXGIGetDebugInterface1(UINT flags,REFIID iid,void** out) { auto fn=(HRESULT(WINAPI*)(UINT,REFIID,void**))GetProcAddress(realDxgi(),"DXGIGetDebugInterface1"); return fn(flags,iid,out); }
extern "C" HRESULT WINAPI ThiefDXGIDeclareAdapterRemovalSupport() { auto fn=(HRESULT(WINAPI*)())GetProcAddress(realDxgi(),"DXGIDeclareAdapterRemovalSupport"); return fn?fn():E_NOTIMPL; }
BOOL WINAPI DllMain(HINSTANCE h,DWORD reason,LPVOID) { if(reason==DLL_PROCESS_ATTACH)DisableThreadLibraryCalls(h); return TRUE; }

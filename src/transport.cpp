#include "portrait_inspection.hpp"
#include "shared_image.hpp"
#include "internal_graphics.hpp"
#include "transport.hpp"
#include "transport_hotkey.hpp"
#include "diagnostic_input.hpp"
#include "controller_tracking.hpp"
#include "first_person.hpp"
#include "locomotion/cinema_policy.hpp"
#include "contracts.hpp"
#include "engine_probe.hpp"
#include "color_transfer.hpp"
#include "xr_color_policy.hpp"
#include "cinema_canvas.hpp"
#include "cinema_gamepad.hpp"
#include "cinema_trace.hpp"
#include "cinema_room.hpp"
#include "room_bootstrap.hpp"
#include "cinema_room_client.hpp"
#include "scene_state.hpp"
#include "menu_pointer_policy.hpp"
#include "camera_hook.hpp"
#include "render_probe.hpp"
#include "stereo_bridge.hpp"
#include "frame_generation.hpp"
#include "framegen/real_frame_submission.hpp"
#include "xr_frame_policy.hpp"
#include "xr_layer_compat.hpp"
#include "xr_output_timing.hpp"
#include "renderer_path_probe.hpp"
#include "draw_probe.hpp"
#include "stereo_timing.hpp"
#include "stall_probe.hpp"
#include <openxr/openxr_platform.h>
#include "xr_math/cinema_quad.hpp"
#include "features/pacing/slot_choice.hpp"
#include <wrl/client.h>
#include <mutex>
#include <thread>
#include <vector>
#include <atomic>
#include <algorithm>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
#define XR_FUNCTIONS(X) X(xrCreateInstance) X(xrGetSystem) X(xrGetD3D12GraphicsRequirementsKHR) X(xrCreateSession) X(xrCreateReferenceSpace) X(xrEnumerateSwapchainFormats) X(xrCreateSwapchain) X(xrEnumerateSwapchainImages) X(xrPollEvent) X(xrBeginSession) X(xrEndSession) X(xrWaitFrame) X(xrBeginFrame) X(xrEndFrame) X(xrAcquireSwapchainImage) X(xrWaitSwapchainImage) X(xrReleaseSwapchainImage) X(xrLocateSpace) X(xrLocateViews) X(xrDestroySwapchain) X(xrDestroySpace) X(xrDestroySession) X(xrDestroyInstance)
struct XrApi {
#define DECL(n) PFN_##n n{};
 XR_FUNCTIONS(DECL)
#undef DECL
 PFN_xrGetInstanceProcAddr get{};
 void load(XrInstance instance) {
#define LOAD(n) get(instance,#n,reinterpret_cast<PFN_xrVoidFunction*>(&n));
 XR_FUNCTIONS(LOAD)
#undef LOAD
 }
};
static void check(HRESULT r,const char* op) { if(FAILED(r)){logf("D3D12 %s failed %08lx",op,r);throw std::runtime_error(op);} }
static void xrcheck(XrResult r,const char* op) { if(XR_FAILED(r)){logf("XR %s failed %d",op,r);throw std::runtime_error(op);} }
static D3D12_RESOURCE_BARRIER barrier(ID3D12Resource* r,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
 D3D12_RESOURCE_BARRIER b{}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};return b;
}
#include "stereo_presenter.hpp"
#include "menu_pointer_layers.hpp"
#include "present_readback.hpp"
#include "performance_overlay.hpp"
#include "game_hud_layer.hpp"
#include "community_motion.hpp"
#include "community_cinema.hpp"
#include "struggle_prompt_layer.hpp"
#include "pause_bindings_layer.hpp"
static std::atomic<DXGI_COLOR_SPACE_TYPE> gameColorSpace{DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709};
void observeColorSpace(DXGI_COLOR_SPACE_TYPE space){gameColorSpace=space;logf("game SetColorSpace1=%u",space);}
static XrRect2Di nativeCinemaRect(uint32_t width,uint32_t height){
 const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
 std::array<uint32_t,4> native{};
 if(!thief::readField(base+thief::gameRva(0x6532f10,0x66e7050),native))native={};
 const auto r=thief::cinemaCanvasRect(width,height,native);
 return {{int32_t(r.x),int32_t(r.y)},{int32_t(r.width),int32_t(r.height)}};
}
struct Slot { ComPtr<ID3D12Resource> texture; ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list; uint64_t fence{},serial{}; DXGI_COLOR_SPACE_TYPE colorSpace{}; thief::SceneStamp scene{};
 ColorTransfer mirror;bool mirrorReady{},mirrorHdr{},mirrorLinear{},cinemaValid{},xrReading{};XrRect2Di cinemaRect{};std::shared_ptr<const thief::StereoPair> mirrorPair;
};
struct Transport {
 std::mutex mutex; ComPtr<ID3D12Device> device; ComPtr<ID3D12CommandQueue> queue; ComPtr<ID3D12Fence> fence;
 Slot slots[3]; uint64_t value{},serial{}; UINT width{},height{}; DXGI_FORMAT format{};
 thief::SceneTransitions scenes;
 PresentReadback readback;
 std::atomic<bool> disabled{false};
 void commands(ComPtr<ID3D12CommandAllocator>& a,ComPtr<ID3D12GraphicsCommandList>& l) {
  check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a)),"allocator");
  check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),nullptr,IID_PPV_ARGS(&l)),"list");excludeDrawList(l.Get());check(l->Close(),"close initial");
 }
 void run();
};
static Transport* transport{};
static std::atomic<uint64_t> outputSize{};
bool matchesGameOutputSize(UINT64 width,UINT height){return width<=UINT_MAX&&outputSize.load()==((width<<32)|height);}
static std::mutex initMutex;
void capture(IDXGISwapChain* swap,ID3D12CommandQueue* queue) {
 try {
  std::lock_guard init(initMutex);
  pollCameraToggle();pollRendererPathProbe();
  flushRenderProbe();
  // Single poll owner under initMutex, including while run() waits for an HMD.
  // Never act on GetAsyncKeyState's shared/consumable "pressed since" low bit.
  static thief::TransportStopHotkey stopHotkey;
  const bool f10Down=debugHotkeyDown(VK_F10);
  DWORD foregroundPid{};if(f10Down)GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
  if(stopHotkey.update(debugHotkeysEnabled(),foregroundPid==GetCurrentProcessId(),f10Down)) {
   disableCameraTracking();if(transport&&!transport->disabled.exchange(true))logf("F10 diagnostic transport stop; Debug Hotkeys enabled, foreground game only");return;
  }
  if(transport && transport->disabled)return;
  ComPtr<IDXGISwapChain3> s; if(FAILED(swap->QueryInterface(IID_PPV_ARGS(&s))))return;
  DXGI_SWAP_CHAIN_DESC windowDesc{};if(SUCCEEDED(swap->GetDesc(&windowDesc)))thief::menuGameWindow(windowDesc.OutputWindow);
  ComPtr<ID3D12Resource> back; check(s->GetBuffer(s->GetCurrentBackBufferIndex(),IID_PPV_ARGS(&back)),"backbuffer");
  auto desc=back->GetDesc();
  outputSize.store((desc.Width<<32)|desc.Height);
  if(!transport) {
   if(!thief::lostLegacy())inspectEngineCandidates();
   transport=new Transport; auto& t=*transport; t.queue=queue;check(queue->GetDevice(IID_PPV_ARGS(&t.device)),"device");
   check(t.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&t.fence)),"fence");
   t.width=(UINT)desc.Width;t.height=desc.Height;t.format=desc.Format;
   logf("capture device=%p size=%ux%u format=%u samples=%u",t.device.Get(),t.width,t.height,t.format,desc.SampleDesc.Count);
   if(desc.SampleDesc.Count!=1)throw std::runtime_error("multisample unsupported");
   for(auto& slot:t.slots) { auto d=desc; d.Flags=D3D12_RESOURCE_FLAG_NONE; D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
    check(t.device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&slot.texture)),"ring texture");t.commands(slot.allocator,slot.list);
   }
   wchar_t only[2]{};GetEnvironmentVariableW(L"THIEF_CAPTURE_ONLY",only,2);
   if(only[0]!=L'1')std::thread([&t]{t.run();}).detach();else logf("capture-only diagnostic: XR disabled");
  }
  auto& t=*transport;
  t.readback.poll(t.fence.Get());
  if(t.queue.Get()!=queue)return;
  if(desc.Width!=t.width || desc.Height!=t.height || desc.Format!=t.format){logf("capture dimensions changed; disabled safely; restart mod for new dimensions");t.disabled=true;return;}
  std::unique_lock lock(t.mutex,std::try_to_lock);if(!lock)return;
  Slot* slot=nullptr;for(auto& candidate:t.slots)if(!candidate.xrReading&&t.fence->GetCompletedValue()>=candidate.fence && (!slot||candidate.serial<slot->serial))slot=&candidate;
  if(!slot)return;
  check(slot->allocator->Reset(),"capture allocator reset");check(slot->list->Reset(slot->allocator.Get(),nullptr),"capture reset");
  slot->mirrorPair.reset(); // This slot's GPU fence has completed.
  const auto captureScene=thief::observeScene();
  auto pair=thief::stereoScene(captureScene)?thief::completedStereoPair():nullptr;
  const bool validPair=pair&&thief::stereoRigMatches(pair->eyes[0].rig,captureScene)&&
   (pair->eyes[0].beforeTemporal||pair->eyes[0].historyIdentity);
  static const bool desktopMirror=thief::alphaFlag("THIEF_DESKTOP_MIRROR",true);
  static bool mirrorOptionReported{};if(!mirrorOptionReported){mirrorOptionReported=true;logf("desktop left-eye mirror enabled=%d; output pass only, no third world render",desktopMirror);}
  // The desktop still receives the immutable left eye. A completed projection
  // pair has no cinema consumer: do not also copy this full-resolution image
  // into the cinema ring. A slot without a new copy must NEVER be offered as a
  // fresh cinema frame, even when the scene changes before the XR thread runs.
  slot->cinemaValid=!(validPair&&nativeStereoPresentationRequested());
  if(slot->cinemaValid){
   slot->cinemaRect=captureScene.documentText?XrRect2Di{{0,0},{int32_t(t.width),int32_t(t.height)}}:nativeCinemaRect(t.width,t.height);
   D3D12_RESOURCE_BARRIER barriers[]={barrier(back.Get(),D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE),barrier(slot->texture.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST)};
   slot->list->ResourceBarrier(2,barriers);slot->list->CopyResource(slot->texture.Get(),back.Get());
   t.readback.record(t.device.Get(),slot->list.Get(),back.Get(),t.value+1);
   for(auto& b:barriers)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
   slot->list->ResourceBarrier(2,barriers);
  }
  if(desktopMirror){
   auto source=validPair?pair->eyes[0].color.Get():slot->texture.Get();auto eyeSize=source->GetDesc();
   if(eyeSize.Width&&eyeSize.Height&&(validPair||slot->cinemaRect.extent.width!=int(t.width)||slot->cinemaRect.extent.height!=int(t.height))){
    const bool hdr=validPair&&pair->eyes[0].linearHdr,linear=validPair&&pair->eyes[0].tonemappedLinear;
    if(!slot->mirrorReady||slot->mirrorHdr!=hdr||slot->mirrorLinear!=linear){
     slot->mirror.initialize(t.device.Get(),desc.Format,hdr,linear,true,!hdr&&!linear);
     slot->mirrorReady=true;slot->mirrorHdr=hdr;slot->mirrorLinear=linear;
    }
    slot->mirrorPair=pair; // Keep immutable left eye alive until this slot retires.
    D3D12_RESOURCE_BARRIER mb[]{barrier(source,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),barrier(back.Get(),D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_RENDER_TARGET)};
    thief::imageBarrier(slot->list.Get(),mb[0]);slot->list->ResourceBarrier(1,mb+1);
    float sx=1,sy=1,ox=0,oy=0;
    if(validPair){
     // The rendered projection determines shape even when eye texels are non-square.
     const auto& f=pair->eyes[0].renderedFov;
     const float spanX=std::tan(f.angleRight)-std::tan(f.angleLeft);
     const float spanY=std::tan(f.angleUp)-std::tan(f.angleDown);
     const float aspect=spanX/spanY;
     if(aspect>0&&std::isfinite(aspect)){
      sx=std::min(1.f,thief::cinemaCanvasAspect/aspect);
      sy=std::min(1.f,aspect/thief::cinemaCanvasAspect);
     }
     ox=(1-sx)*.5f;oy=(1-sy)*.5f;
    }else{
     const auto& rect=slot->cinemaRect;
     sx=float(rect.extent.width)/t.width;sy=float(rect.extent.height)/t.height;
     ox=float(rect.offset.x)/t.width;oy=float(rect.offset.y)/t.height;
    }
    slot->mirror.record(t.device.Get(),slot->list.Get(),source,back.Get(),desc.Format,t.width,t.height,sx,sy,ox,oy);
    for(auto& b:mb)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
    thief::imageBarrier(slot->list.Get(),mb[0]);slot->list->ResourceBarrier(1,mb+1);
    static bool reported{};if(validPair&&!reported){logf("desktop mirror: 16:9 left-eye crop uv=(%.4f,%.4f %.4fx%.4f)",ox,oy,sx,sy);reported=true;}
   }
  }
  if(!slot->cinemaValid){
   t.readback.record(t.device.Get(),slot->list.Get(),back.Get(),t.value+1,D3D12_RESOURCE_STATE_PRESENT);
   static uint64_t skipped{};if(++skipped==1||skipped%600==0)logf("unused cinema copies skipped=%llu; left-eye desktop mirror and GPU lease retained",skipped);
  }
  check(slot->list->Close(),"capture close");ID3D12CommandList* lists[]={slot->list.Get()};queue->ExecuteCommandLists(1,lists);
  slot->fence=++t.value;check(queue->Signal(t.fence.Get(),slot->fence),"capture signal");slot->serial=++t.serial;slot->colorSpace=gameColorSpace.load();slot->scene=t.scenes.update(captureScene);
  if(t.serial==1 || t.serial%600==0)logf("game captured=%llu completedFence=%llu",t.serial,t.fence->GetCompletedValue());
 } catch(const std::exception& e){logf("capture disabled: %s",e.what());if(transport)transport->disabled=true;}
}
void Transport::run() {
 thief::CinemaTraceSession cinemaRecording;
 thief::InternalGraphicsScope graphicsScope;
 XrApi xr; XrInstance instance{};XrSession session{};XrSpace local{},view{};XrSwapchain swapchain{};bool gpuSafe=true,handsAttached=false;
 ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;
 ColorTransfer colorTransfer;
 std::unique_ptr<StereoPresenter<XrApi>> stereoPresenter;
 std::unique_ptr<thief::FrameGenerator> frameGenerator;
 circle::motor::RealFrameSubmission freshSubmission;
 std::unique_ptr<MenuPointerLayers<XrApi>> menuLayers;
 std::unique_ptr<PerformanceOverlay<XrApi>> performanceOverlay;
 std::unique_ptr<GameHudLayer<XrApi>> gameHudLayer;
 std::unique_ptr<StrugglePromptLayer<XrApi>> strugglePromptLayer;
 std::unique_ptr<PauseBindingsLayer<XrApi>> pauseBindings;
 std::unique_ptr<StaticCinemaImage<XrApi>> loadingCard;
 std::unique_ptr<thief::CinemaRoom> cinemaRoom;
 std::future<thief::CinemaRoomLoadResult> loadingRoom;
 ComPtr<ID3D12CommandQueue> presentationQueue;
 ComPtr<ID3D12Fence> presentationFence;uint64_t presentationValue{};
 thief::RoomBootstrapInfo startupPlacement{};bool startupPlacementPending=false;
 thief::RoomBootstrapLink bootstrap;DXGI_FORMAT prewarmedFormat=DXGI_FORMAT_UNKNOWN;
 HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
 try {
  D3D12_COMMAND_QUEUE_DESC presentationDesc{};presentationDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
  if(thief::alphaSettings().cinemaRoom)check(device->CreateCommandQueue(&presentationDesc,IID_PPV_ARGS(&presentationQueue)),"independent XR queue");
  else presentationQueue=queue;
  check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&presentationFence)),"independent XR fence");
  wchar_t bootstrapName[256]{};const auto bootstrapLength=GetEnvironmentVariableW(L"THIEF_ROOM_BOOTSTRAP",bootstrapName,256);
  wchar_t sessionName[192]{};
  const auto sessionLength=GetEnvironmentVariableW(L"THIEF_ROOM_SESSION",sessionName,192);
  const bool hosted=thief::cinemaGame()&&sessionLength&&sessionLength<192&&thief::roomClient::channel.open(sessionName,false);
  if(!hosted&&bootstrapLength&&sessionLength&&sessionLength<192){
   // The title selector starts its sibling directly, inheriting this channel.
   auto next=std::wstring(sessionName)+L".after-"+std::to_wstring(GetCurrentProcessId());
   SetEnvironmentVariableW(L"THIEF_ROOM_BOOTSTRAP",next.c_str());
  }else if(bootstrapLength)SetEnvironmentVariableW(L"THIEF_ROOM_BOOTSTRAP",nullptr);
  bool helperReady=true;
  if(!hosted&&thief::cinemaGame()&&bootstrapLength<256&&std::wstring_view(bootstrapName).find(L".after-")!=std::wstring_view::npos){
   auto name=std::wstring(bootstrapName)+L".ready";
   HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,name.c_str());
   helperReady=ready&&WaitForSingleObject(ready,60000)==WAIT_OBJECT_0;
   if(ready)CloseHandle(ready);
   if(!helperReady)logf("Title-switch room helper unavailable; starting game XR directly");
  }
  if(!hosted&&thief::cinemaGame()&&helperReady&&bootstrapLength&&bootstrapLength<256){
   if(!bootstrap.open(bootstrapName)||!bootstrap.state()||bootstrap.state()->version!=2)throw std::runtime_error("3D Room bootstrap connection lost");
   const auto info=*bootstrap.state();prewarmedFormat=DXGI_FORMAT(info.format);
   XrViewConfigurationView rec[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
   for(unsigned i=0;i<2;++i){rec[i].recommendedImageRectWidth=info.width[i];rec[i].recommendedImageRectHeight=info.height[i];rec[i].maxImageRectWidth=info.maxWidth[i];rec[i].maxImageRectHeight=info.maxHeight[i];}
   if(thief::alphaSettings().cinemaRoom){
    wchar_t asset[32768]{};const auto n=GetEnvironmentVariableW(L"THIEF_ROOM_ASSET",asset,32768);
    if(!n||n>=32768)throw std::runtime_error("3D Room asset missing during handoff");
    loadingRoom=thief::loadCinemaRoomAsync(device.Get(),presentationQueue.Get(),prewarmedFormat,rec,asset);
   }
   // Keep the separate XR app rendering while native startup and D3D room
   // preparation proceed. No headset session from this process yet.
   const auto start=GetTickCount64();uint64_t settled{};
   while(loadingRoom.valid()&&!disabled&&!bootstrap.isClosed()){
    const auto scene=thief::observeScene();const auto now=GetTickCount64();
    const bool content=!scene.loading&&(scene.mainMenu||scene.kind==thief::NativeScene::GameplayCandidate||scene.kind==thief::NativeScene::Cutscene);
    if(!content)settled=0;else if(!settled)settled=now;
    const bool prepared=loadingRoom.wait_for(std::chrono::seconds(0))==std::future_status::ready;
    if(prepared&&((settled&&now-settled>=300)||now-start>=30000))break;
    Sleep(10);
   }
   if(loadingRoom.valid()){
    auto loaded=loadingRoom.get();if(!loaded.error.empty())throw std::runtime_error(loaded.error);
    cinemaRoom=std::move(loaded.room);
   }
   if(!bootstrap.handoff(6000))throw std::runtime_error("3D Room bootstrap did not release XR session");
   startupPlacement=*bootstrap.state();startupPlacementPending=startupPlacement.anchorValid!=0;
   logf("3D Room handoff: game/room prepared in %llu ms; old XR session closed before game session creation",GetTickCount64()-start);
  }

  wchar_t loaderPath[32768]{};GetEnvironmentVariableW(L"THIEF_OPENXR_LOADER",loaderPath,32768);
  auto loader=LoadLibraryExW(loaderPath,nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);if(!loader)throw std::runtime_error("OpenXR loader missing");
  xr.get=(PFN_xrGetInstanceProcAddr)GetProcAddress(loader,"xrGetInstanceProcAddr");if(!xr.get)throw std::runtime_error("OpenXR loader entry missing");if(hosted)xr.get=thief::roomClient::get;xr.load({});
  std::vector<const char*> extensions{XR_KHR_D3D12_ENABLE_EXTENSION_NAME};bool touchPlus=false,touchPro=false,displayRefresh=false,frameController=false,timeConversion=false;
  PFN_xrEnumerateInstanceExtensionProperties enumerateExtensions{};
  if(XR_SUCCEEDED(xr.get(XR_NULL_HANDLE,"xrEnumerateInstanceExtensionProperties",reinterpret_cast<PFN_xrVoidFunction*>(&enumerateExtensions)))&&enumerateExtensions){
   uint32_t n{};if(XR_SUCCEEDED(enumerateExtensions(nullptr,0,&n,nullptr))){std::vector<XrExtensionProperties> available(n,{XR_TYPE_EXTENSION_PROPERTIES});
    if(XR_SUCCEEDED(enumerateExtensions(nullptr,n,&n,available.data())))for(const auto& e:available){
     if(thief::cinemaGame()&&!strcmp(e.extensionName,thief::frameControllerExtension)){frameController=true;extensions.push_back(thief::frameControllerExtension);}
     if(!strcmp(e.extensionName,XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME)){touchPlus=true;extensions.push_back(XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);}
     if(!strcmp(e.extensionName,XR_FB_TOUCH_CONTROLLER_PRO_EXTENSION_NAME)){touchPro=true;extensions.push_back(XR_FB_TOUCH_CONTROLLER_PRO_EXTENSION_NAME);}
     if(!strcmp(e.extensionName,XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME)){displayRefresh=true;extensions.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);}
     if(!strcmp(e.extensionName,XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME)){timeConversion=true;extensions.push_back(XR_KHR_WIN32_CONVERT_PERFORMANCE_COUNTER_TIME_EXTENSION_NAME);}
    }
   }
  }
  logf("XR controller extensions: Touch Plus=%d Touch Pro=%d; base Touch and Index profiles always suggested",touchPlus,touchPro);
  XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};strcpy_s(ci.applicationInfo.applicationName,thief::alphaEnabled()?"KHARVOX THIEF ALPHA-R001":"KHARVOX THIEF");ci.applicationInfo.apiVersion=XR_API_VERSION_1_0;ci.enabledExtensionCount=uint32_t(extensions.size());ci.enabledExtensionNames=extensions.data();
  xrcheck(xr.xrCreateInstance(&ci,&instance),"create instance");xr.load(instance);
  PFN_xrConvertTimeToWin32PerformanceCounterKHR displayToQpc{};
  if(timeConversion)xr.get(instance,"xrConvertTimeToWin32PerformanceCounterKHR",reinterpret_cast<PFN_xrVoidFunction*>(&displayToQpc));
  const bool externalFrameLoop=thief::loadedOfxrBridge();
  PFN_xrGetInstanceProperties instanceProperties{};
  bool runtimePacesCompletedFrames=externalFrameLoop,pimaxRuntime=false;
  thief::deliberateArmJump=false;
  if(XR_SUCCEEDED(xr.get(instance,"xrGetInstanceProperties",reinterpret_cast<PFN_xrVoidFunction*>(&instanceProperties)))&&instanceProperties){
   XrInstanceProperties properties{XR_TYPE_INSTANCE_PROPERTIES};
   if(XR_SUCCEEDED(instanceProperties(instance,&properties))){
    logf("XR active runtime=%s version=%llu",properties.runtimeName,properties.runtimeVersion);
    pimaxRuntime=std::strstr(properties.runtimeName,"Pimax")!=nullptr;
    thief::deliberateArmJump=pimaxRuntime||std::strstr(properties.runtimeName,"VirtualDesktop")||std::strstr(properties.runtimeName,"Virtual Desktop");
    runtimePacesCompletedFrames=thief::xrRuntimePacesCompletedFrames(properties.runtimeName,externalFrameLoop);
   }
  }
  XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};si.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;XrSystemId system{};
  unsigned missing{};
  while(!disabled){auto result=xr.xrGetSystem(instance,&si,&system);if(result==XR_ERROR_FORM_FACTOR_UNAVAILABLE){if(missing++%30==0){logf("XR HMD unavailable (-35); waiting for Virtual Desktop connection");if(missing==1)auditGraphicsHooks();}Sleep(1000);continue;}xrcheck(result,"get HMD system");break;}
  if(disabled)throw std::runtime_error("transport stopped before HMD connected");
  PFN_xrEnumerateViewConfigurationViews enumerateViews{};
  xrcheck(xr.get(instance,"xrEnumerateViewConfigurationViews",reinterpret_cast<PFN_xrVoidFunction*>(&enumerateViews)),"load view recommendations");
  uint32_t viewCount{};
  xrcheck(enumerateViews(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&viewCount,nullptr),"view recommendation count");
  if(viewCount!=2)throw std::runtime_error("unsupported stereo view count");
  XrViewConfigurationView recommendations[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
  xrcheck(enumerateViews(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,2,&viewCount,recommendations),"view recommendations");
  for(unsigned i=0;i<2;++i)logf("XR render target eye=%u recommended=%ux%u max=%ux%u cinemaAllocation=%ux%u; cropped stereo output audit follows first pair",i,recommendations[i].recommendedImageRectWidth,recommendations[i].recommendedImageRectHeight,recommendations[i].maxImageRectWidth,recommendations[i].maxImageRectHeight,width,height);
  XrGraphicsRequirementsD3D12KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR};xrcheck(xr.xrGetD3D12GraphicsRequirementsKHR(instance,system,&req),"D3D12 requirements");auto luid=device->GetAdapterLuid();if(memcmp(&luid,&req.adapterLuid,sizeof(luid)))throw std::runtime_error("XR/game adapter LUID mismatch");
  D3D_FEATURE_LEVEL level=req.minFeatureLevel;D3D12_FEATURE_DATA_FEATURE_LEVELS levels{1,&level,{}};check(device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS,&levels,sizeof(levels)),"XR feature level");
  XrGraphicsBindingD3D12KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D12_KHR};binding.device=device.Get();binding.queue=presentationQueue.Get();XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO};sci.next=&binding;sci.systemId=system;xrcheck(xr.xrCreateSession(instance,&sci,&session),"create session");
  XrReferenceSpaceCreateInfo ri{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};ri.poseInReferenceSpace.orientation.w=1;ri.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;xrcheck(xr.xrCreateReferenceSpace(session,&ri,&local),"local space");ri.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;xrcheck(xr.xrCreateReferenceSpace(session,&ri,&view),"view space");
  wchar_t handsFlag[2]{};GetEnvironmentVariableW(L"THIEF_CONTROLLER_TRACKING",handsFlag,2);
  if(thief::cinemaGame()){
   logf("3D Cinema Game enabled: fixed stereo screen, original game camera/gameplay/HUD; motion controls off, Steam Frame extension=%d",frameController);
   if(hosted&&thief::alphaFlag("THIEF_CINEMA_NATIVE_XBOX",false))thief::enableCinemaXbox();
   if(frameController)thief::attachCinemaGamepad(xr.get,instance,session);
  }
  if(!thief::cinemaGame()&&handsFlag[0]==L'1'){handsAttached=thief::hands::attach(xr.get,instance,session,local,touchPlus,touchPro);logf("THIEF controller tracking attached=%d alphaInput=%d",handsAttached,thief::alphaEnabled());}
  uint32_t count{};xrcheck(xr.xrEnumerateSwapchainFormats(session,0,&count,nullptr),"format count");std::vector<int64_t> formats(count);xrcheck(xr.xrEnumerateSwapchainFormats(session,count,&count,formats.data()),"formats");
  for(auto f:formats)logf("XR supported format=%lld",f);
  const auto colorPlan=thief::xrSdrColorPlan(format,formats);
  const DXGI_FORMAT xrFormat=colorPlan.target;const bool convert=colorPlan.convert;
  if(xrFormat==DXGI_FORMAT_UNKNOWN)throw std::runtime_error("XR offers no correct SDR color-transfer path");
  if(convert)colorTransfer.initialize(device.Get(),xrFormat);
  logf("XR color path source=%u target=%u shaderConversion=%d; native SDR decoded for OpenXR, format support is not color-space equivalence",format,xrFormat,convert);
  XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};sc.usageFlags=(thief::alphaSettings().cinemaRoom?XR_SWAPCHAIN_USAGE_SAMPLED_BIT:0)|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|(convert?0:XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT);sc.format=xrFormat;sc.sampleCount=1;sc.width=width;sc.height=height;sc.faceCount=1;sc.arraySize=1;sc.mipCount=1;xrcheck(xr.xrCreateSwapchain(session,&sc,&swapchain),"create swapchain");
  xrcheck(xr.xrEnumerateSwapchainImages(swapchain,0,&count,nullptr),"image count");std::vector<XrSwapchainImageD3D12KHR> images(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});xrcheck(xr.xrEnumerateSwapchainImages(swapchain,count,&count,(XrSwapchainImageBaseHeader*)images.data()),"images");
  commands(allocator,list);
  stereoPresenter=std::make_unique<StereoPresenter<XrApi>>(xr,session,local,device.Get(),presentationQueue.Get(),xrFormat,recommendations);
  frameGenerator=std::make_unique<thief::FrameGenerator>(device.Get(),queue.Get(),externalFrameLoop);
  menuLayers=std::make_unique<MenuPointerLayers<XrApi>>(xr,session,local,formats);
  performanceOverlay=std::make_unique<PerformanceOverlay<XrApi>>(xr,session,view,device.Get(),presentationQueue.Get(),formats);
  gameHudLayer=std::make_unique<GameHudLayer<XrApi>>(xr,session,local,device.Get(),presentationQueue.Get(),formats);
  strugglePromptLayer=std::make_unique<StrugglePromptLayer<XrApi>>(xr,session,local,device.Get(),presentationQueue.Get(),formats);
  pauseBindings=std::make_unique<PauseBindingsLayer<XrApi>>(xr,session,local,device.Get(),presentationQueue.Get(),formats);
  if(thief::cinemaGame())loadingCard=std::make_unique<StaticCinemaImage<XrApi>>(xr,session,local,device.Get(),presentationQueue.Get(),formats);
  bool awaitingFirstGameImage=bool(loadingCard);
  if(cinemaRoom&&std::find(formats.begin(),formats.end(),int64_t(prewarmedFormat))==formats.end()){cinemaRoom.reset();logf("3D Room handoff format changed; preparing compatible output");}
  if(cinemaRoom)cinemaRoom->attachXr(xr.get,instance,session,local);
  if(!hosted&&thief::alphaSettings().cinemaRoom&&!cinemaRoom){
   try{wchar_t asset[32768]{};const auto n=GetEnvironmentVariableW(L"THIEF_ROOM_ASSET",asset,32768);
    if(!n||n>=32768)throw std::runtime_error("3D Room asset path missing");
    loadingRoom=thief::loadCinemaRoomAsync(device.Get(),presentationQueue.Get(),xrFormat,recommendations,asset);
    logf("3D Room loading asynchronously; XR frame loop and cinema continue during texture preparation");
   }catch(const std::exception& e){logf("3D Room unavailable, keeping normal cinema void: %s",e.what());}
  }
  bool roomLayout=(hosted&&thief::alphaSettings().cinemaRoom)||bool(cinemaRoom)||loadingRoom.valid();
  float cinemaDistance=roomLayout?thief::CinemaRoom::screenDistance:thief::alphaSettings().screenDistance;
  float cinemaWidth=roomLayout?thief::CinemaRoom::screenWidth:thief::alphaSettings().screenWidth;
  uint64_t roomPreviousTime{};bool roomWasVisible{};
  logf("3D Room requested=%d loading=%d; cinema screen width=%.2fm distance=%.2fm; screen transfer unchanged",roomLayout,loadingRoom.valid(),cinemaWidth,cinemaDistance);
  bool menuAttempted=false,menuReady=false;
  thief::MenuPanelLease pointerLease;
  XrCompositionLayerQuad retainedPointerPanel{XR_TYPE_COMPOSITION_LAYER_QUAD};
  uint32_t pointerImageWidth{},pointerImageHeight{};
  installCameraHook();
  installRenderProbe();
  installRendererPathProbe();
  bool running=false,focused=false,visible=false,anchored=false,haveImage=false;uint64_t consumed{},submitted{},presentedEpoch{};XrPosef screen{};screen.orientation.w=1;
  thief::SceneStamp cinemaScene{};
  XrRect2Di cinemaRect{{0,0},{int32_t(width),int32_t(height)}};
  bool gameplayProjectionSeen=false;int lastRoute=-1;
  circle::motor::CinemaEntry cinemaEntry;uint64_t trackingReadySince{},anchorSerial{},menuPlacementSerial{};bool f9Down{};XrTime spaceChangeTime{};
  struct XrLoopTiming {int64_t since{};unsigned frames{},fresh{},discarded{},empty{},rebases{};double sum[7]{},guardMs{},prefetchMs{},guardLateMs{},guardLatePeak{};};XrLoopTiming loopTiming;
  thief::XrOutputTiming outputTiming;
  bool frameOpen=false;XrTime openDisplayTime{};uint64_t frameAttempts{};uint32_t previousLayerCount{};
  thief::XrDisplayCadence displayCadence;
  PFN_xrGetDisplayRefreshRateFB getDisplayRefresh{};
  if(displayRefresh)xr.get(instance,"xrGetDisplayRefreshRateFB",reinterpret_cast<PFN_xrVoidFunction*>(&getDisplayRefresh));
  auto readDisplayRate=[&]{float hz{};if(getDisplayRefresh&&XR_SUCCEEDED(getDisplayRefresh(session,&hz))&&displayCadence.displayRate(hz))logf("XR display refresh queried=%.3f Hz; application throttling excluded from FG cap",hz);};
  readDisplayRate();
  int64_t lastPacingPeriod{};
  // VDXR does not throttle WaitFrame after a discarded frame. Bound retries
  // to the runtime period in WALL time or predicted poses race into the future.
  HANDLE retryTimer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
  if(!retryTimer)retryTimer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
  struct RetryTimerCleanup {HANDLE h;~RetryTimerCleanup(){if(h)CloseHandle(h);}} retryTimerCleanup{retryTimer};
  double retryPeriodMs=0;int64_t previousLoopStart{};thief::XrPhaseGuard phaseGuard;
  double presentationTailMs=1.5;
  logf("XR pose/deadline policy: refresh tracking during producer wait; clockConversion=%d; native non-FG deadline/repeat path, original render poses retained",displayToQpc!=nullptr);
  logf("XR session created; waiting READY; cinema/stereo routing");
  logf("XR Debug Hotkeys=%d; F4 overlay/F9 recenter always enabled; F10=%s",debugHotkeysEnabled(),debugHotkeysEnabled()?"diagnostic stop (foreground game; restart required)":"ignored by mod, available for external overlays");
  thief::beginVrPresence();
  logf("XR frame policy externalOFXR=%d: complete pre-visible synchronization; external bridge closes every frame, native route fresh images only",externalFrameLoop);
  logf("XR wall-clock pacing guard=%s; completed Meta/OFXR frames use xrWaitFrame directly",runtimePacesCompletedFrames?"discard retries only":"all frames (VDXR/unknown runtime)");
  logf("XR phase pacing: intended deadlines, bounded1ms/10%% lateness correction; long stalls rebase, Meta completed frames bypass; CPU submission intervals logged separately");
  while(!disabled) {
   if(loadingRoom.valid()&&loadingRoom.wait_for(std::chrono::seconds(0))==std::future_status::ready){
    auto loaded=loadingRoom.get();cinemaRoom=std::move(loaded.room);
    try{if(!loaded.error.empty())throw std::runtime_error(loaded.error);
     cinemaRoom->attachXr(xr.get,instance,session,local);
     logf("3D Room activated after background load; existing cinema anchor preserved");
    }catch(const std::exception& e){logf("3D Room unavailable, keeping normal cinema void: %s",e.what());if(cinemaRoom&&!cinemaRoom->gpuSafe())throw;cinemaRoom.reset();roomLayout=false;cinemaDistance=thief::alphaSettings().screenDistance;cinemaWidth=thief::alphaSettings().screenWidth;anchored=false;}
   }
   XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};while(xr.xrPollEvent(instance,&ev)==XR_SUCCESS){
    if(ev.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED){auto state=((XrEventDataSessionStateChanged*)&ev)->state;logf("XR session state=%d",state);
     focused=state==XR_SESSION_STATE_FOCUSED;
     visible=focused||state==XR_SESSION_STATE_VISIBLE;
     if(!focused)thief::updateVrPresence(false,visible,false,{},{});
     if(state==XR_SESSION_STATE_READY){XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};bi.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;xrcheck(xr.xrBeginSession(session,&bi),"begin session");running=true;}
     if(state==XR_SESSION_STATE_READY){displayCadence={};lastPacingPeriod=0;previousLoopStart=0;retryPeriodMs=0;phaseGuard={};outputTiming.breakContinuity();performanceOverlay->resetMeasurements();readDisplayRate();}
     if(state==XR_SESSION_STATE_STOPPING){
      if(frameOpen){XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};end.displayTime=openDisplayTime;end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;xr.xrEndFrame(session,&end);frameOpen=false;}
      xr.xrEndSession(session);running=false;
     }
     if(state==XR_SESSION_STATE_EXITING||state==XR_SESSION_STATE_LOSS_PENDING)disabled=true;
    }else if(ev.type==XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB){
     auto change=reinterpret_cast<XrEventDataDisplayRefreshRateChangedFB*>(&ev);
     if(displayCadence.displayRate(change->toDisplayRefreshRate))logf("XR display refresh changed=%.3f Hz",change->toDisplayRefreshRate);
    }else if(ev.type==XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED){
     if(handsAttached)thief::hands::interactionProfilesChanged();
    }else if(ev.type==XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING){
     auto change=reinterpret_cast<XrEventDataReferenceSpaceChangePending*>(&ev);if(change->referenceSpaceType==XR_REFERENCE_SPACE_TYPE_LOCAL)spaceChangeTime=change->changeTime;
    }ev={XR_TYPE_EVENT_DATA_BUFFER};
   }
   if(!running){thief::clearMenuPointer();Sleep(20);continue;}
   // VDXR needs the bound across fresh/discard transitions. Meta's successful
   // frames are already paced by WaitFrame; only abandoned frames need a guard.
   const auto guardStart=thief::performanceTick();
   {
    const auto remaining=phaseGuard.delay(thief::performanceMs(guardStart),thief::performanceMs(previousLoopStart),retryPeriodMs,
     previousLoopStart&&retryPeriodMs>0&&(!runtimePacesCompletedFrames||frameOpen));
    if(remaining>0){
     LARGE_INTEGER due{};due.QuadPart=-std::max<LONGLONG>(1,LONGLONG(remaining*10000));
     if(retryTimer&&SetWaitableTimer(retryTimer,&due,0,nullptr,nullptr,FALSE))WaitForSingleObject(retryTimer,100);
     else Sleep(DWORD(std::ceil(remaining)));
    }
   }
   int64_t loopMarks[8]{};loopMarks[0]=thief::performanceTick();
   const double guardMs=thief::performanceMs(loopMarks[0]-guardStart);
   const double guardLateMs=phaseGuard.lateness(thief::performanceMs(loopMarks[0]));
   thief::StallScope stall(thief::StallLane::XR,"xrWaitFrame",visible);
   previousLoopStart=loopMarks[0];
   XrFrameState fs{XR_TYPE_FRAME_STATE};XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};auto waitResult=xr.xrWaitFrame(session,&wi,&fs);xrcheck(waitResult,"wait frame");loopMarks[1]=thief::performanceTick();
   stall.phase("xrBeginFrame");
   XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};auto beginResult=xr.xrBeginFrame(session,&bi);++frameAttempts;
   if(frameAttempts<=8||XR_FAILED(beginResult))logf("XR frame begin attempt=%llu result=%d previousOpen=%d previousLayers=%u externalOFXR=%d visible=%d shouldRender=%u",frameAttempts,beginResult,frameOpen,previousLayerCount,externalFrameLoop,visible,fs.shouldRender);
   xrcheck(beginResult,"begin frame");loopMarks[2]=thief::performanceTick();
   frameOpen=true;openDisplayTime=fs.predictedDisplayTime;
   stall.phase("tracking-input");
   const XrDuration pacingPeriod=displayCadence.observe(fs.predictedDisplayPeriod);
   retryPeriodMs=std::clamp(double(pacingPeriod)/1e6,4.0,50.0);
   if(pacingPeriod>0&&(!lastPacingPeriod||std::abs(double(pacingPeriod-lastPacingPeriod))>lastPacingPeriod*.005)){
    logf("XR pacing reference=%.3f Hz source=%s appCadence=%.3f Hz; FG producer cap=%.3f real pairs/s",1e9/pacingPeriod,displayCadence.reportedPeriod?"display-rate query/event":"fastest observed (estimate)",1e9/fs.predictedDisplayPeriod,5e8/pacingPeriod);lastPacingPeriod=pacingPeriod;
   }
   if(spaceChangeTime&&fs.predictedDisplayTime>=spaceChangeTime){spaceChangeTime=0;anchored=false;trackingReadySince=0;thief::recenterFirstPerson();}
   XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};xr.xrLocateSpace(view,local,fs.predictedDisplayTime,&head);
   const auto validMask=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
   if(handsAttached)thief::hands::sync(fs.predictedDisplayTime,focused,(head.locationFlags&validMask)==validMask?&head.pose:nullptr);
   if(hosted)thief::updateHostedCinemaPad(thief::roomClient::tracking,focused);
   if(thief::cinemaGame())thief::syncCinemaGamepad(focused);
   thief::updateVrPresence(focused,visible&&fs.shouldRender,(head.locationFlags&validMask)==validMask,head.pose,circle::motor::hands::latest());
   // OpenXR VISIBLE permits rendering without input focus (e.g. SteamVR's
   // dashboard). Keep the view alive; controller actions above still use focused.
   const bool trackingActive=visible;
   updateCameraTracking(head.pose,trackingActive&&fs.shouldRender&&(head.locationFlags&validMask)==validMask);
   XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};locate.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;locate.displayTime=fs.predictedDisplayTime;locate.space=local;
   XrViewState viewState{XR_TYPE_VIEW_STATE};XrView eyeViews[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};uint32_t eyeCount{};
   auto located=xr.xrLocateViews(session,&locate,&viewState,2,&eyeCount,eyeViews);
   constexpr auto eyeMask=XR_VIEW_STATE_POSITION_VALID_BIT|XR_VIEW_STATE_ORIENTATION_VALID_BIT;
   thief::updateStereoRig(eyeViews,head.pose,fs.predictedDisplayTime,XR_SUCCEEDED(located)&&eyeCount==2&&trackingActive&&fs.shouldRender&&(head.locationFlags&validMask)==validMask&&(viewState.viewStateFlags&eyeMask)==eyeMask,cinemaWidth);
   // XR calls remain on their owner thread. Re-locate while waiting rather
   // than freezing the producer's tracking for the whole image wait. Action
   // sync remains once per application frame, so button edges are not repeated.
   auto refreshTracking=[&]{
    XrSpaceLocation h{XR_TYPE_SPACE_LOCATION};
    const auto hr=xr.xrLocateSpace(view,local,fs.predictedDisplayTime,&h);
    XrViewState vs{XR_TYPE_VIEW_STATE};XrView eyes[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};uint32_t count{};
    const auto vr=xr.xrLocateViews(session,&locate,&vs,2,&count,eyes);
    const bool valid=XR_SUCCEEDED(hr)&&XR_SUCCEEDED(vr)&&count==2&&trackingActive&&fs.shouldRender&&
     (h.locationFlags&validMask)==validMask&&(vs.viewStateFlags&eyeMask)==eyeMask;
    updateCameraTracking(h.pose,valid);
    thief::updateStereoRig(eyes,h.pose,fs.predictedDisplayTime,valid,cinemaWidth);
    if(valid){head=h;viewState=vs;eyeCount=count;located=vr;eyeViews[0]=eyes[0];eyeViews[1]=eyes[1];}
   };
   bool f9=(GetAsyncKeyState(VK_F9)&0x8000)!=0;if(f9&&!f9Down)thief::recenterFirstPerson();f9Down=f9;
   if(anchorSerial!=thief::firstPersonRecenterSerial()){anchorSerial=thief::firstPersonRecenterSerial();anchored=false;}
   const bool anchorTracking=trackingActive&&fs.shouldRender&&(head.locationFlags&validMask)==validMask;
   if(anchorTracking){if(!trackingReadySince)trackingReadySince=GetTickCount64();}else{trackingReadySince=0;if(!thief::retainVrPresentation())thief::suspendFirstPerson();}
   auto routeScene=thief::observeScene();
   // Publish input as soon as the new tracked pose exists, before waiting for
   // the producer or either GPU fence. The last displayed screen is the click
   // target until a new screen is presented. Its lease never crosses routes.
   if(!anchored||!pointerLease.matches(routeScene,menuPlacementSerial))pointerLease.clear();
   thief::updateMenuPointer(pointerLease.valid&&menuReady&&anchorTracking?&retainedPointerPanel:nullptr,
    head.pose,thief::hands::latest(),routeScene,menuPlacementSerial,pointerImageWidth,pointerImageHeight);
   thief::CinemaEvent sceneEvent;sceneEvent.kind=thief::CinemaEventKind::Scene;sceneEvent.epoch=thief::stereoRig().epoch;sceneEvent.object=routeScene.controller;sceneEvent.related=routeScene.controllerHandle;
   sceneEvent.flags=unsigned(routeScene.filmImage)|(unsigned(routeScene.nativeMovieOverlay)<<1)|(unsigned(routeScene.mainMenu)<<2)|(unsigned(routeScene.document)<<3)|(unsigned(routeScene.documentText)<<4)|(unsigned(routeScene.documentTransition)<<5)|(unsigned(routeScene.loading)<<6)|(unsigned(routeScene.puzzle)<<7);
   sceneEvent.flags|=(unsigned(thief::stereoScene(routeScene))<<8)|(unsigned(nativeStereoPresentationRequested())<<9)|(unsigned(trackingActive)<<10)|(unsigned(anchorTracking)<<11);
   const unsigned traceRoute=routeScene.loading?6:routeScene.kind==thief::NativeScene::Paused?5:routeScene.mainMenu?3:routeScene.puzzle?4:routeScene.kind==thief::NativeScene::Cutscene?2:routeScene.kind==thief::NativeScene::GameplayCandidate?1:0;
   sceneEvent.reason=traceRoute;sceneEvent.value={double(routeScene.generation),double(routeScene.controllerGeneration),double(routeScene.loadingPhase),routeScene.dt,double(routeScene.manager)};
   thief::cinemaTraceScene(traceRoute,sceneEvent);
   auto pair=fs.shouldRender?thief::completedStereoPair():nullptr;
   stall.phase("framegen-select");
   bool wantsCinema=!thief::stereoScene(routeScene)||!nativeStereoPresentationRequested();
   pair=frameGenerator->select(pair,!wantsCinema&&trackingActive&&fs.shouldRender,pacingPeriod);
   // Circle's once-only handoff: publish tracking first, then wait within the
   // SAME application frame for a fresh real or generated complete pair. Do not
   // insert filler submissions between the midpoint and its pinned endpoint.
   const bool independentCinema=roomLayout&&(wantsCinema||thief::stereoCinemaScene(routeScene));
   const bool freshOnly=!independentCinema&&!wantsCinema&&trackingActive&&fs.shouldRender;
   const auto freshWaitStart=GetTickCount64();
   const auto freshWaitQpc=thief::performanceTick();
   LARGE_INTEGER displayQpc{};
   const bool mappedDeadline=displayToQpc&&XR_SUCCEEDED(displayToQpc(instance,fs.predictedDisplayTime,&displayQpc));
   const double displayMs=mappedDeadline?thief::performanceMs(displayQpc.QuadPart):0;
   const bool nativeRealPacing=!externalFrameLoop&&!thief::frameGenerationRequested();
   // Built-in FG uses the same display deadline, but NEVER the real-image
   // repeat fallback. Expiry does not acknowledge a generated image or its
   // pinned endpoint: select offers that exact output again next XR frame.
   const double waitBudget=!externalFrameLoop?thief::xrFreshWaitBudget(thief::performanceMs(freshWaitQpc),displayMs,retryPeriodMs,presentationTailMs,mappedDeadline):80.;
   double nextTrackingRefresh=2.;
   const auto awaitedEpoch=thief::stereoRig().epoch;
   stall.phase("wait-fresh-pair");
   while(freshSubmission.wait(freshOnly,!disabled,false,pair?pair->serial:0,uint64_t(thief::performanceMs(thief::performanceTick()-freshWaitQpc)))&&
         thief::performanceMs(thief::performanceTick()-freshWaitQpc)+1.0<waitBudget){
    // Sleep(1) may round to the scheduler quantum, especially when the game
    // window is occluded. That defeats an 8ms deadline and a 2ms pose refresh.
    // Reuse the XR-thread timer; no spinning and no global timer-resolution change.
    LARGE_INTEGER pollDue{};pollDue.QuadPart=-10000;
    if(!retryTimer||!SetWaitableTimer(retryTimer,&pollDue,0,nullptr,nullptr,FALSE)||
       WaitForSingleObject(retryTimer,20)!=WAIT_OBJECT_0)break;
    if(thief::performanceMs(thief::performanceTick()-freshWaitQpc)>=nextTrackingRefresh){
     refreshTracking();nextTrackingRefresh=thief::performanceMs(thief::performanceTick()-freshWaitQpc)+2.;
    }
    const auto waitingRig=thief::stereoRig();const auto waitingScene=thief::observeScene();
    if(thief::stereoWaitInvalidated(waitingRig.valid,waitingRig.epoch,awaitedEpoch)||!thief::stereoRigMatches(waitingRig,waitingScene)||!nativeStereoPresentationRequested()){
     thief::CinemaEvent e;e.kind=thief::CinemaEventKind::WaitInvalidated;e.epoch=waitingRig.epoch;e.related=awaitedEpoch;e.reason=!waitingRig.valid?1:waitingRig.epoch!=awaitedEpoch?2:3;e.value[0]=double(GetTickCount64()-freshWaitStart);thief::cinemaTrace(e);
     pair.reset();break;
    }
    pair=frameGenerator->select(thief::completedStereoPair(),true,pacingPeriod);
   }
   // Refresh the route after waiting: pause/quality changes can happen while
   // the producer is busy. A retired pair must not keep the cinema path closed.
   routeScene=thief::observeScene();
   wantsCinema=!thief::stereoScene(routeScene)||!nativeStereoPresentationRequested();
   if(wantsCinema||!freshSubmission.fresh(pair?pair->serial:0)||
      (pair&&(pair->eyes[0].rig.epoch!=thief::stereoRig().epoch||!thief::stereoRigMatches(pair->eyes[0].rig,routeScene))))pair.reset();
   // Only after the bounded fresh-pair wait: keep the last completed eye
   // images during a producer gap on OFXR, with their ORIGINAL render poses.
   // No GPU recopy/release, new pair serial or fabricated fresh/FG sample.
   // Never retain a prior level/menu/recenter epoch into a new route.
   bool heldLegacyCinema=false;
   const bool legacyCinemaGap=thief::lostLegacy()&&routeScene.kind==thief::NativeScene::Cutscene;
   if((externalFrameLoop||independentCinema||nativeRealPacing||legacyCinemaGap)&&!pair&&!wantsCinema&&trackingActive&&fs.shouldRender){
    auto retained=stereoPresenter->retainedPair();
    const auto now=GetTickCount64();
    const bool retainLegacyCinema=legacyCinemaGap&&retained&&retained->eyes[0].rig.cinema&&
       now>=retained->createdAt&&now-retained->createdAt<=45;
    if(retained&&(retainLegacyCinema||((externalFrameLoop||independentCinema||nativeRealPacing)&&
       (externalFrameLoop||retained->eyes[0].rig.cinema||
       thief::xrRetainRealPair(externalFrameLoop,thief::frameGenerationRequested(),retained->generated,true,true))))&&
       retained->eyes[0].rig.epoch==thief::stereoRig().epoch&&thief::stereoRigMatches(retained->eyes[0].rig,routeScene)){
     pair=std::move(retained);heldLegacyCinema=retainLegacyCinema;
    }
   }
   loopMarks[3]=thief::performanceTick();
   const auto freshWaitMs=GetTickCount64()-freshWaitStart;
   stall.phase("cinema-copy");
   if(wantsCinema)gameplayProjectionSeen=false;
   // Never feed partial-eye/native temporal gameplay into the cinema texture.
   // Keep the last menu during startup, then use projection exclusively until
   // a real menu/cutscene frame is ready. Missing pairs must not flash a quad.
   if(fs.shouldRender&&!pair&&wantsCinema){
    std::unique_lock lock(mutex,std::try_to_lock);Slot* newest=nullptr;Slot* ready=nullptr;auto completed=fence->GetCompletedValue();
    if(lock.owns_lock())for(auto& s:slots){if(!s.cinemaValid||s.scene.kind!=routeScene.kind||s.scene.movie!=routeScene.nativeMovieOverlay||s.scene.documentText!=routeScene.documentText)continue;if(s.serial>consumed && (!newest||s.serial>newest->serial))newest=&s;if(s.serial>consumed&&s.fence<=completed&&(!ready||s.serial>ready->serial))ready=&s;}
    circlevr::pacing::SlotOffer offer{newest!=nullptr,newest&&newest->fence<=completed,ready!=nullptr};auto choice=circlevr::pacing::chooseSlot(offer,0);Slot* selected=choice==circlevr::pacing::SlotChoice::TakeNewest?newest:choice==circlevr::pacing::SlotChoice::TakePrevious?ready:nullptr;
    if(selected){
     // Pin only this slot. Do not block native Present/capture while the XR
     // runtime waits for an image or the GPU completes the conversion.
     selected->xrReading=true;
     const auto selectedSerial=selected->serial;const auto selectedScene=selected->scene;const auto selectedRect=selected->cinemaRect;
     lock.unlock();
     if(convert && selected->colorSpace!=DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)throw std::runtime_error("SDR conversion requires SDR game output; disable HDR in game for this prototype");
     uint32_t index{};XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};xrcheck(xr.xrAcquireSwapchainImage(swapchain,&ai,&index),"acquire image");XrSwapchainImageWaitInfo swi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};swi.timeout=XR_INFINITE_DURATION;xrcheck(xr.xrWaitSwapchainImage(swapchain,&swi),"wait image");
     check(allocator->Reset(),"XR allocator reset");check(list->Reset(allocator.Get(),nullptr),"XR list reset");
     if(convert){auto b=barrier(selected->texture.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(1,&b);colorTransfer.record(device.Get(),list.Get(),selected->texture.Get(),images[index].texture,xrFormat,width,height);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);}
     else {D3D12_RESOURCE_BARRIER b[]={barrier(selected->texture.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE),barrier(images[index].texture,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST)};list->ResourceBarrier(2,b);
      D3D12_TEXTURE_COPY_LOCATION dst{images[index].texture,D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX},src{selected->texture.Get(),D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
      for(auto& v:b)std::swap(v.Transition.StateBefore,v.Transition.StateAfter);list->ResourceBarrier(2,b);}
     if(cinemaRoom)cinemaRoom->recordMonoSample(list.Get(),{images[index].texture,false,true,selectedRect,D3D12_RESOURCE_STATE_RENDER_TARGET,xrFormat});
     check(list->Close(),"XR close");ID3D12CommandList* lists[]={list.Get()};
     presentationQueue->ExecuteCommandLists(1,lists);gpuSafe=false;const auto copyFence=++presentationValue;check(presentationQueue->Signal(presentationFence.Get(),copyFence),"XR signal");
     check(presentationFence->SetEventOnCompletion(copyFence,event),"XR completion event");if(WaitForSingleObject(event,2000)!=WAIT_OBJECT_0){allocator.Detach();list.Detach();throw std::runtime_error("GPU timeout; in-flight resources retained until process exit");}gpuSafe=true;
     lock.lock();selected->xrReading=false;lock.unlock();
     if(cinemaRoom)cinemaRoom->monoSampleCompleted();
     XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};xrcheck(xr.xrReleaseSwapchainImage(swapchain,&release),"release image");consumed=selectedSerial;haveImage=true;cinemaScene=selectedScene;cinemaRect=selectedRect;
     if(presentedEpoch!=selectedScene.epoch){presentedEpoch=selectedScene.epoch;logf("XR scene epoch=%llu kind=%s route=cinema source=%ux%u crop=(%d,%d %dx%d) awaiting verified stereo pair",presentedEpoch,thief::sceneName(selectedScene.kind),width,height,cinemaRect.offset.x,cinemaRect.offset.y,cinemaRect.extent.width,cinemaRect.extent.height);}
    }
   }
   loopMarks[4]=thief::performanceTick();
   stall.phase("stereo-copy");
   const auto cinemaHud=pair&&pair->eyes[0].rig.cinema?thief::completedGameHud():nullptr;
   const bool pairReady=pair&&stereoPresenter->present(pair,cinemaHud,cinemaRoom.get(),pimaxRuntime);
   const bool stereoCinema=pairReady&&pair->eyes[0].rig.cinema;
   const bool projection=pairReady&&!stereoCinema;
   loopMarks[5]=thief::performanceTick();
   stall.phase("menu-overlay");
   if(pairReady){gameplayProjectionSeen=true;haveImage=false;}
   bool cinemaAllowed=haveImage&&!gameplayProjectionSeen&&cinemaScene.documentText==routeScene.documentText&&cinemaScene.movie==routeScene.nativeMovieOverlay&&
    (routeScene.kind==thief::NativeScene::GameplayCandidate||cinemaScene.kind==routeScene.kind);
   // A cut can briefly have no completed pair. Keep the same screen anchor
   // throughout the cinematic rather than replacing it on every shot.
   const bool cinemaRoomRoute=roomLayout&&!projection&&(wantsCinema||thief::stereoCinemaScene(routeScene));
   if(!thief::cinemaGame()&&cinemaEntry.update(thief::stereoCinemaScene(routeScene)||(!projection&&(cinemaAllowed||cinemaRoomRoute))))anchored=false;
   if(!anchored&&(awaitingFirstGameImage||stereoCinema||cinemaAllowed||cinemaRoomRoute)&&anchorTracking&&trackingReadySince&&GetTickCount64()-trackingReadySince>=250){
    circlevr::Pose p{{head.pose.orientation.x,head.pose.orientation.y,head.pose.orientation.z,head.pose.orientation.w},{head.pose.position.x,head.pose.position.y,head.pose.position.z}};
    const auto placed=circlevr::xr_math::cinemaQuadPose(p,cinemaDistance);
    screen={{placed.orientation.x,placed.orientation.y,placed.orientation.z,placed.orientation.w},{placed.position.x,placed.position.y,placed.position.z}};anchored=true;
    if(startupPlacementPending){
     const auto& h=head.pose;const auto& q=h.orientation;
     const auto retained=thief::rebaseRoomAnchor(startupPlacement,{h.position.x,h.position.y,h.position.z,thief::roomYaw(q.x,q.y,q.z,q.w)});
     screen.position={retained[0],retained[1],retained[2]};screen.orientation={0,std::sin(retained[3]*.5f),0,std::cos(retained[3]*.5f)};
     startupPlacementPending=false;logf("3D Room bootstrap placement retained relative to tracked head across XR spaces");
    }else if(roomLayout)screen.position.y+=thief::CinemaRoom::screenLift;
    ++menuPlacementSerial;
    logf("cinema anchored AFTER session/tracking/image initialization; yaw only; serial=%llu",anchorSerial);
   }
   XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=local;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;quad.subImage.swapchain=swapchain;quad.subImage.imageRect=cinemaRect;quad.pose=screen;const float panelWidth=cinemaWidth;quad.size={panelWidth,panelWidth/thief::cinemaCanvasAspect};
   if(cinemaScene.documentText&&cinemaRect.extent.height>0&&cinemaRect.extent.width>0){
    const float aspect=float(cinemaRect.extent.width)/cinemaRect.extent.height;
    if(aspect<thief::cinemaCanvasAspect)quad.size.width=quad.size.height*aspect;
    else quad.size.height=quad.size.width/aspect;
   }
   const bool showCinema=!pairReady&&fs.shouldRender&&anchored&&cinemaAllowed;
   const bool stereoMenu=stereoCinema&&anchored&&routeScene.mainMenu;
   XrCompositionLayerQuad filmPanel{XR_TYPE_COMPOSITION_LAYER_QUAD};filmPanel.space=local;filmPanel.pose=screen;
   if(stereoCinema)filmPanel.size={cinemaWidth,cinemaWidth/pair->eyes[0].rig.cinemaAspect};
   XrCompositionLayerQuad hudQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
   // Gameplay keeps its head-following HUD. Cinema/title text is already in
   // both final eye images: never submit a second coplanar copy to the runtime.
   // Calling fill(false) still retires any pending gameplay HUD upload.
   const bool hudLayerReady=gameHudLayer->fill(hudQuad,projection&&anchorTracking,head.pose,anchorSerial);
   const bool hudReady=stereoCinema?stereoPresenter->cinemaHudReady():hudLayerReady;
   if((showCinema||stereoMenu)&&handsAttached&&thief::alphaEnabled()&&thief::alphaSettings().menuPointer&&!menuAttempted){
    menuAttempted=true;
    try{menuReady=menuLayers->initialize(device.Get(),presentationQueue.Get());}
    catch(const std::exception& e){logf("menu pointer visuals unavailable: %s",e.what());if(!menuLayers->gpuSafe())throw;}
   }
   // The title UI uses the SAME screen plane as the stereo background. Map
   // the cropped Flash rectangle back to full native pixels for cursor input;
   // using the eye image's UV crop here would shift every clickable target.
   XrCompositionLayerQuad pointerPanel=stereoMenu?filmPanel:quad;
   if(stereoMenu)pointerPanel.subImage.imageRect=stereoPresenter->cinemaHudInputRect();
   const bool pointerPanelReady=showCinema||(stereoMenu&&hudReady);
   if(pointerPanelReady&&anchored){
    retainedPointerPanel=pointerPanel;pointerImageWidth=stereoMenu?stereoPresenter->cinemaHudInputWidth():width;
    pointerImageHeight=stereoMenu?stereoPresenter->cinemaHudInputHeight():height;
    pointerLease.set(routeScene,menuPlacementSerial);
   }else if(!anchored||!pointerLease.matches(routeScene,menuPlacementSerial))pointerLease.clear();
   const auto pointer=thief::updateMenuPointer(pointerLease.valid&&menuReady&&anchorTracking?&retainedPointerPanel:nullptr,
    head.pose,thief::hands::latest(),routeScene,menuPlacementSerial,pointerImageWidth,pointerImageHeight);
   const XrCompositionLayerBaseHeader* pointerLayers[2]{};
   const unsigned pointerCount=menuLayers->layers(pointer,pointerLayers);
   // Stereo cinema includes UI in its two eye images; gameplay has a HUD layer.
   const XrCompositionLayerBaseHeader* frameLayers[12]{};uint32_t baseLayerCount{};
   const bool roomVisible=thief::showCinemaRoom(bool(cinemaRoom),cinemaRoomRoute,anchored,
    anchorTracking&&XR_SUCCEEDED(located)&&eyeCount==2&&(viewState.viewStateFlags&eyeMask)==eyeMask,fs.shouldRender!=0);
   if(roomVisible){
    const auto now=GetTickCount64();const double dt=roomPreviousTime?double(now-roomPreviousTime)/1000.:0.;roomPreviousTime=now;
    frameLayers[baseLayerCount++]=cinemaRoom->render(eyeViews,screen,nullptr,dt,!showCinema&&!stereoCinema);
   }else roomPreviousTime=0;
   if(roomVisible!=roomWasVisible){roomWasVisible=roomVisible;logf("3D Room visible=%d; environment-only gain, cinema quad unchanged",roomVisible);}
   thief::communityCinema::Film film;
   const auto environmentLayers=baseLayerCount;
   if(projection)frameLayers[baseLayerCount++]=stereoPresenter->layer();
   else if(stereoCinema&&anchored){
    auto layers=frameLayers+baseLayerCount;
    const auto count=stereoPresenter->cinemaLayers(screen,cinemaWidth,layers);
    if(pimaxRuntime&&count==2&&anchorTracking&&XR_SUCCEEDED(located)&&eyeCount==2&&
       (viewState.viewStateFlags&eyeMask)==eyeMask&&film.prepare(layers,eyeViews))
     frameLayers[baseLayerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&film.layer);
    else baseLayerCount+=count;
   }
   else if(showCinema)frameLayers[baseLayerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
   const bool gameImageSubmitted=baseLayerCount>environmentLayers;
   XrCompositionLayerQuad startupQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};bool showingLoading=false;
   if(awaitingFirstGameImage&&loadingCard->fill(startupQuad,!gameImageSubmitted&&anchorTracking&&anchored,quad,loadingScreenPath)){
    frameLayers[baseLayerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&startupQuad);showingLoading=true;
   }
   XrCompositionLayerQuad performanceQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};auto layerCount=baseLayerCount;
   std::array<XrCompositionLayerQuad,3> bindingsQuads{};
   const auto guides=pauseBindings->fill(bindingsQuads,showCinema&&anchorTracking&&thief::controllerGuideScene(routeScene),quad);
   for(unsigned i=0;i<guides;++i)frameLayers[layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&bindingsQuads[i]);
   XrCompositionLayerQuad struggleQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
   const bool portrait=thief::portraitInspectionFresh(thief::portraitInspectionTick.load(std::memory_order_relaxed),GetTickCount64());
   const bool promptReady=strugglePromptLayer->fill(struggleQuad,projection&&fs.shouldRender&&anchorTracking&&focused&&routeScene.kind==thief::NativeScene::GameplayCandidate,head.pose,anchorSerial,portrait);
   if(hudLayerReady)frameLayers[layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&hudQuad);
   if(promptReady)frameLayers[layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&struggleQuad);
   if(showCinema||stereoMenu)for(unsigned i=0;i<pointerCount;++i)frameLayers[layerCount++]=pointerLayers[i];
   const bool panelReady=performanceOverlay->fill(performanceQuad,fs.shouldRender);
   if(panelReady)frameLayers[layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&performanceQuad);
   const uint64_t submittedImage=pairReady?pair->serial:showCinema?(consumed|(1ull<<62)):0;
   const bool freshImage=freshSubmission.fresh(submittedImage);
   // Before visibility, complete empty frames to let the runtime synchronize.
   // In visible gameplay, keep the existing no-repeat/no-black-filler behavior:
   // a missing fresh base image is discarded by the next Begin, not submitted.
   const bool retainedReal=nativeRealPacing&&pairReady&&!pair->generated&&!freshImage;
   const auto submission=thief::xrFrameSubmissionPlan(visible,fs.shouldRender!=0,freshImage,baseLayerCount,layerCount,externalFrameLoop,roomVisible||showingLoading||retainedReal||(heldLegacyCinema&&stereoCinema&&anchored));
   const bool endFrame=submission.endFrame;layerCount=submission.layerCount;
   XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};end.displayTime=fs.predictedDisplayTime;end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;end.layerCount=layerCount;end.layers=layerCount?frameLayers:nullptr;
   loopMarks[6]=thief::performanceTick();
   XrResult result=XR_SUCCESS;
   stall.phase("xrEndFrame");
   if(endFrame){result=xr.xrEndFrame(session,&end);xrcheck(result,"end frame");frameOpen=false;}
   previousLayerCount=endFrame?layerCount:0;
   if(frameAttempts<=8)logf("XR frame end attempt=%llu called=%d result=%d layers=%u fresh=%d externalOFXR=%d",frameAttempts,endFrame,result,layerCount,freshImage,externalFrameLoop);
   loopMarks[7]=thief::performanceTick();
   if(freshOnly){
    if(pairReady&&freshImage){const double tail=thief::performanceMs(loopMarks[7]-loopMarks[3]);presentationTailMs=std::clamp(std::max(tail,presentationTailMs*.95),.5,20.);}
   }
   stall.phase("framegen-prefetch");
   const bool delivered=endFrame&&layerCount&&XR_SUCCEEDED(result);
   if(awaitingFirstGameImage&&gameImageSubmitted&&visible&&delivered&&result==XR_SUCCESS){
    awaitingFirstGameImage=false;logf("Cinema loading card retired on first submitted game image");
   }
   if(delivered&&freshImage)outputTiming.add(thief::performanceMs(loopMarks[7]),pairReady?pair->eyes[0].rig.epoch:0,
    projection?2:stereoCinema?3:1,pairReady&&pair->generated);
   else if(!visible||!fs.shouldRender)outputTiming.breakContinuity();
   frameGenerator->submitted(pair,pairReady&&freshImage&&delivered);
   const double prefetchMs=thief::performanceMs(thief::performanceTick()-loopMarks[7]);
   stall.phase("statistics");
   freshSubmission.accept(submittedImage,(pairReady||showCinema)&&freshImage,delivered);
   loopTiming.fresh+=delivered&&freshImage;loopTiming.discarded+=!endFrame;loopTiming.empty+=endFrame&&!layerCount;
   if(!loopTiming.since)loopTiming.since=loopMarks[0];
   ++loopTiming.frames;loopTiming.guardMs+=guardMs;loopTiming.prefetchMs+=prefetchMs;loopTiming.guardLateMs+=guardLateMs;loopTiming.guardLatePeak=std::max(loopTiming.guardLatePeak,guardLateMs);loopTiming.rebases+=phaseGuard.rebased;for(unsigned i=0;i<7;++i)loopTiming.sum[i]+=thief::performanceMs(loopMarks[i+1]-loopMarks[i]);
   if(thief::performanceMs(loopMarks[7]-loopTiming.since)>=5000){
    const double n=loopTiming.frames;
    logf("XR loop timing frames=%u wait=%.3f begin=%.3f tracking=%.3f cinema=%.3f stereo=%.3f extras=%.3f end=%.3f ms; results=(%d %d %d) focused=%d visible=%d shouldRender=%u layers=%u targetHz=%.2f fresh=%u discarded=%u empty=%u; successful API calls do not prove headset display",loopTiming.frames,loopTiming.sum[0]/n,loopTiming.sum[1]/n,loopTiming.sum[2]/n,loopTiming.sum[3]/n,loopTiming.sum[4]/n,loopTiming.sum[5]/n,loopTiming.sum[6]/n,waitResult,beginResult,result,focused,visible,fs.shouldRender,end.layerCount,1e9/fs.predictedDisplayPeriod,loopTiming.fresh,loopTiming.discarded,loopTiming.empty);
    const double elapsed=thief::performanceMs(loopMarks[0]-loopTiming.since);
    logf("XR cadence loopHz=%.3f displayHz=%.3f predictedHz=%.3f guard=%.3f prefetch=%.3f ms; runtimePacesCompletedFrames=%d",elapsed>0?(n-1)*1000/elapsed:0,1e9/pacingPeriod,1e9/fs.predictedDisplayPeriod,loopTiming.guardMs/n,loopTiming.prefetchMs/n,runtimePacesCompletedFrames);
    const auto percentiles=outputTiming.percentiles();const auto& real=outputTiming.real;const auto& generated=outputTiming.generated;
    logf("XR output intervals samples=%u overflow=%u p50=%.3f p95=%.3f p99=%.3f ms; beforeReal=(n%u mean%.3f min%.3f max%.3f) beforeGenerated=(n%u mean%.3f min%.3f max%.3f); guardWakeLateMean=%.3f peak=%.3f rebases=%u; CPU successful EndFrame spacing, not headset scanout",outputTiming.samples,outputTiming.overflow,percentiles[0],percentiles[1],percentiles[2],real.count,real.mean(),real.minimum,real.maximum,generated.count,generated.mean(),generated.minimum,generated.maximum,loopTiming.guardLateMs/n,loopTiming.guardLatePeak,loopTiming.rebases);
    outputTiming.clearWindow();
    loopTiming={};
   }
   const unsigned metricPresentation=visible&&nativeStereoPresentationConfigured()?thief::stereoPresentation(routeScene):0;
   const bool submittedStereo=delivered&&pairReady&&baseLayerCount>environmentLayers;
   performanceOverlay->sample(metricPresentation,showCinema,submittedStereo?pair.get():nullptr,pacingPeriod,stereoPresenter->outputWidth(),stereoPresenter->outputHeight());
   if(delivered && (++submitted==1||submitted%300==0))logf("XR route=%s accepted=%llu source=%llu period=%.2fms",projection?"stereo-projection":stereoCinema?"stereo-cinema":"mono-cinema",submitted,pairReady?pair->serial:consumed,fs.predictedDisplayPeriod/1e6);
   int route=projection?2:stereoCinema&&baseLayerCount?3:baseLayerCount?1:0;if(route!=lastRoute){logf("XR layer transition route=%d scene=%s pair=%llu; 0=waiting 1=mono-cinema 2=stereo-VR 3=stereo-cinema",route,thief::sceneName(routeScene.kind),pair?pair->serial:0);lastRoute=route;}
   thief::CinemaEvent xrEvent;xrEvent.kind=thief::CinemaEventKind::Xr;xrEvent.reason=unsigned(route);xrEvent.epoch=pair?pair->eyes[0].rig.epoch:sceneEvent.epoch;xrEvent.frame=pair?pair->eyes[0].renderFrame:0;xrEvent.object=pair?pair->serial:0;
   xrEvent.flags=unsigned(delivered)|(unsigned(freshImage)<<1)|(unsigned(pairReady)<<2)|(unsigned(pair&&pair->generated)<<3)|(unsigned(visible)<<4)|(unsigned(fs.shouldRender!=0)<<5);
   xrEvent.value[0]=double(freshWaitMs);for(unsigned i=0;i<7;++i)xrEvent.value[i+1]=thief::performanceMs(loopMarks[i+1]-loopMarks[i]);thief::cinemaTrace(xrEvent);
   static uint64_t rateStart{},rateFrames{},rateUnique{},lastPair{};
   if(pairReady){auto now=GetTickCount64();if(!rateStart)rateStart=now;
    ++rateFrames;if(pair->serial!=lastPair){if(!pair->generated)++rateUnique;lastPair=pair->serial;}
    if(now-rateStart>=3000){logf("XR stereo timing targetHz=%.2f submittedHz=%.2f uniqueRealPairHz=%.2f; FG output/repeats in overlay",1e9/fs.predictedDisplayPeriod,rateFrames*1000.0/(now-rateStart),rateUnique*1000.0/(now-rateStart));rateStart=now;rateFrames=rateUnique=0;}
   }else{rateStart=rateFrames=rateUnique=lastPair=0;}
  }
 }catch(const std::exception& e){logf("XR stopped: %s",e.what());disabled=true;if(bootstrap.state()&&!bootstrap.isClosed())bootstrap.handoff(6000);}
 // A lost runtime is not an explicit request to switch to flat gameplay.
 // Keep the last VR view/input pause even if this session must be restarted.
 if(thief::retainVrPresentation())thief::updateVrPresence(false,false,false,{},{});
 else disableCameraTracking();
 thief::clearMenuPointer();
 if(handsAttached)thief::hands::detach();
 if(thief::cinemaGame())thief::detachCinemaGamepad();
 thief::clearStereoBridge();
 if(stereoPresenter){gpuSafe=gpuSafe&&stereoPresenter->gpuSafe();stereoPresenter->destroy();}
 // Join background preparation before releasing its device/session dependencies.
 if(loadingRoom.valid()){try{auto loaded=loadingRoom.get();gpuSafe=gpuSafe&&(!loaded.room||loaded.room->gpuSafe());}catch(const std::exception& e){logf("3D Room load cleanup: %s",e.what());}}
 if(cinemaRoom){gpuSafe=gpuSafe&&cinemaRoom->gpuSafe();cinemaRoom.reset();}
 if(menuLayers){gpuSafe=gpuSafe&&menuLayers->gpuSafe();menuLayers->destroy();}
 if(performanceOverlay){bool overlaySafe=performanceOverlay->destroy();gpuSafe=gpuSafe&&overlaySafe;}
 if(gameHudLayer){bool hudSafe=gameHudLayer->destroy();gpuSafe=gpuSafe&&hudSafe;}
 if(strugglePromptLayer){bool promptSafe=strugglePromptLayer->destroy();gpuSafe=gpuSafe&&promptSafe;}
 if(pauseBindings){bool bindingsSafe=pauseBindings->destroy();gpuSafe=gpuSafe&&bindingsSafe;}
 if(loadingCard){bool cardSafe=loadingCard->destroy();gpuSafe=gpuSafe&&cardSafe;}
 if(gpuSafe){if(swapchain)xr.xrDestroySwapchain(swapchain);if(view)xr.xrDestroySpace(view);if(local)xr.xrDestroySpace(local);if(session)xr.xrDestroySession(session);if(instance)xr.xrDestroyInstance(instance);}
 else {allocator.Detach();list.Detach();presentationFence.Detach();presentationQueue.Detach();colorTransfer.retainInFlight();}
 if(event)CloseHandle(event);logf("XR worker exited; desktop presentation continues");
}

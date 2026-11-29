#include "room_bootstrap.hpp"
#include "cinema_room.hpp"
#include "cracktro2.hpp"
#include "cracktro_input.hpp"
#include "xr_color_policy.hpp"
#include "alpha_settings.hpp"
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <DirectXMath.h>
#include <vector>
#include <stdexcept>
#include <cstdio>
#include <cstdarg>
using Microsoft::WRL::ComPtr;
// Helper has no game proxy/log subsystem. Launcher captures its optional log.
void logf(const char* format,...){va_list a;va_start(a,format);vfprintf(stderr,format,a);fputc('\n',stderr);va_end(a);}
void excludeDrawList(ID3D12GraphicsCommandList*){}
#include "static_cinema_image.hpp"
#include "cinema_panel_receiver.hpp"
#include "cinema_pad_selector.hpp"
namespace thief {namespace {
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class T>T proc(PFN_xrGetInstanceProcAddr get,XrInstance instance,const char* name){T p{};check(XR_SUCCEEDED(get(instance,name,reinterpret_cast<PFN_xrVoidFunction*>(&p)))&&p,name);return p;}
struct LoadingSwapchains {
 PFN_xrCreateSwapchain xrCreateSwapchain;PFN_xrEnumerateSwapchainImages xrEnumerateSwapchainImages;
 PFN_xrAcquireSwapchainImage xrAcquireSwapchainImage;PFN_xrWaitSwapchainImage xrWaitSwapchainImage;
 PFN_xrReleaseSwapchainImage xrReleaseSwapchainImage;PFN_xrDestroySwapchain xrDestroySwapchain;
};
}
int runRoomBootstrap(const wchar_t* loaderPath,const wchar_t* name,DWORD parentId){
 RoomBootstrapLink link;if(!link.open(name,true))return 10;
 HANDLE parent=OpenProcess(SYNCHRONIZE,FALSE,parentId);if(!parent)return 11;
 XrInstance instance{};XrSession session{};XrSpace local{},view{};bool running=false,exitRequested=false;
 PFN_xrGetInstanceProcAddr get{};std::unique_ptr<CinemaRoom> room;
 LoadingSwapchains loadingApi{};std::unique_ptr<StaticCinemaImage<LoadingSwapchains>> loading;
 ComPtr<ID3D12Device> device;ComPtr<ID3D12CommandQueue> queue;int result=12;
 try{
  auto library=LoadLibraryExW(loaderPath,nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);check(library!=nullptr,"bootstrap XR loader");
  get=reinterpret_cast<PFN_xrGetInstanceProcAddr>(GetProcAddress(library,"xrGetInstanceProcAddr"));check(get!=nullptr,"bootstrap XR entry");
  wchar_t skip[2]{};
  const bool showIntro=!(GetEnvironmentVariableW(L"THIEF_SKIP_CRACKTRO",skip,2)==1&&skip[0]==L'1');
  auto extensions=(showIntro||cinemaGame())?cracktroExtensions(get):std::vector<const char*>{XR_KHR_D3D12_ENABLE_EXTENSION_NAME};XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
  strcpy_s(ci.applicationInfo.applicationName,"KHARVOX THIEF loading room");ci.applicationInfo.apiVersion=XR_API_VERSION_1_0;ci.enabledExtensionCount=uint32_t(extensions.size());ci.enabledExtensionNames=extensions.data();
  check(XR_SUCCEEDED(proc<PFN_xrCreateInstance>(get,{},"xrCreateInstance")(&ci,&instance)),"bootstrap instance");
  XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};si.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;XrSystemId system{};
  check(XR_SUCCEEDED(proc<PFN_xrGetSystem>(get,instance,"xrGetSystem")(instance,&si,&system)),"bootstrap HMD");
  XrViewConfigurationView views[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};uint32_t count{};
  check(XR_SUCCEEDED(proc<PFN_xrEnumerateViewConfigurationViews>(get,instance,"xrEnumerateViewConfigurationViews")(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,2,&count,views))&&count==2,"bootstrap recommendations");
  XrGraphicsRequirementsD3D12KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR};check(XR_SUCCEEDED(proc<PFN_xrGetD3D12GraphicsRequirementsKHR>(get,instance,"xrGetD3D12GraphicsRequirementsKHR")(instance,system,&req)),"bootstrap adapter requirements");
  auto dxgi=LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);check(dxgi!=nullptr,"bootstrap system DXGI");
  auto factoryFn=reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(GetProcAddress(dxgi,"CreateDXGIFactory1"));check(factoryFn!=nullptr,"bootstrap factory entry");
  ComPtr<IDXGIFactory4> factory;ComPtr<IDXGIAdapter1> adapter;check(SUCCEEDED(factoryFn(IID_PPV_ARGS(&factory))),"bootstrap factory");
  check(SUCCEEDED(factory->EnumAdapterByLuid(req.adapterLuid,IID_PPV_ARGS(&adapter))),"bootstrap adapter");
  check(SUCCEEDED(D3D12CreateDevice(adapter.Get(),req.minFeatureLevel,IID_PPV_ARGS(&device))),"bootstrap device");
  D3D12_COMMAND_QUEUE_DESC q{};q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;check(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"bootstrap queue");
  XrGraphicsBindingD3D12KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D12_KHR};binding.device=device.Get();binding.queue=queue.Get();
  XrSessionCreateInfo sc{XR_TYPE_SESSION_CREATE_INFO};sc.next=&binding;sc.systemId=system;
  check(XR_SUCCEEDED(proc<PFN_xrCreateSession>(get,instance,"xrCreateSession")(instance,&sc,&session)),"bootstrap session");
  CracktroInput input;if(showIntro||cinemaGame())input.attach(get,instance,session);
  XrReferenceSpaceCreateInfo ri{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};ri.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;ri.poseInReferenceSpace.orientation.w=1;
  check(XR_SUCCEEDED(proc<PFN_xrCreateReferenceSpace>(get,instance,"xrCreateReferenceSpace")(session,&ri,&local)),"bootstrap local space");
  auto formatsFn=proc<PFN_xrEnumerateSwapchainFormats>(get,instance,"xrEnumerateSwapchainFormats");check(XR_SUCCEEDED(formatsFn(session,0,&count,nullptr)),"bootstrap formats");
  std::vector<int64_t> formats(count);check(XR_SUCCEEDED(formatsFn(session,count,&count,formats.data())),"bootstrap formats");
  const auto format=xrSdrColorPlan(DXGI_FORMAT_R8G8B8A8_UNORM,formats).target;check(format!=DXGI_FORMAT_UNKNOWN,"bootstrap SDR format");
  wchar_t asset[32768]{};auto length=GetEnvironmentVariableW(L"THIEF_ROOM_ASSET",asset,32768);check(length&&length<32768,"bootstrap asset");
  const bool roomEnabled=alphaSettings().cinemaRoom;
  if(showIntro||roomEnabled){room=std::make_unique<CinemaRoom>();room->initialize(get,instance,session,local,device.Get(),queue.Get(),format,views,asset);}
  if(cinemaGame()){
   loadingApi={proc<PFN_xrCreateSwapchain>(get,instance,"xrCreateSwapchain"),proc<PFN_xrEnumerateSwapchainImages>(get,instance,"xrEnumerateSwapchainImages"),
    proc<PFN_xrAcquireSwapchainImage>(get,instance,"xrAcquireSwapchainImage"),proc<PFN_xrWaitSwapchainImage>(get,instance,"xrWaitSwapchainImage"),
    proc<PFN_xrReleaseSwapchainImage>(get,instance,"xrReleaseSwapchainImage"),proc<PFN_xrDestroySwapchain>(get,instance,"xrDestroySwapchain")};
   loading=std::make_unique<StaticCinemaImage<LoadingSwapchains>>(loadingApi,session,local,device.Get(),queue.Get(),formats);
  }
  std::unique_ptr<Cracktro2> intro;
  if(showIntro)intro=std::make_unique<Cracktro2>(std::filesystem::path(asset).parent_path().parent_path()/"cracktro2");
  const auto dismissed=OpenEventW(EVENT_MODIFY_STATE,FALSE,(std::wstring(name)+L".dismissed").c_str());
  check(dismissed!=nullptr,"bootstrap dismissal event");
  struct EventOwner {HANDLE handle;~EventOwner(){CloseHandle(handle);}} dismissal{dismissed};
  bool focused=false,playing=showIntro;uint64_t introStart{};
  RoomBootstrapInfo info;info.format=format;for(unsigned i=0;i<2;++i){info.width[i]=views[i].recommendedImageRectWidth;info.height[i]=views[i].recommendedImageRectHeight;info.maxWidth[i]=views[i].maxImageRectWidth;info.maxHeight[i]=views[i].maxImageRectHeight;}link.publish(info);
  const auto poll=proc<PFN_xrPollEvent>(get,instance,"xrPollEvent");const auto wait=proc<PFN_xrWaitFrame>(get,instance,"xrWaitFrame");
  const auto begin=proc<PFN_xrBeginFrame>(get,instance,"xrBeginFrame");const auto end=proc<PFN_xrEndFrame>(get,instance,"xrEndFrame");
  const auto locate=proc<PFN_xrLocateViews>(get,instance,"xrLocateViews");
  CinemaPadSelector padSelector;
  CinemaChannel channel;
  std::unique_ptr<CinemaPanelReceiver<LoadingSwapchains>> receiver;
  if(cinemaGame()&&channel.open(name,true)){
   channel.data->adapter=device->GetAdapterLuid();channel.data->format=format;std::copy_n(views,2,channel.data->recommendations);
   ri.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
   check(XR_SUCCEEDED(proc<PFN_xrCreateReferenceSpace>(get,instance,"xrCreateReferenceSpace")(session,&ri,&view)),"cinema view space");
   receiver=std::make_unique<CinemaPanelReceiver<LoadingSwapchains>>(loadingApi,session,local,view,device.Get(),queue.Get());
  }
  bool recenterHeld=false;
  bool anchored=false,visible=false,ready=false,done=false;XrPosef screen{};uint64_t previous=GetTickCount64(),exitDeadline{};
  while(!done){
   if((link.stopped()||WaitForSingleObject(parent,0)!=WAIT_TIMEOUT)&&!exitRequested){
    if(!running)break;exitRequested=true;exitDeadline=GetTickCount64()+2000;
    check(XR_SUCCEEDED(proc<PFN_xrRequestExitSession>(get,instance,"xrRequestExitSession")(session)),"bootstrap exit request");
   }
   if(exitRequested&&GetTickCount64()>=exitDeadline)break;
   for(;;){XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};auto r=poll(instance,&event);if(r==XR_EVENT_UNAVAILABLE)break;check(XR_SUCCEEDED(r),"bootstrap events");
    if(event.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING){done=true;break;}
    if(event.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED){auto& e=*reinterpret_cast<XrEventDataSessionStateChanged*>(&event);if(e.session!=session)continue;
     focused=e.state==XR_SESSION_STATE_FOCUSED;visible=e.state==XR_SESSION_STATE_VISIBLE||focused;
     if(e.state==XR_SESSION_STATE_READY){XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};bi.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;check(XR_SUCCEEDED(proc<PFN_xrBeginSession>(get,instance,"xrBeginSession")(session,&bi)),"bootstrap begin session");running=true;}
     if(e.state==XR_SESSION_STATE_STOPPING){proc<PFN_xrEndSession>(get,instance,"xrEndSession")(session);running=false;done=true;}
     if(e.state==XR_SESSION_STATE_EXITING||e.state==XR_SESSION_STATE_LOSS_PENDING)done=true;
    }
   }
   if(done)break;if(!running){Sleep(5);continue;}
   XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};XrFrameState frame{XR_TYPE_FRAME_STATE};check(XR_SUCCEEDED(wait(session,&wi,&frame)),"bootstrap wait");
   XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};check(XR_SUCCEEDED(begin(session,&bi)),"bootstrap begin");
   XrView eyes[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};XrViewState state{XR_TYPE_VIEW_STATE};XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};li.space=local;li.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;li.displayTime=frame.predictedDisplayTime;
   auto located=locate(session,&li,&state,2,&count,eyes);const auto mask=XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT;
   const bool valid=XR_SUCCEEDED(located)&&count==2&&(state.viewStateFlags&mask)==mask;
   const bool recenter=receiver&&focused&&(GetAsyncKeyState(VK_F9)&0x8000);
   if(recenter&&!recenterHeld)anchored=false;recenterHeld=recenter;
   if(valid){const auto& a=eyes[0].pose;const auto& b=eyes[1].pose;
    const auto& qa=a.orientation;const auto& qb=b.orientation;const float sign=qa.x*qb.x+qa.y*qb.y+qa.z*qb.z+qa.w*qb.w<0?-1.f:1.f;
    float x=qa.x+sign*qb.x,y=qa.y+sign*qb.y,z=qa.z+sign*qb.z,w=qa.w+sign*qb.w;
    const float norm=std::sqrt(x*x+y*y+z*z+w*w);check(std::isfinite(norm)&&norm>.001f,"bootstrap head orientation");
    const float yaw=roomYaw(x/norm,y/norm,z/norm,w/norm);
    const std::array<float,4> head{(a.position.x+b.position.x)*.5f,(a.position.y+b.position.y)*.5f,(a.position.z+b.position.z)*.5f,yaw};
    if(!anchored){screen.orientation={0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)};
     const bool inRoom=playing||roomEnabled;
     const float distance=inRoom?CinemaRoom::screenDistance:alphaSettings().screenDistance;
     screen.position={head[0]-std::sin(yaw)*distance,head[1]+(inRoom?CinemaRoom::screenLift:0),head[2]-std::cos(yaw)*distance};anchored=true;}
    link.pose(head,{screen.position.x,screen.position.y,screen.position.z,roomYaw(0,screen.orientation.y,0,screen.orientation.w)});
   }
   const auto now=GetTickCount64();const double dt=double(now-previous)/1000.;previous=now;
   if(ready&&playing&&input.pressed(focused)){
    playing=false;intro->stopMusic();SetEvent(dismissed);if(!roomEnabled&&loading)anchored=false;
    logf("Cracktro 2 dismissed");
   }
   if(receiver){CinemaTracking tracking{};
    for(DWORD i=0;i<4;++i)tracking.padConnected[i]=XInputGetState(i,&tracking.pad[i])==ERROR_SUCCESS;
    if(!playing)tracking.frameConnected=input.frameGamepad(focused,tracking.framePad);
    tracking.activePad=padSelector.choose(tracking.pad,tracking.padConnected,tracking.framePad,tracking.frameConnected,focused&&!playing);
    std::copy_n(eyes,2,tracking.eyes);tracking.time=frame.predictedDisplayTime;tracking.period=frame.predictedDisplayPeriod;tracking.tick=GetTickCount64();tracking.valid=valid&&frame.shouldRender;tracking.focused=focused;tracking.visible=visible;receiver->update(channel,tracking,screen,room.get());}
   const bool haveGame=receiver&&receiver->visible()&&!playing;
   const XrCompositionLayerBaseHeader* layers[10]{};unsigned layerCount=0;
   XrCompositionLayerQuad card{XR_TYPE_COMPOSITION_LAYER_QUAD};
   bool cardVisible=false;
   if(valid&&anchored&&frame.shouldRender){
    const auto* pixels=playing?intro->render(introStart?double(now-introStart)/1000.:0.):nullptr;
    if(room&&(playing||roomEnabled||!loading))layers[layerCount++]=room->render(eyes,screen,nullptr,dt,!haveGame,pixels);
    if(haveGame)layerCount+=receiver->append(layers+layerCount);
    else if(loading&&!playing){
     XrCompositionLayerQuad panel{XR_TYPE_COMPOSITION_LAYER_QUAD};panel.pose=screen;
     const float width=roomEnabled?CinemaRoom::screenWidth:alphaSettings().screenWidth;
     panel.size={width,width*9/16.f};
     if(loading->fill(card,true,panel,loadingScreenPath)){
      layers[layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&card);cardVisible=true;
     }
     if(loading->unavailable()&&!roomEnabled)throw std::runtime_error("Cinema loading image unavailable");
    }
   }
   XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};ei.displayTime=frame.predictedDisplayTime;ei.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;ei.layerCount=layerCount;ei.layers=layerCount?layers:nullptr;
   check(XR_SUCCEEDED(end(session,&ei)),"bootstrap end");
   if(!ready&&layerCount&&visible&&(playing||!loading||cardVisible||loading->unavailable())){ready=true;if(playing){input.pressed(focused);introStart=GetTickCount64();intro->startMusic();}link.markReady();logf("3D Room bootstrap ready: visible tracked frame submitted BEFORE game launch; loading card=%d",cardVisible);}
  }
  result=ready?0:13;
 }catch(const std::exception& e){logf("3D Room bootstrap failed: %s",e.what());}
 // Destroy the old session before the game creates its own. Two foreground
 // OpenXR applications must never compete for headset ownership.
 const bool cardSafe=!loading||loading->destroy();loading.reset();
 const bool safe=cardSafe&&(!room||room->gpuSafe());room.reset();
 if(safe&&get&&instance){if(view)proc<PFN_xrDestroySpace>(get,instance,"xrDestroySpace")(view);if(local)proc<PFN_xrDestroySpace>(get,instance,"xrDestroySpace")(local);if(session)proc<PFN_xrDestroySession>(get,instance,"xrDestroySession")(session);proc<PFN_xrDestroyInstance>(get,instance,"xrDestroyInstance")(instance);}
 if(safe)link.markClosed();CloseHandle(parent);return result;
}
}
